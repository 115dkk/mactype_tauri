#include "unity_font_hook.h"

#include "dll.h"
#include "generated_unity_anticheat_catalog.h"
#include "unload_lifecycle.h"
#include "hook_lifecycle.h"
#include "profile_runtime.h"
#include "renderer_raii.h"
#include "unity_font_catalog.h"
#include "unity_font_evidence.h"
#include "unity_font_hook_core.h"
#include "unity_targets.h"
#include "unity_font_selection_context.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "detour_transaction.h"
#include <freetype/freetype.h>

namespace {

using renderer::unity::UnityEntry;
using renderer::unity::UnityTarget;
using PublicRenderFunction = FT_Error (*)(FT_GlyphSlot, FT_Render_Mode);
using InternalRenderFunction = FT_Error (*)(
	FT_Library, FT_GlyphSlot, FT_Render_Mode, const FT_Vector*);
using FaceOpenFunction = FT_Error (__fastcall *)(
	FT_Library, const FT_Open_Args*, FT_Long, FT_Face*, FT_Bool);
using FaceDoneFunction = FT_Error (*)(FT_Face);
using TextCoreFontLoadFunction = int (*)(const char*, int, int);
using LegacyCharacterLookupFunction = FT_Face (*)(
	void*, const void*, const void*, unsigned int);
using LegacyOsFaceResolverFunction = FT_Face (*)(void*, const void*);
using FreeTypeCharIndexFunction = FT_UInt (*)(FT_Face, FT_ULong);
using FontCatalogLoadFunction = void (*)(void*);

struct UnityLifecycleState final : renderer::ProviderStopPhase
{
	renderer_raii::UniqueModuleReference unityPlayer;
	std::mutex mutex;
	std::atomic<bool> operational{false};
	renderer::unity::UnityTargets targets;
	std::atomic<std::shared_ptr<const renderer::unity::FontFileRedirectTable>> redirects;
	std::mutex faceReplacementMutex;
	renderer::unity::FaceReplacementRegistry faceReplacements;
	std::atomic<FT_Stream_IoFunc> fileStreamRead{nullptr};
	renderer_raii::UniqueHandle evidenceMapping;
	renderer_raii::UniqueMappedView evidenceView;
};

UnityLifecycleState& ProcessUnityLifecycle()
{
	// Explicit unload drains the contained references outside the loader lock.
	// Process termination leaves the tiny state allocation to the OS.
	static UnityLifecycleState* state = new UnityLifecycleState;
	return *state;
}

renderer::unity::UnityFontEvidenceV1* UnityEvidence() noexcept
{
	return static_cast<renderer::unity::UnityFontEvidenceV1*>(
		ProcessUnityLifecycle().evidenceView.get());
}

void InitializeUnityEvidenceIfRequested(UnityLifecycleState& lifecycle) noexcept
{
	wchar_t enabled[2]{};
	if (GetEnvironmentVariableW(
		L"MACTYPE_UNITY_EVIDENCE", enabled, _countof(enabled)) != 1 ||
		enabled[0] != L'1')
		return;
	wchar_t mappingName[96]{};
	if (!renderer::unity::FormatUnityFontEvidenceMappingName(
		GetCurrentProcessId(), mappingName, _countof(mappingName)))
		return;
	renderer_raii::UniqueHandle mapping(CreateFileMappingW(
		INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
		static_cast<DWORD>(sizeof(renderer::unity::UnityFontEvidenceV1)),
		mappingName));
	if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS)
		return;
	renderer_raii::UniqueMappedView view(MapViewOfFile(
		mapping.get(), FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
		sizeof(renderer::unity::UnityFontEvidenceV1)));
	if (!view)
		return;
	renderer::unity::InitializeUnityFontEvidence(
		*static_cast<renderer::unity::UnityFontEvidenceV1*>(view.get()),
		GetCurrentProcessId());
	lifecycle.evidenceMapping = std::move(mapping);
	lifecycle.evidenceView = std::move(view);
}

enum class AntiCheatInspection : unsigned char
{
	clear,
	detected,
	unavailable,
};

bool MatchesAntiCheatName(std::wstring name)
{
	std::transform(name.begin(), name.end(), name.begin(), [](wchar_t value) {
		return static_cast<wchar_t>(std::towlower(value));
	});
	for (const wchar_t* const exact : renderer::unity::kAntiCheatTopLevelExact)
	{
		if (name == exact)
			return true;
	}
	for (const wchar_t* const prefixValue : renderer::unity::kAntiCheatTopLevelPrefixes)
	{
		std::wstring const prefix(prefixValue);
		if (name.size() >= prefix.size() &&
			name.compare(0, prefix.size(), prefix.data(), prefix.size()) == 0)
			return true;
	}
	return false;
}

