#include "image_subsystem.h"

#include "renderer_raii.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renderer {
namespace image_subsystem {
namespace {

constexpr std::size_t kMaximumReadBytes = 64U * 1024U;
constexpr std::size_t kOptionalMagicOffset = 0;
constexpr std::size_t kSubsystemOffset = 68;

bool ReadExact(HANDLE file, void* data, DWORD size) noexcept
{
    DWORD bytesRead = 0;
    return ReadFile(file, data, size, &bytesRead, nullptr) && bytesRead == size;
}

struct ImageHeader
{
    ImageSubsystem subsystem = ImageSubsystem::unavailable;
    bool x64 = false;
};

ImageHeader ReadImageHeader(const wchar_t* imagePath, std::size_t limit) noexcept
{
    if (imagePath == nullptr || *imagePath == L'\0')
        return {};

    try
    {
        renderer_raii::UniqueHandle input = renderer_raii::AdoptHandle(
            CreateFileW(
                imagePath, GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!input)
            return {};

        IMAGE_DOS_HEADER dos{};
        if (!ReadExact(input.get(), &dos, sizeof(dos)) ||
            dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew < static_cast<LONG>(sizeof(dos)))
            return {};

        LARGE_INTEGER peOffset{};
        peOffset.QuadPart = dos.e_lfanew;
        DWORD signature = 0;
        IMAGE_FILE_HEADER coff{};
        const std::size_t optionalOffset =
            static_cast<std::size_t>(dos.e_lfanew) + sizeof(signature) + sizeof(coff);
        if (optionalOffset > limit ||
            !SetFilePointerEx(input.get(), peOffset, nullptr, FILE_BEGIN) ||
            !ReadExact(input.get(), &signature, sizeof(signature)) ||
            signature != IMAGE_NT_SIGNATURE ||
            !ReadExact(input.get(), &coff, sizeof(coff)) ||
            coff.SizeOfOptionalHeader > limit - optionalOffset ||
            coff.SizeOfOptionalHeader < kSubsystemOffset + sizeof(WORD))
            return {};

        std::vector<unsigned char> bytes(coff.SizeOfOptionalHeader);
        if (!ReadExact(input.get(), bytes.data(), coff.SizeOfOptionalHeader))
            return {};

        WORD optionalMagic = 0;
        WORD subsystem = 0;
        std::memcpy(&optionalMagic, bytes.data() + kOptionalMagicOffset, sizeof(optionalMagic));
        std::memcpy(&subsystem, bytes.data() + kSubsystemOffset, sizeof(subsystem));
        if (optionalMagic != IMAGE_NT_OPTIONAL_HDR32_MAGIC &&
            optionalMagic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
            return {};
        const bool x64 = coff.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            optionalMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
            coff.SizeOfOptionalHeader >= sizeof(IMAGE_OPTIONAL_HEADER64);
        if (subsystem == 3)
            return {ImageSubsystem::console, x64};
        if (subsystem == 2)
            return {ImageSubsystem::gui, x64};
        return {ImageSubsystem::other, x64};
    }
    catch (...)
    {
        return {};
    }
}

} // namespace

ImageSubsystem Classify(const wchar_t* imagePath) noexcept
{
    return ReadImageHeader(imagePath, kMaximumReadBytes).subsystem;
}

bool IsX64PE(const wchar_t* imagePath) noexcept
{
    return ReadImageHeader(imagePath, SIZE_MAX).x64;
}

} // namespace image_subsystem
} // namespace renderer
