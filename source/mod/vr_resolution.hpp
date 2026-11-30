#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string_view>

namespace cogboxvr {
struct EyeSize { uint32_t width{}, height{}; };

struct NumericSetting {
    const wchar_t* key;
    double fallback, minimum, maximum;
};
inline constexpr NumericSetting renderScale{L"RenderScale", 1.0, std::numeric_limits<double>::denorm_min(),
                                            std::numeric_limits<double>::max()};
inline constexpr NumericSetting panelDistance{L"PanelDistanceMeters", 1.35, 0.5, 5.0};
inline constexpr NumericSetting gameCameraForward{L"GameCameraForwardMeters", 0.45, 0.0, 1.0};
inline constexpr NumericSetting hudScale{L"HUDScale", 0.70, 0.35, 1.0};

inline double ParseProfileNumber(std::string_view value, const NumericSetting& setting) {
    value = value.substr(0, value.find_first_of(";#"));
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == value.npos) return setting.fallback;
    value = value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
    double number{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() &&
           std::isfinite(number) && number >= setting.minimum && number <= setting.maximum
           ? number : setting.fallback;
}

inline std::filesystem::path VrProfileForExecutable(const std::filesystem::path& exe) {
    auto folder = exe.parent_path();
    const auto port = folder.filename();
    if (_wcsicmp(port.c_str(), L"port-tu6") == 0 ||
        (_wcsicmp(port.c_str(), L"port") == 0 && _wcsicmp(exe.filename().c_str(), L"gowj.exe") == 0))
        folder = folder.parent_path().parent_path();
    return folder / L"CogBoxVR.ini";
}

inline std::filesystem::path VrProfilePath() {
    std::array<wchar_t, 32768> filename{};
    const DWORD length = GetModuleFileNameW(nullptr, filename.data(), DWORD(filename.size()));
    if (!length || length >= filename.size()) return {};
    return VrProfileForExecutable(filename.data());
}

inline double ReadProfileNumber(const std::filesystem::path& ini, const NumericSetting& setting) {
    if (ini.empty()) return setting.fallback;
    wchar_t value[128]{};
    const auto count = GetPrivateProfileStringW(L"VR", setting.key, L"", value, 128, ini.c_str());
    if (count == 127) return setting.fallback;
    char ascii[128]{};
    for (DWORD i = 0; i < count; ++i) {
        if (value[i] > 127) return setting.fallback;
        ascii[i] = char(value[i]);
    }
    return ParseProfileNumber({ascii, count}, setting);
}

inline double ReadResolutionScale() {
    return ReadProfileNumber(VrProfilePath(), renderScale);
}

inline EyeSize ScaleEye(uint32_t width, uint32_t height, double scale,
                        uint32_t maxWidth, uint32_t maxHeight) {
    if (!width || !height || !maxWidth || !maxHeight) return {};
    if (!std::isfinite(scale) || scale <= 0.0) scale = 1.0;
    const double effective = (std::min)({scale, double(maxWidth)/width, double(maxHeight)/height});
    return {uint32_t((std::max)(1.0, std::round(width * effective))),
            uint32_t((std::max)(1.0, std::round(height * effective)))};
}
}