AntiCheatInspection InspectCurrentInstallationForAntiCheat()
{
	try
	{
		std::wstring path(32768, L'\0');
		DWORD const length = GetModuleFileNameW(
			nullptr, &path[0], static_cast<DWORD>(path.size()));
		if (length == 0 || length >= path.size())
			return AntiCheatInspection::unavailable;
		path.resize(length);
		std::wstring::size_type const slash = path.find_last_of(L"\\/");
		if (slash == std::wstring::npos)
			return AntiCheatInspection::unavailable;
		path.resize(slash + 1);
		std::wstring const search = path + L"*";
		WIN32_FIND_DATAW entry{};
		auto find = renderer_raii::AdoptFindHandle(FindFirstFileW(search.c_str(), &entry));
		if (!find)
			return AntiCheatInspection::unavailable;
		for (unsigned int count = 0;; ++count)
		{
			if (count >= 4096)
				return AntiCheatInspection::unavailable;
			if (wcscmp(entry.cFileName, L".") != 0 &&
				wcscmp(entry.cFileName, L"..") != 0 &&
				MatchesAntiCheatName(entry.cFileName))
				return AntiCheatInspection::detected;
			if (!FindNextFileW(find.get(), &entry))
			{
				return GetLastError() == ERROR_NO_MORE_FILES
					? AntiCheatInspection::clear
					: AntiCheatInspection::unavailable;
			}
		}
	}
	catch (...)
	{
		return AntiCheatInspection::unavailable;
	}
	return AntiCheatInspection::unavailable;
}


thread_local bool g_skipUnityFaceOpenRedirect = false;

class ScopedFaceOpenRedirectBypass final
{
public:
	ScopedFaceOpenRedirectBypass() noexcept
		: previous_(g_skipUnityFaceOpenRedirect)
	{
		g_skipUnityFaceOpenRedirect = true;
	}

	~ScopedFaceOpenRedirectBypass()
	{
		g_skipUnityFaceOpenRedirect = previous_;
	}

	ScopedFaceOpenRedirectBypass(const ScopedFaceOpenRedirectBypass&) = delete;
	ScopedFaceOpenRedirectBypass& operator=(
		const ScopedFaceOpenRedirectBypass&) = delete;

private:
	bool previous_;
};

void ReadUnityFaceFamilyName(FT_Face face, std::wstring& family) noexcept;

bool ReadFaceStream(FT_Face face, FT_StreamRec& stream) noexcept
{
	stream = {};
	if (face == nullptr ||
		!renderer::unity::IsReadableMemoryRange(face, sizeof(*face)))
		return false;
	FT_Stream const source = face->stream;
	if (source == nullptr ||
		!renderer::unity::IsReadableMemoryRange(source, sizeof(*source)))
		return false;
	std::memcpy(&stream, source, sizeof(stream));
	// FreeType only borrows pathname.pointer, so identification must never read
	// through a value that may have outlived its face-open caller.
	return stream.read != nullptr && stream.base == nullptr &&
		stream.pathname.pointer != nullptr;
}

bool ReadFaceLibrary(FT_Face face, FT_Library& library) noexcept
{
	library = nullptr;
	if (face == nullptr || face->driver == nullptr)
		return false;
	struct FreeTypeModuleMirror final
	{
		const void* clazz;
		FT_Library library;
		FT_Memory memory;
	};
	if (!renderer::unity::IsReadableMemoryRange(
		face->driver, sizeof(FreeTypeModuleMirror)))
		return false;
	FreeTypeModuleMirror module{};
	std::memcpy(&module, face->driver, sizeof(module));
	if (module.library == nullptr || module.memory != face->memory)
		return false;
	FT_Int major = 0;
	FT_Int minor = 0;
	FT_Int patch = 0;
	FT_Library_Version(module.library, &major, &minor, &patch);
	if (major != 2)
		return false;
	library = module.library;
	return true;
}

