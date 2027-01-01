#include "directwrite_virtual_font.h"
#include "big_endian.h"
#include "sfnt_names.h"
#include "virtual_font_cache.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <string>
#include <strsafe.h>
#include <utility>
#include <vector>


namespace directwrite_virtual_font {
namespace {

constexpr UINT32 MakeTag(char a, char b, char c, char d) noexcept
{
	return (static_cast<UINT32>(static_cast<unsigned char>(a)) << 24) |
		(static_cast<UINT32>(static_cast<unsigned char>(b)) << 16) |
		(static_cast<UINT32>(static_cast<unsigned char>(c)) << 8) |
		static_cast<UINT32>(static_cast<unsigned char>(d));
}

namespace sfnt = renderer::sfnt;
// Every unique identifier (name ID 3) this module writes carries this token.
constexpr WCHAR kAliasUniqueIdMarker[] = L";MacTypeAlias;";
constexpr UINT32 kTagHead = MakeTag('h', 'e', 'a', 'd');
constexpr UINT32 kTagDsig = MakeTag('D', 'S', 'I', 'G');
constexpr UINT32 kTagOs2 = MakeTag('O', 'S', '/', '2');
constexpr UINT32 kSfntChecksum = 0xB1B0AFBA;
constexpr size_t kOs2WeightClassOffset = 4;
constexpr size_t kOs2WidthClassOffset = 6;
constexpr size_t kOs2SelectionOffset = 62;
constexpr UINT16 kOs2SelectionItalic = 0x0001;
constexpr UINT16 kOs2SelectionBold = 0x0020;
constexpr UINT16 kOs2SelectionRegular = 0x0040;
constexpr size_t kHeadMacStyleOffset = 44;
constexpr UINT16 kHeadMacStyleBold = 0x0001;

bool IsBoldWeightClass(UINT16 weight) noexcept
{
	return weight >= 600;
}

using renderer::big_endian::Read16;
using renderer::sfnt::DecodeName;
using renderer::sfnt::IsUnicodeNameRecord;
using renderer::sfnt::NameRecord;
using renderer::sfnt::ReadNameTable;
using renderer::sfnt::TableChecksum;
using renderer::sfnt::WriteU16;
using renderer::sfnt::WriteU32;

class FontFileFragment
{
public:
	explicit FontFileFragment(IDWriteFontFileStream* stream) noexcept :
		stream_(stream)
	{
	}

	~FontFileFragment()
	{
		if (context_ != nullptr)
			stream_->ReleaseFileFragment(context_);
	}

	FontFileFragment(FontFileFragment const&) = delete;
	FontFileFragment& operator=(FontFileFragment const&) = delete;

	HRESULT Read(UINT64 offset, UINT64 size) noexcept
	{
		return stream_->ReadFileFragment(&start_, offset, size, &context_);
	}

	void const* get() const noexcept { return start_; }

private:
	CComPtr<IDWriteFontFileStream> stream_;
	void const* start_ = nullptr;
	void* context_ = nullptr;
};

struct ReplacementFileIdentity
{
	std::wstring path;
	UINT64 size = 0;
	UINT64 lastWriteTime = 0;
};

struct ReplacementFile
{
	std::vector<BYTE> bytes;
	UINT32 faceIndex = 0;
	ReplacementFileIdentity identity;
};

[[nodiscard]] std::expected<ReplacementFile, HRESULT> ReadReplacementFile(
	IDWriteFontFaceReference* reference,
	bool readBytes)
{
	CComPtr<IDWriteFontFile> file;
	HRESULT result = reference->GetFontFile(&file);
	if (FAILED(result) || file == nullptr)
		return std::unexpected(FAILED(result) ? result : E_FAIL);

	void const* key = nullptr;
	UINT32 keySize = 0;
	result = file->GetReferenceKey(&key, &keySize);
	if (FAILED(result))
		return std::unexpected(result);

	CComPtr<IDWriteFontFileLoader> fileLoader;
	result = file->GetLoader(&fileLoader);
	if (FAILED(result) || fileLoader == nullptr)
		return std::unexpected(FAILED(result) ? result : E_FAIL);

	CComPtr<IDWriteFontFileStream> stream;
	result = fileLoader->CreateStreamFromKey(key, keySize, &stream);
	if (FAILED(result) || stream == nullptr)
		return std::unexpected(FAILED(result) ? result : E_FAIL);

	UINT64 fileSize = 0;
	result = stream->GetFileSize(&fileSize);
	if (FAILED(result))
		return std::unexpected(result);
	if (fileSize == 0 || fileSize > std::numeric_limits<UINT32>::max())
		return std::unexpected(HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE));

