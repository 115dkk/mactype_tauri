#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "renderer_raii.h"
#include <dwrite_3.h>
#include <atlbase.h>
#include <atlcomcli.h>
#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <vector>

namespace directwrite_system_fonts {

template<class Table, class Method>
bool PatchMethod(Table& hooks, size_t slot, Method replacement, Method& original, bool& patched)
{
	if (!hooks.vtable)
		return false;
	void** entry = hooks.vtable + slot;
	void* address = std::bit_cast<void*>(replacement);
	if (patched)
		return *entry == address;
	if (!*entry || *entry == address)
		return false;
	original = std::bit_cast<Method>(*entry);
	auto protection = renderer_raii::PageProtection::TrySet(entry, sizeof(*entry), PAGE_READWRITE);
	if (protection)
	{
		InterlockedExchangePointer(entry, address);
		if (protection.restore())
			return patched = true;
		InterlockedExchangePointer(entry, std::bit_cast<void*>(original));
	}
	original = nullptr;
	return false;
}

template<class Table, class Method>
void RestoreMethod(Table& hooks, size_t slot, Method replacement, Method original, bool& patched) noexcept
{
	if (!patched || !hooks.vtable || !original)
		return;
	void** entry = hooks.vtable + slot;
	if (*entry != std::bit_cast<void*>(replacement))
	{
		patched = false;
		return;
	}
	auto protection = renderer_raii::PageProtection::TrySet(entry, sizeof(*entry), PAGE_READWRITE);
	if (protection)
	{
		InterlockedExchangePointer(entry, std::bit_cast<void*>(original));
		if (protection.restore())
			patched = false;
	}
}

enum MethodId { Collection, Set3, Collection3, Set6, Collection6, Set7, Collection7 };
struct Slot { size_t factory; size_t index; };
// IUnknown occupies slots 0-2; Factory, Factory1, Factory2, Factory3,
// Factory4, Factory5, Factory6, and Factory7 end at 23, 25, 30, 39, 42,
// 47, 54, and 56 respectively in dwrite_3.h.
inline constexpr std::array<Slot, 7> Slots{{
	{0, 3}, {1, 35}, {1, 38}, {2, 50}, {2, 51}, {3, 55}, {3, 56}
}};
using Methods = std::array<void*, Slots.size()>;

class Registry
{
	struct Table
	{
		void** vtable;
		Methods originals{};
		std::array<bool, Slots.size()> patched{};
	};
	std::vector<Table> tables;

	Table* Find(void** vtable)
	{
		for (auto& table : tables)
			if (table.vtable == vtable)
				return &table;
		return nullptr;
	}

public:
	bool Patch(std::array<void**, 4> interfaces, Methods const& replacements)
	{
		// Grow the vector before retaining pointers for rollback.
		for (auto methods : interfaces)
			if (methods && !Find(methods))
				tables.push_back({methods});
		std::array<Table*, Slots.size()> changed{};
		for (size_t i = 0; i < Slots.size(); ++i)
		{
			auto const [factory, index] = Slots[i];
			auto table = Find(interfaces[factory]);
			if (!table)
				continue;
			bool const installed = table->patched[i];
			if (!PatchMethod(*table, index, replacements[i], table->originals[i], table->patched[i]))
			{
				while (i > 0)
				{
					--i;
					if (auto previous = changed[i])
						RestoreMethod(*previous, Slots[i].index, replacements[i],
							previous->originals[i], previous->patched[i]);
				}
				return false;
			}
			if (!installed)
				changed[i] = table;
		}
		return true;
	}

	bool Restore(Methods const& replacements) noexcept
	{
		bool restored = true;
		for (size_t i = Slots.size(); i-- > 0;)
			for (auto& table : tables)
			{
				RestoreMethod(table, Slots[i].index, replacements[i], table.originals[i], table.patched[i]);
				if (table.patched[i])
					restored = false;
			}
		return restored;
	}

	void* Original(void** methods, MethodId id)
	{
		auto table = Find(methods);
		return table ? table->originals[id] : nullptr;
	}
};

template<class Output, class Lookup, class Native, class Resolve>
HRESULT Answer(Output** out, Lookup lookup, Native native, Resolve resolve)
{
	if (!out)
		return E_POINTER;
	*out = nullptr;
	auto const original = lookup();
	if (!original)
		return E_UNEXPECTED;
	CComPtr<Output> stock;
	HRESULT const result = native(original, &stock);
	if (FAILED(result) || !stock)
		return result;
	if (auto answer = resolve(stock.p, out))
		return *answer;
	*out = stock.Detach();
	return result;
}

} // namespace directwrite_system_fonts