FT_Face ReplaceCharacterLookupFace(
	FT_Face face,
	unsigned int character,
	renderer::unity::FontRefSelection selection) noexcept
{
	if (face == nullptr ||
		selection == renderer::unity::FontRefSelection::nativeFamily)
		return face;
	try
	{
		UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
		auto const redirects = lifecycle.redirects.load(std::memory_order_acquire);
		if (!redirects || redirects->empty() ||
			!lifecycle.operational.load(std::memory_order_acquire) ||
			!lifecycle.targets.Get<FaceDoneFunction>(UnityTarget::faceDone))
			return face;

		std::optional<renderer::unity::FaceOpenPathRedirect> redirect;
		FT_StreamRec sourceStream{};
		FT_Library library = nullptr;
		FaceOpenFunction openFace = nullptr;
		FaceDoneFunction doneFace = nullptr;
		{
			std::scoped_lock cacheLock(
				lifecycle.faceReplacementMutex);
			if (lifecycle.faceReplacements.IsReplacement(face))
				return face;
			auto const cached = lifecycle.faceReplacements.Lookup(face);
			if (cached.state ==
				renderer::unity::FaceReplacementRegistry::State::pending)
				return face;
			if (cached.state ==
				renderer::unity::FaceReplacementRegistry::State::published)
			{
				FT_Face const replacement =
					static_cast<FT_Face>(const_cast<void*>(cached.replacement));
				if (FT_Get_Char_Index(replacement, character) == 0)
					return face;
				if (auto* const evidence = UnityEvidence())
					renderer::unity::RecordUnityFontFaceReplacementHit(
						*evidence);
				return replacement;
			}

			if (!ReadFaceStream(face, sourceStream))
				return face;
			FT_Stream_IoFunc const canonicalRead =
				lifecycle.fileStreamRead.load(std::memory_order_acquire);
			if (canonicalRead != nullptr && sourceStream.read != canonicalRead)
				return face;
			std::wstring nativeFamily;
			ReadUnityFaceFamilyName(face, nativeFamily);
			if (nativeFamily.empty())
				return face;
			redirect = renderer::unity::ResolveFamilyFaceOpenPath(
				*redirects, nativeFamily.c_str());
			if (!redirect)
				return face;

			if (auto* const evidence = UnityEvidence())
				renderer::unity::RecordUnityFontFaceReplacementCandidate(
					*evidence, nativeFamily.c_str());
			openFace = lifecycle.targets.Get<FaceOpenFunction>(UnityTarget::faceOpen);
			doneFace = lifecycle.targets.Get<FaceDoneFunction>(UnityTarget::faceDone);
			if (!ReadFaceLibrary(face, library) || openFace == nullptr ||
				doneFace == nullptr ||
				!lifecycle.faceReplacements.Reserve(face))
				return face;
		}

		FT_Open_Args arguments{};
		arguments.flags = FT_OPEN_PATHNAME;
		arguments.pathname = const_cast<FT_String*>(
			redirect->replacementUtf8.c_str());
		FT_Face replacement = nullptr;
		FT_Error result = 0;
		{
			ScopedFaceOpenRedirectBypass bypass;
			// ft_open_face_internal enters the hooked Done_Face on late allocation
			// failures, so holding the registry mutex here would deadlock this thread.
			result = openFace(
				library, &arguments,
				static_cast<FT_Long>(redirect->replacementFaceIndex),
				&replacement, 0);
		}
		if (result != 0 || replacement == nullptr)
		{
			{
				std::scoped_lock cacheLock(
					lifecycle.faceReplacementMutex);
				lifecycle.faceReplacements.Abandon(face);
			}
			if (auto* const evidence = UnityEvidence())
				renderer::unity::RecordUnityFontFaceReplacement(
					*evidence, false, redirect->replacementPath.c_str());
			return face;
		}

		FT_StreamRec replacementStream{};
		bool const replacementStreamReadable =
			ReadFaceStream(replacement, replacementStream);
		FT_Stream_IoFunc canonicalRead =
			lifecycle.fileStreamRead.load(std::memory_order_acquire);
		if (replacementStreamReadable && canonicalRead == nullptr)
		{
			FT_Stream_IoFunc expected = nullptr;
			if (lifecycle.fileStreamRead.compare_exchange_strong(
					expected, replacementStream.read,
					std::memory_order_acq_rel, std::memory_order_acquire))
				canonicalRead = replacementStream.read;
			else
				canonicalRead = expected;
		}
		bool const customSource = replacementStreamReadable &&
			canonicalRead != nullptr && sourceStream.read != canonicalRead;
		if (!replacementStreamReadable || customSource)
		{
			{
				std::scoped_lock cacheLock(
					lifecycle.faceReplacementMutex);
				lifecycle.faceReplacements.Abandon(face);
			}
			doneFace(replacement);
			if (!replacementStreamReadable)
			{
				if (auto* const evidence = UnityEvidence())
					renderer::unity::RecordUnityFontFaceReplacement(
						*evidence, false, redirect->replacementPath.c_str());
			}
			return face;
		}

		bool published = false;
		bool replacementHasGlyph = false;
		{
			std::scoped_lock cacheLock(
				lifecycle.faceReplacementMutex);
			published = lifecycle.faceReplacements.Publish(face, replacement);
			if (published)
				replacementHasGlyph =
					FT_Get_Char_Index(replacement, character) != 0;
		}
		if (!published)
		{
			doneFace(replacement);
			return face;
		}
		if (auto* const evidence = UnityEvidence())
		{
			renderer::unity::RecordUnityFontFaceReplacement(
				*evidence, true, redirect->replacementPath.c_str());
			if (replacementHasGlyph)
				renderer::unity::RecordUnityFontFaceReplacementHit(
					*evidence);
		}
		return replacementHasGlyph ? replacement : face;
	}
	catch (...)
	{
	}
	return face;
}

FT_Error HookFaceDone(FT_Face face) noexcept
{
	UnityEntry<FaceDoneFunction> const original(ProcessUnityLifecycle, UnityTarget::faceDone);
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	if (original == nullptr)
		return 0x06; // FT_Err_Invalid_Argument

	renderer::unity::FaceReplacementRegistry::ReleaseResult released;
	try
	{
		std::scoped_lock cacheLock(
			lifecycle.faceReplacementMutex);
		released = lifecycle.faceReplacements.Release(face);
	}
	catch (...)
	{
	}
	// Unity exports no FT_Reference_Face, so its Done_Face on a native face is
	// final and the paired replacement can be released immediately afterward.
	FT_Error const result = original(face);
	if (released.pairedReplacement != nullptr)
		original(static_cast<FT_Face>(
			const_cast<void*>(released.pairedReplacement)));
	return result;
}

