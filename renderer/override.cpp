// override.cpp - キレイなTextOut
// 2006/09/27

#include "override.h"
#include "child_process_relay.h"
#include "ft.h"
#include "fteng.h"
#include "supinfo.h"
#include "undocAPI.h"
#include "freetype_raii.h"
#include "engine_font.h"
#include "gdi_font_identity.h"
#include "path_text.h"

#include <malloc.h>		// _alloca
#include <mbctype.h>	// _getmbcp

#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "WindowsCodecs.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "uxtheme.lib")

#if defined(_DEBUG)
void Dbg_TractGetTextExtent(LPCSTR lpString, int cbString, LPSIZE lpSize);
void Dbg_TractGetTextExtent(LPCWSTR lpString, int cbString, LPSIZE lpSize);
void Dbg_TraceExtTextOutW(int nXStart, int nYStart, UINT fuOptions, LPCWSTR lpString, int cbString, const int* lpDx);
void Dbg_TraceScriptItemize(const WCHAR* pwcInChars, int cInChars);
void Dbg_TraceScriptShape(const WCHAR* pwcChars, int cChars, const SCRIPT_ANALYSIS* psa, const WORD* pwOutGlyphs, int cGlyphs);
#else
#define Dbg_TraceExtTextOutW(x,y,f,s,c,p)
#define Dbg_TractGetTextExtent(s,c,p)
#define Dbg_TraceScriptItemize(s,c)
#define Dbg_TraceScriptShape(s,c,p,g,o)
#endif
constexpr int CCH_MAX_STACK = 256;

using __D2D1CreateFactory = HRESULT (WINAPI *)(
										D2D1_FACTORY_TYPE factoryType,
										REFIID riid,
										const D2D1_FACTORY_OPTIONS *pFactoryOptions,
										void **ppIFactory);
using __DWriteCreateFactory = HRESULT (WINAPI*)(
										__in DWRITE_FACTORY_TYPE factoryType,
										__in REFIID iid,
										__out IUnknown **factory
										);


CFontCache FontCache;
CDCArray DCArray;
CDCRelationCache DCRelation;
CDCHwndCache DCHwndCache;
CDCRefCache DCRef; // HDC reference count
//CPaintBufferCache PaintBufferCache;
std::wstring nullstring;
extern HINSTANCE g_dllInstance;
BOOL g_ccbRender = true;
BOOL g_ccbCache = true;
HFONT g_alterGUIFont = nullptr;
HFONT g_alterSysFont = nullptr;

//BOOL FreeTypeGetTextExtentPoint(HDC hdc, LPCSTR lpString, int cbString, LPSIZE lpSize, const FREETYPE_PARAMS* params);

HFONT GetCurrentFont(HDC hdc)
{
	HFONT hCurFont = reinterpret_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
	if (!hCurFont) {
		// nullptrの場合はSystemを設定しておく
		hCurFont = reinterpret_cast<HFONT>(GetStockObject(SYSTEM_FONT));
	}
	return hCurFont;
}

//判断是否是有效普通显示DC，用于跳过字幕
BOOL IsValidDC(HDC hdc)
{
	if (GetDeviceCaps(hdc, TECHNOLOGY) != DT_RASDISPLAY) {
		return FALSE;
	}
	return TRUE;

}

namespace {
bool AdmissionEnvironmentFlag(const wchar_t* name)
{
	SetLastError(ERROR_SUCCESS);
	const DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
	return length != 0 || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
}

bool AdmissionModuleLoaded(const wchar_t* name)
{
	return GetModuleHandleW(name) != nullptr;
}

renderer::RendererOwnership ProcessRendererOwnership()
{
	std::wstring owner;
	DWORD length = GetEnvironmentVariableW(L"MACTYPE_RENDERER_OWNER", nullptr, 0);
	while (length > owner.size())
	{
		owner.resize(length);
		length = GetEnvironmentVariableW(
			L"MACTYPE_RENDERER_OWNER", owner.data(), static_cast<DWORD>(owner.size()));
	}
	owner.resize(length);
	return renderer::ClassifyRendererOwnership(
		owner, renderer::path_text::ModulePath(g_dllInstance).value_or(std::wstring()));
}
} // namespace

BOOL IsRendererOwner()
{
	return ProcessRendererOwnership() == renderer::RendererOwnership::self;
}

BOOL IsProcessExcluded()
{
	const auto policy = renderer::CurrentRendererPolicy();
	if (!policy)
		return TRUE;
	const renderer::RendererOwnership ownership = ProcessRendererOwnership();
	if (ownership != renderer::RendererOwnership::unclaimed)
		return ownership == renderer::RendererOwnership::other;
	return policy->process_excluded(
		AdmissionEnvironmentFlag(L"MACTYPE_FORCE_LOAD"),
		AdmissionEnvironmentFlag(L"MACTYPE_FORCE_EXCLUDE"), AdmissionModuleLoaded);
}

BOOL IsProcessUnload()
{
	const auto policy = renderer::CurrentRendererPolicy();
	if (!policy)
		return TRUE;
	// A core that yields to another one still attaches: its injector expects a quiet skip,
	// and refusing to load would read as a failure.
	if (ProcessRendererOwnership() != renderer::RendererOwnership::unclaimed)
		return FALSE;
	return policy->process_unload(
		AdmissionEnvironmentFlag(L"MACTYPE_FORCE_LOAD"), AdmissionModuleLoaded);
}

BOOL IsExeUnload(LPCTSTR name, const renderer::RendererPolicyRef& policy)
{
	return !policy || policy->exe_unload(name,
		AdmissionEnvironmentFlag(L"MACTYPE_FORCE_LOAD"));
}

BOOL IsExeUnload(LPCTSTR name)
{
	return IsExeUnload(name, renderer::CurrentRendererPolicy());
}

//切り上げ除算
int div_ceil(int a, int b)
{
	if(a % b)
		return (a>0)? (a/b+1): (a/b-1);
	return a / b;
}

template <typename _TCHAR>	//修改这个函数，使它在失败的时候返回false，由调用者负责调用Windows原函数，实现线程安全。
BOOL _GetTextExtentPoint32AorW(HDC hdc, _TCHAR* lpString, int cbString, LPSIZE lpSize)
{
	const auto policy = CGdippSettings::GetRendererPolicy();
	const renderer::RendererPolicyScope policyScope(policy);
	if ((!policy || policy->raster().widthMode == SETTING_WIDTHMODE_GDI32)
		|| !IsValidDC(hdc) || !lpString || cbString <= 0) {
		return false;
	}

	FREETYPE_PARAMS params(0, hdc);

	if(FreeTypeGetTextExtentPoint(hdc, lpString, cbString, lpSize, &params)) {
		Dbg_TractGetTextExtent(lpString, cbString, lpSize);
		return TRUE;
	}
	else
		return false;
}

//firefox





