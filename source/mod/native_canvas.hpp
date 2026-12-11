#pragma once
#include "hud_plane.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

namespace cogboxvr {

// Last position transform in the stock translated vertex shader. UV and
// material transforms sometimes follow it in the same constant bank.
inline int CanvasPositionRegister(uint64_t vs) {
    switch (vs) {
    case 0xf64e37ff1ec8b042: return 5;
    case 0x64e91a614738df85: return 0;
    case 0x3a48a5d20ac178a6: return 0; // Tac-Com and the G3/Judgment active-rounds overlay
    case 0x2353936a9bc318b7:
    case 0xe94ca7def9e09503:
    case 0x51b0fc3cb4c455a2:
    case 0xf6950281b2176c2e: return 6;
    default: return -1;
    }
}

using CanvasMatrix = std::array<std::array<float,4>,4>;

// Fingerprints of the retail Lancer Dot art, which contains only four tiny
// triangles at the center of a transparent 256x256 BC3 texture.
inline bool IsLancerDotData(const void* data,uint32_t bytes,bool tiledGuest) {
    if (!data || bytes!=65536) return false;
    const auto* p=static_cast<const uint8_t*>(data);
    const auto word=[&](size_t offset) {
        uint64_t value;
        std::memcpy(&value,p+offset,sizeof(value));
        return value;
    };
    if (tiledGuest) {
        if (word(0xc120)!=0x97c40f891e10f901ull || word(0x3e50)!=0x03cc27984e32f901ull) return false;
    } else if (word(0x8e00)!=0x600cc039827300faull || word(0x8230)!=0xc497890f101e01f9ull) return false;
    uint64_t hash=14695981039346656037ull;
    for (uint32_t i=0;i<bytes;++i) hash=(hash^p[i])*1099511628211ull;
    return hash==(tiledGuest?0xa62d27cbf3d1e9f0ull:0x6953cd100dfe45eaull);
}

enum class ReticleArt { Atlas, VerifiedDot, CompanionDot, WholeTile, HammerburstDot };

// The stock VS ends with the Xenos reciprocal/divided-coordinate conversion
// and then scale.xyz * clip.xyz + offset.xyz * clip.w. Preserve that viewport
// correction on the input to the HUD map and undo it on the outgoing rows.
struct CanvasCoordinates {
    CanvasMatrix nativeClip{};
    float sx{}, sy{}, ox{}, oy{}, depth{};
    bool canonicalizeFlags{};

    bool read(const uint8_t* matrixBytes, const uint32_t* system) {
        CanvasMatrix m;
        std::memcpy(m.data(),matrixBytes,sizeof(m));
        for (const auto& row : m)
            for (float value : row)
                if (!std::isfinite(value)) return false;
        sx=std::bit_cast<float>(system[4]); sy=std::bit_cast<float>(system[5]);
        ox=std::bit_cast<float>(system[8]); oy=std::bit_cast<float>(system[9]);
        const float sz=std::bit_cast<float>(system[6]), oz=std::bit_cast<float>(system[10]);
        if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(ox) || !std::isfinite(oy) ||
            !std::isfinite(sz) || !std::isfinite(oz) || std::abs(sx)<1e-8f || std::abs(sy)<1e-8f) return false;
        if (std::abs(sz)<1e-8f && (oz<0 || oz>1)) return false;
        depth=std::abs(sz)<1e-8f ? 0.f : (.5f-oz)/sz;
        const auto flags=system[0]&7u;
        canonicalizeFlags=flags!=1;
        float xyMultiplier=1.f;
        if ((flags&3u)!=1) {
            // A reciprocal or already-divided varying W would be nonlinear.
            // Known orthographic Canvas paths supply a constant input W.
            if (std::abs(m[0][3])+std::abs(m[1][3])+std::abs(m[2][3])>1e-6f ||
                std::abs(m[3][3])<1e-6f) return false;
            m[3][3]=(flags&1) ? m[3][3] : 1.f/m[3][3];
            if (flags&2) xyMultiplier=m[3][3];
        }
        for (int i=0;i<4;++i) {
            const float w=m[i][3];
            nativeClip[i]={sx*xyMultiplier*m[i][0]+ox*w,sy*xyMultiplier*m[i][1]+oy*w,0.f,w};
        }
        return true;
    }

    CanvasMatrix project(const HudPlaneMap& map) const {
        CanvasMatrix result{};
        for (int i=0;i<4;++i) {
            const auto& c=nativeClip[i];
            const auto coordinate=[&](int k) { return map.row[k][0]*c[0]+map.row[k][1]*c[1]+map.row[k][2]*c[3]; };
            const float w=coordinate(2);
            // HUD draws have no depth/stencil. Keep their vertices inside
            // the D3D near/far clip range at any head pose.
            result[i]={(coordinate(0)-ox*w)/sx,(coordinate(1)-oy*w)/sy,depth*w,w};
        }
        return result;
    }
};

