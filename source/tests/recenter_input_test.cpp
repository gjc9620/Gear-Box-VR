#include "recenter_input.hpp"

#include <cstdio>

int main() {
    cogboxvr::RecenterChord chord;
    if (chord.Update(false, false, false)) return 1;
    if (!chord.Update(false, true, false)) return 2;
    if (chord.Update(false, true, false)) return 3;
    if (!chord.Update(false, true, true)) return 4;
    if (chord.Update(false, true, true)) return 5;
    if (chord.Update(false, false, true)) return 6;
    if (!chord.Update(false, true, true)) return 7;
    if (chord.Update(false, std::nullopt, std::nullopt)) return 8;
    if (chord.Update(false, true, true)) return 9;
    if (chord.Update(false, false, false)) return 10;
    if (!chord.Update(false, false, true)) return 11;
    if (!chord.Update(true, false, true)) return 12;
    if (chord.Update(true, false, true)) return 13;
    if (chord.Update(false, false, false)) return 14;
    if (!chord.Update(true, false, false)) return 15;
    std::puts("Recenter chords fire once per press, require release after regaining focus, and retain F8");
}