void ClearFaceReplacementCache(UnityLifecycleState& lifecycle) noexcept
{
	try
	{
		std::scoped_lock lock(lifecycle.faceReplacementMutex);
		// Unity may still hold a returned replacement pointer after detach. Its
		// FreeType library outlives the renderer, so only the bookkeeping is cleared.
		lifecycle.faceReplacements.Clear();
		lifecycle.fileStreamRead.store(nullptr, std::memory_order_release);
	}
	catch (...)
	{
	}
}

void HookFontCatalogLoad(void* entry) noexcept
{
	UnityEntry<FontCatalogLoadFunction> const original(ProcessUnityLifecycle, UnityTarget::fontCatalogLoad);
	if (original == nullptr)
		return;
	// The legacy OS font catalog (Unity 2019 and still Unity 6000.3) opens
	// every installed font by pathname while building its private family
	// list. Redirecting those discovery opens replaces the catalog identity
	// itself (for example, Malgun becomes Pretendard), so the later fallback
	// search can no longer select the configured source and draws nothing.
	// Keep discovery native; pathname substitution resumes when Unity opens
	// the face it selected for actual text.
	ScopedFaceOpenRedirectBypass bypass;
	original(entry);
}

void ReadUnityFaceFamilyName(FT_Face face, std::wstring& family) noexcept
{
	family.clear();
	if (face == nullptr || face->family_name == nullptr)
		return;
	try
	{
		constexpr std::size_t kMaximumFamilyBytes = 255;
		std::size_t const length =
			strnlen_s(face->family_name, kMaximumFamilyBytes);
		if (length == 0 || length == kMaximumFamilyBytes ||
			length > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
			return;
		int const required = MultiByteToWideChar(
			CP_UTF8, MB_ERR_INVALID_CHARS, face->family_name,
			static_cast<int>(length), nullptr, 0);
		if (required <= 0)
			return;
		family.resize(static_cast<std::size_t>(required));
		if (MultiByteToWideChar(
				CP_UTF8, MB_ERR_INVALID_CHARS, face->family_name,
				static_cast<int>(length), &family[0], required) != required)
			family.clear();
	}
	catch (...)
	{
		family.clear();
	}
}

FT_Error __fastcall HookFaceOpen(
	FT_Library library,
	const FT_Open_Args* arguments,
	FT_Long faceIndex,
	FT_Face* face,
	FT_Bool testMacFonts) noexcept
{
	UnityEntry<FaceOpenFunction> const original(ProcessUnityLifecycle, UnityTarget::faceOpen);
	if (original == nullptr)
		return 0x06; // FT_Err_Invalid_Argument

	try
	{
		auto const redirects = ProcessUnityLifecycle().redirects.load(std::memory_order_acquire);
		std::optional<renderer::unity::FaceOpenPathRedirect> redirect;
		if (!g_skipUnityFaceOpenRedirect &&
			renderer::unity::CurrentFontRefAllowsFaceRedirect() &&
			arguments != nullptr && redirects &&
			ProcessUnityLifecycle().operational.load(
				std::memory_order_acquire) &&
			(redirect = renderer::unity::ResolveFaceOpenPath(
				*redirects, arguments->flags, arguments->pathname,
				faceIndex)))
		{
			FT_Open_Args redirectedArguments = *arguments;
			redirectedArguments.pathname = const_cast<FT_String*>(
				redirect->replacementUtf8.c_str());
			renderer::unity::UnityFontEvidenceV1* const evidence =
				UnityEvidence();
			if (evidence != nullptr)
				renderer::unity::RecordUnityFontFileOpen(
					*evidence, redirect->sourcePath.c_str());
			FT_Error const redirectedResult = original(
				library, &redirectedArguments,
				static_cast<FT_Long>(redirect->replacementFaceIndex),
				face, testMacFonts);
			bool const redirected = redirectedResult == 0 &&
				face != nullptr && *face != nullptr;
			if (evidence != nullptr)
			{
				renderer::unity::RecordUnityFontRedirect(
					*evidence, redirect->sourcePath.c_str(),
					redirect->replacementPath.c_str(), redirected);
				if (redirected)
				{
					FT_Face const redirectedFace = *face;
					renderer::unity::RecordUnityFontFaceDetails(
						*evidence,
						redirectedFace->charmap != nullptr,
						static_cast<LONG>(redirectedFace->num_glyphs),
						FT_Get_Char_Index(redirectedFace, 0xC124));
				}
			}
			if (redirected || face == nullptr || *face != nullptr)
				return redirectedResult;
		}
	}
	catch (...)
	{
	}
	return original(library, arguments, faceIndex, face, testMacFonts);
}

int HookTextCoreFontLoad(
	const char* requestedPath,
	int pointSize,
	int faceIndex) noexcept
{
	UnityEntry<TextCoreFontLoadFunction> const original(ProcessUnityLifecycle, UnityTarget::fontLoad);
	if (original == nullptr)
		return 0x06; // FT_Err_Invalid_Argument

	try
	{
		auto const redirects = ProcessUnityLifecycle().redirects.load(std::memory_order_acquire);
		std::optional<renderer::unity::FaceOpenPathRedirect> redirect;
		if (redirects &&
			ProcessUnityLifecycle().operational.load(
				std::memory_order_acquire) &&
			(redirect = renderer::unity::ResolveTextCoreFontLoadPath(
				*redirects, requestedPath, faceIndex)))
		{
			renderer::unity::UnityFontEvidenceV1* const evidence =
				UnityEvidence();
			if (evidence != nullptr)
				renderer::unity::RecordUnityFontFileOpen(
					*evidence, redirect->sourcePath.c_str());
			int const redirectedResult = original(
				redirect->replacementUtf8.c_str(), pointSize,
				static_cast<int>(redirect->replacementFaceIndex));
			bool const redirected = redirectedResult == 0;
			if (evidence != nullptr)
				renderer::unity::RecordUnityFontRedirect(
					*evidence, redirect->sourcePath.c_str(),
					redirect->replacementPath.c_str(), redirected);
			if (redirected)
				return redirectedResult;
		}
	}
	catch (...)
	{
	}
	ScopedFaceOpenRedirectBypass bypass;
	return original(requestedPath, pointSize, faceIndex);
}

FT_Face HookLegacyCharacterLookup(
	void* dynamicFontData,
	const void* fontRef,
	const void* fallbackFonts,
	unsigned int character) noexcept
{
	UnityEntry<LegacyCharacterLookupFunction> const original(ProcessUnityLifecycle, UnityTarget::characterLookup);
	if (original == nullptr)
		return nullptr;
	FT_Face face = original(
		dynamicFontData, fontRef, fallbackFonts, character);
	auto requestedFamily = renderer::unity::ReadLegacyFontRefFamily(fontRef);
	auto const redirects = ProcessUnityLifecycle().redirects.load(std::memory_order_acquire);
	std::optional<renderer::unity::FacePathResolution> familyRedirect;
	if (redirects && requestedFamily)
		familyRedirect = redirects->ResolveFamilyFace(requestedFamily->c_str());
	bool const mappedFamily = familyRedirect.has_value();
	renderer::unity::FontRefSelection const selection = !requestedFamily
		? renderer::unity::FontRefSelection::undecoded
		: (mappedFamily
			? renderer::unity::FontRefSelection::mappedFamily
			: renderer::unity::FontRefSelection::nativeFamily);
	if (face != nullptr)
		face = ReplaceCharacterLookupFace(face, character, selection);

	// FT_Library is not thread-safe, so Unity serializes its FreeType calls and
	// the hooked lookup and Done_Face cannot interleave. These evidence reads do
	// not need the replacement-registry lock after the lookup returns.
	renderer::unity::UnityFontEvidenceV1* const evidence = UnityEvidence();
	if (evidence != nullptr)
	{
		std::wstring resolvedFaceFamily;
		unsigned int const glyphIndex = face != nullptr
			? FT_Get_Char_Index(face, character)
			: 0;
		unsigned int const sampleKoreanGlyph = face != nullptr
			? FT_Get_Char_Index(face, 0xC124)
			: 0;
		ReadUnityFaceFamilyName(face, resolvedFaceFamily);
		renderer::unity::RecordUnityFontFaceResolution(
			*evidence, face != nullptr, glyphIndex, sampleKoreanGlyph);
		renderer::unity::RecordUnityFontCharacterLookup(
			*evidence,
			requestedFamily ? requestedFamily->c_str() : nullptr,
			mappedFamily, character, face != nullptr,
			glyphIndex, sampleKoreanGlyph,
			resolvedFaceFamily.empty()
				? nullptr
				: resolvedFaceFamily.c_str());
	}
	return face;
}

FT_Face HookLegacyOsFaceResolver(
	void* dynamicFontData,
	const void* fontRef) noexcept
{
	UnityEntry<LegacyOsFaceResolverFunction> const original(ProcessUnityLifecycle, UnityTarget::osFaceResolver);
	if (original == nullptr)
		return nullptr;
	auto requestedFamily = renderer::unity::ReadLegacyFontRefFamily(fontRef);
	std::optional<renderer::unity::FacePathResolution> familyRedirect;
	if (requestedFamily)
	{
		auto const redirects = ProcessUnityLifecycle().redirects.load(
			std::memory_order_acquire);
		if (redirects)
			familyRedirect = redirects->ResolveFamilyFace(requestedFamily->c_str());
	}
	bool const mappedFamily = familyRedirect.has_value();
	renderer::unity::FontRefSelection const selection = !requestedFamily
		? renderer::unity::FontRefSelection::undecoded
		: (mappedFamily
			? renderer::unity::FontRefSelection::mappedFamily
			: renderer::unity::FontRefSelection::nativeFamily);
	renderer::unity::ScopedFontRefSelectionContext familyContext(selection);
	FT_Face const face = original(dynamicFontData, fontRef);
	renderer::unity::UnityFontEvidenceV1* const evidence = UnityEvidence();
	if (evidence != nullptr)
	{
		std::wstring resolvedFamily;
		ReadUnityFaceFamilyName(face, resolvedFamily);
		unsigned int const sampleKoreanGlyph = face != nullptr
			? FT_Get_Char_Index(face, 0xC124)
			: 0;
		renderer::unity::RecordUnityFontOsFaceResolution(
			*evidence,
			requestedFamily ? requestedFamily->c_str() : nullptr,
			mappedFamily,
			face != nullptr,
			sampleKoreanGlyph,
			resolvedFamily.empty() ? nullptr : resolvedFamily.c_str());
	}
	return face;
}

bool IsKoreanCharacter(FT_ULong character) noexcept
{
	return (character >= 0x1100 && character <= 0x11FF) ||
		(character >= 0x3130 && character <= 0x318F) ||
		(character >= 0xA960 && character <= 0xA97F) ||
		(character >= 0xAC00 && character <= 0xD7AF) ||
		(character >= 0xD7B0 && character <= 0xD7FF);
}

FT_UInt HookFreeTypeCharIndex(FT_Face face, FT_ULong character) noexcept
{
	UnityEntry<FreeTypeCharIndexFunction> const original(ProcessUnityLifecycle, UnityTarget::freeTypeCharIndex);
	if (original == nullptr)
		return 0;
	FT_UInt const glyphIndex = original(face, character);
	if (IsKoreanCharacter(character))
	{
		renderer::unity::UnityFontEvidenceV1* const evidence = UnityEvidence();
		if (evidence != nullptr)
		{
			std::wstring family;
			ReadUnityFaceFamilyName(face, family);
			renderer::unity::RecordUnityFontCharacterLookup(
				*evidence,
				family.empty() ? nullptr : family.c_str(),
				false,
				static_cast<unsigned int>(character),
				glyphIndex != 0,
				glyphIndex,
				0,
				family.empty() ? nullptr : family.c_str());
		}
	}
	return glyphIndex;
}

bool IsSupportedRenderMode(FT_Render_Mode mode) noexcept
{
	return mode == FT_RENDER_MODE_NORMAL || mode == FT_RENDER_MODE_LIGHT ||
		mode == FT_RENDER_MODE_LCD || mode == FT_RENDER_MODE_LCD_V;
}

void ApplyProfileCoverage(FT_GlyphSlot slot, FT_Render_Mode mode) noexcept
{
	if (slot == nullptr || !IsSupportedRenderMode(mode) ||
		slot->format != FT_GLYPH_FORMAT_BITMAP ||
		!ProcessUnityLifecycle().operational.load(std::memory_order_acquire))
		return;
	try
	{
		renderer::RendererPolicyRef const policy = renderer::CurrentRendererPolicy();
		if (!policy || !policy->hooks().unityFontEnabledForProcess)
			return;
		FT_Bitmap& bitmap = slot->bitmap;
		renderer::unity::ApplyCoverage(
			bitmap.buffer,
			bitmap.pitch,
			bitmap.rows,
			bitmap.width,
			bitmap.pixel_mode,
			policy->unity_coverage());
	}
	catch (...)
	{
	}
}

void RecordRenderEvidence(FT_Error result, FT_GlyphSlot slot) noexcept
{
	renderer::unity::UnityFontEvidenceV1* const evidence = UnityEvidence();
	if (evidence == nullptr)
		return;
	renderer::unity::RecordUnityFontRender(
		*evidence,
		static_cast<LONG>(result),
		slot != nullptr ? slot->glyph_index : 0,
		slot != nullptr ? slot->bitmap.width : 0,
		slot != nullptr ? slot->bitmap.rows : 0);
}

FT_Error HookPublicRender(FT_GlyphSlot slot, FT_Render_Mode mode) noexcept
{
	UnityEntry<PublicRenderFunction> const original(ProcessUnityLifecycle, UnityTarget::publicRender);
	if (original == nullptr)
		return 0x06; // FT_Err_Invalid_Argument
	FT_Error const result = original(slot, mode);
	RecordRenderEvidence(result, slot);
	if (result == 0)
		ApplyProfileCoverage(slot, mode);
	return result;
}

FT_Error __fastcall HookInternalRender(
	FT_Library library,
	FT_GlyphSlot slot,
	FT_Render_Mode mode,
	const FT_Vector* origin) noexcept
{
	UnityEntry<InternalRenderFunction> const original(ProcessUnityLifecycle, UnityTarget::internalRender);
	if (original == nullptr)
		return 0x06; // FT_Err_Invalid_Argument
	FT_Error const result = original(library, slot, mode, origin);
	RecordRenderEvidence(result, slot);
	if (result == 0)
		ApplyProfileCoverage(slot, mode);
	return result;
}

bool AttachUnityRenderer(
	UnityLifecycleState& lifecycle,
	renderer_raii::UniqueModuleReference module,
	const renderer::unity::ResolvedAdapter& adapter,
	std::shared_ptr<const renderer::unity::FontFileRedirectTable> redirects,
	renderer::ProviderStartup& startup) noexcept
{
	std::uintptr_t const base = reinterpret_cast<std::uintptr_t>(module.get());
	bool const substitutionRequired = redirects && !redirects->empty();
	renderer::unity::FontSubstitutionBoundary const substitutionBoundary =
		substitutionRequired
			? renderer::unity::SelectFontSubstitutionBoundary(adapter)
			: renderer::unity::FontSubstitutionBoundary::unavailable;
	renderer::unity::UnityTargets::Hooks const hooks{
		std::bit_cast<void*>(&HookPublicRender),
		std::bit_cast<void*>(&HookInternalRender),
		std::bit_cast<void*>(&HookTextCoreFontLoad),
		std::bit_cast<void*>(&HookFaceOpen),
		std::bit_cast<void*>(&HookLegacyCharacterLookup),
		std::bit_cast<void*>(&HookFaceDone),
		std::bit_cast<void*>(&HookLegacyOsFaceResolver),
		std::bit_cast<void*>(&HookFreeTypeCharIndex),
		std::bit_cast<void*>(&HookFontCatalogLoad)
	};
	if (!lifecycle.targets.Prepare(base, adapter, substitutionBoundary, UnityEvidence() != nullptr,
		hooks, renderer::unity::IsExecutableMemoryRange))
		return false;
	auto const target = base + adapter.targetRva;
	LONG const status = lifecycle.targets.Attach<renderer_raii::DetourTransaction>(&startup);
	if (status != NOERROR)
	{
		if (startup.cancelled)
			return false;
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			target, true, renderer::CapabilityReason::transactionFailed, status);
		return false;
	}
	lifecycle.redirects.store(
		std::move(redirects), std::memory_order_release);

	lifecycle.unityPlayer = std::move(module);
	lifecycle.operational.store(
		!lifecycle.stopping.load(std::memory_order_acquire),
		std::memory_order_release);
	renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
		target, true, renderer::CapabilityReason::none);
	return true;
}

