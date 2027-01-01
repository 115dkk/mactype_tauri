#pragma once

#include "renderer_policy.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

namespace renderer {

bool IsCanonicalProfileDigest(const std::string& digest) noexcept;
bool Sha256ProfileDigest(
	const unsigned char* bytes,
	std::size_t size,
	std::string& digest) noexcept;

enum class ProfilePublicationStatus : unsigned char
{
	rejected,
	published,
};

struct ProfilePublication final
{
	ProfilePublicationStatus status = ProfilePublicationStatus::rejected;
	std::uint64_t generation = 0;
	std::uint64_t revision = 0;
	RendererPolicyRef snapshot;

	[[nodiscard]] bool published() const noexcept
	{
		return status == ProfilePublicationStatus::published;
	}
};

RendererPolicyRef ParseDelayedSettings();

class ProfileRuntime final
{
public:
	ProfileRuntime() = default;
	ProfileRuntime(const ProfileRuntime&) = delete;
	ProfileRuntime& operator=(const ProfileRuntime&) = delete;

	[[nodiscard]] ProfilePublication Publish(
		RendererPolicyCandidate candidate) noexcept;
	[[nodiscard]] RendererPolicyRef Load() const noexcept;
	[[nodiscard]] RendererPolicyRef Acquire(RendererPolicyRef (*parse)()) const;
	[[nodiscard]] bool MatchesProfileDigest(
		const std::string& expected) const noexcept;
	void ClearForQuietUnload() noexcept;

private:
	mutable std::mutex publishMutex_;
	std::atomic<RendererPolicyRef> current_;
	std::uint64_t generation_ = 0;
	std::uint64_t revision_ = 0;
};

ProfileRuntime& ProcessProfileRuntime();
RendererPolicyRef CurrentRendererPolicy() noexcept;

// Nested GDI/DWrite hooks and raster helpers share the outer call's policy.
// The thread-local slot borrows this stack owner; it owns no exit-time resource.
class RendererPolicyScope final
{
public:
	explicit RendererPolicyScope(RendererPolicyRef policy) noexcept;
	explicit RendererPolicyScope(RendererPolicyRef (*parse)() = ParseDelayedSettings)
		: RendererPolicyScope(ProcessProfileRuntime().Acquire(parse)) {}
	explicit operator bool() const noexcept { return !!policy_; }
	const RendererPolicySnapshot* operator->() const noexcept { return policy_.get(); }
	const RendererPolicyRef& snapshot() const noexcept { return policy_; }
	~RendererPolicyScope();
	RendererPolicyScope(const RendererPolicyScope&) = delete;
	RendererPolicyScope& operator=(const RendererPolicyScope&) = delete;
private:
	RendererPolicyRef policy_;
	const RendererPolicyRef* previous_;
};
void ClearProcessProfileRuntimeForQuietUnload() noexcept;

} // namespace renderer
