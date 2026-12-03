#include "recenter_input.hpp"

#include <windows.h>
#include <xinput.h>

namespace cogboxvr {
namespace {

bool KeyDown(int key) {
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

bool GameHasForeground() {
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId();
}

// Borrow only pads already opened by the game. This works with the bundled
// SDL3 runtime without initializing another input backend or pumping events.
bool SdlChordDown() {
    const auto module = GetModuleHandleW(L"SDL3.dll");
    if (!module) return false;

    struct Gamepad;
    using JoystickId = std::uint32_t;
    enum Button { LeftStick = 7, RightStick = 8 }; // SDL_GamepadButton
    struct Api {
        JoystickId* (*list)(int*);
        Gamepad* (*get)(JoystickId);
        bool (*down)(Gamepad*, Button);
        void (*free)(void*);
        void (*lock)();
        void (*unlock)();
    };
    static const Api api{
        reinterpret_cast<decltype(Api::list)>(GetProcAddress(module, "SDL_GetGamepads")),
        reinterpret_cast<decltype(Api::get)>(GetProcAddress(module, "SDL_GetGamepadFromID")),
        reinterpret_cast<decltype(Api::down)>(GetProcAddress(module, "SDL_GetGamepadButton")),
        reinterpret_cast<decltype(Api::free)>(GetProcAddress(module, "SDL_free")),
        reinterpret_cast<decltype(Api::lock)>(GetProcAddress(module, "SDL_LockJoysticks")),
        reinterpret_cast<decltype(Api::unlock)>(GetProcAddress(module, "SDL_UnlockJoysticks")),
    };
    if (!api.list || !api.get || !api.down || !api.free || !api.lock || !api.unlock) return false;

    // Keep the borrowed handle alive from lookup through the last button read.
    api.lock();
    int count = 0;
    auto* ids = api.list(&count);
    bool pressed = false;
    for (int i = 0; ids && i < count && !pressed; ++i) {
        if (auto* pad = api.get(ids[i]))
            pressed = api.down(pad, LeftStick) && api.down(pad, RightStick);
    }
    api.free(ids);
    api.unlock();
    return pressed;
}

}

bool RecenterInput::XInputChordDown() {
    static_assert(XUSER_MAX_COUNT == std::tuple_size_v<decltype(nextXInputCheck_)>);
    constexpr WORD sticks = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    const auto now = GetTickCount64();
    for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
        if (now < nextXInputCheck_[slot]) continue;
        XINPUT_STATE state{};
        if (XInputGetState(slot, &state) != ERROR_SUCCESS) {
            nextXInputCheck_[slot] = now + 1000;
            continue;
        }
        if ((state.Gamepad.wButtons & sticks) == sticks) return true;
    }
    return false;
}

bool RecenterInput::Poll(bool xrFocused) {
    // The non-input QA desktop uses scripted guest controls and private poses.
    static const bool privateQa = GetEnvironmentVariableW(L"COGBOX_QA_SIM_DATA", nullptr, 0) != 0;
    if (privateQa) return false;

    const bool foreground = GameHasForeground();
    std::optional<bool> keyboard, sticks;
    if (foreground) keyboard = KeyDown('Q') && KeyDown('E');
    if (foreground || xrFocused) sticks = SdlChordDown() || XInputChordDown();
    return chord_.Update(KeyDown(VK_F8), keyboard, sticks);
}

}
