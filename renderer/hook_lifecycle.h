#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace renderer {

enum class RuntimePhase : unsigned char
{
    uninitialized,
    starting,
    active,
    failed,
    stopping,
};

enum class HookCapability : unsigned char
{
    gdi,
    childInjection,
    directWrite,
    directWriteCore,
    direct2D,
    gdiPlus,
    fontSubstitution,
    unityFont,
};

enum class CapabilityState : unsigned char
{
    unknown,
    pending,
    active,
    unavailable,
    failed,
    stopped,
};

enum class CapabilityReason : unsigned char
{
    none,
    moduleMissing,
    interfaceUnsupported,
    explicitlyDisabled,
    transactionFailed,
    lifecycleStopping,
    initializationFailed,
    antiCheatDetected,
    safetyEvidenceUnavailable,
};

class HookAttempt
{
public:
    [[nodiscard]] bool valid() const noexcept { return sequence_ != 0; }

private:
    friend class HookCoordinator;

    HookCapability capability_ = HookCapability::gdi;
    std::uintptr_t target_ = 0;
    std::uint64_t generation_ = 0;
    std::uint64_t sequence_ = 0;
};

struct CapabilityRecord
{
    HookCapability capability = HookCapability::gdi;
    std::uintptr_t target = 0;
    CapabilityState state = CapabilityState::unknown;
    CapabilityReason reason = CapabilityReason::none;
    bool modulePresent = false;
    unsigned int attempts = 0;
    long status = 0;
    CapabilityReason firstFailureReason = CapabilityReason::none;
    long firstFailureStatus = 0;
};

struct HookLifecycleSnapshot
{
    RuntimePhase phase = RuntimePhase::uninitialized;
    long failureStatus = 0;
    std::uint64_t generation = 0;
    std::uint64_t revision = 0;
    std::vector<CapabilityRecord> capabilities;
};

struct ProviderStartup final
{
    bool cancelled = false;
};

class HookCoordinator
{
public:
    bool BeginStart() noexcept;
    bool CompleteStart() noexcept;
    bool FailStart(long status) noexcept;
    [[nodiscard]] std::unique_lock<std::mutex> TryAdmitInstallation(ProviderStartup* startup = nullptr) noexcept;
    static std::uint64_t ThreadStopRefusals() noexcept;
    bool BeginStop() noexcept;
    bool AbortStop() noexcept;
    bool CompleteStop() noexcept;
	bool ClearForQuietUnload() noexcept;
    void Publish(HookCapability capability, std::uintptr_t target, bool modulePresent,
                 CapabilityReason reason, long status = 0);
    long InstallDemand(HookCapability capability, void* target, long (*install)(void*, ProviderStartup*),
                       bool modulePresent = true, std::uintptr_t evidenceTarget = 0,
                       ProviderStartup* startup = nullptr);
    [[nodiscard]] HookAttempt BeginAttempt(
        HookCapability capability,
        std::uintptr_t target,
        bool modulePresent,
        bool installation = false, ProviderStartup* startup = nullptr);
    bool CompleteAttempt(
        const HookAttempt& attempt,
        bool succeeded,
        CapabilityReason reason,
        long status) noexcept;
    [[nodiscard]] HookLifecycleSnapshot Snapshot() const;
    RuntimePhase phase() const noexcept;
    long failure_status() const noexcept;

private:
    struct CapabilityEntry
    {
        CapabilityRecord record;
        std::uint64_t pendingSequence = 0;
        bool hasFailureEvidence = false;
    };

    mutable std::mutex mutex_;
    std::mutex installationMutex_;
    RuntimePhase phase_ = RuntimePhase::uninitialized;
    RuntimePhase phaseBeforeStop_ = RuntimePhase::uninitialized;
    long failureStatus_ = 0;
    std::uint64_t generation_ = 0;
    std::uint64_t revision_ = 0;
    std::uint64_t nextAttemptSequence_ = 1;
    std::vector<CapabilityEntry> capabilities_;
};

class HookAttemptGuard final
{
public:
    HookAttemptGuard(HookCoordinator& owner, HookCapability capability,
                     std::uintptr_t target, bool modulePresent, ProviderStartup* startup = nullptr)
        : owner_(owner), attempt_(owner.BeginAttempt(capability, target, modulePresent, true, startup)) {}
    HookAttemptGuard(const HookAttemptGuard&) = delete;
    HookAttemptGuard& operator=(const HookAttemptGuard&) = delete;
    ~HookAttemptGuard();
    bool valid() const noexcept { return attempt_.valid(); }
    void Complete(bool succeeded, long status) noexcept;

private:
    HookCoordinator& owner_;
    HookAttempt attempt_;
};

// Process-owned hook state intentionally outlives DLL static destruction. The
// explicit unload path drains it before releasing the renderer image.
HookCoordinator& ProcessHookCoordinator();

template<typename Discover>
void DiscoverHooksOnce(Discover discover)
{
    static std::atomic<bool> loaded{false};
    static std::mutex mutex;
    if (loaded.load(std::memory_order_acquire))
        return;
    std::lock_guard lock(mutex);
    if (loaded.load(std::memory_order_relaxed))
        return;
    // A nested discovery can be refused and the stop rolled back before we return.
    const auto before = HookCoordinator::ThreadStopRefusals();
    discover();
    if (before == HookCoordinator::ThreadStopRefusals())
        loaded.store(true, std::memory_order_release);
}

// Only the worker that was refused knows what a rolled-back stop left undone,
// so it asks again until the hooks are admitted or its own provider stops.
template<typename Install, typename Wait>
bool InstallUnlessStopped(Install install, Wait wait)
{
    for (;;) {
        const auto before = HookCoordinator::ThreadStopRefusals();
        install();
        if (before == HookCoordinator::ThreadStopRefusals())
            return true;
        if (!wait())
            return false;
    }
}

} // namespace renderer