bool InitializeUnityFontHook(renderer::ProviderStartup& startup)
{
	const renderer::RendererPolicyScope policy;
	if (!policy || !policy->hooks().unityFontEnabledForProcess)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, false, renderer::CapabilityReason::explicitlyDisabled);
		return false;
	}
	if (policy->hooks().unityFontMode == renderer::UnityFontHookMode::mostGames)
	{
		AntiCheatInspection const inspection = InspectCurrentInstallationForAntiCheat();
		if (inspection != AntiCheatInspection::clear)
		{
			renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont, 0, false,
				inspection == AntiCheatInspection::detected
					? renderer::CapabilityReason::antiCheatDetected
					: renderer::CapabilityReason::safetyEvidenceUnavailable,
				ERROR_ACCESS_DENIED);
			return false;
		}
	}

	HMODULE rawModule = nullptr;
	if (!GetModuleHandleExW(0, L"UnityPlayer.dll", &rawModule))
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, false, renderer::CapabilityReason::moduleMissing, ERROR_MOD_NOT_FOUND);
		return false;
	}
	renderer_raii::UniqueModuleReference module(rawModule);
	std::size_t mappedSize = 0;
	if (!renderer::QueryMappedModuleSize(module.get(), &mappedSize))
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, true, renderer::CapabilityReason::initializationFailed, ERROR_BAD_EXE_FORMAT);
		return false;
	}
	auto const descriptors =
		renderer::unity::ProductionAdapterDescriptors();
	auto adapter = renderer::unity::ResolveAdapter(
		std::span<const unsigned char>(
			reinterpret_cast<const unsigned char*>(module.get()), mappedSize),
		descriptors);
	if (!adapter)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, true, renderer::CapabilityReason::interfaceUnsupported, ERROR_NOT_SUPPORTED);
		return false;
	}
	if (ProcessUnityLifecycle().stopping.load(std::memory_order_acquire))
	{
		startup.cancelled = true;
		return false;
	}
	std::shared_ptr<const renderer::unity::FontFileRedirectTable> redirects;
	if (policy->hooks().fontSubstitution && policy->substitutions_ready() &&
		policy->font_substitutions() &&
		!policy->font_substitutions()->rules().empty())
	{
		auto installedFonts = renderer::unity::EnumerateInstalledFontFaces();
		if (installedFonts)
			redirects = renderer::unity::FontFileRedirectTable::Build(
				*installedFonts, *policy->font_substitutions());
	}
	if (redirects && !redirects->empty() &&
		renderer::unity::SelectFontSubstitutionBoundary(*adapter) ==
			renderer::unity::FontSubstitutionBoundary::unavailable)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, true, renderer::CapabilityReason::interfaceUnsupported, ERROR_NOT_SUPPORTED);
		return false;
	}
	InitializeUnityEvidenceIfRequested(ProcessUnityLifecycle());
	if (ProcessUnityLifecycle().stopping.load(std::memory_order_acquire))
	{
		startup.cancelled = true;
		return false;
	}
	return AttachUnityRenderer(
		ProcessUnityLifecycle(), std::move(module), *adapter,
		std::move(redirects), startup);
}


