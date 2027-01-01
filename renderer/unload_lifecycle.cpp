#include "unload_lifecycle.h"
#include "hook_lifecycle.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace renderer {

namespace {

std::atomic<HMODULE> g_rendererLease{nullptr};
std::mutex g_relayMutex;
std::condition_variable g_relaysIdle;
unsigned int g_activeRelays = 0;
std::mutex g_unityMutex;
std::condition_variable g_unityIdle;
std::condition_variable g_unityAdmission;
unsigned int g_activeUnityCalls = 0;
thread_local unsigned int g_unityDepth = 0;
bool g_unityDetaching = false;

} // namespace

RelayTrampolineLease::RelayTrampolineLease() noexcept
{
	std::lock_guard lock(g_relayMutex);
	++g_activeRelays;
}

RelayTrampolineLease::~RelayTrampolineLease()
{
	std::lock_guard lock(g_relayMutex);
	if (--g_activeRelays == 0)
		g_relaysIdle.notify_all();
}

LONG DetachAfterRelays(LONG (*detach)(), DWORD timeoutMilliseconds)
{
	std::unique_lock lock(g_relayMutex);
	if (!g_relaysIdle.wait_for(lock, std::chrono::milliseconds(timeoutMilliseconds),
		[] { return g_activeRelays == 0; }))
		return ERROR_BUSY;
	// Keep new relays from copying the old trampoline until Detours replaces it.
	return detach();
}

UnityTrampolineLease::UnityTrampolineLease() noexcept
{
	// FT_Open_Face can re-enter FT_Done_Face while detach waits for the caller.
	if (g_unityDepth++ != 0)
		return;
	std::unique_lock lock(g_unityMutex);
	g_unityAdmission.wait(lock, [] { return !g_unityDetaching; });
	++g_activeUnityCalls;
}

UnityTrampolineLease::~UnityTrampolineLease()
{
	if (--g_unityDepth != 0)
		return;
	std::lock_guard lock(g_unityMutex);
	if (--g_activeUnityCalls == 0)
		g_unityIdle.notify_one();
}

LONG DetachAfterUnityCalls(LONG (*detach)(), DWORD timeoutMilliseconds)
{
	std::unique_lock lock(g_unityMutex);
	g_unityDetaching = true;
	bool const idle = g_unityIdle.wait_for(lock, std::chrono::milliseconds(timeoutMilliseconds),
		[] { return g_activeUnityCalls == 0; });
	LONG const status = idle ? detach() : ERROR_BUSY;
	g_unityDetaching = false;
	g_unityAdmission.notify_all();
	return status;
}

bool ProviderStopPhase::BeginStartup(bool resumeInterrupted) noexcept
{
	if (resumeInterrupted)
	{
		auto const runtime = ProcessHookCoordinator().phase();
		if (phase_ != Phase::interrupted ||
			(runtime != RuntimePhase::active && runtime != RuntimePhase::starting))
			return false;
	}
	if (Starting() || Active() || phase_ == Phase::stopping)
		return false;
	startupWorker.reset();
	stopping.store(false, std::memory_order_release);
	phase_ = Phase::starting;
	return true;
}

LONG ProviderStopPhase::LaunchWorker(std::unique_lock<std::mutex>& lock,
	renderer_raii::UniqueHandle& worker, LPTHREAD_START_ROUTINE entry, LONG (*prepare)())
{
	// A loader callback can reenter the adapter. Stop must not miss an
	// unpublished worker while its creator has dropped the state lock.
	struct Reservation
	{
		std::unique_lock<std::mutex>& lock;
		unsigned& pending;
		~Reservation()
		{
			if (!lock.owns_lock())
				lock.lock();
			--pending;
		}
	} reservation{lock, pendingLaunches_};
	++pendingLaunches_;
	lock.unlock();
	if (prepare)
	{
		LONG const status = prepare();
		if (status != NOERROR)
			return status;
	}
	HMODULE module = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
		reinterpret_cast<LPCWSTR>(entry), &module))
		return static_cast<LONG>(GetLastError());
	renderer_raii::UniqueModuleReference reference(module);
	auto thread = renderer_raii::AdoptHandle(CreateThread(
		nullptr, 0, entry, reference.get(), CREATE_SUSPENDED, nullptr));
	if (!thread)
		return static_cast<LONG>(GetLastError());
	lock.lock();
	worker = std::move(thread);
	reference.release();
	if (ResumeThread(worker.get()) != static_cast<DWORD>(-1))
		return NOERROR;
	LONG const status = static_cast<LONG>(GetLastError());
	worker.reset();
	lock.unlock();
	FreeLibrary(module);
	return status;
}

