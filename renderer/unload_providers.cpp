#include "unload_lifecycle.h"

#include "directwrite.h"
#include "hook_lifecycle.h"
#include "unity_font_hook.h"

namespace renderer {
namespace {

UnloadProviderPreparation PrepareDirectWrite(void*, DWORD timeout) noexcept
{
	return PrepareDirectWriteLifecycleStop(timeout);
}

void AbortDirectWrite(void*) noexcept
{
	AbortDirectWriteLifecycleStop();
}

bool CommitDirectWrite(void*, DWORD) noexcept
{
	return CommitDirectWriteLifecycleStop();
}

void FinishDirectWrite(void*) noexcept
{
	FinishDirectWriteLifecycleStop();
}

UnloadProviderPreparation PrepareUnity(void*, DWORD timeout) noexcept
{
	return PrepareUnityFontHookLifecycleStop(timeout);
}

void AbortUnity(void*) noexcept
{
	AbortUnityFontHookLifecycleStop();
}

bool CommitUnity(void*, DWORD timeout) noexcept
{
	return CommitUnityFontHookLifecycleStop(timeout);
}

void FinishUnity(void*) noexcept
{
	FinishUnityFontHookLifecycleStop();
}

} // namespace

void AbortRendererStop() noexcept
{
	if (ProcessHookCoordinator().AbortStop())
	{
		StartDirectWriteLifecycle(true);
		StartUnityFontHookLifecycle(true);
	}
}

RendererProviderDrainTransaction
MakeProcessRendererProviderDrainTransaction() noexcept
{
	const UnloadProviderAdapter providers[] = {
		{nullptr, PrepareDirectWrite, AbortDirectWrite, CommitDirectWrite, FinishDirectWrite},
		{nullptr, PrepareUnity, AbortUnity, CommitUnity, FinishUnity},
	};
	return RendererProviderDrainTransaction(providers, _countof(providers));
}

} // namespace renderer
