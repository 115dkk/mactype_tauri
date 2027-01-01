#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "unload_lifecycle.h"

void StartUnityFontHookLifecycle(bool resumeInterrupted = false);
renderer::UnloadProviderPreparation PrepareUnityFontHookLifecycleStop(
	DWORD timeoutMilliseconds = 3000);
void AbortUnityFontHookLifecycleStop();
bool CommitUnityFontHookLifecycleStop(DWORD timeoutMilliseconds);
void FinishUnityFontHookLifecycleStop();
