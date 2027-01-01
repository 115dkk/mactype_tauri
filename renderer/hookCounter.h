#pragma once
#include <atomic>
#include <windows.h>

class HCounter {
	static std::atomic<int> ref;

public:
	HCounter() noexcept {
		++this->ref;
	}

	~HCounter() {
		--this->ref;
	}

	HCounter(const HCounter&) = delete;
	HCounter& operator=(const HCounter&) = delete;

	static bool wait(DWORD timeoutMilliseconds) noexcept;
};