	ReplacementFileIdentity identity;
	CComPtr<IDWriteLocalFontFileLoader> localLoader;
	if (SUCCEEDED(fileLoader->QueryInterface(&localLoader)) &&
		localLoader != nullptr)
	{
		UINT32 pathLength = 0;
		if (SUCCEEDED(localLoader->GetFilePathLengthFromKey(
				key, keySize, &pathLength)) && pathLength != 0 &&
			pathLength <= 32767)
		{
			std::vector<WCHAR> path(static_cast<size_t>(pathLength) + 1);
			if (SUCCEEDED(localLoader->GetFilePathFromKey(
					key, keySize, path.data(), pathLength + 1)))
			{
				WIN32_FILE_ATTRIBUTE_DATA attributes = {};
				if (GetFileAttributesExW(
						path.data(), GetFileExInfoStandard, &attributes) &&
					(attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
				{
					ULARGE_INTEGER size = {};
					size.LowPart = attributes.nFileSizeLow;
					size.HighPart = attributes.nFileSizeHigh;
					ULARGE_INTEGER writeTime = {};
					writeTime.LowPart = attributes.ftLastWriteTime.dwLowDateTime;
					writeTime.HighPart = attributes.ftLastWriteTime.dwHighDateTime;
					if (size.QuadPart == fileSize)
					{
						identity.path.assign(path.data(), pathLength);
						identity.size = size.QuadPart;
						identity.lastWriteTime = writeTime.QuadPart;
					}
				}
			}
		}
	}

	UINT32 const faceIndex = reference->GetFontFaceIndex();
	std::vector<BYTE> bytes;
	if (readBytes)
	{
		FontFileFragment fragment(stream);
		result = fragment.Read(0, fileSize);
		if (FAILED(result) || fragment.get() == nullptr)
			return std::unexpected(FAILED(result) ? result : E_FAIL);

		BYTE const* first = static_cast<BYTE const*>(fragment.get());
		bytes.assign(first, first + static_cast<size_t>(fileSize));
	}
	return ReplacementFile{
		.bytes = std::move(bytes),
		.faceIndex = faceIndex,
		.identity = std::move(identity),
	};
}

bool IsIdentityName(UINT16 id, bool rewriteSubfamily) noexcept
{
	switch (id)
	{
	case 2:  // Subfamily
	case 17: // Typographic subfamily
		return rewriteSubfamily;
	case 1:  // Font family
	case 3:  // Unique identifier
	case 4:  // Full name
	case 6:  // PostScript name
	case 16: // Typographic family
	case 18: // Compatible full name
	case 20: // PostScript CID findfont name
	case 21: // WWS family
	case 25: // Variations PostScript prefix
		return true;
	default:
		return false;
	}
}

bool EncodeName(
	NameRecord const& record,
	std::wstring const& value,
	std::vector<BYTE>& encoded)
{
	encoded.clear();
	if (IsUnicodeNameRecord(record))
	{
		if (value.size() >
			static_cast<size_t>(std::numeric_limits<UINT16>::max()) / 2)
			return false;
		encoded.reserve(value.size() * 2);
		for (WCHAR const character : value)
		{
			encoded.push_back(static_cast<BYTE>(character >> 8));
			encoded.push_back(static_cast<BYTE>(character));
		}
		return true;
	}
	if (record.platform != 1 || value.empty())
		return false;

	BOOL usedDefault = FALSE;
	int const required = WideCharToMultiByte(
		CP_MACCP, WC_NO_BEST_FIT_CHARS, value.data(),
		static_cast<int>(value.size()), nullptr, 0, nullptr, &usedDefault);
	if (required <= 0 || usedDefault ||
		static_cast<UINT32>(required) > std::numeric_limits<UINT16>::max())
		return false;
	encoded.resize(static_cast<size_t>(required));
	usedDefault = FALSE;
	return WideCharToMultiByte(
		CP_MACCP, WC_NO_BEST_FIT_CHARS, value.data(),
		static_cast<int>(value.size()),
		reinterpret_cast<char*>(encoded.data()), required,
		nullptr, &usedDefault) == required && !usedDefault;
}

bool EqualsInsensitive(std::wstring const& left, WCHAR const* right) noexcept
{
	return _wcsicmp(left.c_str(), right) == 0;
}

bool ContainsInsensitive(std::wstring const& text, WCHAR const* part) noexcept
{
	size_t const partLength = wcslen(part);
	for (size_t start = 0; start + partLength <= text.size(); ++start)
	{
		if (_wcsnicmp(text.c_str() + start, part, partLength) == 0)
			return true;
	}
	return false;
}

bool IsRegularStyle(std::wstring const& style) noexcept
{
	return style.empty() || EqualsInsensitive(style, L"Regular") ||
		EqualsInsensitive(style, L"Normal") ||
		EqualsInsensitive(style, L"Roman");
}

std::wstring FindSubfamily(
	std::vector<NameRecord> const& records,
	NameRecord const& identityRecord)
{
	for (UINT16 const wanted : std::array<UINT16, 2>{{17, 2}})
	{
		for (NameRecord const& record : records)
		{
			if (record.id != wanted ||
				record.platform != identityRecord.platform ||
				record.encoding != identityRecord.encoding ||
				record.language != identityRecord.language)
				continue;
			auto style = DecodeName(record);
			if (style && !style->empty())
				return std::move(*style);
		}
	}
	return L"Regular";
}

UINT32 StableFamilyHash(std::wstring const& family) noexcept
{
	UINT32 hash = 2166136261u;
	for (WCHAR const character : family)
	{
		hash ^= static_cast<UINT16>(character);
		hash *= 16777619u;
	}
	return hash;
}

std::wstring HexHash(UINT32 value)
{
	WCHAR buffer[9] = {};
	StringCchPrintfW(buffer, ARRAYSIZE(buffer), L"%08X", value);
	return buffer;
}

std::wstring PostScriptToken(std::wstring const& value)
{
	std::wstring token;
	token.reserve(value.size());
	for (WCHAR const character : value)
	{
		if ((character >= L'A' && character <= L'Z') ||
			(character >= L'a' && character <= L'z') ||
			(character >= L'0' && character <= L'9'))
			token.push_back(character);
		else if (character == L'-' && !token.empty() && token.back() != L'-')
			token.push_back(character);
	}
	return token;
}

Identity MakeIdentity(std::wstring const& family, std::wstring const& style)
{
	Identity identity;
	identity.family = family;
	identity.subfamily = style.empty() ? L"Regular" : style;
	identity.fullName = family;
	if (!IsRegularStyle(identity.subfamily))
	{
		identity.fullName.push_back(L' ');
		identity.fullName.append(identity.subfamily);
	}

	std::wstring familyToken = PostScriptToken(family);
	if (familyToken.empty())
		familyToken = L"MacTypeAlias" + HexHash(StableFamilyHash(family));
	identity.postScriptName = familyToken;
	if (!IsRegularStyle(identity.subfamily))
	{
		std::wstring const styleToken = PostScriptToken(identity.subfamily);
		if (!styleToken.empty())
		{
			identity.postScriptName.push_back(L'-');
			identity.postScriptName.append(styleToken);
		}
	}
	if (identity.postScriptName.size() > 63)
		identity.postScriptName.resize(63);
	return identity;
}

std::wstring IdentityValue(
	UINT16 id,
	Identity const& identity,
	UINT32 familyHash)
{
	switch (id)
	{
	case 1:
	case 16:
	case 21:
		return identity.family;
	case 3:
		return identity.postScriptName + kAliasUniqueIdMarker + HexHash(familyHash);
	case 2:
	case 17:
		return identity.subfamily;
	case 4:
	case 18:
		return identity.fullName;
	case 6:
	case 20:
		return identity.postScriptName;
	case 25:
	{
		size_t const separator = identity.postScriptName.find(L'-');
		return identity.postScriptName.substr(0, separator);
	}
	default:
		return std::wstring();
	}
}

// A bold-advertised alias of a face that also backs a regular alias would
// otherwise share its full and PostScript names, and DirectWrite keeps only
// the first of two fonts with identical names.
std::wstring AdvertisedSubfamily(std::wstring const& backingSubfamily)
{
	return ContainsInsensitive(backingSubfamily, L"Italic") ?
		L"Bold Italic" : L"Bold";
}

bool BuildNameTable(
	sfnt::Bytes original,
	std::wstring const& family,
	bool advertiseBold,
	std::vector<BYTE>& rewritten,
	Identity& representativeIdentity)
{
	auto const names = ReadNameTable(original);
	if (!names)
		return false;

	bool haveRepresentative = false;
	UINT32 const familyHash = StableFamilyHash(family);
	std::vector<BYTE> strings;
	auto append = [&](size_t field, sfnt::Bytes value) {
		if (strings.size() > std::numeric_limits<UINT16>::max())
			return false;
		WriteU16(rewritten, field, static_cast<UINT16>(value.size()));
		WriteU16(rewritten, field + 2, static_cast<UINT16>(strings.size()));
		strings.insert(strings.end(), value.begin(), value.end());
		return true;
	};
	UINT16 kept = 0;
	rewritten.resize(6 + names->records.size() * 12);
	std::vector<BYTE> encoded;
	for (NameRecord record : names->records)
	{
		if (IsIdentityName(record.id, advertiseBold))
		{
			std::wstring subfamily = FindSubfamily(names->records, record);
			if (advertiseBold)
				subfamily = AdvertisedSubfamily(subfamily);
			Identity const identity = MakeIdentity(family, subfamily);
			if (!EncodeName(record, IdentityValue(record.id, identity, familyHash), encoded))
				continue;
			record.value = encoded;
			if (!haveRepresentative && IsUnicodeNameRecord(record))
			{
				representativeIdentity = identity;
				haveRepresentative = true;
			}
		}
		size_t const offset = 6 + kept * 12;
		WriteU16(rewritten, offset, record.platform);
		WriteU16(rewritten, offset + 2, record.encoding);
		WriteU16(rewritten, offset + 4, record.language);
		WriteU16(rewritten, offset + 6, record.id);
		if (!append(offset + 8, record.value))
			return false;
		++kept;
	}
	if (!haveRepresentative)
		return false;
	rewritten.resize(6 + kept * 12);
	if (names->format == 1)
	{
		size_t const tagsOffset = rewritten.size();
		rewritten.resize(tagsOffset + 2 + names->languageTags.size() * 4);
		WriteU16(rewritten, tagsOffset, static_cast<UINT16>(names->languageTags.size()));
		for (size_t index = 0; index < names->languageTags.size(); ++index)
		{
			if (!append(tagsOffset + 2 + index * 4, names->languageTags[index]))
				return false;
		}
	}
	WriteU16(rewritten, 0, names->format);
	WriteU16(rewritten, 2, kept);
	WriteU16(rewritten, 4, static_cast<UINT16>(rewritten.size()));
	rewritten.insert(rewritten.end(), strings.begin(), strings.end());
	return true;
}

struct SfntTable : sfnt::Table
{
	std::vector<BYTE> replacement;
};

bool AxisValue(
	AliasOptions const& options,
	DWRITE_FONT_AXIS_TAG wanted,
	FLOAT& value) noexcept
{
	for (DWRITE_FONT_AXIS_VALUE const& axis : options.axisValues)
	{
		if (axis.axisTag == wanted && std::isfinite(axis.value))
		{
			value = axis.value;
			return true;
		}
	}
	return false;
}

bool FixedCoordinate(FLOAT value, std::int32_t& fixed) noexcept
{
	double const scaled = static_cast<double>(value) * 65536.0;
	if (!std::isfinite(scaled) ||
		scaled < static_cast<double>((std::numeric_limits<std::int32_t>::min)()) ||
		scaled > static_cast<double>((std::numeric_limits<std::int32_t>::max)()))
		return false;
	fixed = static_cast<std::int32_t>(std::lround(scaled));
	return true;
}

bool BuildPinnedFvar(
	sfnt::Bytes original,
	AliasOptions const& options,
	std::vector<BYTE>& rewritten)
{
	auto const fvar = sfnt::ReadFvar(original);
	if (!fvar)
		return false;
	std::vector<std::int32_t> pinned(fvar->axes.size());
	for (size_t axisIndex = 0; axisIndex < pinned.size(); ++axisIndex)
	{
		bool found = false;
		for (DWRITE_FONT_AXIS_VALUE const& axis : options.axisValues)
		{
			if (axis.axisTag == fvar->axes[axisIndex].tag &&
				FixedCoordinate(axis.value, pinned[axisIndex]))
			{
				found = true;
				break;
			}
		}
		if (!found)
			return false;
	}

	for (size_t index = 0; index < fvar->instances.size(); ++index)
	{
		bool matches = true;
		for (size_t axis = 0; axis < pinned.size(); ++axis)
		{
			if (fvar->Coordinate(index, axis) != pinned[axis])
			{
				matches = false;
				break;
			}
		}
		if (!matches)
			continue;
		auto const instance = fvar->instances[index];
		rewritten.assign(fvar->prefix.begin(), fvar->prefix.end());
		rewritten.insert(rewritten.end(), instance.begin(), instance.end());
		WriteU16(rewritten, 12, 1);
		return true;
	}
	return false;
}

UINT16 WidthClass(FLOAT width) noexcept
{
	constexpr std::array<FLOAT, 9> widths = {
		50.0f, 62.5f, 75.0f, 87.5f, 100.0f,
		112.5f, 125.0f, 150.0f, 200.0f,
	};
	size_t nearest = 0;
	FLOAT distance = std::fabs(width - widths[0]);
	for (size_t index = 1; index < widths.size(); ++index)
	{
		FLOAT const candidate = std::fabs(width - widths[index]);
		if (candidate < distance)
		{
			nearest = index;
			distance = candidate;
		}
	}
	return static_cast<UINT16>(nearest + 1);
}

void AdvertiseOs2Weight(std::vector<BYTE>& table, UINT16 weight)
{
	WriteU16(table, kOs2WeightClassOffset, weight);
	UINT16 selection = *Read16(table, kOs2SelectionOffset);
	if (IsBoldWeightClass(weight))
	{
		selection = static_cast<UINT16>(
			(selection | kOs2SelectionBold) & ~kOs2SelectionRegular);
	}
	else
	{
		selection = static_cast<UINT16>(selection & ~kOs2SelectionBold);
		if ((selection & kOs2SelectionItalic) == 0)
			selection = static_cast<UINT16>(selection | kOs2SelectionRegular);
	}
	WriteU16(table, kOs2SelectionOffset, selection);
}

void AdvertiseOs2Width(std::vector<BYTE>& table, UINT16 width)
{
	WriteU16(table, kOs2WidthClassOffset, width);
}

void AdvertiseHeadWeight(std::vector<BYTE>& table, UINT16 weight)
{
	UINT16 macStyle = *Read16(table, kHeadMacStyleOffset);
	macStyle = IsBoldWeightClass(weight) ?
		static_cast<UINT16>(macStyle | kHeadMacStyleBold) :
		static_cast<UINT16>(macStyle & ~kHeadMacStyleBold);
	WriteU16(table, kHeadMacStyleOffset, macStyle);
}

} // namespace

std::optional<std::wstring> AliasFamilyFromNameTable(std::vector<BYTE> const& nameTable)
{
	auto const names = ReadNameTable(nameTable);
	if (!names)
		return std::nullopt;
	bool alias = false;
	std::optional<std::wstring> english;
	std::optional<std::wstring> first;
	for (NameRecord const& record : names->records)
	{
		if (!IsUnicodeNameRecord(record) || (record.id != 1 && record.id != 3))
			continue;
		std::optional<std::wstring> value = DecodeName(record);
		if (!value || value->empty())
			continue;
		if (record.id == 3)
		{
			alias = alias || value->find(kAliasUniqueIdMarker) != std::wstring::npos;
			continue;
		}
		if (!first)
			first = *value;
		if (!english && record.platform == 3 && record.language == 0x0409)
			english = std::move(*value);
	}
	if (!alias)
		return std::nullopt;
	return english ? english : first;
}
HRESULT BuildAliasedSfnt(
	std::vector<BYTE> const& source,
	UINT32 faceIndex,
	std::wstring const& family,
	AliasOptions const& options,
	std::vector<BYTE>& output,
	Identity& identity)
{
	output.clear();
	auto const face = sfnt::View(source).FaceAt(faceIndex);
	if (!face)
		return DWRITE_E_FILEFORMAT;

	std::vector<SfntTable> tables;
	tables.reserve(face->TableCount());
	bool rewroteVariable = false;
	// EBDT/bdat and EBLC/bloc may share bytes, so a face copies each byte twice at most.
	size_t copyBudget = source.size() * 2;
	for (size_t index = 0; index < face->TableCount(); ++index)
	{
		auto const table = face->TableAt(index);
		if (!table)
			return DWRITE_E_FILEFORMAT;
		if (table->tag == kTagDsig)
			continue;
		if (table->bytes.size() > copyBudget)
			return DWRITE_E_FILEFORMAT;
		copyBudget -= table->bytes.size();
		tables.push_back({*table, {}});
		if (table->tag != sfnt::kFvar || options.axisValues.empty())
			continue;
		if (!BuildPinnedFvar(table->bytes, options, tables.back().replacement))
			return DWRITE_E_FILEFORMAT;
		rewroteVariable = true;
	}

	FLOAT pinnedWeight = 0;
	FLOAT pinnedWidth = 0;
	bool const havePinnedWeight = rewroteVariable && AxisValue(
		options, DWRITE_FONT_AXIS_TAG_WEIGHT, pinnedWeight);
	bool const havePinnedWidth = rewroteVariable && AxisValue(
		options, DWRITE_FONT_AXIS_TAG_WIDTH, pinnedWidth);
	UINT16 advertisedWeight = options.weight;
	if (havePinnedWeight && !options.overrideWeight)
	{
		pinnedWeight = (std::max)(1.0f, (std::min)(1000.0f, pinnedWeight));
		advertisedWeight = static_cast<UINT16>(std::lround(pinnedWeight));
	}
	bool const advertiseWeight = options.overrideWeight || havePinnedWeight;
	UINT16 const advertisedWidth = WidthClass(pinnedWidth);

	bool foundName = false;
	bool foundHead = false;
	bool foundOs2 = false;
	for (SfntTable& table : tables)
	{
		if (table.tag == sfnt::kName)
		{
			if (!BuildNameTable(
					table.bytes,
					family,
					advertiseWeight && IsBoldWeightClass(advertisedWeight),
					table.replacement,
					identity))
				return DWRITE_E_FILEFORMAT;
			foundName = true;
		}
		else if (table.tag == kTagHead)
		{
			if (table.bytes.size() < 12 ||
				(advertiseWeight && table.bytes.size() < kHeadMacStyleOffset + 2))
				return DWRITE_E_FILEFORMAT;
			if (advertiseWeight)
			{
				table.replacement.assign(table.bytes.begin(), table.bytes.end());
				AdvertiseHeadWeight(table.replacement, advertisedWeight);
			}
			foundHead = true;
		}
		else if (table.tag == kTagOs2)
		{
			if ((advertiseWeight || havePinnedWidth) &&
				table.bytes.size() < kOs2SelectionOffset + 2)
				return DWRITE_E_FILEFORMAT;
			if (advertiseWeight || havePinnedWidth)
			{
				table.replacement.assign(table.bytes.begin(), table.bytes.end());
				if (advertiseWeight)
					AdvertiseOs2Weight(table.replacement, advertisedWeight);
				if (havePinnedWidth)
					AdvertiseOs2Width(table.replacement, advertisedWidth);
			}
			foundOs2 = true;
		}
	}
	if (!foundName || !foundHead || tables.empty() ||
		((advertiseWeight || havePinnedWidth) && !foundOs2) ||
		tables.size() > std::numeric_limits<UINT16>::max())
		return DWRITE_E_FILEFORMAT;

	size_t const directorySize = 12 + tables.size() * 16;
	output.assign(directorySize, 0);
	WriteU32(output, 0, face->scaler);
	WriteU16(output, 4, static_cast<UINT16>(tables.size()));
	UINT16 entrySelector = 0;
	UINT16 powerOfTwo = 1;
	while (static_cast<size_t>(powerOfTwo) * 2 <= tables.size())
	{
		powerOfTwo = static_cast<UINT16>(powerOfTwo * 2);
		++entrySelector;
	}
	UINT16 const searchRange = static_cast<UINT16>(powerOfTwo * 16);
	WriteU16(output, 6, searchRange);
	WriteU16(output, 8, entrySelector);
	WriteU16(output, 10,
		static_cast<UINT16>(tables.size() * 16 - searchRange));

	size_t headOutputOffset = 0;
	for (size_t index = 0; index < tables.size(); ++index)
	{
		while ((output.size() & 3) != 0)
			output.push_back(0);
		if (output.size() > std::numeric_limits<UINT32>::max())
			return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
		UINT32 const tableOffset = static_cast<UINT32>(output.size());
		SfntTable const& table = tables[index];
		if (!table.replacement.empty())
			output.insert(output.end(), table.replacement.begin(), table.replacement.end());
		else
			output.insert(output.end(), table.bytes.begin(), table.bytes.end());
		UINT32 const tableLength = static_cast<UINT32>(output.size() - tableOffset);
		if (table.tag == kTagHead)
		{
			WriteU32(output, static_cast<size_t>(tableOffset) + 8, 0);
			headOutputOffset = tableOffset;
		}
		size_t const recordOffset = 12 + index * 16;
		WriteU32(output, recordOffset, table.tag);
		WriteU32(output, recordOffset + 4,
			TableChecksum(std::span<const BYTE>(
				output.data() + tableOffset, tableLength)));
		WriteU32(output, recordOffset + 8, tableOffset);
		WriteU32(output, recordOffset + 12, tableLength);
	}
	while ((output.size() & 3) != 0)
		output.push_back(0);
	if (output.size() > std::numeric_limits<UINT32>::max())
		return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);