#ifdef USE_DETOURS
BOOL WINAPI IMPL_CreateProcessInternalW(
	HANDLE token,
	LPCTSTR applicationName,
	LPTSTR commandLine,
	LPSECURITY_ATTRIBUTES processAttributes,
	LPSECURITY_ATTRIBUTES threadAttributes,
	BOOL inheritHandles,
	DWORD creationFlags,
	LPVOID environment,
	LPCTSTR currentDirectory,
	LPSTARTUPINFO startupInfo,
	LPPROCESS_INFORMATION processInformation,
	PHANDLE newToken)
{
	ChildProcessCreateCall const call{
		token,
		applicationName,
		commandLine,
		processAttributes,
		threadAttributes,
		inheritHandles,
		creationFlags,
		environment,
		currentDirectory,
		startupInfo,
		processInformation,
		newToken,
	};
	return ExecuteVerifiedChildInjection(call, ORIG_CreateProcessInternalW)
		.ReturnToHookCaller();
}
#endif





//Snowie!!
LPCWSTR GetCachedFont(HFONT lFont)
{
	CFontCache::const_iterator it= FontCache.find(lFont);
	if (it==FontCache.end())
		return nullptr;
	else
		return it->second->lpRealName;
}

LPCWSTR GetCachedFontLocale(HFONT lFont)
{
	CFontCache::const_iterator it= FontCache.find(lFont);
	if (it==FontCache.end())
		return nullptr;
	else
		return it->second->lpGDIName;
}

void AddToCachedFont(HFONT lfont, LPWSTR lpFaceName, LPWSTR lpGDIName)
{
	if (!lfont) return;	//不可以添加空节点
	CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_CACHEDFONT);
	if (GetCachedFont(lfont)) return;	//已经存在的字体
	FontCache[lfont] = new CFontSubResult(lpFaceName, lpGDIName);
}

void DeleteCachedFont(HFONT lfont)
{
	if (!lfont) return;	//不可以删除头结点
	CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_CACHEDFONT);
	CFontCache::iterator it= FontCache.find(lfont);
	if (it!=FontCache.end())
	{
		delete it->second;
		FontCache.erase(it);
	}
}

int WINAPI IMPL_GetTextFaceAliasW(HDC hdc, int nLen, LPWSTR lpAliasW)
{
	int bResult = ORIG_GetTextFaceAliasW(hdc, nLen, lpAliasW);
	//LOGFONT lf, lf2;
	//StringCchCopy(lf.lfFaceName, LF_FACESIZE, lpAliasW);
	//LOGFONT * lplf = &lf;
	LPCWSTR fontcache=GetCachedFont(GetCurrentFont(hdc));
	if (fontcache){
		if (lpAliasW)
			StringCchCopy(lpAliasW, LF_FACESIZE, fontcache);
		bResult = wcslen(fontcache)+1;
	}
	return bResult;
}

// Won't get any better for clipbox, obsolete.

DWORD WINAPI IMPL_GetGlyphOutlineW(__in HDC hdc, __in UINT uChar, __in UINT fuFormat, __out LPGLYPHMETRICS lpgm, __in DWORD cjBuffer, __out_bcount_opt(cjBuffer) LPVOID pvBuffer, __in CONST MAT2 *lpmat2)
{
	const auto policy = CGdippSettings::GetRendererPolicy();
	const renderer::RendererPolicyScope policyScope(policy);
	DWORD ret= ORIG_GetGlyphOutlineW(hdc, uChar, fuFormat, lpgm, cjBuffer, pvBuffer, lpmat2);
	if ((policy && policy->raster().clipBoxFix) && (!cjBuffer || !pvBuffer)) {
		if (!(fuFormat & (GGO_BITMAP | GGO_GRAY2_BITMAP | GGO_GRAY4_BITMAP | GGO_GRAY8_BITMAP | GGO_NATIVE))) {
			//lpgm->gmptGlyphOrigin.x -= 1;
			//lpgm->gmptGlyphOrigin.y += 1;
			//lpgm->gmBlackBoxX += 3;
			//lpgm->gmBlackBoxY += 2;

			static int n = static_cast<int>(floor(1.5*policy->raster().screenDpi / 96));
			int nDeltaY = n, nDeltaBlackY = n;
			TEXTMETRIC tm = { 0 };
			GetTextMetrics(hdc, &tm);
			if (lpgm->gmptGlyphOrigin.y < tm.tmAscent) {	// origin out of the top of the box
				if (lpgm->gmptGlyphOrigin.y + nDeltaY>tm.tmAscent) {
					nDeltaY = tm.tmAscent - lpgm->gmptGlyphOrigin.y;	// limit the top position of the origin
				}
			}
			else nDeltaY = 0;
			lpgm->gmptGlyphOrigin.y += nDeltaY;
			lpgm->gmBlackBoxY += nDeltaY;
			if (tm.tmAscent - lpgm->gmptGlyphOrigin.y + lpgm->gmBlackBoxY - 1 < tm.tmHeight)	// still has some room to scale up
			{
				if (tm.tmAscent - lpgm->gmptGlyphOrigin.y + lpgm->gmBlackBoxY + 1 + nDeltaBlackY > tm.tmHeight)
					lpgm->gmBlackBoxY = tm.tmHeight - tm.tmAscent + lpgm->gmptGlyphOrigin.y + 1;
				else
					lpgm->gmBlackBoxY += nDeltaBlackY;
			}
		}
	}
// 	TEXTMETRIC tm;
// 	GetTextMetrics(hdc, &tm);

	return ret;
}

DWORD WINAPI IMPL_GetGlyphOutlineA(__in HDC hdc, __in UINT uChar, __in UINT fuFormat, __out LPGLYPHMETRICS lpgm, __in DWORD cjBuffer, __out_bcount_opt(cjBuffer) LPVOID pvBuffer, __in CONST MAT2 *lpmat2)
{
	//fuFormat |= GGO_UNHINTED;
	const auto policy = CGdippSettings::GetRendererPolicy();
	const renderer::RendererPolicyScope policyScope(policy);
	DWORD ret=  ORIG_GetGlyphOutlineA(hdc, uChar, fuFormat, lpgm, cjBuffer, pvBuffer, lpmat2);
// 	{
// 		lpgm->gmptGlyphOrigin.y+=1;
// 		lpgm->gmBlackBoxY+=1;
// 	}
	if ((policy && policy->raster().clipBoxFix) && (!cjBuffer || !pvBuffer)) {
		if (!(fuFormat & (GGO_BITMAP | GGO_GRAY2_BITMAP | GGO_GRAY4_BITMAP | GGO_GRAY8_BITMAP | GGO_NATIVE))) {
			static int n = static_cast<int>(floor(1.5*policy->raster().screenDpi / 96));
			int nDeltaY = n, nDeltaBlackY = n;
			TEXTMETRIC tm = { 0 };
			GetTextMetrics(hdc, &tm);
			if (lpgm->gmptGlyphOrigin.y < tm.tmAscent) {	// origin out of the top of the box
				if (lpgm->gmptGlyphOrigin.y + nDeltaY>tm.tmAscent) {
					nDeltaY = tm.tmAscent - lpgm->gmptGlyphOrigin.y;	// limit the top position of the origin
				}
			}
			else nDeltaY = 0;
			lpgm->gmptGlyphOrigin.y += nDeltaY;

			lpgm->gmBlackBoxY += nDeltaY;
			if (tm.tmAscent - lpgm->gmptGlyphOrigin.y + lpgm->gmBlackBoxY - 1 < tm.tmHeight)
			{
				if (tm.tmAscent - lpgm->gmptGlyphOrigin.y + lpgm->gmBlackBoxY + 1 + nDeltaBlackY > tm.tmHeight)
					lpgm->gmBlackBoxY = tm.tmHeight - tm.tmAscent + lpgm->gmptGlyphOrigin.y + 1;
				else
					lpgm->gmBlackBoxY += nDeltaBlackY;
			}
		}
	}
	return ret;
}



