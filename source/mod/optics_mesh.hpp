#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

// Stock Gears 3 meshes COG_Sniper_Scope_Zoom and COG_ElephantGun_Scope_SM
// each contain an opaque barrel section and an additive lens. Sample their
// triangle topology without depending on winding, vertex base or shader cache.
inline bool IsScopeMesh(const uint32_t* indices, uint32_t count) {
    uint64_t expected{};
    switch (count) {
    case 10170: expected=0x18d855b400d54d7b; break;
    case 84: expected=0xe3b8f32e3274e53d; break;
    case 6168: expected=0xb6ed494aba7f4da4; break;
    case 300: expected=0xfa20901ef07f7457; break;
    default: return false;
    }
    if (!indices) return false;
    const uint32_t base=std::min({indices[0],indices[1],indices[2]});
    uint64_t fingerprint=14695981039346656037ull;
    for (unsigned i=0;i<12;++i) {
        const auto* triangle=indices+3*(i*(count/3-1)/11);
        std::array<uint32_t,3> face{triangle[0],triangle[1],triangle[2]};
        std::sort(face.begin(),face.end());
        for (uint32_t index : face) fingerprint=(fingerprint^(index-base))*1099511628211ull;
    }
    return fingerprint==expected;
}
