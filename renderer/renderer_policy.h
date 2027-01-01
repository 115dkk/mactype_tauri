#pragma once

#include "font_substitution.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#ifndef MAX_FONT_SETTINGS
inline constexpr int MAX_FONT_SETTINGS = 16;
#endif

class CFontSettings
{
public:
	CFontSettings() noexcept { Clear(); }

	int GetHintingMode() const noexcept { return GetParam(0); }
	void SetHintingMode(int value) noexcept { SetParam(0, value); }
	int GetAntiAliasMode() const noexcept { return GetParam(1); }
	void SetAntiAliasMode(int value) noexcept { SetParam(1, value); }
	int GetNormalWeight() const noexcept { return GetParam(2); }
	void SetNormalWeight(int value) noexcept { SetParam(2, value); }
	int GetBoldWeight() const noexcept { return GetParam(3); }
	void SetBoldWeight(int value) noexcept { SetParam(3, value); }
	int GetItalicSlant() const noexcept { return GetParam(4); }
	void SetItalicSlant(int value) noexcept { SetParam(4, value); }
	int GetKerning() const noexcept { return GetParam(5); }
	void SetKerning(int value) noexcept { SetParam(5, value); }

	int GetParam(int index) const noexcept;
	void SetParam(int index, int value) noexcept;
	void Clear() noexcept;
	void SetSettings(const int* values, int count) noexcept;

private:
	int settings_[MAX_FONT_SETTINGS];
	static const signed char bounds_[MAX_FONT_SETTINGS][2];
};

