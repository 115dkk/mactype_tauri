#include "unity_font_catalog.h"

#include "sfnt_names.h"
#include "renderer_raii.h"

#include <atlbase.h>
#include <dwrite_3.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <set>
#include <utility>

namespace renderer { namespace unity {
namespace {

using DWriteCreateFactoryFunction = HRESULT (WINAPI*)(
	DWRITE_FACTORY_TYPE, REFIID, IUnknown**);

bool EqualOrdinalIgnoreCase(
	std::wstring_view left,
	std::wstring_view right) noexcept
{
	if (left.size() != right.size() ||
		left.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
		return false;
	return CompareStringOrdinal(
		left.data(), static_cast<int>(left.size()),
		right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

void Trim(std::wstring& value);

bool AppendSfntFaceNames(
	sfnt::Face const& face,
	long faceIndex,
	std::vector<SfntFamilyFace>& families)
{
	auto const table = face.Find(sfnt::kName);
	if (table.data() == face.file.data())
		return false;
	auto const names = sfnt::ReadNameTable(table, sfnt::NameScope::catalog);
	if (!names)
		return false;
	auto const first = families.size();
	for (auto const& record : names->records)
	{
		if (!sfnt::IsUnicodeNameRecord(record) ||
			(record.id != 1 && record.id != 16) || record.value.size() > 4096)
			continue;
		auto family = sfnt::DecodeName(record);
		if (!family || family->find(L'\0') != std::wstring::npos)
			continue;
		Trim(*family);
		if (!family->empty() && std::none_of(
			families.begin() + first, families.end(),
			[&](SfntFamilyFace const& existing) {
				return EqualOrdinalIgnoreCase(existing.family, *family);
			}))
			families.push_back({std::move(*family), faceIndex});
	}
	return families.size() != first;
}

bool AppendUnique(
	std::vector<InstalledFontFace>& fonts,
	const std::wstring& family,
	const std::wstring& path,
	long faceIndex = 0,
	const std::vector<AxisValue>& axisValues = {})
{
	if (family.empty() || path.empty())
		return true;
	if (std::any_of(fonts.begin(), fonts.end(), [&](const InstalledFontFace& font) {
			return EqualOrdinalIgnoreCase(font.family, family) &&
				EqualOrdinalIgnoreCase(font.filePath, path) &&
				font.faceIndex == faceIndex;
		}))
		return true;
	fonts.push_back({family, path, faceIndex, axisValues});
	return true;
}

bool AppendLocalizedStrings(
	IDWriteLocalizedStrings* localized,
	std::vector<std::wstring>& names)
{
	if (localized == nullptr)
		return false;
	UINT32 const count = localized->GetCount();
	if (count == 0 || count > 4096)
		return false;
	for (UINT32 index = 0; index < count; ++index)
	{
		UINT32 length = 0;
		if (FAILED(localized->GetStringLength(index, &length)) ||
			length == 0 || length > 4096)
			continue;
		std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1);
		if (FAILED(localized->GetString(
			index, buffer.data(), static_cast<UINT32>(buffer.size()))))
			continue;
		std::wstring name(buffer.data(), length);
		if (std::none_of(names.begin(), names.end(), [&](const std::wstring& value) {
				return EqualOrdinalIgnoreCase(value, name);
			}))
			names.push_back(std::move(name));
	}
	return !names.empty();
}

bool ReadFamilyNames(
	IDWriteFontFamily* family,
	std::vector<std::wstring>& names)
{
	CComPtr<IDWriteLocalizedStrings> localized;
	return family != nullptr &&
		SUCCEEDED(family->GetFamilyNames(&localized)) && localized &&
		AppendLocalizedStrings(localized, names);
}

void AppendFontInformationalNames(
	IDWriteFont* font,
	std::vector<std::wstring>& names)
{
	constexpr DWRITE_INFORMATIONAL_STRING_ID nameKinds[] = {
		DWRITE_INFORMATIONAL_STRING_WIN32_FAMILY_NAMES,
		DWRITE_INFORMATIONAL_STRING_TYPOGRAPHIC_FAMILY_NAMES,
	};
	for (DWRITE_INFORMATIONAL_STRING_ID const kind : nameKinds)
	{
		CComPtr<IDWriteLocalizedStrings> localized;
		BOOL exists = FALSE;
		if (SUCCEEDED(font->GetInformationalStrings(
			kind, &localized, &exists)) && exists && localized)
			AppendLocalizedStrings(localized, names);
	}
}

std::optional<std::wstring> ReadLocalFilePath(IDWriteFontFile* file)
{
	if (file == nullptr)
		return std::nullopt;
	const void* referenceKey = nullptr;
	UINT32 referenceKeySize = 0;
	if (FAILED(file->GetReferenceKey(&referenceKey, &referenceKeySize)) ||
		referenceKey == nullptr || referenceKeySize == 0)
		return std::nullopt;
	CComPtr<IDWriteFontFileLoader> loader;
	if (FAILED(file->GetLoader(&loader)) || !loader)
		return std::nullopt;
	CComPtr<IDWriteLocalFontFileLoader> localLoader;
	if (FAILED(loader->QueryInterface(
		__uuidof(IDWriteLocalFontFileLoader),
		reinterpret_cast<void**>(&localLoader))) || !localLoader)
		return std::nullopt;
	UINT32 pathLength = 0;
	if (FAILED(localLoader->GetFilePathLengthFromKey(
		referenceKey, referenceKeySize, &pathLength)) ||
		pathLength == 0 || pathLength > 32767)
		return std::nullopt;
	std::vector<wchar_t> buffer(static_cast<std::size_t>(pathLength) + 1);
	if (FAILED(localLoader->GetFilePathFromKey(
		referenceKey, referenceKeySize, buffer.data(),
		static_cast<UINT32>(buffer.size()))))
		return std::nullopt;
	return std::wstring(buffer.data(), pathLength);
}

std::optional<std::vector<AxisValue>> ReadFontAxisValues(
	IDWriteFontFace* face)
{
	if (face == nullptr)
		return std::nullopt;
	CComPtr<IDWriteFontFace5> face5;
	if (FAILED(face->QueryInterface(
		__uuidof(IDWriteFontFace5),
		reinterpret_cast<void**>(&face5))) || !face5)
		return std::nullopt;
	if (!face5->HasVariations())
		return std::nullopt;
	UINT32 const axisCount = face5->GetFontAxisValueCount();
	if (axisCount == 0 || axisCount > 256)
		return std::nullopt;
	std::vector<DWRITE_FONT_AXIS_VALUE> directWriteAxes(axisCount);
	if (FAILED(face5->GetFontAxisValues(
		directWriteAxes.data(), axisCount)))
		return std::nullopt;
	std::vector<AxisValue> axisValues;
	axisValues.reserve(axisCount);
	for (const DWRITE_FONT_AXIS_VALUE& axis : directWriteAxes)
	{
		axisValues.push_back({
			static_cast<std::uint32_t>(axis.axisTag), axis.value});
	}
	return axisValues;
}

bool AppendFamilyFiles(
	IDWriteFontFamily* family,
	const std::vector<std::wstring>& names,
	std::vector<InstalledFontFace>& fonts)
{
	UINT32 const fontCount = family->GetFontCount();
	if (fontCount == 0 || fontCount > 65536)
		return false;
	for (UINT32 fontIndex = 0; fontIndex < fontCount; ++fontIndex)
	{
		CComPtr<IDWriteFont> font;
		if (FAILED(family->GetFont(fontIndex, &font)) || !font)
			continue;
		std::vector<std::wstring> fontNames = names;
		AppendFontInformationalNames(font, fontNames);
		CComPtr<IDWriteFontFace> face;
		if (FAILED(font->CreateFontFace(&face)) || !face)
			continue;
		UINT32 const faceIndex = face->GetIndex();
		if (faceIndex > static_cast<UINT32>((std::numeric_limits<long>::max)()))
			continue;
		std::vector<AxisValue> axisValues;
		if (auto parsedAxes = ReadFontAxisValues(face))
			axisValues = std::move(*parsedAxes);
		UINT32 fileCount = 0;
		if (FAILED(face->GetFiles(&fileCount, nullptr)) ||
			fileCount == 0 || fileCount > 64)
			continue;
		std::vector<IDWriteFontFile*> rawFiles(fileCount, nullptr);
		if (FAILED(face->GetFiles(&fileCount, rawFiles.data())))
		{
			for (IDWriteFontFile* rawFile : rawFiles)
			{
				CComPtr<IDWriteFontFile> file;
				file.Attach(rawFile);
			}
			continue;
		}
		for (IDWriteFontFile* rawFile : rawFiles)
		{
			CComPtr<IDWriteFontFile> file;
			file.Attach(rawFile);
			auto path = ReadLocalFilePath(file);
			if (!path)
				continue;
			for (const std::wstring& name : fontNames)
				AppendUnique(
					fonts, name, *path, static_cast<long>(faceIndex), axisValues);
		}
	}
	return true;
}

void Trim(std::wstring& value)
{
	std::wstring::size_type const first = value.find_first_not_of(L" \t");
	if (first == std::wstring::npos)
	{
		value.clear();
		return;
	}
	std::wstring::size_type const last = value.find_last_not_of(L" \t");
	value = value.substr(first, last - first + 1);
}

void AppendRegisteredFamilyNames(
	const std::wstring& registeredName,
	const std::wstring& path,
	std::vector<InstalledFontFace>& fonts)
{
	std::wstring families = registeredName;
	std::wstring::size_type const suffix = families.rfind(L" (");
	if (suffix != std::wstring::npos && families.back() == L')')
		families.resize(suffix);
	std::wstring::size_type begin = 0;
	for (;;)
	{
		std::wstring::size_type const separator = families.find(L'&', begin);
		std::wstring family = families.substr(
			begin, separator == std::wstring::npos
				? std::wstring::npos
				: separator - begin);
		Trim(family);
		AppendUnique(fonts, family, path);
		if (separator == std::wstring::npos)
			break;
		begin = separator + 1;
	}
}

void AppendRegisteredFonts(
	HKEY root,
	std::vector<InstalledFontFace>& fonts)
{
	HKEY rawKey = nullptr;
	if (RegOpenKeyExW(
		root, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts",
		0, KEY_QUERY_VALUE, &rawKey) != ERROR_SUCCESS)
		return;
	renderer_raii::UniqueRegistryKey key(rawKey);
	std::vector<wchar_t> name(32768);
	std::vector<wchar_t> data(32768);
	for (DWORD index = 0; index < 65536; ++index)
	{
		DWORD nameLength = static_cast<DWORD>(name.size());
		DWORD dataBytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
		DWORD type = 0;
		LONG const status = RegEnumValueW(
			key.get(), index, name.data(), &nameLength, nullptr, &type,
			reinterpret_cast<BYTE*>(data.data()), &dataBytes);
		if (status == ERROR_NO_MORE_ITEMS)
			break;
		if (status != ERROR_SUCCESS ||
			(type != REG_SZ && type != REG_EXPAND_SZ) ||
			nameLength == 0 || dataBytes < sizeof(wchar_t) ||
			dataBytes > data.size() * sizeof(wchar_t) ||
			(dataBytes % sizeof(wchar_t)) != 0)
			continue;
		std::size_t const returnedCharacters =
			dataBytes / sizeof(wchar_t);
		data[(std::min)(returnedCharacters, data.size() - 1)] = L'\0';
		std::wstring path(data.data());
		if (type == REG_EXPAND_SZ)
		{
			DWORD const required = ExpandEnvironmentStringsW(
				path.c_str(), nullptr, 0);
			if (required == 0 || required > 32768)
				continue;
			std::vector<wchar_t> expanded(required);
			if (ExpandEnvironmentStringsW(
				path.c_str(), expanded.data(), required) != required)
				continue;
			path.assign(expanded.data());
		}
		bool const absolute = path.size() >= 3 && path[1] == L':' &&
			(path[2] == L'\\' || path[2] == L'/');
		if (!absolute)
		{
			std::wstring const relativePath = path;
			std::vector<wchar_t> windows(32768);
			UINT const length = GetWindowsDirectoryW(
				windows.data(), static_cast<UINT>(windows.size()));
			if (length == 0 || length >= windows.size())
				continue;
			path.assign(windows.data(), length);
			path.append(L"\\Fonts\\");
			path.append(relativePath);
		}
		if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
			continue;
		AppendRegisteredFamilyNames(
			std::wstring(name.data(), nameLength), path, fonts);
	}
}

bool AppendUniquePath(
	std::vector<std::wstring>& paths,
	const std::wstring& path)
{
	if (path.empty() || std::any_of(
		paths.begin(), paths.end(), [&](const std::wstring& existing) {
			return EqualOrdinalIgnoreCase(existing, path);
		}))
		return false;
	paths.push_back(path);
	return true;
}

void AppendSfntFile(
	const std::wstring& path,
	std::vector<InstalledFontFace>& fonts)
{
	DWORD const attributes = GetFileAttributesW(path.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES ||
		(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0)
		return;
	renderer_raii::UniqueHandle file(CreateFileW(
		path.c_str(), GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
	if (!file)
		return;
	LARGE_INTEGER size{};
	constexpr LONGLONG kMaximumFontFileBytes = 256LL * 1024LL * 1024LL;
	if (!GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 ||
		size.QuadPart > kMaximumFontFileBytes ||
		static_cast<ULONGLONG>(size.QuadPart) >
			(std::numeric_limits<std::size_t>::max)())
		return;
	renderer_raii::UniqueHandle mapping(CreateFileMappingW(
		file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
	if (!mapping)
		return;
	renderer_raii::UniqueMappedView view(MapViewOfFile(
		mapping.get(), FILE_MAP_READ, 0, 0, 0));
	if (!view)
		return;
	auto faces = ParseSfntFamilyFaces(std::span<const unsigned char>(
		static_cast<const unsigned char*>(view.get()),
		static_cast<std::size_t>(size.QuadPart)));
	if (!faces)
		return;
	for (const SfntFamilyFace& face : *faces)
		AppendUnique(fonts, face.family, path, face.faceIndex);
}

void AppendSfntCatalog(std::vector<InstalledFontFace>& fonts)
{
	std::vector<std::wstring> paths;
	paths.reserve(fonts.size());
	for (const InstalledFontFace& font : fonts)
		AppendUniquePath(paths, font.filePath);

	std::vector<wchar_t> windows(32768);
	UINT const windowsLength = GetWindowsDirectoryW(
		windows.data(), static_cast<UINT>(windows.size()));
	if (windowsLength != 0 &&
		windowsLength < static_cast<UINT>(windows.size()))
	{
		std::wstring const fontDirectory =
			std::wstring(windows.data(), windowsLength) + L"\\Fonts\\";
		constexpr const wchar_t* patterns[] = {L"*.ttf", L"*.ttc", L"*.otf"};
		for (const wchar_t* const pattern : patterns)
		{
			WIN32_FIND_DATAW entry{};
			auto find = renderer_raii::AdoptFindHandle(
				FindFirstFileW((fontDirectory + pattern).c_str(), &entry));
			if (!find)
				continue;
			for (unsigned int count = 0; count < 4096; ++count)
			{
				if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
					AppendUniquePath(paths, fontDirectory + entry.cFileName);
				if (!FindNextFileW(find.get(), &entry))
					break;
			}
		}
	}
	if (paths.size() > 4096)
		paths.resize(4096);
	for (const std::wstring& path : paths)
		AppendSfntFile(path, fonts);
}

} // namespace

std::optional<std::vector<SfntFamilyFace>> ParseSfntFamilyFaces(
	std::span<const unsigned char> bytes) noexcept
{
	try
	{
		sfnt::View const view(bytes);
		std::vector<SfntFamilyFace> familyFaces;
		for (UINT32 index = 0; index < view.FaceCount(); ++index)
		{
			auto const face = view.FaceAt(index);
			if (!face || !AppendSfntFaceNames(*face, static_cast<long>(index), familyFaces))
				return std::nullopt;
		}
		if (familyFaces.empty())
			return std::nullopt;
		return familyFaces;
	}
	catch (...)
	{
		return std::nullopt;
	}
}

std::optional<std::vector<std::wstring>> ParseSfntFamilyNames(
	std::span<const unsigned char> bytes) noexcept
{
	try
	{
		auto faces = ParseSfntFamilyFaces(bytes);
		if (!faces)
			return std::nullopt;
		std::vector<std::wstring> familyNames;
		for (const SfntFamilyFace& face : *faces)
		{
			if (std::none_of(
				familyNames.begin(), familyNames.end(),
				[&](const std::wstring& existing) {
					return EqualOrdinalIgnoreCase(existing, face.family);
				}))
				familyNames.push_back(face.family);
		}
		if (familyNames.empty())
			return std::nullopt;
		return familyNames;
	}
	catch (...)
	{
		return std::nullopt;
	}
}

std::optional<std::vector<InstalledFontFace>>
EnumerateInstalledFontFaces() noexcept
{
	try
	{
		std::vector<InstalledFontFace> fonts;
		renderer_raii::UniqueModuleReference dwrite(LoadLibraryW(L"dwrite.dll"));
		if (!dwrite)
			return std::nullopt;
		FARPROC const rawCreateFactory = GetProcAddress(
			dwrite.get(), "DWriteCreateFactory");
		if (rawCreateFactory == nullptr)
			return std::nullopt;
		DWriteCreateFactoryFunction createFactory = nullptr;
		static_assert(sizeof(createFactory) == sizeof(rawCreateFactory));
		std::memcpy(&createFactory, &rawCreateFactory, sizeof(createFactory));

		CComPtr<IDWriteFactory> factory;
		if (FAILED(createFactory(
			DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
			reinterpret_cast<IUnknown**>(&factory))) || !factory)
			return std::nullopt;
		CComPtr<IDWriteFontCollection> collection;
		if (FAILED(factory->GetSystemFontCollection(&collection, FALSE)) ||
			!collection)
			return std::nullopt;
		UINT32 const familyCount = collection->GetFontFamilyCount();
		if (familyCount == 0 || familyCount > 65536)
			return std::nullopt;
		for (UINT32 familyIndex = 0; familyIndex < familyCount; ++familyIndex)
		{
			CComPtr<IDWriteFontFamily> family;
			if (FAILED(collection->GetFontFamily(familyIndex, &family)) ||
				!family)
				continue;
			std::vector<std::wstring> names;
			if (!ReadFamilyNames(family, names))
				continue;
			// One unusable family does not invalidate the bounded system catalog.
			static_cast<void>(AppendFamilyFiles(family, names, fonts));
		}
		AppendRegisteredFonts(HKEY_LOCAL_MACHINE, fonts);
		AppendRegisteredFonts(HKEY_CURRENT_USER, fonts);
		AppendSfntCatalog(fonts);
		if (fonts.empty())
			return std::nullopt;
		return fonts;
	}
	catch (...)
	{
		return std::nullopt;
	}
}

}} // namespace renderer::unity