int WINAPI IMPL_GetTextFaceW( __in HDC hdc, __in int c, __out_ecount_part_opt(c, return)  LPWSTR lpName)
{
	int nSize = ORIG_GetTextFaceW(hdc, c, lpName);
	LPCWSTR fontcache=GetCachedFontLocale(GetCurrentFont(hdc));

	if (fontcache){
		if (lpName) {
			int len = Min(LF_FACESIZE, c);
			StringCchCopy(lpName, len, fontcache);
			nSize = static_cast<int>(wcslen(fontcache)) > len ? len : static_cast<int>(wcslen(fontcache) + 1);
		}
		else {
			// a request for the size of font
			nSize = Min(LF_FACESIZE, static_cast<int>(wcslen(fontcache)) + 1);
		}
	}
	return nSize;
}

int WINAPI IMPL_GetTextFaceA( __in HDC hdc, __in int c, __out_ecount_part_opt(c, return)  LPSTR lpName)
{
	int nSize = ORIG_GetTextFaceA(hdc, c, lpName);
	LPCWSTR fontcache=GetCachedFontLocale(GetCurrentFont(hdc));
	if (fontcache){
		//int len=Min(LF_FACESIZE, c);
		size_t _Dsize = 2 * wcslen(fontcache) + 1;
		std::vector<char> destination(_Dsize, 0);
		int len =wcstombs(destination.data(), fontcache, _Dsize);
		if (lpName)
			StringCchCopyA(lpName, LF_FACESIZE, destination.data());
		nSize = len+1;
	}
	return nSize;
}

HGDIOBJ WINAPI IMPL_GetStockObject(__in int i)
{
	switch (i)
	{
		case DEFAULT_GUI_FONT:
			{
				static const bool initialized = (CGdippSettings::GetRendererPolicy(), true);
				(void)initialized;
				if (g_alterGUIFont)
					return g_alterGUIFont;
				else
					return ORIG_GetStockObject(i);
			}

		default: return ORIG_GetStockObject(i);
	}
	return ORIG_GetStockObject(i);

}

BOOL WINAPI IMPL_BeginPath(HDC hdc)
{
	BOOL ret=ORIG_BeginPath(hdc);
	if (ret)
	{
		DCArray.insert(hdc);
	}
	return ret;
}

BOOL WINAPI IMPL_EndPath(HDC hdc)
{
	BOOL ret=ORIG_EndPath(hdc);
	if (ret)
	{
		DCArray.erase(hdc);
	}
	return ret;
}

BOOL WINAPI IMPL_AbortPath(HDC hdc)
{
	BOOL ret=ORIG_AbortPath(hdc);
	if (ret)
	{
		DCArray.erase(hdc);
	}
	return ret;
}

int WINAPI IMPL_GetObjectA(__in HANDLE h, __in int c, __out_bcount_opt(c) LPVOID pv)
{
	int ret = ORIG_GetObjectA(h, c, pv);
	if (ret==sizeof(LOGFONTA))
	{
		LPCWSTR fontcache = GetCachedFont(reinterpret_cast<HFONT>(h));
		if (fontcache && pv)
		{
			size_t _Dsize = 2 * wcslen(fontcache) + 1;
			std::vector<char> destination(_Dsize, 0);
			wcstombs(destination.data(),fontcache,_Dsize);
			StringCchCopyA(static_cast<LOGFONTA*>(pv)->lfFaceName, LF_FACESIZE, destination.data());
		}
	}
	return ret;
}

int WINAPI IMPL_GetObjectW(__in HANDLE h, __in int c, __out_bcount_opt(c) LPVOID pv)
{
	int ret = ORIG_GetObjectW(h, c, pv);
	if (ret==sizeof(LOGFONTW))
	{
		LPCWSTR fontcache = GetCachedFont(reinterpret_cast<HFONT>(h));
		if (fontcache && pv)
		{
			StringCchCopyW(static_cast<LOGFONTW*>(pv)->lfFaceName, LF_FACESIZE, fontcache);
		}
	}
	return ret;
}

HFONT WINAPI IMPL_CreateFontIndirectExW(CONST ENUMLOGFONTEXDV *penumlfex)
{
	if (!penumlfex) return nullptr;
	TRACE(L"Creating font \"%s\"\n", penumlfex->elfEnumLogfontEx.elfLogFont.lfFaceName);
	if (renderer::engine_font::TakeRequest())
	{
		TRACE(L"Engine font, Ignored, ");
		ENUMLOGFONTEXDV engineFont(*penumlfex);
		engineFont.elfEnumLogfontEx.elfLogFont.lfClipPrecision = 0;
		HFONT const font = ORIG_CreateFontIndirectExW(&engineFont);
		return font;
	}
	// Another core's engine font keeps its mark until that core's own hook clears it.
	if (penumlfex->elfEnumLogfontEx.elfLogFont.lfClipPrecision == FONT_MAGIC_NUMBER)
		return ORIG_CreateFontIndirectExW(penumlfex);

	// Applications other than the preview keep substitution when they turn rendering off.
	if (!g_ccbRender && IsRendererOwner())
		return ORIG_CreateFontIndirectExW(penumlfex);

	// A process that was already drawing when the hooks arrived keeps its
	// stock GDI identities: a Qt GDI engine pairs the cmap of an HFONT made
	// before the hooks with glyphs from an HFONT made after them.
	if (renderer::gdi_font_identity::StockIdentityCommitted())
		return ORIG_CreateFontIndirectExW(penumlfex);



	if(!penumlfex) {
			SetLastError(ERROR_INVALID_PARAMETER);
			return nullptr;
		}
		const auto policy = CGdippSettings::GetRendererPolicy();
		const renderer::RendererPolicyScope policyScope(policy);
		if (!policy || policy->font_excluded(penumlfex->elfEnumLogfontEx.elfLogFont.lfFaceName)) {
			TRACE(L"Font exception! ");
			return ORIG_CreateFontIndirectExW(penumlfex);
			//TRACE(L"Handle = %x\n" , (int)h);
		}


		ENUMLOGFONTEXDV mfont(*penumlfex);
		LOGFONT& lf = mfont.elfEnumLogfontEx.elfLogFont;
		LOGFONT lfOrg(lf);
		BOOL bForced = false;
		if (bForced = CopyForceFont(policy, lf, lfOrg)) {

			TRACE(L"Font substitutes to \"%s\"\n", lf.lfFaceName);
		}
		else
			TRACE(L"Normal font\n");
		//bypass = true;
		HFONT hf = ORIG_CreateFontIndirectExW(&mfont);
		//	AddFontToFT(lplf->lfFaceName, lplf->lfWeight, !!lplf->lfItalic);
		//}
		if (hf && bForced) {
			AddToCachedFont(hf, const_cast<WCHAR*>(penumlfex->elfEnumLogfontEx.elfLogFont.lfFaceName), lfOrg.lfFaceName);
		}
		//bypass = false;
		TRACE(L"Create font %s handle %x\n", lfOrg.lfFaceName, static_cast<int>(reinterpret_cast<INT_PTR>(hf)));
		return hf;
}

