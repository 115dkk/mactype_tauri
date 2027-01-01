#pragma once

#include <mmsystem.h>	//mmioFOURCC
inline constexpr FOURCC FOURCC_GDIPP = mmioFOURCC('G', 'D', 'I', 'P');

struct GDIPP_CREATE_MAGIC {
	int dummy;
	FOURCC magic;
};

//参照
//http://www.catch22.net/tuts/undoc01.asp

#ifdef _GDIPP_DLL
template <typename _STARTUPINFO>
bool IsGdiPPStartupInfo(const _STARTUPINFO& si)
{
	if(si.cbReserved2 >= sizeof(int) + sizeof(FOURCC)) {
		GDIPP_CREATE_MAGIC* pMagic = reinterpret_cast<GDIPP_CREATE_MAGIC*>(si.lpReserved2);
		if (pMagic->dummy == 0 && pMagic->magic == FOURCC_GDIPP) {
			return true;
		}
	}
	return false;
}
#endif
