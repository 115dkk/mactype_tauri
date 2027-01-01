#include "sfnt_names.h"

#include "big_endian.h"

#include <algorithm>
#include <array>
#include <utility>

namespace renderer {
namespace sfnt {

using big_endian::Read16;
using big_endian::Read32;

void WriteU16(std::vector<BYTE>& bytes, std::size_t offset, UINT16 value)
{
	bytes[offset] = static_cast<BYTE>(value >> 8);
	bytes[offset + 1] = static_cast<BYTE>(value);
}

void WriteU32(std::vector<BYTE>& bytes, std::size_t offset, UINT32 value)
{
	bytes[offset] = static_cast<BYTE>(value >> 24);
	bytes[offset + 1] = static_cast<BYTE>(value >> 16);
	bytes[offset + 2] = static_cast<BYTE>(value >> 8);
	bytes[offset + 3] = static_cast<BYTE>(value);
}

UINT32 TableChecksum(std::span<const BYTE> bytes) noexcept
{
	UINT32 checksum = 0;
	for (std::size_t offset = 0; offset < bytes.size(); offset += 4)
	{
		UINT32 word = 0;
		for (std::size_t byteIndex = 0; byteIndex < 4; ++byteIndex)
		{
			word <<= 8;
			if (offset + byteIndex < bytes.size())
				word |= bytes[offset + byteIndex];
		}
		checksum += word;
	}
	return checksum;
}

View::View(Bytes bytes) noexcept : bytes_(bytes)
{
	if (bytes.size() < 12)
		return;
	collection_ = *Read32(bytes, 0) == 0x74746366;
	// Keep every consumer within the installed catalog's per-file work budget.
	constexpr UINT32 kMaxFaces = 256;
	UINT32 const count = collection_ ? *Read32(bytes, 8) : 1;
	if (count <= kMaxFaces && (!collection_ || count <= (bytes.size() - 12) / 4))
		count_ = count;
}

std::optional<Face> View::FaceAt(UINT32 index) const
{
	if (index >= count_)
		return std::nullopt;
	std::size_t const offset = collection_ ? *Read32(bytes_, 12 + index * 4) : 0;
	if (!big_endian::CanRead(bytes_, offset, 12))
		return std::nullopt;
	UINT32 const scaler = *Read32(bytes_, offset);
	if (scaler != 0x00010000 && scaler != 0x4F54544F &&
		scaler != 0x74727565 && scaler != 0x74797031)
		return std::nullopt;
	UINT16 const count = *Read16(bytes_, offset + 4);
	if (!count || count > 4096 || !big_endian::CanRead(bytes_, offset + 12, count * 16))
		return std::nullopt;
	return Face{scaler, bytes_, bytes_.subspan(offset + 12, count * 16)};
}

std::optional<Table> Face::TableAt(std::size_t index) const noexcept
{
	if (index >= TableCount())
		return std::nullopt;
	std::size_t const record = index * 16;
	UINT32 const start = *Read32(directory, record + 8);
	UINT32 const length = *Read32(directory, record + 12);
	if (!big_endian::CanRead(file, start, length))
		return std::nullopt;
	return Table{*Read32(directory, record), file.subspan(start, length)};
}

Bytes Face::Find(UINT32 tag) const noexcept
{
	for (std::size_t i = 0; i < TableCount(); ++i)
	{
		if (*Read32(directory, i * 16) != tag)
			continue;
		auto const table = TableAt(i);
		return table ? table->bytes : Bytes{};
	}
	return {};
}

std::optional<Fvar> ReadFvar(Bytes table)
{
	if (table.size() < 16)
		return std::nullopt;
	std::size_t const offset = *Read16(table, 4);
	std::size_t const axes = *Read16(table, 8);
	std::size_t const stride = *Read16(table, 10);
	std::size_t const count = *Read16(table, 12);
	std::size_t const size = *Read16(table, 14);
	if (!axes || stride < 20 || !count || size < 4 + axes * 4 ||
		!big_endian::CanRead(table, offset, axes * stride))
		return std::nullopt;
	std::size_t const start = offset + axes * stride;
	if (!big_endian::CanRead(table, start, count * size))
		return std::nullopt;

	Fvar result;
	result.prefix = table.first(start);
	result.standardLayout = *Read32(table, 0) == 0x00010000 && *Read16(table, 6) == 2 &&
		offset >= 16 && (size == 4 + axes * 4 || size == 6 + axes * 4);
	result.axes.reserve(axes);
	for (std::size_t i = 0; i < axes; ++i)
	{
		std::size_t const axis = offset + i * stride;
		auto const minimum = static_cast<std::int32_t>(*Read32(table, axis + 4));
		auto const value = static_cast<std::int32_t>(*Read32(table, axis + 8));
		auto const maximum = static_cast<std::int32_t>(*Read32(table, axis + 12));
		if (minimum > value || value > maximum)
			result.standardLayout = false;
		result.axes.push_back({_byteswap_ulong(*Read32(table, axis)), value});
	}
	result.instances.reserve(count);
	for (std::size_t i = 0; i < count; ++i)
		result.instances.push_back(table.subspan(start + i * size, size));
	return result;
}

std::optional<std::int32_t> Fvar::Coordinate(
	std::size_t instance, std::size_t axis) const noexcept
{
	if (instance >= instances.size() || axis >= axes.size())
		return std::nullopt;
	return static_cast<std::int32_t>(*Read32(instances[instance], 4 + axis * 4));
}

bool IsUnicodeNameRecord(NameRecord const& record) noexcept
{
	return record.platform == 0 || record.platform == 3;
}

std::optional<std::wstring> DecodeName(NameRecord const& record)
{
	std::wstring value;
	if (IsUnicodeNameRecord(record))
	{
		if ((record.value.size() & 1) != 0)
			return std::nullopt;
		value.reserve(record.value.size() / 2);
		for (std::size_t offset = 0; offset < record.value.size(); offset += 2)
		{
			value.push_back(static_cast<WCHAR>(*Read16(record.value, offset)));
		}
		return value;
	}
	if (record.platform != 1 || record.value.empty())
		return std::nullopt;

	int const required = MultiByteToWideChar(
		CP_MACCP, 0,
		reinterpret_cast<char const*>(record.value.data()),
		static_cast<int>(record.value.size()), nullptr, 0);
	if (required <= 0)
		return std::nullopt;
	value.resize(static_cast<std::size_t>(required));
	if (MultiByteToWideChar(
			CP_MACCP, 0,
			reinterpret_cast<char const*>(record.value.data()),
			static_cast<int>(record.value.size()), value.data(), required) != required)
		return std::nullopt;
	return value;
}

std::optional<NameTable> ReadNameTable(Bytes table, NameScope scope)
{
	if (table.size() < 6)
		return std::nullopt;
	NameTable result;
	result.format = *Read16(table, 0);
	std::size_t const count = *Read16(table, 2);
	std::size_t const storage = *Read16(table, 4);
	std::size_t const recordsEnd = 6 + count * 12;
	bool const catalog = scope == NameScope::catalog;
	if (result.format > 1 || recordsEnd > table.size() || storage > table.size() ||
		(catalog ? count > 4096 : storage < recordsEnd))
		return std::nullopt;
	auto stringAt = [&](std::size_t field) -> std::optional<Bytes> {
		std::size_t const length = *Read16(table, field);
		std::size_t const start = storage + *Read16(table, field + 2);
		if (!big_endian::CanRead(table, start, length))
			return std::nullopt;
		return table.subspan(start, length);
	};
	result.records.reserve(count);
	for (std::size_t offset = 6; offset < recordsEnd; offset += 12)
	{
		auto const value = stringAt(offset + 8);
		if (!value && catalog)
			continue;
		if (!value)
			return std::nullopt;
		result.records.push_back({*Read16(table, offset), *Read16(table, offset + 2),
			*Read16(table, offset + 4), *Read16(table, offset + 6), *value});
	}
	if (result.format == 1 && !catalog)
	{
		auto const countTags = Read16(table, recordsEnd);
		std::size_t const tagsOffset = recordsEnd + 2;
		if (!countTags || storage < tagsOffset + *countTags * 4)
			return std::nullopt;
		result.languageTags.reserve(*countTags);
		for (std::size_t index = 0; index < *countTags; ++index)
		{
			auto const tag = stringAt(tagsOffset + index * 4);
			if (!tag)
				return std::nullopt;
			result.languageTags.push_back(*tag);
		}
	}
	return result;
}

std::optional<std::vector<std::wstring>> ReadTypographicFamilyNames(
	std::vector<BYTE> const& table)
{
	auto const names = ReadNameTable(table);
	if (!names)
		return std::nullopt;
	std::vector<std::wstring> families;
	for (UINT16 const wanted : std::array<UINT16, 2>{{16, 1}})
	{
		for (NameRecord const& record : names->records)
		{
			if (record.id != wanted)
				continue;
			auto family = DecodeName(record);
			if (!family || family->empty())
				continue;
			bool const known = std::any_of(
				families.begin(), families.end(),
				[&](std::wstring const& existing) {
					return CompareStringOrdinal(
						existing.c_str(), static_cast<int>(existing.size()),
						family->c_str(), static_cast<int>(family->size()),
						TRUE) == CSTR_EQUAL;
				});
			if (!known)
				families.push_back(std::move(*family));
		}
		if (!families.empty())
			return families;
	}
	return std::nullopt;
}

} // namespace sfnt
} // namespace renderer
