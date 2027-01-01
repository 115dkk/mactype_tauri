#pragma once

#include "unity_font_hook_core.h"
#include "unload_lifecycle.h"

#include <bit>

namespace renderer::unity {

enum class UnityTarget : size_t
{
	publicRender, internalRender, fontLoad, faceOpen, characterLookup,
	faceDone, osFaceResolver, freeTypeCharIndex, fontCatalogLoad, count
};

class UnityTargets
{
	struct Entry
	{
		void* original = nullptr;
		void* hook = nullptr;
	};
	static constexpr size_t count = static_cast<size_t>(UnityTarget::count);
	std::array<Entry, count> entries_{};
	bool attached_ = false;

public:
	using Hooks = std::array<void*, count>;

	template<class Validate>
	bool Prepare(std::uintptr_t base, ResolvedAdapter const& adapter,
		FontSubstitutionBoundary boundary, bool evidence, Hooks const& hooks, Validate valid) noexcept
	{
		if (attached_)
			return false;
		bool const substitute = boundary != FontSubstitutionBoundary::unavailable;
		bool const lookup = adapter.characterLookupRva &&
			adapter.characterLookupAbi == CharacterLookupAbi::legacyDynamicFont;
		bool const publicRender = adapter.abi == RenderAbi::publicRender;
		struct Target { DWORD rva; bool required; };
		Target const targets[count] = {
			{adapter.targetRva, publicRender},
			{adapter.targetRva, !publicRender},
			{adapter.fontLoadRva, boundary == FontSubstitutionBoundary::textCoreFontLoad},
			{adapter.faceOpenRva, boundary == FontSubstitutionBoundary::freeTypeFaceOpen ||
				(substitute && adapter.faceOpenRva && adapter.faceOpenAbi == FaceOpenAbi::unityInternal)},
			{adapter.characterLookupRva, lookup && (substitute || evidence)},
			{adapter.faceDoneRva, substitute && lookup && adapter.faceDoneRva &&
				adapter.faceDoneAbi == FaceDoneAbi::standard},
			{adapter.osFaceResolverRva, (substitute || evidence) && adapter.osFaceResolverRva &&
				adapter.osFaceResolverAbi == CharacterLookupAbi::legacyDynamicFont},
			{adapter.freeTypeCharIndexRva, evidence && adapter.freeTypeCharIndexRva &&
				adapter.freeTypeCharIndexAbi == FreeTypeCharIndexAbi::standard},
			{adapter.fontCatalogLoadRva, substitute && adapter.fontCatalogLoadRva &&
				adapter.fontCatalogLoadAbi == FontCatalogLoadAbi::systemCatalogEntry}
		};
		std::array<Entry, count> selected{};
		for (size_t i = 0; i < count; ++i)
		{
			auto const [rva, required] = targets[i];
			if (!required)
				continue;
			if (!rva || rva > UINTPTR_MAX - base)
				return false;
			auto address = reinterpret_cast<void*>(base + rva);
			if (!valid(address, 32))
				return false;
			selected[i] = {address, hooks[i]};
		}
		entries_ = selected;
		return true;
	}

	template<class Transaction>
	LONG Attach(ProviderStartup* startup = nullptr) noexcept
	{
		if (attached_)
			return ERROR_ALREADY_EXISTS;
		Transaction transaction;
		for (auto& entry : entries_)
			if (entry.hook && transaction.Attach(&entry.original, entry.hook, nullptr, startup) != NOERROR)
				break;
		auto const status = transaction.Commit();
		attached_ = status == NOERROR;
		if (!attached_)
			entries_ = {};
		return status;
	}

	template<class Transaction>
	LONG Detach() noexcept
	{
		if (!attached_)
			return NOERROR;
		Transaction transaction;
		for (size_t i = 0; i < count; ++i)
		{
			// Detach the face-open fallback before the TextCore loader.
			auto id = static_cast<UnityTarget>(i);
			if (id == UnityTarget::fontLoad)
				id = UnityTarget::faceOpen;
			else if (id == UnityTarget::faceOpen)
				id = UnityTarget::fontLoad;
			auto& entry = entries_[static_cast<size_t>(id)];
			if (entry.hook && transaction.Detach(&entry.original, entry.hook) != NOERROR)
				break;
		}
		auto const status = transaction.Commit();
		if (status == NOERROR)
			attached_ = false;
		return status;
	}

	bool attached() const noexcept { return attached_; }

	template<class Method>
	Method Get(UnityTarget id) const noexcept
	{
		return std::bit_cast<Method>(entries_[static_cast<size_t>(id)].original);
	}
};

template<class Method>
class UnityEntry
{
	UnityTrampolineLease lease_;
	Method original_;

public:
	template<class Provider>
	UnityEntry(Provider provider, UnityTarget id) noexcept
		: original_(provider().targets.template Get<Method>(id)) {}
	operator Method() const noexcept { return original_; }
};

} // namespace renderer::unity