// Only the two basic Canvas shaders use this exact vertex layout. Reticle
// artwork shares an atlas with other HUD elements. Check the submitted
// triangle positions instead of treating all those texture draws as sights.
class CanvasQuadCache {
    static constexpr uint32_t stride=48, maxVertices=32;
    struct Entry {
        uint32_t addr{}, bytes{};
        bool direct{};
        std::array<std::array<uint32_t,6>,maxVertices> vertices{};
    };
    std::array<Entry,4> entries_{};
    size_t next_{};
    uint64_t leftList_{},rightList_{};
public:
    void clear() { for (auto& entry : entries_) entry.bytes=0; }
    void forgetDirect() { for (auto& entry : entries_) if (entry.direct) entry.bytes=0; }
    void directLists(uint64_t left,uint64_t right) {
        if (left!=leftList_ || right!=rightList_) forgetDirect();
        leftList_=left; rightList_=right;
    }
    static bool smallUpload(uint32_t bytes) { return bytes>=3*stride && bytes<=maxVertices*stride; }
    void upload(bool direct,uint32_t addr,const void* src,uint32_t size) {
        for (auto& e : entries_) {
            if (e.bytes && e.direct==direct && uint64_t(addr)<uint64_t(e.addr)+e.bytes &&
                uint64_t(e.addr)<uint64_t(addr)+size) e.bytes=0;
        }
        if (!src || !smallUpload(size)) return;
        auto& e=entries_[next_++%entries_.size()]; e.addr=addr; e.bytes=size; e.direct=direct;
        const auto* data=static_cast<const uint8_t*>(src);
        for (uint32_t i=0;i<size/stride;++i) std::memcpy(e.vertices[i].data(),data+i*stride,24);
    }
    bool centered(const CanvasCoordinates& c,const uint32_t* system,uint32_t fetch0,uint32_t fetch1,
                  const uint32_t* indices,uint32_t count,ReticleArt art=ReticleArt::Atlas,float aspect=1.f) const {
        if (count<3 || count>96 || (fetch0&3)!=3) return false;
        const bool atlas=art==ReticleArt::Atlas;
        const bool direct=(fetch1&0x80000000u)!=0;
        // The t96 mirror wraps guest addresses to 512 MiB. The t97 direct
        // upload instead uses the full aligned D3D ring offset.
        const uint32_t addr=fetch0&(direct?~3u:0x1ffffffcu);
        for (const auto& e : entries_) {
            if (!e.bytes || e.direct!=direct || addr<e.addr || addr>=uint64_t(e.addr)+e.bytes ||
                (addr-e.addr)%stride) continue;
            float minX=2.f,maxX=-2.f,minY=2.f,maxY=-2.f;
            uint8_t uvCorners=0;
            bool allCorners=true;
            for (uint32_t i=0;i<count;++i) {
                uint32_t v=((indices?indices[i]:i)+system[1])&0xffffffu;
                v=std::min(std::max(v,system[20]),system[21]);
                if (uint64_t(v)*stride+(atlas?16:24)>((fetch1>>2)&0xffffffu)*4ull) return false;
                const uint64_t index=uint64_t((addr-e.addr)/stride)+v;
                if (index>=e.bytes/stride) return false;
                const auto& words=e.vertices[size_t(index)];
                const auto component=[&](int j) {
                    uint32_t value=words[j];
                    const unsigned endian=fetch1&3;
                    if (endian==1 || endian==2) value=((value&0xff00ffu)<<8)|((value>>8)&0xff00ffu);
                    if (endian>=2) value=(value<<16)|(value>>16);
                    return std::bit_cast<float>(value);
                };
                float x=0,y=0,w=0;
                for (int j=0;j<4;++j) {
                    const float value=component(j);
                    x+=value*c.nativeClip[j][0]; y+=value*c.nativeClip[j][1]; w+=value*c.nativeClip[j][3];
                }
                if (!std::isfinite(x) || !std::isfinite(y) || !(w>1e-6f)) return false;
                x/=w; y/=w;
                if (atlas && (std::abs(x)>.20f || std::abs(y)>.22f)) return false;
                if (!atlas) {
                    const float u=component(4), texV=component(5);
                    const bool right=std::abs(u-1.f)<.003f,bottom=std::abs(texV-1.f)<.003f;
                    allCorners=allCorners && (right || std::abs(u)<.003f) && (bottom || std::abs(texV)<.003f);
                    uvCorners|=uint8_t(1u<<((bottom?2:0)+(right?1:0)));
                }
                minX=std::min(minX,x); maxX=std::max(maxX,x); minY=std::min(minY,y); maxY=std::max(maxY,y);
            }
            if (atlas)
                return maxX>minX && maxY>minY && std::abs(minX+maxX)<.22f && std::abs(minY+maxY)<.22f;
            const float width=maxX-minX,height=maxY-minY;
            if (!allCorners || uvCorners!=15 || width<=0 || height<=0 ||
                std::abs(minX+maxX)>.025f || std::abs(minY+maxY)>.025f) return false;
            if (art==ReticleArt::HammerburstDot)
                return width<.065f && std::abs(width*aspect-height)<.10f*height;
            if (art==ReticleArt::WholeTile) {
                // Gears 2 can draw the full crosshair texture on one centred
                // square. The transparent quad can exceed the atlas bounds.
                return width<=.45f && std::abs(width*aspect-height)<.035f*height;
            }
            // When the tiled guest upload was split, the native 6-index
            // square must immediately follow the geometry-verified primary
            // and have the measured full-art footprint (20% of native width).
            return art==ReticleArt::VerifiedDot ||
                (width>.37f && width<.43f && std::abs(width*aspect-height)<.035f*height);
        }
        return false;
    }
};
}
