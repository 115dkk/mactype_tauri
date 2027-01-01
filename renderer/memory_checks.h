#pragma once

#include <windows.h>
#include <cstddef>
#include <limits>

namespace renderer {

inline bool CheckedAdd(std::size_t left, std::size_t right, std::size_t* result) noexcept
{
	if (result == nullptr || right > (std::numeric_limits<std::size_t>::max)() - left)
		return false;
	*result = left + right;
	return true;
}

inline bool IsReadableProtection(DWORD protection) noexcept
{
	switch (protection & 0xffu) {
	case PAGE_READONLY:
	case PAGE_READWRITE:
	case PAGE_WRITECOPY:
	case PAGE_EXECUTE_READ:
	case PAGE_EXECUTE_READWRITE:
	case PAGE_EXECUTE_WRITECOPY:
		return true;
	default:
		return false;
	}
}

} // namespace renderer
