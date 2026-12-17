#pragma once

#include "CornerSettings.h"
#include "GlassSettings.h"
#include "Settings.h"
#include <array>
#include <cstdint>
#include <string>
#include <type_traits>
#include <windows.h>

namespace glass {

inline constexpr CLSID TapClsid = {
    0x1575369e, 0x7cb2, 0x4c96, {0xa1, 0x33, 0xe2, 0x9e, 0x64, 0xe8, 0x9b, 0x7d}};
inline constexpr std::uint32_t ProtocolMagic = 0x47444B31;
inline constexpr std::uint32_t ProtocolVersion = 82;

enum class Command : std::uint32_t { Enable = 1, Disable, Status, Dump, Observe };
inline constexpr std::uint32_t ShellGlass = 1;
inline constexpr std::uint32_t DockEffect = 2;
inline constexpr std::uint32_t NotificationAboveTaskbar = 4;
inline constexpr std::uint32_t DockCrystalGlass = 8;
inline constexpr std::uint32_t EffectFlags =
    ShellGlass | DockEffect | NotificationAboveTaskbar | DockCrystalGlass;

struct Request {
    std::uint32_t magic = ProtocolMagic;
    std::uint32_t version = ProtocolVersion;
    Command command = Command::Status;
    std::uint32_t flags = EffectFlags;
    Settings settings;
    SurfaceSettings glass;
    CornerSettings corners;
    std::uint64_t operation = 0;
    std::uint64_t parent = 0;
};

struct Response {
    std::uint32_t magic = ProtocolMagic;
    HRESULT result = S_OK;
    std::uint32_t enabled = 0;
    std::uint32_t taskbars = 0;
    std::uint32_t styledElements = 0;
    std::uint32_t failures = 0;
    std::uint32_t elements = 0;
    std::uint32_t created = 0;
    std::uint32_t removed = 0;
    std::uint32_t watching = 0;
    std::array<BYTE, 32> moduleDigest{};
};

static_assert(std::is_trivially_copyable_v<Request>);
static_assert(sizeof(Request) == 200 && sizeof(Response) == 72);

inline std::wstring PipeName(DWORD processId) {
    return L"\\\\.\\pipe\\GlassDockbar.v" + std::to_wstring(ProtocolVersion) + L"." +
           std::to_wstring(processId);
}

}
