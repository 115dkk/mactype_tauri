#include "../../../renderer/unity_targets.h"
#include "../../../renderer/unload_lifecycle.h"
#include "../../../renderer/hookCounter.h"
#include "../../../renderer/hook_lifecycle.h"

#include <atomic>
#include "test_support.h"
#include <iostream>
#include <optional>
#include <thread>
#include <vector>

namespace {

struct FakeProvider final
{
    renderer::UnloadProviderPreparation preparation =
        renderer::UnloadProviderPreparation::prepared;
    unsigned int prepares = 0;
    unsigned int aborts = 0;
    unsigned int commits = 0;
    bool commitResult = true;
    unsigned int finishes = 0;
    std::optional<HCounter> drawing;
};

renderer::UnloadProviderPreparation PrepareFake(
    void* context,
    DWORD) noexcept
{
    auto& fake = *static_cast<FakeProvider*>(context);
    ++fake.prepares;
    return fake.preparation;
}

void AbortFake(void* context) noexcept
{
    ++static_cast<FakeProvider*>(context)->aborts;
}

bool CommitFake(void* context, DWORD) noexcept
{
    auto& fake = *static_cast<FakeProvider*>(context);
    ++fake.commits;
    fake.drawing.reset();
    return fake.commitResult;
}

void FinishFake(void* context) noexcept
{
    ++static_cast<FakeProvider*>(context)->finishes;
}

renderer::UnloadProviderAdapter Adapter(FakeProvider& fake)
{
    return {&fake, PrepareFake, AbortFake, CommitFake, FinishFake};
}

} // namespace