BOOL WINAPI IMPL_DeleteObject(HGDIOBJ hObject)
{
	if (hObject == g_alterGUIFont)	//我的系统字体，不可以释放掉
		return true;
	BOOL bResult = ORIG_DeleteObject(hObject);
	if (bResult) DeleteCachedFont(reinterpret_cast<HFONT>(hObject));
	return bResult;
}


HFONT WINAPI IMPL_CreateFontIndirectW(CONST LOGFONTW *lplf)	//重新启用这个hook，只为兼容搜狗输入法
{
	ENUMLOGFONTEXDVW envlf = {0};
	memcpy(&envlf.elfEnumLogfontEx.elfLogFont, lplf, sizeof(LOGFONTW));
	return IMPL_CreateFontIndirectExW(&envlf);
}




class FreeTypeFontEngine;
extern FreeTypeFontEngine* g_pFTEngine;


BOOL __stdcall IMPL_RemoveFontResourceExW(__in LPCWSTR name, __in DWORD fl, __reserved PVOID pdv)
{
	g_pFTEngine->RemoveFont(name);
	return ORIG_RemoveFontResourceExW(name, fl, pdv);
}


BOOL WINAPI IMPL_TextOutA(HDC hdc, int nXStart, int nYStart, LPCSTR lpString, int cbString)
{
	return IMPL_ExtTextOutA(hdc, nXStart, nYStart, 0, nullptr, lpString, cbString, nullptr);
}



BOOL WINAPI IMPL_TextOutW(HDC hdc, int nXStart, int nYStart, LPCWSTR lpString, int cbString)
{
	return IMPL_ExtTextOutW(hdc, nXStart, nYStart, 0, nullptr, lpString, cbString, nullptr);
}




void AnsiDxToUnicodeDx(LPCSTR lpStringA, int cbString, const int* lpDxA, int* lpDxW, int ACP)
{
	LPCSTR lpEndA = lpStringA + cbString;
	while(lpStringA < lpEndA) {
		*lpDxW = *lpDxA++;
		if(IsDBCSLeadByteEx(ACP, *lpStringA)) {
			*lpDxW += *lpDxA++;
			lpStringA++;
		}
		lpDxW++;
		lpStringA++;
	}
}

// ANSI->Unicodeに変換してExtTextOutWに投げるExtTextOutA

BOOL WINAPI IMPL_ExtTextOutA(HDC hdc, int nXStart, int nYStart, UINT fuOptions, CONST RECT *lprc, LPCSTR lpString, UINT cbString, CONST INT *lpDx)
{
	if (!hdc || !lpString || !cbString || !g_ccbRender || !(fuOptions & ETO_IGNORELANGUAGE)) {
		return ORIG_ExtTextOutA(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	}

	//However, if the ANSI version of ExtTextOut is called with ETO_GLYPH_INDEX,
	//the function returns TRUE even though the function does nothing.
	//とりあえずオリジナルに飛ばす
	if (fuOptions & ETO_GLYPH_INDEX)
		return ORIG_ExtTextOutA(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);

	//HDBENCHチート
//		return ORIG_ExtTextOutA(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);

	LPWSTR lpszUnicode;
	int bufferLength;
	BOOL result;
	WCHAR szStack[CCH_MAX_STACK];
	int dxStack[CCH_MAX_STACK];
	int nACP = GdiGetCodePage(hdc);//CP_ACP;



	lpszUnicode = _StrDupExAtoW(lpString, cbString, szStack, CCH_MAX_STACK, &bufferLength, nACP);
	if(!lpszUnicode) {
		//メモリ不足: 一応オリジナルに投げとく
		return ORIG_ExtTextOutA(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	}
	renderer_raii::UniqueMallocMemory<WCHAR> unicodeBuffer(
		lpszUnicode == szStack ? nullptr : lpszUnicode);

	int* lpDxW = nullptr;
	renderer_raii::UniqueMallocMemory<int> dxBuffer;
	result = FALSE;
	if(lpDx && cbString && _getmbcp()) {
		if (cbString < CCH_MAX_STACK) {
			lpDxW = dxStack;
			ZeroMemory(lpDxW, sizeof(int) * cbString);
		} else {
			dxBuffer.reset(static_cast<int*>(calloc(sizeof(int), cbString)));
			lpDxW = dxBuffer.get();
			if (!lpDxW) {
				goto CleanUp;
			}
		}
		if (nACP!=CP_SYMBOL)
		{
			AnsiDxToUnicodeDx(lpString, cbString, lpDx, lpDxW, nACP);
			lpDx = lpDxW;
		}
	}

	result = IMPL_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, static_cast<LPCWSTR>(lpszUnicode), bufferLength, lpDx);

CleanUp:
	return result;
}




enum ExtTextOut_ErrorCode {
	ETOE_OK				= 0,
	ETOE_CREATEDC		= 1,
	ETOE_SETFONT		= 2,
	ETOE_CREATEDIB		= 3,
	ETOE_FREETYPE		= 4,
	ETOE_INVALIDARG		= 11,
	ETOE_ROTATION		= 12,
	ETOE_LARGESIZE		= 13,
	ETOE_INVALIDHDC		= 14,
	ETOE_ROTATEFONT		= 15,
	ETOE_NOAREA			= 16,
	ETOE_GETTEXTEXTENT	= 17,
	ETOE_MONO			= 18,
	ETOE_GENERAL		= 19,
};

//例外モドキ
#define ETO_TRY()		ExtTextOut_ErrorCode error = ETOE_OK; {
#define ETO_THROW(code)	error = (code); goto _EXCEPTION_THRU
#define ETO_CATCH()		} _EXCEPTION_THRU:



class CETOBitmap
{
private:
	CBitmapCache&	m_cache;
	HDC				m_hdc;
	HBITMAP			m_hBmp;
	BYTE*			m_lpPixels;
	renderer_raii::SelectedBitmap m_selectedBitmap;

public:
	CETOBitmap(CBitmapCache& cache)
		: m_cache(cache)
		, m_hdc(nullptr)
		, m_hBmp(nullptr)
		, m_lpPixels(nullptr)
	{
	}
	HDC CreateDC(HDC dc)
	{
		m_hdc = m_cache.CreateDC(dc);
		return m_hdc;
	}
	bool CreateDIBandSelect(int cx, int cy)
	{
		m_hBmp = m_cache.CreateDIB(cx, cy, &m_lpPixels);
		if (!m_hBmp) {
			return false;
		}
		m_selectedBitmap = renderer_raii::SelectObject(m_hdc, m_hBmp);
		return static_cast<bool>(m_selectedBitmap);
	}
	void RestoreBitmap()
	{
		m_selectedBitmap.reset();
	}
};

// extract the possibly largest integer from the string
int StrToBestInt(const WCHAR* wstr) {
	int result = 0;
	const WCHAR* ptr = wstr;

	while ((*ptr < L'0' || *ptr > L'9') && *ptr != L'\0') ++ptr;	// fast forward to the digits
	// Process digits
	while (*ptr >= L'0' && *ptr <= L'9') {
		int digit = *ptr - L'0';

		// Overflow check
		if (result > (INT_MAX - digit) / 10) {
			return -1; // Overflow
		}

		result = result * 10 + digit;
		++ptr;
	}

	return result;
}

int DisplayFromDC(HDC dc) {
	if (!dc) {
		return -1;
	}
	CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_DCRELATION);
	// fetch realDC from memoryDC
	auto it = DCRelation.find(dc);
	if (it != DCRelation.end()) {
		dc = it->second;
	}
	HWND hwnd = nullptr;
	auto dit = DCHwndCache.find(dc);
	if (dit != DCHwndCache.end()) {
		hwnd = dit->second;
	}
	else {
		hwnd = WindowFromDC(dc);
	}
	if (hwnd) {
		auto monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL);
		if (!monitor) return -1;	// Minimized window?

		MONITORINFOEX mi;
		mi.cbSize = sizeof(MONITORINFOEX);
		GetMonitorInfo(monitor, &mi);
		TRACE(L"Display name: %s\n", mi.szDevice);
		return StrToBestInt(mi.szDevice);
	}
	else {
		TRACE(L"!! Display not found: %d -------------\n", dc);
	}
	return -1;
}

