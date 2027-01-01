#include "common.h"
#include <VersionHelpers.h>
#include <atomic>

#pragma once

#define HOOK_MANUALLY HOOK_DEFINE
#define HOOK_DEFINE(rettype, name, argtype, arglist) \
	extern rettype(WINAPI * ORIG_##name) argtype;  \
	extern std::atomic<bool> IsHooked_##name; \
	extern rettype WINAPI REF_##name argtype;
#include "hooklist.h"
#undef HOOK_DEFINE
#undef HOOK_MANUALLY

#include "unload_lifecycle.h"

#define HOOK_MANUALLY(rettype, name, argtype, arglist) \
	extern LONG hook_demand_##name(void* target, renderer::ProviderStartup* startup = nullptr);
#define HOOK_DEFINE(rettype, name, argtype, arglist) ;
#include "hooklist.h"
#undef HOOK_DEFINE
#undef HOOK_MANUALLY

void StartDirectWriteLifecycle(bool resumeInterrupted = false);
// Blocks until the DirectWrite lifecycle has left its starting phase and any
// pre-existing-factory hook worker has hooked the known factories, or until
// timeoutMs passes. Returns immediately when the lifecycle never started or
// is already stopping.
void WaitForDirectWriteHooksSettled(DWORD timeoutMs);
renderer::UnloadProviderPreparation PrepareDirectWriteLifecycleStop(
	DWORD timeoutMilliseconds = 3000);
void AbortDirectWriteLifecycleStop();
bool CommitDirectWriteLifecycleStop();
void FinishDirectWriteLifecycleStop();
bool RestoreDirectWriteVtableHooks(DWORD timeoutMilliseconds = 3000);