int main()
{
    using Preparation = renderer::UnloadProviderPreparation;
    renderer::ProviderStopPhase phase;
    auto& coordinator = renderer::ProcessHookCoordinator();
    Require(phase.PrepareStop() == Preparation::alreadyStopped &&
            coordinator.BeginStart() && coordinator.CompleteStart(),
            "dormant provider must not join the stop");
    Require(phase.BeginStartup(false) && phase.PrepareStop() == Preparation::prepared &&
            phase.AbortStop() && phase.Starting(), "rollback lost an unfinished worker");
    Require(phase.PrepareStop() == Preparation::prepared, "could not stop during startup");
    phase.CompleteStartup(false);
    Require(phase.AbortStop() && !phase.Starting() && !phase.Active() &&
            !phase.BeginStartup(true), "a real failure must not be retried on rollback");
    Require(phase.BeginStartup(false) && coordinator.BeginStop() &&
            phase.PrepareStop() == Preparation::prepared, "could not interrupt startup");
    phase.CompleteStartup(false, true);
    Require(phase.AbortStop() && !phase.BeginStartup(true) && coordinator.AbortStop() &&
            phase.BeginStartup(true) && !phase.BeginStartup(true),
            "interrupted startup must resume once, only after coordinator rollback");
    Require(phase.PrepareStop() == Preparation::prepared, "stop did not prepare");
    phase.CompleteStartup(true);
    Require(phase.AbortStop() && phase.Active(), "rollback lost a completed worker");
    Require(phase.PrepareStop() == Preparation::prepared &&
            phase.BeginCommit() == Preparation::prepared && !phase.AbortStop() &&
            phase.PrepareStop() == Preparation::prepared &&
            phase.BeginCommit() == Preparation::prepared, "partial commit must only retry");
    phase.FinishStop();
    Require(phase.PrepareStop() == Preparation::alreadyStopped,
            "finished provider cannot rejoin the drain");

    {
        static renderer::ProviderStopPhase retry;
        static std::mutex state;
        std::unique_lock lock(state);
        Require(retry.BeginStartup(false), "retry setup failed");
        retry.CompleteStartup(false, true);
        Require(retry.BeginStartup(true), "interrupted worker failed to reserve a retry");
        auto prepare = []() -> LONG {
            bool entered = false;
            std::thread loader([&] {
                std::unique_lock initializer(state, std::try_to_lock);
                entered = initializer.owns_lock() &&
                    retry.PrepareStop() == Preparation::unsafeToUnload &&
                    !retry.BeginStartup(true);
            });
            loader.join();
            Require(entered, "loader callback blocked or drain overtook an unpublished worker");
            return ERROR_MOD_NOT_FOUND;
        };
        Require(retry.LaunchWorker(lock, retry.startupWorker, nullptr, prepare) == ERROR_MOD_NOT_FOUND &&
            lock.owns_lock() && !retry.startupWorker, "failed worker launch leaked its reservation");
        retry.CompleteStartup(false);
        Require(retry.PrepareStop() == Preparation::prepared, "failed launch blocked later teardown");
    }

    for (auto nested : {renderer::HookCapability::directWrite, renderer::HookCapability::unityFont}) {
        renderer::ProviderStopPhase outer;
        Require(outer.BeginStartup(false), "outer provider could not start");
        renderer::ProviderStartup startup;
        Require(coordinator.BeginStop() && outer.PrepareStop() == Preparation::prepared,
            "stop did not interrupt enumeration");
        renderer::HookAttemptGuard refused(coordinator, nested, 0x111, true);
        Require(!refused.valid() && outer.AbortStop() && coordinator.AbortStop(),
            "nested provider was not refused and rolled back");
        Require(!outer.CompleteStartup(true, startup) && outer.Active() && !outer.BeginStartup(true),
            "nested refusal restarted an already attached provider");
    }

    unsigned int installed[4]{};
    auto install = [&](unsigned int slot, renderer::ProviderStartup& startup) {
        coordinator.InstallDemand(
            slot ? renderer::HookCapability::direct2D : renderer::HookCapability::directWrite,
            &installed[slot], [](void* count, renderer::ProviderStartup*) -> long {
                ++*static_cast<unsigned int*>(count);
                return NOERROR;
            }, true, 0, &startup);
    };
    Require(phase.BeginStartup(false), "multi-step startup did not begin");
    renderer::ProviderStartup firstStart;
    install(0, firstStart);
    Require(coordinator.BeginStop() && phase.PrepareStop() == Preparation::prepared,
            "could not stop between factory and Direct2D entry hooks");
    for (unsigned int slot = 1; slot < 4; ++slot)
        install(slot, firstStart);
    Require(phase.CompleteStartup(true, firstStart) && phase.AbortStop() &&
            !phase.BeginStartup(true) && coordinator.AbortStop() && phase.BeginStartup(true),
            "factory success must not hide an interrupted Direct2D installation");
    renderer::ProviderStartup resumed;
    for (unsigned int slot = 0; slot < 4; ++slot)
        install(slot, resumed);
    Require(!phase.CompleteStartup(true, resumed) && phase.Active() && !phase.BeginStartup(true),
            "a completed retry must not trigger another start");
    for (auto count : installed)
        Require(count == 1, "rollback must install only the missing entry hooks");

    FakeProvider first;
    FakeProvider unsafe;
    unsafe.preparation = renderer::UnloadProviderPreparation::unsafeToUnload;
    std::array<renderer::UnloadProviderAdapter, 2> providers{
        Adapter(first), Adapter(unsafe)};
    {
        renderer::RendererProviderDrainTransaction drain(
            providers.data(), providers.size());
        Require(!drain.Prepare(),
            "an unsafe provider must reject the whole renderer drain");
    }
    Require(first.prepares == 1 && first.aborts == 1 && first.commits == 0 &&
        unsafe.prepares == 1 && unsafe.aborts == 0 && unsafe.commits == 0,
        "provider preparation rollback did not preserve transactional order");

    FakeProvider commitFailure;
    commitFailure.commitResult = false;
    FakeProvider notYetCommitted;
    providers = {Adapter(commitFailure), Adapter(notYetCommitted)};
    {
        renderer::RendererProviderDrainTransaction drain(
            providers.data(), providers.size());
        Require(drain.Prepare() && !drain.Commit(),
            "a provider commit failure must remain retryable");
    }
    Require(commitFailure.commits == 1 && commitFailure.aborts == 0 &&
        notYetCommitted.commits == 0 && notYetCommitted.aborts == 1,
        "commit failure did not retain the partial provider and abort later work");

    FakeProvider abandonedFirst;
    FakeProvider abandonedSecond;
    providers = {Adapter(abandonedFirst), Adapter(abandonedSecond)};
    {
        renderer::RendererProviderDrainTransaction drain(
            providers.data(), providers.size());
        Require(drain.Prepare(), "valid providers did not prepare");
    }
    Require(abandonedFirst.aborts == 1 && abandonedSecond.aborts == 1,
        "an abandoned prepared drain did not roll back every provider");

    FakeProvider dormant;
    dormant.preparation = renderer::UnloadProviderPreparation::alreadyStopped;
    auto const provider = Adapter(dormant);
    auto const detach = []() -> LONG { return NOERROR; };
    {
        struct { renderer::unity::UnityTargets targets; } state;
        auto lookup = [&]() -> auto& {
            Require(renderer::DetachAfterUnityCalls(detach, 0) == ERROR_BUSY,
                "provider lookup happened before callback admission");
            return state;
        };
        renderer::unity::UnityEntry<int(*)()> faceDone(lookup, renderer::unity::UnityTarget::faceDone);
        Require(!faceDone, "a missing Unity trampoline should select the hook's sentinel");
        {
            renderer::unity::UnityEntry<int(*)()> nested(lookup, renderer::unity::UnityTarget::faceOpen);
        }
        Require(renderer::DetachAfterUnityCalls(detach, 0) == ERROR_BUSY,
            "the paired face must still be able to use the copied trampoline");
    }
    {
        HCounter otherProvider;
        Require(renderer::DetachAfterUnityCalls(detach, 0) == NOERROR,
            "Unity detach must ignore other providers after the last Unity call");
    }
    for (bool reverse : {false, true}) {
        FakeProvider directWrite;
        FakeProvider unity;
        providers = {Adapter(directWrite), Adapter(unity)};
        if (reverse)
            std::swap(providers[0], providers[1]);
        directWrite.drawing.emplace();
        unity.drawing.emplace();
        {
            HCounter inFlight;
            renderer::RendererProviderDrainTransaction drain(providers.data(), providers.size());
            Require(drain.Prepare() && !drain.Commit(0) &&
                directWrite.commits == 1 && unity.commits == 1 &&
                directWrite.finishes == 0 && unity.finishes == 0,
                "both providers must detach before the shared drain and keep their resources");
        }
        renderer::RendererProviderDrainTransaction finish(providers.data(), providers.size());
        Require(finish.Prepare() && finish.Commit(0) &&
            directWrite.finishes == 1 && unity.finishes == 1,
            "retry must release both providers after the last lease exits");
    }
    {
        HCounter gdiLease;
        renderer::RendererProviderDrainTransaction drain(&provider, 1);
        Require(drain.Prepare(), "a dormant provider must allow preparation");
        {
            renderer::RelayTrampolineLease relayLease;
            Require(renderer::DetachAfterRelays(detach, 0) == ERROR_BUSY,
                "detach must protect a relay's copied trampoline");
        }
        Require(renderer::DetachAfterRelays(detach, 0) == NOERROR,
            "an ordinary drawing lease must not block hook detach");
        constexpr DWORD timeout = 32;
        auto const start = GetTickCount64();
        Require(!drain.Commit(timeout),
            "a GDI-only drain must remain retryable while a hook lease is held");
        Require(GetTickCount64() - start >= timeout,
            "the drain returned before the lease deadline");
    }
    renderer::RendererProviderDrainTransaction retry(&provider, 1);
    Require(retry.Prepare() && retry.Commit(0),
        "a retry must complete immediately after the last hook lease exits");

    renderer::UnloadAttemptGate gate;
    Require(gate.TryBegin(), "the first unload attempt must acquire admission");
    Require(gate.active(), "an acquired unload attempt must be observable");
    Require(!gate.TryBegin(), "a concurrent unload attempt must be rejected");
    gate.EndForRetry();
    Require(!gate.active(), "a failed unload must publish retry admission");
    Require(gate.TryBegin(), "a later unload attempt must be able to retry");
    gate.EndForRetry();

    std::atomic<bool> start{false};
    std::atomic<unsigned int> winners{0};
    std::vector<std::thread> threads;
    for (unsigned int index = 0; index < 16; ++index) {
        threads.emplace_back([&] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            if (gate.TryBegin()) {
                winners.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& thread : threads) {
        thread.join();
    }
    Require(winners.load(std::memory_order_relaxed) == 1,
            "exactly one racing unload caller must acquire admission");
    gate.EndForRetry();

    HMODULE const kernel32 = GetModuleHandleW(L"kernel32.dll");
    Require(renderer::AcquireProcessRendererLease(kernel32),
            "a mapped image must be able to acquire an owned module lease");
    Require(renderer::ProcessRendererLeaseHeld(),
            "the process lease must remain published until safe unload takes it");
    HMODULE const lease = renderer::TakeProcessRendererLease();
    Require(lease == kernel32 && !renderer::ProcessRendererLeaseHeld(),
            "taking the process lease must atomically close plain detach admission");
    Require(FreeLibrary(lease) != FALSE,
            "the focused test must release the extra system-module reference");

    std::cout << "Unload lifecycle tests passed.\n";
    return 0;
}
