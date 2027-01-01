#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace renderer {
namespace sfnt {

void WriteU16(std::vector<BYTE>& bytes, std::size_t offset, UINT16 value);
void WriteU32(std::vector<BYTE>& bytes, std::size_t offset, UINT32 value);
[[nodiscard]] UINT32 TableChecksum(std::span<const BYTE> bytes) noexcept;

using Bytes = std::span<const BYTE>;
constexpr UINT32 kName = 0x6E616D65;
constexpr UINT32 kFvar = 0x66766172;

struct Table
{
	UINT32 tag;
	Bytes bytes;
};

struct Face
{
	UINT32 scaler;
	Bytes file;
	Bytes directory;
	[[nodiscard]] std::size_t TableCount() const noexcept { return directory.size() / 16; }
	[[nodiscard]] std::optional<Table> TableAt(std::size_t index) const noexcept;
	[[nodiscard]] Bytes Find(UINT32 tag) const noexcept;
};

// Faces and parsed records borrow the font file, not the View.
class View
{
public:
	explicit View(Bytes bytes) noexcept;
	[[nodiscard]] UINT32 FaceCount() const noexcept { return count_; }
	[[nodiscard]] std::optional<Face> FaceAt(UINT32 index) const;

private:
	Bytes bytes_;
	UINT32 count_ = 0;
	bool collection_ = false;
};

struct Fvar
{
	struct Axis
	{
		UINT32 tag;
		std::int32_t defaultValue;
	};
	Bytes prefix;
	bool standardLayout;
	std::vector<Axis> axes;
	std::vector<Bytes> instances;
	[[nodiscard]] std::optional<std::int32_t> Coordinate(
		std::size_t instance, std::size_t axis) const noexcept;
};

[[nodiscard]] std::optional<Fvar> ReadFvar(Bytes table);

struct NameRecord
{
	UINT16 platform = 0;
	UINT16 encoding = 0;
	UINT16 language = 0;
	UINT16 id = 0;
	Bytes value;
};

struct NameTable
{
	UINT16 format;
	std::vector<NameRecord> records;
	std::vector<Bytes> languageTags;
};

[[nodiscard]] bool IsUnicodeNameRecord(NameRecord const& record) noexcept;
[[nodiscard]] std::optional<std::wstring> DecodeName(NameRecord const& record);
enum class NameScope { complete, catalog };
[[nodiscard]] std::optional<NameTable> ReadNameTable(
	Bytes table, NameScope scope = NameScope::complete);

// Every decodable typographic family name (ID 16); the family names (ID 1)
// when the table has no ID 16 record. Duplicates are removed.
[[nodiscard]] std::optional<std::vector<std::wstring>>
ReadTypographicFamilyNames(std::vector<BYTE> const& table);

} // namespace sfnt
} // namespace renderer