extern ControlIder CID;
// 取代Windows的ExtTextOutW
BOOL WINAPI IMPL_ExtTextOutW(HDC hdc, int nXStart, int nYStart, UINT fuOptions, CONST RECT *lprc, LPCWSTR lpString, UINT cbString, CONST INT *SyslpDx)
{
	INT* lpDx = const_cast<INT*>(SyslpDx);

	if (!hdc || !lpString || !cbString || !g_ccbRender || cbString>8192) {		//no valid param or rendering is disabled from control center.
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	}
	if (!(fuOptions & ETO_GLYPH_INDEX) && cbString==1 && *lpString==32)	//空格
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions | ETO_IGNORELANGUAGE, lprc, lpString, cbString, lpDx);	//空格就不用处理了。。。反正都一样

	CThreadLocalInfo* pTLInfo = g_TLInfo.GetPtr();
	if(!pTLInfo) {
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	}

	if (DCArray.find(hdc)!=DCArray.end())
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);

	if (!(fuOptions & ETO_GLYPH_INDEX) && !(fuOptions & ETO_IGNORELANGUAGE) && !lpDx && CID.myiscomplexscript(lpString,cbString))		//complex script
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	const auto policy = CGdippSettings::GetRendererPolicy();
	const renderer::RendererPolicyScope policyScope(policy);
	if (!policy || (!policy->admission().displayAffinity.empty() &&
		!policy->display_allowed(DisplayFromDC(hdc))))
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);

	CAutoVectorPtr<INT> newdx;
	if (!lpDx) {
		newdx.Allocate(cbString);
		SIZE p = { 0 };
		BOOL r = false;
		if (fuOptions & ETO_GLYPH_INDEX)
			r = GetTextExtentExPointI(hdc, const_cast<LPWORD>(reinterpret_cast<const WORD*>(lpString)), cbString, 0, nullptr, newdx, &p);
		else
			r = GetTextExtentExPointW(hdc, lpString, cbString, 0, nullptr, newdx, &p);
		if (r) {
			for (int i = cbString - 1; i > 0; --i) {
				newdx[i] -= newdx[i - 1];
			}
			lpDx = newdx;
		}
		else {
			newdx.Free();
		}
	}




	if (pTLInfo->InExtTextOut()) {	//是异常之后的自动还原执行
		return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	}

	XFORM xfm;
	static XFORM stdXfm = {1.0,0,0,1.0,0,0};
	bool bZoomedDC = false;
	std::unique_ptr<CDCTransformer> DCTrans;
	if (GetTransform)
	{
		GetTransform(hdc, GT_WORLD_TO_DEVICE, &xfm);
		if (memcmp(&xfm, &stdXfm, sizeof(XFORM)-sizeof(FLOAT)*2)) //(xfm.eM11!=1.0 || xfm.eM22!=1.0)	//如果存在坐标转换
		{
			bool bZoomInOut = (xfm.eM12==0 && xfm.eM21==0 && xfm.eM11>0 && xfm.eM22>0);	//只是缩放,且是正数缩放
			if (!bZoomInOut)
				return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);	//放弃渲染
			else
			{
				bZoomedDC = true;
				DCTrans = std::make_unique<CDCTransformer>();
				DCTrans->init(xfm);
			}
		}
	}


	//	return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	//	return ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);


	COwnedCriticalSectionLock ownedSectionLock(1, COwnedCriticalSectionLock::OCS_DC);	//获取所有权，防止冲突
	CBitmapCache& cache	= pTLInfo->BitmapCache();
	CETOBitmap bmp(cache);

	HDC		hCanvasDC		= nullptr;
	renderer_raii::UniqueFont hMyCurFont;
	renderer_raii::UniqueFont hZoomedFont;
	renderer_raii::SelectedFont canvasFontSelection;
	renderer_raii::SelectedFont zoomFontSelection;
	BOOL	bForceFont = false;
	std::vector<int> outlpDx;
	renderer_raii::ReferencedGlyphBuffer glyphs(static_cast<size_t>(cbString));
	std::vector<FT_DRAW_STATE> ftDrawState(static_cast<size_t>(cbString), FT_DRAW_NORMAL);
	renderer_raii::UniqueMallocMemory<OUTLINETEXTMETRIC> otm;

ETO_TRY();
	//设置标志，
	pTLInfo->InExtTextOut(true);

	POINT	curPos = { nXStart, nYStart };	//记录开始的位置
	POINT	destPos;
	SIZE	drawSize;

	HFONT	hCurFont		= nullptr;
	BOOL	bShadow			= FALSE;

	UINT	align;
	SIZE	textSize;
	SIZE	realSize = { 0 };