LONG PrepareUnityStartup()
{
	return GetModuleHandleW(L"UnityPlayer.dll") ? NOERROR : ERROR_MOD_NOT_FOUND;
}

DWORD WINAPI StartUnityFontHookWorker(LPVOID moduleReference)
{
	renderer_raii::UniqueModuleReference selfReference(
		static_cast<HMODULE>(moduleReference));
	bool succeeded = false;
	renderer::ProviderStartup startup;
	try
	{
		succeeded = InitializeUnityFontHook(startup);
	}
	catch (...)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, false, renderer::CapabilityReason::initializationFailed, ERROR_UNHANDLED_EXCEPTION);
	}
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	bool interrupted;
	{
		std::scoped_lock lock(lifecycle.mutex);
		interrupted = lifecycle.CompleteStartup(succeeded, startup);
		lifecycle.operational.store(lifecycle.Active() && lifecycle.targets.attached(), std::memory_order_release);
	}
	// A timed-out stop may have rolled back before this worker recorded its result.
	if (interrupted)
		StartUnityFontHookLifecycle(true);
	HMODULE const rawSelfReference = selfReference.release();
	FreeLibraryAndExitThread(
		rawSelfReference, succeeded ? ERROR_SUCCESS : ERROR_DLL_INIT_FAILED);
	return 0;
}

} // namespace

