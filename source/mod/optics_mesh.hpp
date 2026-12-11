#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

// Stock Gears 3 meshes COG_Sniper_Scope_Zoom and COG_ElephantGun_Scope_SM
// each contain an opaque barrel section and an additive lens. Sample their
// triangle topology without depending on winding, vertex base or shader cache.
enum class SightMesh : uint8_t { None, Scope, Hammerburst };
inline SightMesh IdentifySightMesh(const uint32_t* indices, uint32_t count,bool gears3=true) {
    uint64_t expected{};
    auto kind=SightMesh::Scope;
    switch (count) {
    case 10170: expected=0x18d855b400d54d7b; break;
    case 84: expected=0xe3b8f32e3274e53d; break;
    case 6168: expected=0xb6ed494aba7f4da4; break;
    case 300: expected=0xfa20901ef07f7457; break;
    // GearGame.xxx, Locust_Hammerburst.Locust_Hammerburst, all three LODs.
    // The shoulder weapon and first-person iron sight use the same mesh.
    case 13416: expected=0x5e996cd4e07383bc; kind=SightMesh::Hammerburst; break;
    case 5928: expected=0x0e6892eda1de00d6; kind=SightMesh::Hammerburst; break;
    case 2247: expected=0x4ed6315820c16aa5; kind=SightMesh::Hammerburst; break;
    default: return SightMesh::None;
    }
    if (!indices || (kind==SightMesh::Hammerburst && !gears3)) return SightMesh::None;
    const uint32_t base=std::min({indices[0],indices[1],indices[2]});
    uint64_t fingerprint=14695981039346656037ull;
    for (unsigned i=0;i<12;++i) {
        const auto* triangle=indices+3*(i*(count/3-1)/11);
        std::array<uint32_t,3> face{triangle[0],triangle[1],triangle[2]};
        std::sort(face.begin(),face.end());
        for (uint32_t index : face) fingerprint=(fingerprint^(index-base))*1099511628211ull;
    }
    return fingerprint==expected ? kind : SightMesh::None;
}
inline bool IsScopeMesh(const uint32_t* indices,uint32_t count) {
    return IdentifySightMesh(indices,count,false)==SightMesh::Scope;
}
