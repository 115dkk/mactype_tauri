#include "hookCounter.h"

std::atomic<int> HCounter::ref(0);

bool HCounter::wait(DWORD timeoutMilliseconds) noexcept
{
	const ULONGLONG start = GetTickCount64();
	while (ref.load() != 0)
	{
		if (GetTickCount64() - start >= timeoutMilliseconds)
			return false;
		Sleep(1);
	}
	return true;
}