#pragma once

#include <windows.h>

#include <atomic>
#include <array>
#include <cstddef>

#include "hookCounter.h"
#include "hook_lifecycle.h"
#include "renderer_raii.h"

namespace renderer {

enum class UnloadProviderPreparation : unsigned char
{
	prepared,
	alreadyStopped,
	unsafeToUnload,
};

struct ProviderStartup final
{
	const std::uint64_t before = HookCoordinator::ThreadStopRefusals();
	bool cancelled = false;
	bool Interrupted() const noexcept
	{
		return cancelled || before != HookCoordinator::ThreadStopRefusals();
	}
};

// The adapter's state mutex serializes transitions; workers observe stopping.
class ProviderStopPhase
{
public:
	bool BeginStartup(bool resumeInterrupted) noexcept;
	LONG LaunchStartup(LPTHREAD_START_ROUTINE entry) noexcept;
	void CompleteStartup(bool succeeded, bool interrupted = false) noexcept;
	bool CompleteStartup(bool succeeded, const ProviderStartup& startup) noexcept
	{
		bool const interrupted = startup.Interrupted();
		CompleteStartup(succeeded, interrupted);
		return interrupted;
	}
	bool Starting() const noexcept { return phase_ == Phase::starting; }
	bool Active() const noexcept { return phase_ == Phase::active; }
	UnloadProviderPreparation PrepareStop() noexcept;
	bool AbortStop() noexcept;
	UnloadProviderPreparation BeginCommit() noexcept;
	void FinishStop() noexcept;

	renderer_raii::UniqueHandle startupWorker;
	std::atomic<bool> stopping{false};

private:
	enum class Phase { dormant, starting, interrupted, active, failed, stopping, stopped };
	Phase phase_ = Phase::dormant;
	Phase beforeStop_ = Phase::dormant;
	bool committing_ = false;
};

struct UnloadProviderAdapter final
{
	void* context = nullptr;
	UnloadProviderPreparation (*prepare)(void*, DWORD) noexcept = nullptr;
	void (*abort)(void*) noexcept = nullptr;
	bool (*commit)(void*, DWORD) noexcept = nullptr;
	void (*finish)(void*) noexcept = nullptr;
};

class RendererProviderDrainTransaction final
{
public:
	RendererProviderDrainTransaction(
		const UnloadProviderAdapter* providers,
		std::size_t count) noexcept;
	~RendererProviderDrainTransaction();
	RendererProviderDrainTransaction(
		RendererProviderDrainTransaction&& other) noexcept;
	RendererProviderDrainTransaction& operator=(
		RendererProviderDrainTransaction&& other) noexcept;
	RendererProviderDrainTransaction(
		const RendererProviderDrainTransaction&) = delete;
	RendererProviderDrainTransaction& operator=(
		const RendererProviderDrainTransaction&) = delete;

	bool Prepare(DWORD timeoutMilliseconds = 3000) noexcept;
	void Abort() noexcept;
	bool Commit(DWORD timeoutMilliseconds = 3000) noexcept;

private:
	static constexpr std::size_t kMaximumProviders = 8;
	std::array<UnloadProviderAdapter, kMaximumProviders> providers_{};
	std::array<bool, kMaximumProviders> prepared_{};
	std::size_t count_ = 0;
	bool valid_ = false;
	bool settled_ = false;
};

RendererProviderDrainTransaction MakeProcessRendererProviderDrainTransaction() noexcept;
void AbortRendererStop() noexcept;
LONG DetachProcessHooks();

class RelayTrampolineLease final
{
public:
	RelayTrampolineLease() noexcept;
	~RelayTrampolineLease();

private:
	HCounter hookLease_;
};

LONG DetachAfterRelays(LONG (*detach)(), DWORD timeoutMilliseconds = 3000);

class UnityTrampolineLease final
{
public:
	UnityTrampolineLease() noexcept;
	~UnityTrampolineLease();

private:
	HCounter hookLease_;
};

LONG DetachAfterUnityCalls(LONG (*detach)(), DWORD timeoutMilliseconds);

// Serializes the prepare/commit unload protocol while allowing a failed
// attempt to publish retry admission again.
class UnloadAttemptGate
{
public:
	bool TryBegin() noexcept;
	void EndForRetry() noexcept;
	bool active() const noexcept;

private:
	std::atomic<bool> active_{false};
};

UnloadAttemptGate& ProcessUnloadAttemptGate() noexcept;

// Active renderers keep one owned reference to their own image. A balanced
// caller release of its own LoadLibrary reference cannot unmap live hooks;
// Windows references are not owner-tagged, so unmatched releases are outside
// the supported contract. SafeUnload takes this lease only after quiescence.
bool AcquireProcessRendererLease(HMODULE module) noexcept;
HMODULE TakeProcessRendererLease() noexcept;
bool ProcessRendererLeaseHeld() noexcept;

// Releases renderer-owned heavyweight resources in dependency order. The
// supported callers are SafeUnload and the verified quiet-skip evidence path,
// both of which execute outside the loader lock after admission has closed.
bool DrainProcessRendererResourcesOutsideLoaderLock() noexcept;

} // namespace renderer