//================ Is valid DC? =====================
	if (!IsValidDC(hdc)) {
		ETO_THROW(ETOE_INVALIDHDC);	// hdc is invalid
	}

	int nSize=GetOutlineTextMetrics(hdc, 0, nullptr);
	if (!nSize) {
		//nSize = sizeof(OUTLINETEXTMETRIC);
		ETO_THROW(ETOE_INVALIDHDC);
	}	//耗时50-100ms

	otm.reset(static_cast<OUTLINETEXTMETRIC*>(malloc(nSize)));
	if (!otm) {
		ETO_THROW(ETOE_GENERAL);
	}
	memset(otm.get(), 0, nSize);
	otm->otmSize = nSize;
	TEXTMETRIC& tm = otm->otmTextMetrics;
	LOGFONT	lf = { 0 };
	std::wstring strFamilyName;
	GetOutlineTextMetrics(hdc, nSize, otm.get());

	const LPWSTR familyName = reinterpret_cast<LPWSTR>(
		reinterpret_cast<DWORD_PTR>(otm.get()) + reinterpret_cast<DWORD_PTR>(otm->otmpFamilyName));
	strFamilyName = familyName;	//Get TTF font info

	const bool bVertical = policy->raster().fontLoader==SETTING_FONTLOADER_FREETYPE?  strFamilyName.c_str()[0]==L'@' :false;

	int nFontHeight = bZoomedDC ? DCTrans->TransformYAB(tm.tmHeight) : tm.tmHeight;
	if ((policy->raster().maxHeight && nFontHeight > policy->raster().maxHeight) || (policy->raster().minHeight && nFontHeight < policy->raster().minHeight))  {
		ETO_THROW(ETOE_INVALIDHDC);	//Font size too small or too big.
	}

	if (policy->font_excluded(strFamilyName.c_str())) {	// check if it's excluded
		ETO_THROW(ETOE_INVALIDHDC);
	}	//20-50ms

	// check pitch to make sure it's truetype or opentype
	if ((otm->otmTextMetrics.tmPitchAndFamily & (TMPF_TRUETYPE | TMPF_VECTOR)) == 0) {	//opentype (collection) sets the vector bit, truetype sets the truetype bit
		CGdippSettings::AddFontExclude(strFamilyName.c_str(), policy);
		ETO_THROW(ETOE_INVALIDHDC);	// set the font as an exclusion and exit
	}
