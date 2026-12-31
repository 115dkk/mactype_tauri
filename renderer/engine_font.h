#pragma once

#include <utility>

namespace renderer::engine_font {

inline thread_local bool requested = false;

// Covers one font the renderer creates for itself, which must reach GDI
// unsubstituted. FONT_MAGIC_NUMBER marks such a request for every core in the
// process, but each hook that recognizes the mark has to clear it before GDI sees
// it. The scope lets this core know its own request after another core's hook ran
// first; without it the two hooks take each other's requests for ordinary fonts and
// recurse.
class RequestScope final
{
public:
	RequestScope() noexcept : previous_(std::exchange(requested, true)) {}
	~RequestScope() { requested = previous_; }
	RequestScope(const RequestScope&) = delete;
	RequestScope& operator=(const RequestScope&) = delete;

private:
	bool previous_;
};

// True once per request: a font another core creates further down the hook chain
// is not this core's.
[[nodiscard]] inline bool TakeRequest() noexcept
{
	return std::exchange(requested, false);
}

} // namespace renderer::engine_font