void StartUnityFontHookLifecycle(bool resumeInterrupted)
{
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	std::unique_lock lock(lifecycle.mutex);
	if (!lifecycle.BeginStartup(resumeInterrupted))
		return;
	if (lifecycle.targets.attached())
	{
		lifecycle.CompleteStartup(true);
		return;
	}
	lifecycle.operational.store(false, std::memory_order_release);
	LONG const status = lifecycle.LaunchWorker(lock, lifecycle.startupWorker,
		StartUnityFontHookWorker, PrepareUnityStartup);
	if (status == ERROR_MOD_NOT_FOUND)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, false, renderer::CapabilityReason::moduleMissing, ERROR_MOD_NOT_FOUND);
		lifecycle.CompleteStartup(false);
		return;
	}
	if (status != NOERROR)
	{
		renderer::ProcessHookCoordinator().Publish(renderer::HookCapability::unityFont,
			0, false, renderer::CapabilityReason::initializationFailed, status);
		lifecycle.CompleteStartup(false);
	}
}

renderer::UnloadProviderPreparation PrepareUnityFontHookLifecycleStop(
	DWORD timeoutMilliseconds)
{
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	HANDLE worker = nullptr;
	{
		std::scoped_lock lock(lifecycle.mutex);
		auto const result = lifecycle.PrepareStop();
		if (result != renderer::UnloadProviderPreparation::prepared)
			return result;
		lifecycle.operational.store(false, std::memory_order_release);
		worker = lifecycle.startupWorker.get();
	}
	if (worker != nullptr &&
		WaitForSingleObject(worker, timeoutMilliseconds) != WAIT_OBJECT_0)
	{
		AbortUnityFontHookLifecycleStop();
		return renderer::UnloadProviderPreparation::unsafeToUnload;
	}
	return renderer::UnloadProviderPreparation::prepared;
}