//====================end================================

	hCanvasDC = bmp.CreateDC(hdc);
	if(!hCanvasDC) {
		ETO_THROW(ETOE_CREATEDC);
	}	//0ms

	align = GetTextAlign(hdc);	// Get align
	//	align &= ~TA_UPDATECP;
	if(align & TA_UPDATECP) {
		GetCurrentPositionEx(hdc, &curPos);
	}


	hCurFont = GetCurrentFont(hdc);	// get font name of current DC, warning: the font name is potaintially incorrect.
	if (!hCurFont) {		// failed
		ETO_THROW(ETOE_SETFONT);
	}
	TRACE(L"Draw text \"%s\", font=\"%s\", handle=%x\n", lpString, strFamilyName.c_str(), static_cast<int>(reinterpret_cast<INT_PTR>(hCurFont)));
	if (!ORIG_GetObjectW(hCurFont, sizeof(LOGFONT), &lf)) {
		ETO_THROW(ETOE_SETFONT);
	}//30ms
	StringCchCopy(lf.lfFaceName, LF_FACESIZE, familyName);	// copy the correct font name from otm info to lf
	if (lf.lfEscapement != 0) {
		ETO_THROW(ETOE_ROTATEFONT);// rotated font
	}
	canvasFontSelection = renderer_raii::SelectObject(hCanvasDC, hCurFont);
	if (!canvasFontSelection)
	{
		hMyCurFont.reset(CreateFontIndirect(&lf));
		canvasFontSelection = renderer_raii::SelectObject(hCanvasDC, hMyCurFont.get());
	}

	if (lf.lfHeight >= 0) {
		// use height from tm if not specified in lf
		lf.lfHeight = -(tm.tmHeight-tm.tmInternalLeading);	//optimized
	}

	if (bZoomedDC)
	{
		//DCTrans->SetSourceOffset(curPos.x, curPos.y);
		curPos.x = DCTrans->TransformXAB(curPos.x);
		curPos.y = DCTrans->TransformYAB(curPos.y);
		lf.lfHeight = DCTrans->TransformYAB(lf.lfHeight);
		lf.lfWidth = DCTrans->TransformXAB(lf.lfWidth);
		tm.tmHeight = abs(DCTrans->TransformYAB(tm.tmHeight));
		tm.tmInternalLeading = abs(DCTrans->TransformYAB(tm.tmInternalLeading));
		tm.tmAscent = DCTrans->TransformYAB(tm.tmAscent);
		tm.tmDescent = DCTrans->TransformYAB(tm.tmDescent);
		tm.tmAveCharWidth = DCTrans->TransformXAB(tm.tmAveCharWidth);
// 			lf.lfWidth = tm.tmAveCharWidth;
		if (lpDx && cbString)	//firefox uses coord Y of ETO_PDY to print vertical text
		{
			int szDx=fuOptions&ETO_PDY ? cbString*2:cbString;
			outlpDx.resize(static_cast<size_t>(szDx));
			DCTrans->TransformlpDx(lpDx, outlpDx.data(), szDx);	//lpDx has a size of cbString -1
		}
	}
	FREETYPE_PARAMS params(fuOptions & ~ETO_OPAQUE, hdc, &lf, otm.get());
	if (bZoomedDC)
		params.charExtra = DCTrans->TransformXAB(params.charExtra);
	SetTextCharacterExtra(hCanvasDC, params.charExtra);
	BITMAP bm;
	HBITMAP hbmpSrc = reinterpret_cast<HBITMAP>(GetCurrentObject(hdc, OBJ_BITMAP));

	if(hbmpSrc && ORIG_GetObjectW(hbmpSrc, sizeof(BITMAP), &bm) && bm.bmBitsPixel <= 16) {
		ETO_THROW(ETOE_MONO);	// ignore monochrome font, since freetype has really bad support of it.
		//params.ftOptions |= FTO_MONO;
	}

	if(!params.IsMono() && policy->raster().shadowEnabled) {
		bShadow = true;
	}
	int xs = 0, ys=0;
	if (bShadow) {
		const int* shadow = policy->raster().shadowParams.data();
		xs = shadow[0], ys = shadow[1];
		params.alpha = shadow[2] | shadow[3];
	}
	else
		params.alpha = 1;

	int width=0;

	FreeTypeDrawInfo FTInfo(params, bZoomedDC ? hCanvasDC : hdc, &lf, &cache,
		bZoomedDC && !outlpDx.empty() ? outlpDx.data() : lpDx, cbString, xs, ys);

	lf.lfQuality = 0;	//magic number means this is a non scaled font;
	if (lf.lfWidth)
		++lf.lfQuality;
	if (bZoomedDC)
	{
		hZoomedFont.reset(CreateFontIndirect(&lf));
		if (!DCTrans->TransformMode() || lf.lfWidth)
			++lf.lfQuality;	//scaled font
		zoomFontSelection = renderer_raii::SelectObject(hCanvasDC, hZoomedFont.get());
		SetGraphicsMode(hCanvasDC, GM_ADVANCED);
	}

	if (!FreeTypeGetGlyph(FTInfo, lpString, cbString, width, glyphs.data(), ftDrawState.data()))
	{
		ETO_THROW(ETOE_FREETYPE);
	}
	if (FTInfo.xBase<0)	// Change start position if diacritics are found
	{
		width-=FTInfo.xBase;	// increase width
		FTInfo.x -= FTInfo.xBase;	// increase width for cursor
		curPos.x+=FTInfo.xBase;	// change cursor position
		for (int i=0;i<cbString;++i)
			FTInfo.Dx[i]-=FTInfo.xBase;	// modify the start position of painting
	}

	//POINT destSize;	//LP下的大小和起始位置

	textSize.cx = width;
	textSize.cy = FTInfo.y + tm.tmHeight;
	realSize.cx = FTInfo.x;
	realSize.cy = FTInfo.y + tm.tmHeight;

	//******************

	{
		RECT rc = { 0 };
		const UINT horiz = align & (TA_LEFT|TA_RIGHT|TA_CENTER);
		const UINT vert  = align & (TA_BASELINE|TA_TOP|TA_BOTTOM);

		switch (horiz) {
		case TA_CENTER:
			rc.left  = curPos.x - div_ceil(textSize.cx, 2);
			rc.right = curPos.x + div_ceil(textSize.cx, 2);
			//no move
			break;
		case TA_RIGHT:
			rc.left  = curPos.x - textSize.cx;
			rc.right = curPos.x;
			curPos.x -= realSize.cx;//move pos
			break;
		default:
			rc.left  = curPos.x;
			rc.right = curPos.x + textSize.cx;
			curPos.x += realSize.cx;//move pos
			break;
		}

		switch (vert) {
		case TA_BASELINE:
			rc.top = curPos.y - tm.tmAscent;
			rc.bottom = curPos.y + tm.tmDescent + FTInfo.y;
			//trace(L"ascent=%d descent=%d\n", metric.tmAscent, metric.tmDescent);
			break;
		case TA_BOTTOM:
			rc.top = curPos.y - textSize.cy;
			rc.bottom = curPos.y;
			break;
		default:
			rc.top = curPos.y;
			rc.bottom = curPos.y + textSize.cy;
			break;
		}
		//rc.bottom++;
		destPos.x = rc.left;
		destPos.y = rc.top;
		drawSize.cx = textSize.cx;
		drawSize.cy = rc.bottom - rc.top;
	}

	//trace(L"MovedCursor=%d %d\n", curPos.x, curPos.y);
	//trace(L"TargetRect=%d %d %d %d\n", rc.left, rc.top, rc.right, rc.bottom);
	//trace(L"DestPos=%dx%d Size=%dx%d\n", destPos.x, destPos.y, destSize.cx, destSize.cy);
	//trace(L"CanvasPos=%dx%d Size=%dx%d\n", canvasPos.x, canvasPos.y, canvasSize.cx, canvasSize.cy);

	if(drawSize.cx < 1 || drawSize.cy < 1) {
		ETO_THROW(ETOE_NOAREA); //throw no area
	}
	//drawSize.cx += tm.tmMaxCharWidth;	//加上一个最大字体宽度

	//bitmap

	if (!bmp.CreateDIBandSelect(drawSize.cx+4, drawSize.cy+4)) {
		ETO_THROW(ETOE_CREATEDIB);
	}

	int xorg=0, yorg=0;
	if	(lprc && (fuOptions & ETO_CLIPPED)) {
		const RECT rcBlt = { destPos.x, destPos.y, destPos.x + drawSize.cx, destPos.y + drawSize.cy };
		RECT rcClip = { 0 };
		if (bZoomedDC)
		{
			RECT rcTrans;
			DCTrans->TransformRectAB(lprc, &rcTrans);
			IntersectRect(&rcClip, &rcBlt, &rcTrans);
		}
		else
			IntersectRect(&rcClip, &rcBlt, lprc);
		xorg = rcClip.left-destPos.x; //计算偏移
		yorg = rcClip.top-destPos.y;
		destPos.x = rcClip.left;
		destPos.y = rcClip.top;
		drawSize.cx = rcClip.right-rcClip.left;
		drawSize.cy = rcClip.bottom-rcClip.top;
	}

	{
		const BOOL fillrect = (lprc && (fuOptions & ETO_OPAQUE));
		//clear bitmap

		if(fillrect || GetBkMode(hdc) == OPAQUE) {
			COLORREF  bgcolor = GetBkColor(hdc); //両方とも同じ背景色に
			//	bgcolor = 0;
			if ((bgcolor>>24)%2 || (bgcolor>>28)%2)
				bgcolor = GetPaletteColor(hdc, bgcolor);
			SetBkMode(hCanvasDC, OPAQUE);
			SetBkColor(hCanvasDC, bgcolor);

			RECT rc = { xorg, yorg, drawSize.cx+ xorg, drawSize.cy+ yorg };
			if (bZoomedDC)
			{
				rc.right+=2;
				rc.bottom+=2;
			}
			cache.FillSolidRect(bgcolor, &rc);

			if(fillrect) {
				//FillRect(hdc, lprc, (HBRUSH)GetCurrentObject(hdc, OBJ_BRUSH));
				ORIG_ExtTextOutW(hdc, 0, 0, ETO_OPAQUE, lprc, nullptr, 0, nullptr);
			}
		}
		else
		{
			if (!bZoomedDC)
			{
				if (!(BitBlt(hCanvasDC, xorg, yorg, drawSize.cx, drawSize.cy, hdc, destPos.x, destPos.y, SRCCOPY)))
				{
					ETO_THROW(ETOE_FREETYPE);
				}
			}
			else
			{
				SetWorldTransform(hCanvasDC, DCTrans->GetTransform());
				if (!(BitBlt(hCanvasDC, DCTrans->TransformXCoordinateBA(xorg), DCTrans->TransformYCoordinateBA(yorg),
					DCTrans->TransformXCoordinateBA(drawSize.cx+4), DCTrans->TransformYCoordinateBA(drawSize.cy+4), hdc,
					DCTrans->TransformXCoordinateBA(destPos.x), DCTrans->TransformYCoordinateBA(destPos.y), SRCCOPY)))
				{
					SetWorldTransform(hCanvasDC, &stdXfm);
					ETO_THROW(ETOE_FREETYPE);
				}
				SetWorldTransform(hCanvasDC, &stdXfm);
			}
		}
	}

	//setup
	SetTextAlign(hCanvasDC, TA_LEFT | TA_TOP);
	//debug
	//Dbg_TraceExtTextOutW(nXStart, nYStart, fuOptions, lpString, cbString, lpDx);

	//textout
	SetTextColor(hCanvasDC, FTInfo.params->color);
	SetBkMode(hCanvasDC, TRANSPARENT);
	FTInfo.hdc = hCanvasDC;

	if (!FreeTypeTextOut(hCanvasDC, cache, lpString, cbString, FTInfo, glyphs.data(), ftDrawState.data())) {
		ETO_THROW(ETOE_FREETYPE);
	}

	//blt + clipping
	if (!bZoomedDC)
		BitBlt(hdc, destPos.x, destPos.y, drawSize.cx, drawSize.cy, hCanvasDC, xorg, yorg, SRCCOPY);
	else
	{
		SetWorldTransform(hCanvasDC, DCTrans->GetTransform());
		BitBlt(hdc, DCTrans->TransformXCoordinateBA(destPos.x), DCTrans->TransformYCoordinateBA(destPos.y),
			DCTrans->TransformXCoordinateBA(drawSize.cx), DCTrans->TransformYCoordinateBA(drawSize.cy), hCanvasDC,
			DCTrans->TransformXCoordinateBA(xorg), DCTrans->TransformYCoordinateBA(yorg), SRCCOPY);
		SetWorldTransform(hCanvasDC, &stdXfm);
	}

	//}
	//GdiFlush();
	if(align & TA_UPDATECP) {
		if (!bZoomedDC)
			MoveToEx(hdc, curPos.x, curPos.y, nullptr);
		else
			MoveToEx(hdc, DCTrans->TransformXCoordinateBA(curPos.x), DCTrans->TransformYCoordinateBA(curPos.y), nullptr);
	}