void ProviderStopPhase::CompleteStartup(bool succeeded, bool interrupted) noexcept
{
	auto& phase = phase_ == Phase::stopping ? beforeStop_ : phase_;
	phase = interrupted ? Phase::interrupted : succeeded ? Phase::active : Phase::failed;
}

UnloadProviderPreparation ProviderStopPhase::PrepareStop() noexcept
{
	if (pendingLaunches_)
		return UnloadProviderPreparation::unsafeToUnload;
	if (phase_ == Phase::dormant || phase_ == Phase::stopped)
		return UnloadProviderPreparation::alreadyStopped;
	if (phase_ != Phase::stopping)
	{
		beforeStop_ = phase_;
		phase_ = Phase::stopping;
		stopping.store(true, std::memory_order_release);
	}
	return UnloadProviderPreparation::prepared;
}

bool ProviderStopPhase::AbortStop() noexcept
{
	if (phase_ != Phase::stopping || committing_)
		return false;
	if (startupWorker && WaitForSingleObject(startupWorker.get(), 0) == WAIT_OBJECT_0)
		startupWorker.reset();
	phase_ = beforeStop_;
	stopping.store(false, std::memory_order_release);
	return true;
}

UnloadProviderPreparation ProviderStopPhase::BeginCommit() noexcept
{
	if (phase_ == Phase::dormant || phase_ == Phase::stopped)
		return UnloadProviderPreparation::alreadyStopped;
	if (phase_ != Phase::stopping)
		return UnloadProviderPreparation::unsafeToUnload;
	committing_ = true;
	return UnloadProviderPreparation::prepared;
}

void ProviderStopPhase::FinishStop() noexcept
{
	startupWorker.reset();
	phase_ = Phase::stopped;
	beforeStop_ = Phase::dormant;
	committing_ = false;
}

RendererProviderDrainTransaction::RendererProviderDrainTransaction(
	const UnloadProviderAdapter* providers,
	std::size_t count) noexcept
{
	if (providers == nullptr || count == 0 || count > kMaximumProviders)
		return;
	for (std::size_t index = 0; index < count; ++index)
	{
		if (providers[index].prepare == nullptr ||
			providers[index].abort == nullptr ||
			providers[index].commit == nullptr ||
			providers[index].finish == nullptr)
			return;
		providers_[index] = providers[index];
	}
	count_ = count;
	valid_ = true;
}

RendererProviderDrainTransaction::~RendererProviderDrainTransaction()
{
	Abort();
}

RendererProviderDrainTransaction::RendererProviderDrainTransaction(
	RendererProviderDrainTransaction&& other) noexcept
	: providers_(other.providers_), prepared_(other.prepared_),
	  count_(other.count_), valid_(other.valid_), settled_(other.settled_)
{
	other.count_ = 0;
	other.valid_ = false;
	other.settled_ = true;
	other.prepared_.fill(false);
}

RendererProviderDrainTransaction&
RendererProviderDrainTransaction::operator=(
	RendererProviderDrainTransaction&& other) noexcept
{
	if (this == &other)
		return *this;
	Abort();
	providers_ = other.providers_;
	prepared_ = other.prepared_;
	count_ = other.count_;
	valid_ = other.valid_;
	settled_ = other.settled_;
	other.count_ = 0;
	other.valid_ = false;
	other.settled_ = true;
	other.prepared_.fill(false);
	return *this;
}