void AbortUnityFontHookLifecycleStop()
{
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	std::scoped_lock lock(lifecycle.mutex);
	if (!lifecycle.AbortStop())
		return;
	bool const operational = lifecycle.Active() && lifecycle.targets.attached();
	lifecycle.operational.store(operational, std::memory_order_release);
}

static LONG DetachUnityHooks()
{
	return ProcessUnityLifecycle().targets.Detach<renderer_raii::DetourTransaction>();
}

bool CommitUnityFontHookLifecycleStop(DWORD timeoutMilliseconds)
{
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	{
		std::scoped_lock lock(lifecycle.mutex);
		auto const result = lifecycle.BeginCommit();
		if (result != renderer::UnloadProviderPreparation::prepared)
			return result == renderer::UnloadProviderPreparation::alreadyStopped;
	}
	return !lifecycle.targets.attached() ||
		renderer::DetachAfterUnityCalls(DetachUnityHooks, timeoutMilliseconds) == NOERROR;
}

void FinishUnityFontHookLifecycleStop()
{
	UnityLifecycleState& lifecycle = ProcessUnityLifecycle();
	ClearFaceReplacementCache(lifecycle);

	renderer_raii::UniqueModuleReference player;
	std::scoped_lock lock(lifecycle.mutex);
	lifecycle.FinishStop();
	lifecycle.evidenceView.reset();
	lifecycle.evidenceMapping.reset();
	player.swap(lifecycle.unityPlayer);
	lifecycle.targets = {};
	lifecycle.redirects.store(
		std::shared_ptr<const renderer::unity::FontFileRedirectTable>{},
		std::memory_order_release);
	lifecycle.stopping.store(false, std::memory_order_release);
	lifecycle.operational.store(false, std::memory_order_release);
}
