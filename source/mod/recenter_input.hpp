#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace cogboxvr {

class RecenterChord {
public:
    bool Update(bool f8, std::optional<bool> keyboard, std::optional<bool> sticks) {
        bool pressed = NewlyPressed(f8, f8_);
        pressed |= NewlyPressed(keyboard, keyboard_);
        pressed |= NewlyPressed(sticks, sticks_);
        return pressed;
    }

private:
    static bool NewlyPressed(std::optional<bool> down, std::optional<bool>& previous) {
        // A newly focused source must first observe release before it can fire.
        const bool pressed = down == true && previous == false;
        previous = down;
        return pressed;
    }

    std::optional<bool> f8_{false};
    std::optional<bool> keyboard_, sticks_;
};

class RecenterInput {
public:
    bool Poll(bool xrFocused);

private:
    bool XInputChordDown();

    RecenterChord chord_;
    std::array<std::uint64_t, 4> nextXInputCheck_{};
};

}