namespace renderer {

enum class UnityFontHookMode : unsigned char
{
	off = 0,
	selectedGames = 1,
	mostGames = 2,
	allGames = 3,
};

// A process that hosts several MacType cores can name the one that renders, by the full
// path of its module; every other core stays loaded without hooks.
enum class RendererOwnership : unsigned char
{
	unclaimed,
	self,
	other,
};

[[nodiscard]] RendererOwnership ClassifyRendererOwnership(
	const std::wstring& owner, const std::wstring& self) noexcept;

struct HookPolicy final
{
	bool childProcesses = false;
	bool directWrite = false;
	bool fontSubstitution = false;
	bool skipPrivateFreeType = false;
	bool skipConsoleProcesses = false;
	UnityFontHookMode unityFontMode = UnityFontHookMode::off;
	bool unityFontEnabledForProcess = false;
};

struct AdmissionPolicy final
{
	bool includeOnly = false;
	bool runFromGdiExe = false;
	std::wstring executableDirectory;
	std::vector<std::wstring> excludeModules, includeModules, unloadModules;
	std::vector<std::wstring> excludeFonts, includeFonts;
	std::vector<std::wstring> unityIncludeGames, unityExcludeGames;
	std::set<int> displayAffinity;
};

struct FreeTypeStartupPolicy final
{
	int cacheMaxFaces = 0;
	int cacheMaxSizes = 0;
	int cacheMaxBytes = 0;
};

struct FontLinkEntry final
{
	std::wstring sourceFamily;
	std::vector<std::wstring> linkedFamilies;
};

struct FontLinkPolicy final
{
	std::array<bool, 256> allowDefault{};
	std::array<std::wstring, 0x60> defaultFamilies{};
	std::vector<FontLinkEntry> entries;
};

struct RasterPolicy final
{
	std::uint64_t generation = 0;
	int fontLoader = 0;
	int fontLinkMode = 0;
	int gammaMode = 0;
	int bitmapHeight = 0;
	int bolderMode = 0;
	int widthMode = 0;
	int minHeight = 0;
	int maxHeight = 0;
	int screenDpi = 96;
	bool clipBoxFix = false;
	bool shadowEnabled = false;
	std::array<int, 4> shadowParams{};
	int lcdFilter = 0;
	bool hintSmallFont = false;
	bool harmonyLcd = false;
	bool loadColorFont = false;
	bool invertColor = false;
	bool useMapping = false;
	bool substituteAllFonts = false;
	float gamma = 1.0f;
	float renderWeight = 1.0f;
	float contrast = 1.0f;
	std::array<unsigned char, 256> coverageTuning{};
	std::array<unsigned char, 256> coverageTuningR{};
	std::array<unsigned char, 256> coverageTuningG{};
	std::array<unsigned char, 256> coverageTuningB{};
	std::shared_ptr<const FontLinkPolicy> fontLinks;
	int shadowAlpha = 1;
	int shadowLightAlpha = 1;
	std::uint32_t shadowDarkColor = 0;
	std::uint32_t shadowLightColor = 0;
};

struct AlphaBlendTable final
{
	static constexpr int BASE = 0x4000;
	struct Channels
	{
		std::array<int, 256> gray, red, green, blue;
	};
	Channels solid, dark, light;
	explicit AlphaBlendTable(const RasterPolicy& policy) noexcept;
	int conv1(unsigned char value) const noexcept { return linear_[value]; }
	unsigned char conv2(int value) const noexcept
	{
		return inverse_[value / (BASE * BASE / (inverse_.size() - 1))];
	}

private:
	std::array<int, 257> linear_;
	std::array<unsigned char, 256 * 16 + 1> inverse_;
};

struct UnityCoverageLut final
{
	std::array<unsigned char, 256> gray{};
	std::array<std::array<unsigned char, 256>, 3> rgb{};
};

struct DirectWritePolicy final
{
	bool enabled = false;
	float gamma = 0.0f;
	float contrast = 1.0f;
	float clearTypeLevel = 1.0f;
	int renderingMode = 0;
	int antiAliasMode = 0;
};

struct FontIndividualPolicy final
{
	std::wstring family;
	CFontSettings settings;
};

struct RendererPolicyCandidate final
{
	bool valid = false;
	std::string profileDigest;
	HookPolicy hooks;
	AdmissionPolicy admission;
	FreeTypeStartupPolicy freeType;
	RasterPolicy raster;
	DirectWritePolicy directWrite;
	CFontSettings commonFontSettings;
	std::vector<FontIndividualPolicy> individualFonts;
	std::vector<font_substitution::Rule> substitutionRules;
	font_substitution::BoldMode substitutionBoldMode =
		font_substitution::BoldMode::sameFamily;
	std::vector<font_substitution::BoldPair> substitutionBoldPairs;
	bool substitutionsReady = false;
};

class ProfileRuntime;

class RendererPolicySnapshot final
{
public:
	[[nodiscard]] std::uint64_t generation() const noexcept
	{
		return generation_;
	}
	[[nodiscard]] std::uint64_t revision() const noexcept
	{
		return revision_;
	}
	[[nodiscard]] const std::string& profile_digest() const noexcept
	{
		return profileDigest_;
	}
	[[nodiscard]] std::uint64_t digest() const noexcept { return digest_; }
	[[nodiscard]] const HookPolicy& hooks() const noexcept { return hooks_; }
	[[nodiscard]] const AdmissionPolicy& admission() const noexcept { return admission_; }
	[[nodiscard]] bool font_excluded(const wchar_t* family) const noexcept;
	[[nodiscard]] bool display_allowed(int display) const noexcept;
	[[nodiscard]] bool process_excluded(
		bool forceLoad, bool forceExclude, bool (*moduleLoaded)(const wchar_t*)) const;
	[[nodiscard]] bool process_unload(
		bool forceLoad, bool (*moduleLoaded)(const wchar_t*)) const;
	[[nodiscard]] bool exe_unload(const wchar_t* name, bool forceLoad) const;
	[[nodiscard]] bool unity_font_enabled_for_executable(const wchar_t* path) const noexcept;
	[[nodiscard]] const FreeTypeStartupPolicy& free_type() const noexcept
	{
		return freeType_;
	}
	[[nodiscard]] const RasterPolicy& raster() const noexcept { return raster_; }
	[[nodiscard]] const AlphaBlendTable& alpha_blend() const noexcept { return alphaBlend_; }
	[[nodiscard]] const DirectWritePolicy& direct_write() const noexcept
	{
		return directWrite_;
	}
	[[nodiscard]] const UnityCoverageLut& unity_coverage() const noexcept
	{
		return unityCoverage_;
	}
	[[nodiscard]] bool substitutions_ready() const noexcept
	{
		return substitutionsReady_;
	}
	[[nodiscard]] const CFontSettings& common_font_settings() const noexcept
	{
		return commonFontSettings_;
	}
	[[nodiscard]] const std::vector<FontIndividualPolicy>&
	individual_fonts() const noexcept
	{
		return individualFonts_;
	}
	[[nodiscard]] const std::shared_ptr<const font_substitution::Snapshot>&
	font_substitutions() const noexcept
	{
		return substitutions_;
	}
	[[nodiscard]] CFontSettings font_settings_for(
		const wchar_t* family) const noexcept;

private:
	friend class ProfileRuntime;

	RendererPolicySnapshot(
		RendererPolicyCandidate candidate,
		std::uint64_t generation,
		std::uint64_t revision,
		std::shared_ptr<const font_substitution::Snapshot> substitutions);

	std::uint64_t generation_ = 0;
	std::uint64_t revision_ = 0;
	std::string profileDigest_;
	std::uint64_t digest_ = 0;
	HookPolicy hooks_;
	AdmissionPolicy admission_;
	FreeTypeStartupPolicy freeType_;
	RasterPolicy raster_;
	AlphaBlendTable alphaBlend_;
	DirectWritePolicy directWrite_;
	UnityCoverageLut unityCoverage_;
	CFontSettings commonFontSettings_;
	std::vector<FontIndividualPolicy> individualFonts_;
	std::shared_ptr<const font_substitution::Snapshot> substitutions_;
	bool substitutionsReady_ = false;
};

using RendererPolicyRef = std::shared_ptr<const RendererPolicySnapshot>;

} // namespace renderer
