#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

enum class UnityFontHookStopPreparation : unsigned char
{
	prepared,
	alreadyStopped,
	unsafeToUnload,
};

void StartUnityFontHookLifecycle(bool resumeInterrupted = false);
UnityFontHookStopPreparation PrepareUnityFontHookLifecycleStop(
	DWORD timeoutMilliseconds = 3000);
void AbortUnityFontHookLifecycleStop();
bool CommitUnityFontHookLifecycleStop(DWORD timeoutMilliseconds);
void FinishUnityFontHookLifecycleStop();
