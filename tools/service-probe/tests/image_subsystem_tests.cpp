#include "../../../renderer/image_subsystem.h"

#include "test_support.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <windows.h>

namespace {

std::filesystem::path Expand(const wchar_t* value)
{
    const DWORD required = ExpandEnvironmentStringsW(value, nullptr, 0);
    Require(required > 1, "environment expansion failed");
    std::wstring expanded(required, L'\0');
    const DWORD written = ExpandEnvironmentStringsW(
        value, expanded.data(), static_cast<DWORD>(expanded.size()));
    Require(written == required, "environment expansion was truncated");
    expanded.resize(required - 1);
    return expanded;
}

template <typename Value>
void Store(std::vector<unsigned char>& bytes, std::size_t offset, Value value)
{
    Require(offset <= bytes.size() && sizeof(Value) <= bytes.size() - offset,
            "test fixture write exceeded its buffer");
    std::memcpy(bytes.data() + offset, &value, sizeof(Value));
}

} // namespace

int main()
{
    using renderer::image_subsystem::ImageSubsystem;

    Require(
        renderer::image_subsystem::Classify(
            Expand(L"%SystemRoot%\\System32\\cmd.exe").c_str()) ==
            ImageSubsystem::console,
        "cmd.exe must be classified as a console image");
    Require(
        renderer::image_subsystem::Classify(
            Expand(L"%SystemRoot%\\explorer.exe").c_str()) ==
            ImageSubsystem::gui,
        "explorer.exe must be classified as a GUI image");

    const std::filesystem::path fixtureRoot =
        std::filesystem::temp_directory_path() /
        ("mactype-image-subsystem-" +
         std::to_string(GetCurrentProcessId()) + "-" +
         std::to_string(GetTickCount64()));
    std::filesystem::create_directories(fixtureRoot);

    const std::filesystem::path junk = fixtureRoot / "junk.exe";
    {
        std::ofstream output(junk, std::ios::binary | std::ios::trunc);
        output << "not a portable executable";
    }
    Require(
        renderer::image_subsystem::Classify(junk.c_str()) ==
            ImageSubsystem::unavailable,
        "junk input must be unavailable");
    Require(
        renderer::image_subsystem::Classify(
            (fixtureRoot / "missing.exe").c_str()) ==
            ImageSubsystem::unavailable,
        "a missing image must be unavailable");

    const std::filesystem::path truncated = fixtureRoot / "truncated.exe";
    {
        std::vector<unsigned char> bytes(0x78, 0);
        Store<std::uint16_t>(bytes, 0, 0x5a4d);
        Store<std::int32_t>(bytes, 0x3c, 0x60);
        Store<std::uint32_t>(bytes, 0x60, 0x00004550);
        Store<std::uint16_t>(bytes, 0x60 + 4 + 16, 0x00f0);
        std::ofstream output(truncated, std::ios::binary | std::ios::trunc);
        output.write(
            reinterpret_cast<const char*>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
    }
    Require(
        renderer::image_subsystem::Classify(truncated.c_str()) ==
            ImageSubsystem::unavailable,
        "an optional header truncated from the bytes read must be unavailable");

    const auto image = fixtureRoot / "machine.exe";
    constexpr std::size_t pe = 0x80;
    std::vector<unsigned char> bytes(pe + sizeof(IMAGE_NT_HEADERS64));
    Store<WORD>(bytes, 0, IMAGE_DOS_SIGNATURE);
    Store<LONG>(bytes, 0x3c, pe);
    Store<DWORD>(bytes, pe, IMAGE_NT_SIGNATURE);
    Store<WORD>(bytes, pe + 4, IMAGE_FILE_MACHINE_AMD64);
    Store<WORD>(bytes, pe + 20, sizeof(IMAGE_OPTIONAL_HEADER64));
    Store<WORD>(bytes, pe + 24, IMAGE_NT_OPTIONAL_HDR64_MAGIC);
    bool passed = true;
    auto check = [&](std::size_t size, bool x64, const char* name) {
        std::ofstream output(image, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(size));
        output.close();
        Require(output.good(), "could not write the PE fixture");
        if (renderer::image_subsystem::IsX64PE(image.c_str()) != x64) {
            std::cerr << "incorrect x64 decision: " << name << '\n';
            passed = false;
        }
    };
    check(bytes.size(), true, "AMD64");
    constexpr std::size_t distantPe = 0x12000;
    bytes.insert(bytes.begin() + pe, distantPe - pe, 0);
    Store<LONG>(bytes, 0x3c, distantPe);
    check(bytes.size(), true, "AMD64 with PE header beyond 64 KiB");
    Require(renderer::image_subsystem::Classify(image.c_str()) == ImageSubsystem::unavailable,
            "subsystem admission must stay within the first 64 KiB");
    check(bytes.size() - 1, false, "short distant optional header");
    bytes.erase(bytes.begin() + pe, bytes.begin() + distantPe);
    Store<LONG>(bytes, 0x3c, pe);
    check(0x3f, false, "short DOS header");
    check(pe + 6, false, "truncated after AMD64 machine");
    check(bytes.size() - 1, false, "short optional header");
    Store<DWORD>(bytes, pe, 0);
    check(bytes.size(), false, "bad NT signature");
    Store<DWORD>(bytes, pe, IMAGE_NT_SIGNATURE);
    Store<WORD>(bytes, 0, 0);
    check(bytes.size(), false, "bad DOS signature");
    Store<WORD>(bytes, 0, IMAGE_DOS_SIGNATURE);
    Store<LONG>(bytes, 0x3c, -1);
    check(bytes.size(), false, "negative PE offset");
    Store<LONG>(bytes, 0x3c, 0x7fffffff);
    check(bytes.size(), false, "PE offset outside file");
    Store<LONG>(bytes, 0x3c, pe);
    Store<WORD>(bytes, pe + 4, IMAGE_FILE_MACHINE_I386);
    Store<WORD>(bytes, pe + 20, sizeof(IMAGE_OPTIONAL_HEADER32));
    Store<WORD>(bytes, pe + 24, IMAGE_NT_OPTIONAL_HDR32_MAGIC);
    check(pe + sizeof(IMAGE_NT_HEADERS32), false, "x86");

    std::error_code ignored;
    std::filesystem::remove_all(fixtureRoot, ignored);
    return passed ? 0 : 1;
}