	UINT32 const adjustment = kSfntChecksum - TableChecksum(output);
	WriteU32(output, headOutputOffset + 8, adjustment);
	return S_OK;
}

std::expected<AliasedReference, HRESULT> CreateAliasedReference(
	IDWriteFactory3* factory,
	IDWriteFontFaceReference* replacementReference,
	WCHAR const* aliasFamily,
	AliasOptions const& options)
{
	if (factory == nullptr || replacementReference == nullptr ||
		aliasFamily == nullptr ||
		*aliasFamily == L'\0')
		return std::unexpected(E_INVALIDARG);

	try
	{
		auto sourceFile = ReadReplacementFile(replacementReference, false);
		if (!sourceFile)
			return std::unexpected(sourceFile.error());
		std::vector<BYTE> source = std::move(sourceFile->bytes);
		UINT32 faceIndex = sourceFile->faceIndex;
		ReplacementFileIdentity sourceIdentity = std::move(sourceFile->identity);
		Identity identity;
		HRESULT result = S_OK;

		AliasOptions effectiveOptions = options;
		CComPtr<IDWriteFontFaceReference1> replacementReference1;
		if (SUCCEEDED(replacementReference->QueryInterface(
				&replacementReference1)) && replacementReference1 != nullptr)
		{
			UINT32 const axisCount = replacementReference1->GetFontAxisValueCount();
			effectiveOptions.axisValues.resize(axisCount);
			if (axisCount != 0 && FAILED(replacementReference1->GetFontAxisValues(
					effectiveOptions.axisValues.data(), axisCount)))
				return std::unexpected(E_FAIL);
		}

		namespace cache = renderer::virtual_font_cache;
		auto makeManifestKey = [&]() {
			cache::ManifestKey key;
			key.replacementPath = sourceIdentity.path;
			key.replacementSize = sourceIdentity.size;
			key.replacementLastWriteTime = sourceIdentity.lastWriteTime;
			key.faceIndex = faceIndex;
			key.aliasFamily = aliasFamily;
			key.overrideWeight = effectiveOptions.overrideWeight;
			key.weight = effectiveOptions.weight;
			key.profileDigest = effectiveOptions.profileDigest;
			key.axes.reserve(effectiveOptions.axisValues.size());
			for (DWRITE_FONT_AXIS_VALUE const& axis : effectiveOptions.axisValues)
				key.axes.push_back({static_cast<UINT32>(axis.axisTag), axis.value});
			return key;
		};

		cache::ManifestKey manifestKey = makeManifestKey();
		cache::ManifestValue manifestValue;
		bool manifestHit = false;
		// A cache read failure rebuilds the alias from its source file.
		auto manifestLookup = cache::LookupManifestFont(manifestKey);
		if (manifestLookup && manifestLookup->has_value())
		{
			manifestValue = std::move(**manifestLookup);
			manifestHit = true;
		}

		DWRITE_FONT_SIMULATIONS const simulations =
			replacementReference->GetSimulations();
		CComPtr<IDWriteFactory6> factory6;
		if (replacementReference1 != nullptr)
			factory->QueryInterface(&factory6);
		auto analyze = [](IDWriteFontFile* file) {
			BOOL supported = FALSE;
			DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
			DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_UNKNOWN;
			UINT32 faceCount = 0;
			HRESULT const status = file->Analyze(
				&supported, &fileType, &faceType, &faceCount);
			return FAILED(status) ? status :
				(!supported || faceCount == 0 ? DWRITE_E_FILEFORMAT : S_OK);
		};
		auto makeReference = [&](
			IDWriteFontFile* file,
			CComPtr<IDWriteFontFaceReference>& created) {
			created.Release();
			if (factory6 != nullptr)
			{
				CComPtr<IDWriteFontFaceReference1> created1;
				HRESULT const status = factory6->CreateFontFaceReference(
					file,
					0,
					simulations,
					effectiveOptions.axisValues.data(),
					static_cast<UINT32>(effectiveOptions.axisValues.size()),
					&created1);
				if (SUCCEEDED(status))
					created = created1;
				return status;
			}
			return factory->CreateFontFaceReference(
				file, 0, simulations, &created);
		};

		bool rebuiltBrokenHit = false;
		for (;;)
		{
			bool const fromManifest = manifestHit;
			std::wstring backingPath;
			CComPtr<IDWriteFontFile> fontFile;
			if (fromManifest)
			{
				backingPath = manifestValue.virtualFontPath;
				result = factory->CreateFontFileReference(
					backingPath.c_str(), nullptr, &fontFile);
				if (SUCCEEDED(result) && fontFile != nullptr)
					result = analyze(fontFile);
				if (FAILED(result) || fontFile == nullptr)
				{
					// Cache cleanup failure does not invalidate a fresh rebuild.
					static_cast<void>(cache::DropManifestFont(manifestKey));
					manifestHit = false;
					rebuiltBrokenHit = true;
					continue;
				}
				identity.family = manifestValue.family;
				identity.subfamily = manifestValue.subfamily;
				identity.fullName = manifestValue.fullName;
				identity.postScriptName = manifestValue.postScriptName;
			}
			else
			{
				auto fullSource = ReadReplacementFile(replacementReference, true);
				if (!fullSource)
					return std::unexpected(fullSource.error());
				source = std::move(fullSource->bytes);
				faceIndex = fullSource->faceIndex;
				sourceIdentity = std::move(fullSource->identity);
				manifestKey = makeManifestKey();
				std::vector<BYTE> aliased;
				result = BuildAliasedSfnt(
					source, faceIndex, aliasFamily, effectiveOptions, aliased, identity);
				if (FAILED(result))
					return std::unexpected(result);
				auto persisted = renderer::virtual_font_cache::PersistFont(aliased);
				if (!persisted)
					return std::unexpected(persisted.error());
				backingPath = std::move(*persisted);
				result = factory->CreateFontFileReference(
					backingPath.c_str(), nullptr, &fontFile);
				if (SUCCEEDED(result) && fontFile != nullptr)
					result = analyze(fontFile);
				if (FAILED(result) || fontFile == nullptr)
					return std::unexpected(FAILED(result) ? result : E_FAIL);
				manifestValue.virtualFontPath = backingPath;
				manifestValue.virtualFontSize = static_cast<UINT64>(aliased.size());
				manifestValue.family = identity.family;
				manifestValue.subfamily = identity.subfamily;
				manifestValue.fullName = identity.fullName;
				manifestValue.postScriptName = identity.postScriptName;
			}

			CComPtr<IDWriteFontFaceReference> created;
			result = makeReference(fontFile, created);
			if ((FAILED(result) || created == nullptr) &&
				fromManifest && !rebuiltBrokenHit)
			{
				// Cache cleanup failure does not invalidate a fresh rebuild.
				static_cast<void>(cache::DropManifestFont(manifestKey));
				manifestHit = false;
				rebuiltBrokenHit = true;
				continue;
			}
			if (FAILED(result) || created == nullptr)
				return std::unexpected(FAILED(result) ? result : E_FAIL);
			if (!fromManifest)
			{
				// The in-memory alias remains usable when manifest persistence fails.
				static_cast<void>(
					cache::StoreManifestFont(manifestKey, manifestValue));
			}
			return AliasedReference{
				.reference = created,
				.axisValues = std::move(effectiveOptions.axisValues),
				.identity = std::move(identity),
			};
		}
	}
	catch (std::bad_alloc const&)
	{
		return std::unexpected(E_OUTOFMEMORY);
	}
	catch (...)
	{
		return std::unexpected(E_FAIL);
	}
}

} // namespace directwrite_virtual_font
