#include "vr_resolution.hpp"
#include <cstdio>

int main() {
    using namespace cogboxvr;
    const std::filesystem::path profile = L"C:/Example VR";
    for (const auto* game : {L"Gears2/port-tu6/gow2.exe", L"Gears3/port-tu6/gow3.exe", L"Judgment/PORT/GowJ.exe"})
        if (VrProfileForExecutable(profile/game) != profile/L"CogBoxVR.ini") return 10;
    if (VrProfileForExecutable(profile/L"port/transition_probe.exe") != profile/L"port/CogBoxVR.ini") return 11;
    if (ParseProfileNumber(" 0.5 ; lighter ", renderScale) != .5 ||
        ParseProfileNumber("0.75", renderScale) != .75 || ParseProfileNumber("1.25", renderScale) != 1.25) return 1;
    for (const char* invalid : {"", "0", "-1", "nan", "inf", "0,5", "50%", "2junk", "1e999"})
        if (ParseProfileNumber(invalid, renderScale) != 1.0) return 2;
    auto atHalf = ScaleEye(2064, 2208, .5, 8192, 8192);
    if (atHalf.width != 1032 || atHalf.height != 1104) return 3;
    auto limited = ScaleEye(2000, 3000, 10.0, 5000, 4500);
    if (limited.width != 3000 || limited.height != 4500) return 4;
    auto odd = ScaleEye(2001, 2203, .5, 8192, 8192);
    if (odd.width != 1001 || odd.height != 1102) return 5;
    for (const char* invalid : {"", "-1", "nan", "inf", "1,2", "2junk"})
        if (ParseProfileNumber(invalid, panelDistance) != 1.35 ||
            ParseProfileNumber(invalid, gameCameraForward) != .45) return 6;
    if (ParseProfileNumber("0", panelDistance) != 1.35 || ParseProfileNumber("5.01", panelDistance) != 1.35 ||
        ParseProfileNumber("0 ; native camera", gameCameraForward) != 0 ||
        ParseProfileNumber("1.01", gameCameraForward) != .45) return 7;
    if (ParseProfileNumber("2.0 # legacy screen", panelDistance) != 2.0 ||
        ParseProfileNumber("0.5", panelDistance) != .5 || ParseProfileNumber("5", panelDistance) != 5 ||
        ParseProfileNumber("1", gameCameraForward) != 1 || ParseProfileNumber("0.25", gameCameraForward) != .25) return 8;
    if (ParseProfileNumber("0.35", hudScale) != .35 ||
        ParseProfileNumber("1 ; original size", hudScale) != 1 ||
        ParseProfileNumber("0.5", hudScale) != .5) return 9;
    for (const char* invalid : {"", "nan", "0.3499", "1.01", "bad"})
        if (ParseProfileNumber(invalid, hudScale) != .70) return 10;
    std::puts("resolution, view-distance and HUD settings passed");
}
