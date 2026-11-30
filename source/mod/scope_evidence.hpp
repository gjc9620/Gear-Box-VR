#pragma once
#include <cstdint>

// A narrow cutscene camera can share the exact same projection as an optic.
// Recognize the original sight, including the mesh sections on Gears 3.
inline bool ScopeOverlayProgram(uint64_t vs, uint64_t ps, bool additive, bool depthOrStencil) {
    return additive && !depthOrStencil &&
           ((vs==0x64e91a614738df85 && ps==0x4ac7db891575477d) ||
            (vs==0x3a48a5d20ac178a6 && ps==0xe5f53de0d1c09a98));
}
inline bool ScopeOverlaySize(uint32_t width, uint32_t height) {
    return width==height && width>=128 && (width & (width-1))==0;
}

class ScopeEvidence {
    bool previous_{}, current_{};
public:
    void record() { current_=true; }
    bool allowNativeSource() const { return previous_; }
    bool presentOptic(bool nativeSource) const { return nativeSource && current_; }
    void nextFrame() { previous_=current_; current_=false; }
};
