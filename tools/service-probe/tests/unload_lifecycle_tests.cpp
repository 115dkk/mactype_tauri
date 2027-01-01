#include "../../../renderer/unload_lifecycle.h"
#include "../../../renderer/hookCounter.h"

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
        renderer::UnityTrampolineLease faceDone;
        {
            renderer::UnityTrampolineLease nested;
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