bool RendererProviderDrainTransaction::Prepare(
	DWORD timeoutMilliseconds) noexcept
{
	if (!valid_ || settled_)
		return false;
	for (std::size_t index = 0; index < count_; ++index)
	{
		UnloadProviderPreparation const preparation =
			providers_[index].prepare(
				providers_[index].context, timeoutMilliseconds);
		if (preparation == UnloadProviderPreparation::prepared)
		{
			prepared_[index] = true;
		}
		else if (preparation == UnloadProviderPreparation::unsafeToUnload)
		{
			Abort();
			return false;
		}
	}
	return true;
}

void RendererProviderDrainTransaction::Abort() noexcept
{
	if (settled_)
		return;
	for (std::size_t index = count_; index != 0; --index)
	{
		std::size_t const provider = index - 1;
		if (!prepared_[provider])
			continue;
		providers_[provider].abort(providers_[provider].context);
		prepared_[provider] = false;
	}
	settled_ = true;
}

bool RendererProviderDrainTransaction::Commit(
	DWORD timeoutMilliseconds) noexcept
{
	if (!valid_ || settled_)
		return false;
	const ULONGLONG start = GetTickCount64();
	auto remaining = [=]() noexcept -> DWORD {
		const ULONGLONG elapsed = GetTickCount64() - start;
		return elapsed < timeoutMilliseconds ?
			timeoutMilliseconds - static_cast<DWORD>(elapsed) : 0;
	};
	for (std::size_t index = 0; index < count_; ++index)
	{
		if (!prepared_[index])
			continue;
		if (!providers_[index].commit(
			providers_[index].context, remaining()))
		{
			// A provider commit may have detached part of its state. Leave that
			// provider in its retryable stop phase, but roll back providers that
			// have not begun commit yet.
			prepared_[index] = false;
			for (std::size_t later = count_; later > index + 1; --later)
			{
				std::size_t const provider = later - 1;
				if (prepared_[provider])
				{
					providers_[provider].abort(providers_[provider].context);
					prepared_[provider] = false;
				}
			}
			settled_ = true;
			return false;
		}
	}
	settled_ = true;
	// Dormant providers and retries still have to drain process-wide leases.
	if (!HCounter::wait(remaining()))
		return false;
	for (std::size_t index = 0; index < count_; ++index)
	{
		if (prepared_[index])
			providers_[index].finish(providers_[index].context);
	}
	return true;
}

bool UnloadAttemptGate::TryBegin() noexcept
{
	bool expected = false;
	return active_.compare_exchange_strong(
		expected, true, std::memory_order_acq_rel, std::memory_order_acquire);
}

void UnloadAttemptGate::EndForRetry() noexcept
{
	active_.store(false, std::memory_order_release);
}

bool UnloadAttemptGate::active() const noexcept
{
	return active_.load(std::memory_order_acquire);
}

UnloadAttemptGate& ProcessUnloadAttemptGate() noexcept
{
	static UnloadAttemptGate gate;
	return gate;
}

bool AcquireProcessRendererLease(HMODULE module) noexcept
{
	if (module == nullptr)
		return false;
	if (g_rendererLease.load(std::memory_order_acquire) != nullptr)
		return true;

	HMODULE lease = nullptr;
	if (!GetModuleHandleExW(
			GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
			reinterpret_cast<LPCWSTR>(module),
			&lease))
		return false;

	HMODULE expected = nullptr;
	if (!g_rendererLease.compare_exchange_strong(
			expected, lease, std::memory_order_release, std::memory_order_acquire)) {
		FreeLibrary(lease);
	}
	return true;
}

HMODULE TakeProcessRendererLease() noexcept
{
	return g_rendererLease.exchange(nullptr, std::memory_order_acq_rel);
}

bool ProcessRendererLeaseHeld() noexcept
{
	return g_rendererLease.load(std::memory_order_acquire) != nullptr;
}

} // namespace renderer
