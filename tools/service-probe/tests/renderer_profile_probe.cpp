#include "../../../preview-helper/include/legacy_control_center.h"

#include <Windows.h>

#include <cwchar>

namespace {

// The substituting profile maps Arial to Courier New, and only Courier New has a
// fixed pitch. Face names cannot tell the two apart: the renderer reports the
// requested name for a substituted font.
bool HasFixedPitch(const wchar_t* family)
{
    LOGFONTW request{};
    request.lfHeight = -16;
    request.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(request.lfFaceName, family);
    HDC const dc = CreateCompatibleDC(nullptr);
    HFONT const font = CreateFontIndirectW(&request);
    HGDIOBJ const previous = SelectObject(dc, font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, previous);
    DeleteObject(font);
    DeleteDC(dc);
    // Despite its name, the bit is clear for a fixed pitch.
    return (metrics.tmPitchAndFamily & TMPF_FIXED_PITCH) == 0;
}

bool ArialIsSubstituted()
{
    return HasFixedPitch(L"Arial");
}

HMODULE Load(const wchar_t* path)
{
    return LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

// Two cores share the process. Only the named owner may render, whichever of
// them arrives first and whatever the other one's profile asks for.
int ProveOwnership(const wchar_t* ownerPath, const wchar_t* yieldingPath,
    const wchar_t* substitutingProfile, bool ownerFirst)
{
    if (ArialIsSubstituted())
        return 10;
    SetEnvironmentVariableW(L"MACTYPE_RENDERER_OWNER", ownerPath);
    HMODULE const first = Load(ownerFirst ? ownerPath : yieldingPath);
    HMODULE const second = Load(ownerFirst ? yieldingPath : ownerPath);
    HMODULE const owner = ownerFirst ? first : second;
    if (first == nullptr || second == nullptr || first == second)
        return 11;
    if (ArialIsSubstituted())
        return 12;

    auto const create = reinterpret_cast<mactype::CreateControlCenter>(
        GetProcAddress(owner, "CreateControlCenter"));
    if (create == nullptr)
        return 13;
    mactype::IControlCenter* controlCenter = nullptr;
    create(&controlCenter);
    if (controlCenter == nullptr)
        return 14;
    controlCenter->LoadSetting(substitutingProfile);
    if (!ArialIsSubstituted())
        return 15;
    controlCenter->EnableRender(FALSE);
    if (ArialIsSubstituted())
        return 16;
    controlCenter->EnableRender(TRUE);
    return ArialIsSubstituted() ? 0 : 17;
}

// Without a named owner both cores hook font creation, as a renderer that
// predates the owner rule does next to a newer one. A family that is not
// installed makes each core create a font of its own to learn what GDI picks.
int ProveCoexistence(const wchar_t* firstPath, const wchar_t* secondPath)
{
    HMODULE const first = Load(firstPath);
    HMODULE const second = Load(secondPath);
    if (first == nullptr || second == nullptr || first == second)
        return 20;
    HasFixedPitch(L"MacType Missing Family");
    return ArialIsSubstituted() ? 0 : 21;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    if (argc == 5) {
        bool const ownerFirst = std::wcscmp(argv[2], L"owner-first") == 0;
        if (!ownerFirst && std::wcscmp(argv[2], L"owner-last") != 0)
            return 64;
        return ProveOwnership(argv[1], argv[3], argv[4], ownerFirst);
    }
    if (argc == 4 && std::wcscmp(argv[2], L"both") == 0)
        return ProveCoexistence(argv[1], argv[3]);
    if (argc != 3 ||
        (std::wcscmp(argv[2], L"load") != 0 &&
         std::wcscmp(argv[2], L"reject") != 0)) {
        return 64;
    }

    bool const loaded = Load(argv[1]) != nullptr;
    bool const expectLoad = std::wcscmp(argv[2], L"load") == 0;
    // Process termination owns successful-test cleanup. Calling FreeLibrary
    // here would race the renderer's deliberately asynchronous startup probe.
    return loaded == expectLoad ? 0 : (loaded ? 2 : 3);
}