ETO_CATCH();
	bmp.RestoreBitmap();
	zoomFontSelection.reset();
	canvasFontSelection.reset();
	if(error == ETOE_OK) {
		pTLInfo->InExtTextOut(false);
		return TRUE;
	}
	int ret = ORIG_ExtTextOutW(hdc, nXStart, nYStart, fuOptions, lprc, lpString, cbString, lpDx);
	pTLInfo->InExtTextOut(false);
	return ret;
}

BOOL WINAPI IMPL_MySetProcessMitigationPolicy(
	_In_ PROCESS_MITIGATION_POLICY MitigationPolicy,
	_In_ PVOID                     lpBuffer,
	_In_ SIZE_T                    dwLength
	)
{
	if (MitigationPolicy == ProcessDynamicCodePolicy) {
		PPROCESS_MITIGATION_DYNAMIC_CODE_POLICY(lpBuffer)->ProhibitDynamicCode = false;
	}
	return ORIG_MySetProcessMitigationPolicy(MitigationPolicy, lpBuffer, dwLength);
}




DWORD WINAPI IMPL_GetFontData(_In_ HDC     hdc,
	_In_ DWORD   dwTable,
	_In_ DWORD   dwOffset,
	_Out_writes_bytes_to_opt_(cjBuffer, return) PVOID pvBuffer,
	_In_ DWORD   cjBuffer
) {
	if (dwTable != 0x656d616e)	// Only the name table is simulated; other tables use substituted font data.
		return ORIG_GetFontData(hdc, dwTable, dwOffset, pvBuffer, cjBuffer);

	DWORD ret = GDI_ERROR;
	ENUMLOGFONTEXDVW envlf = { 0 };
	HFONT hCurFont = GetCurrentFont(hdc);
	if (GetCachedFontLocale(hCurFont) && GetObjectW(hCurFont, sizeof(LOGFONT), &envlf.elfEnumLogfontEx.elfLogFont)) {// call hooked version of GetObject to retrieve font info that the app originally want to create
		renderer_raii::UniqueDeviceContext memdc(CreateCompatibleDC(hdc));
		renderer_raii::UniqueFont realFont(ORIG_CreateFontIndirectExW(&envlf));
		if (memdc && realFont) {
			auto selectedFont = renderer_raii::SelectObject(memdc.get(), realFont.get());
			if (selectedFont) {
				ret = ORIG_GetFontData(memdc.get(), dwTable, dwOffset, pvBuffer, cjBuffer);	// get font data from the real font
			}
		}
	}
	if (ret == GDI_ERROR)	// any of the above operations failed or the font is not substituted
		ret = ORIG_GetFontData(hdc, dwTable, dwOffset, pvBuffer, cjBuffer);	 // fallback to original
	return ret;
}


void inline hdcAddRef(HDC dc)  {
	auto it = DCRef.find(dc);
	if (it == DCRef.end()) {
		DCRef[dc] = 1;
	}
	else {
		DCRef[dc] = it->second+1;
	}
}

void inline hdcReleaseRef(HDC dc) {
	auto it = DCRef.find(dc);
	if (it != DCRef.end()) {
		if (it->second > 1) {
			DCRef[dc] = it->second-1;
		}
		else {
			TRACE(L"%d is removed\n", dc);
			DCRef.erase(it);
		}
	}
}

HWND getMyActiveWindow() {
	HWND activeHwnd = GetForegroundWindow();
	if (activeHwnd) {
		DWORD processId;
		GetWindowThreadProcessId(activeHwnd, &processId);
		if (processId == GetCurrentProcessId()) {
			// the active window belongs to the current process.
			return activeHwnd;
		}
	}
	// enum current top-level windows and return the first one.
	EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM lParam)->BOOL {
		*reinterpret_cast<HWND*>(lParam) = hwnd;
		return false;
		}, LPARAM(&activeHwnd));
	return activeHwnd;
}

HDC WINAPI IMPL_CreateCompatibleDC(_In_opt_ HDC hdc) {
	auto memdc = CreateCompatibleDC(hdc);
	if (memdc) {
		TRACE(L"CreateCompatibleDC: %d->%d\n", memdc, hdc);
		CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_DCRELATION);
		// unchain dc relations
		auto it = DCRelation.find(hdc);
		if (it != DCRelation.end()) {
			TRACE(L"Unchain: %d->%d->%d\n", memdc, hdc, it->second);
			hdc = it->second;
		}

		hdcAddRef(memdc);
		if (hdc) {
			DCRelation[memdc] = hdc;
			hdcAddRef(hdc);
		}
		else {
			// hdc = 0, create a relationship
			auto hWnd = getMyActiveWindow();
			TRACE(L"[CreateCompatibleDC] Relation %d->%d\n", memdc, hWnd);
			DCHwndCache[memdc] = hWnd;
		}
	}
	return memdc;
}

BOOL WINAPI IMPL_DeleteDC(_In_ HDC hdc) {
	auto ret = ORIG_DeleteDC(hdc);
	if (ret) {
		CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_DCRELATION);
		DCRelation.erase(hdc);
		hdcReleaseRef(hdc);
		TRACE(L"DeleteDC %d", hdc);
	}
	return ret;
}

HDC WINAPI IMPL_GetDC(_In_opt_ HWND hWnd) {
	auto dc = ORIG_GetDC(hWnd);
	if (dc) {
		if (!hWnd) {
			hWnd = getMyActiveWindow();
		}
		if (hWnd) {
			CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_DCRELATION);
			TRACE(L"[GetDC] Custom Relation %d->%d\n", dc, hWnd);
			hdcAddRef(dc);
			DCHwndCache[dc] = hWnd;
		}
	}
	return dc;
}

BOOL WINAPI IMPL_ReleaseDC(_In_opt_ HWND hWnd, _In_ HDC hDC) {
	CCriticalSectionLock sectionLock(CCriticalSectionLock::CS_DCRELATION);
	hdcReleaseRef(hDC);
	return ORIG_ReleaseDC(hWnd, hDC);
}



//EOF
