#ifndef _GDIPP_EXE
#include "settings.h"
#include "override.h"
#include "directwrite.h"
#include "hook_lifecycle.h"
#include "hookCounter.h"
#include "unload_lifecycle.h"
#include <shlwapi.h>	//DLLVERSIONINFO
#include "undocAPI.h"
#include <windows.h>
#include <dwrite_1.h>
#include <dwrite_2.h>
#include <dwrite_3.h>
#include <locale>
#include <new>
#include "crc32.h"

// win2k以降
//#pragma comment(linker, "/subsystem:windows,5.0")

EXTERN_C LRESULT CALLBACK GetMsgProc(int code, WPARAM wParam, LPARAM lParam)
{
	HCounter exportLease;
	//何もしない
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

EXTERN_C HRESULT WINAPI GdippDllGetVersion(DLLVERSIONINFO* pdvi)
{
	HCounter exportLease;
	if (!pdvi || pdvi->cbSize < sizeof(DLLVERSIONINFO)) {
		return E_INVALIDARG;
	}

	const UINT cbSize = pdvi->cbSize;
	ZeroMemory(pdvi, cbSize);
	pdvi->cbSize = cbSize;

	HRSRC hRsrc = FindResource(GetDLLInstance(), MAKEINTRESOURCE(VS_VERSION_INFO), RT_VERSION);
	if (!hRsrc) {
		return E_FAIL;
	}

	HGLOBAL hGlobal = LoadResource(GetDLLInstance(), hRsrc);
	if (!hGlobal) {
		return E_FAIL;
	}

	const WORD* lpwPtr = static_cast<const WORD*>(LockResource(hGlobal));
	if (lpwPtr[1] != sizeof(VS_FIXEDFILEINFO)) {
		return E_FAIL;
	}

	const VS_FIXEDFILEINFO* pvffi = reinterpret_cast<const VS_FIXEDFILEINFO*>(lpwPtr + 20);
	if (pvffi->dwSignature != VS_FFI_SIGNATURE ||
			pvffi->dwStrucVersion != VS_FFI_STRUCVERSION) {
		return E_FAIL;
	}

	//8.0.2006.1027
	// -> Major: 8, Minor: 2006, Build: 1027
	pdvi->dwMajorVersion	= HIWORD(pvffi->dwFileVersionMS);
	pdvi->dwMinorVersion	= LOWORD(pvffi->dwFileVersionMS) * 10 + HIWORD(pvffi->dwFileVersionLS);
	pdvi->dwBuildNumber		= LOWORD(pvffi->dwFileVersionLS);
	pdvi->dwPlatformID		= DLLVER_PLATFORM_NT;

	if (pdvi->cbSize < sizeof(DLLVERSIONINFO2)) {
		return S_OK;
	}

	DLLVERSIONINFO2* pdvi2 = reinterpret_cast<DLLVERSIONINFO2*>(pdvi);
	pdvi2->ullVersion		= MAKEDLLVERULL(pdvi->dwMajorVersion, pdvi->dwMinorVersion, pdvi->dwBuildNumber, 2);
	return S_OK;
}

#endif	//!_GDIPP_EXE

extern LONG g_bHookEnabled;
#include "gdiPlusFlat2.h"

#ifdef USE_DETOURS
//detours
#include "detours.h"
#include "detour_transaction.h"
//
#define HOOK_MANUALLY(rettype, name, argtype, arglist) ;
#define HOOK_DEFINE(rettype, name, argtype, arglist) \
	if (IsHooked_##name) transaction.Detach( \
		reinterpret_cast<PVOID*>(&ORIG_##name), reinterpret_cast<PVOID>(REF_##name));
LONG renderer::DetachProcessHooks()
{
	renderer_raii::DetourTransaction transaction;

#undef HOOK_MANUALLY
#define HOOK_MANUALLY HOOK_DEFINE
#include "hooklist.h"
#undef HOOK_MANUALLY


	LONG error = transaction.Commit();

	if (error != NOERROR) {
		TRACE(_T("DetachProcessHooks error: %#x\n"), error);
	} else {
#define HOOK_MANUALLY HOOK_DEFINE
#undef HOOK_DEFINE
#define HOOK_DEFINE(rettype, name, argtype, arglist) IsHooked_##name = false;
#include "hooklist.h"
#undef HOOK_DEFINE
#undef HOOK_MANUALLY
	}
	return error;
}
#undef HOOK_DEFINE
#undef HOOK_MANUALLY

#else
#include "easyhook.h"
#define HOOK_MANUALLY(rettype, name, argtype, arglist) ;
#define HOOK_DEFINE(rettype, name, argtype, arglist) \
	ORIG_##name = name;
#pragma optimize("s", on)
LONG renderer::DetachProcessHooks()
{
#include "hooklist.h"
	LhUninstallAllHooks();
	return LhWaitForPendingRemovals();
}
#pragma optimize("", on)
#undef HOOK_DEFINE
#undef HOOK_MANUALLY
#endif

HMODULE GetSelfModuleHandle()
{
	MEMORY_BASIC_INFORMATION mbi;

	return ((::VirtualQuery(GetSelfModuleHandle, &mbi, sizeof(mbi)) != 0)
		? static_cast<HMODULE>(mbi.AllocationBase) : nullptr);
}

EXTERN_C void WINAPI CreateControlCenter(IControlCenter** ret)
{
	HCounter exportLease;
	if (ret == nullptr)
		return;
	*ret = nullptr;
	if (renderer::ProcessHookCoordinator().phase() !=
		renderer::RuntimePhase::active)
		return;
	*ret = static_cast<IControlCenter*>(new (std::nothrow) CControlCenter);
}

EXTERN_C void WINAPI ReloadConfig()
{
	HCounter exportLease;
	if (renderer::ProcessHookCoordinator().phase() !=
		renderer::RuntimePhase::active)
		return;
	CControlCenter::ReloadConfig();
}

extern HINSTANCE g_dllInstance;
EXTERN_C DWORD WINAPI SafeUnload(LPVOID)
{
	renderer::UnloadAttemptGate& unloadGate =
		renderer::ProcessUnloadAttemptGate();
	if (!unloadGate.TryBegin())
		return ERROR_BUSY;
	renderer::HookCoordinator& hookCoordinator =
		renderer::ProcessHookCoordinator();
	bool const coordinatorStopStarted = hookCoordinator.BeginStop();
	if (!coordinatorStopStarted &&
		hookCoordinator.phase() != renderer::RuntimePhase::stopping &&
		hookCoordinator.phase() != renderer::RuntimePhase::uninitialized)
	{
		unloadGate.EndForRetry();
		return ERROR_BUSY;
	}
	{
		// Leased GDI calls need CS_LIBRARY to finish. The unload gate already
		// serializes attempts without holding a renderer lock across a wait.
		BOOL const last = InterlockedExchange(&g_bHookEnabled, FALSE);
		renderer::RendererProviderDrainTransaction providerDrain =
			renderer::MakeProcessRendererProviderDrainTransaction();
		if (!providerDrain.Prepare())
		{
			if (last)
				InterlockedExchange(&g_bHookEnabled, last);
			if (coordinatorStopStarted)
				hookCoordinator.AbortStop();
			unloadGate.EndForRetry();
			return ERROR_BUSY;
		}
		LONG const status = last ?
			renderer::DetachAfterRelays(renderer::DetachProcessHooks) : NOERROR;
		if (status != NOERROR)
		{
			providerDrain.Abort();
			InterlockedExchange(&g_bHookEnabled, last);
			if (coordinatorStopStarted)
				hookCoordinator.AbortStop();
			unloadGate.EndForRetry();
			return status == ERROR_BUSY ? ERROR_BUSY : ERROR_ACCESS_DENIED;
		}
		if (!providerDrain.Commit())
		{
			unloadGate.EndForRetry();
			return ERROR_BUSY;
		}
		if (hookCoordinator.phase() == renderer::RuntimePhase::stopping &&
			!hookCoordinator.CompleteStop())
		{
			unloadGate.EndForRetry();
			return ERROR_BUSY;
		}
	}
	if (!renderer::DrainProcessRendererResourcesOutsideLoaderLock())
	{
		unloadGate.EndForRetry();
		return ERROR_UNHANDLED_EXCEPTION;
	}

	HMODULE const rendererLease = renderer::TakeProcessRendererLease();
	FreeLibraryAndExitThread(
		rendererLease != nullptr ? rendererLease : g_dllInstance,
		ERROR_SUCCESS);
	return ERROR_SUCCESS;
}

std::string WstringToString(const std::wstring& str)
{// wstringתstring
	setlocale(LC_CTYPE, "");
	std::vector<char> buffer(str.size() * 4 + 1, '\0');
	wcstombs(buffer.data(), str.c_str(), buffer.size());
	std::string str1(buffer.data());
	return str1;
}

// make a unique name with fullname + crc32_of_fullname + familyname +stylename
std::wstring MakeUniqueFontName(const std::wstring& strFullName, const std::wstring& strFamilyName, const std::wstring& strStyleName)
{
	std::size_t const byteLength = strFullName.size() * sizeof(WCHAR);
	return strFullName + to_wstring(crc32::getCrc32(
		0, strFullName.c_str(), byteLength)) + strFamilyName + strStyleName;
}

void DebugOut(const WCHAR* szFormat, ...) {
#ifdef TRACE
	va_list args;
	va_start(args, szFormat);
	WCHAR buffer[1024] = { 0 };
	_vsnwprintf_s(
		buffer, _countof(buffer), _TRUNCATE, szFormat, args);
	va_end(args);
	std::wstring fullmsg = L"[MTCore] " + std::wstring(buffer);
	OutputDebugString(fullmsg.c_str());
#endif
}
