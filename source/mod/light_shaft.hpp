#pragma once
#include "shadow_receiver.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace cogboxvr {
enum class LightShaftPass : uint8_t { None, Extract, Blur, Composite };
inline LightShaftPass DirectionalLightShaft(uint64_t vs,uint64_t ps) {
    if (vs==0x8E485B68E28012F8ull && (ps==0xB6D1B65A750F848Full || ps==0x9EF4122E9CB31D8Dull))
        return LightShaftPass::Extract;
    if (vs==0x9370847CBEF07C60ull && (ps==0x4406A4BEB8989EF4ull || ps==0x511CFA6D3B45E7AFull))
        return LightShaftPass::Blur;
    if (vs==0xD56D5744D53B1E72ull && (ps==0xF41A9686BD9221ADull || ps==0x91FCBD6EF73E47C8ull))
        return LightShaftPass::Composite;
    return LightShaftPass::None;
}

// The game stores the directional source in aspect-scaled UV of the guarded
// quarter-resolution buffer. The final VS explicitly maps clip XY to this
// texture. In the two earlier passes c3.zw clamp to (extent-3)/extent: one
// guard texel at each end and an inclusive final texel instead of the edge.
inline bool LightShaftScreen(LightShaftPass pass,const float* vs,const float* ps,
                             std::array<float,4>& screen) {
    float sx,sy,bx,by;
    if (pass==LightShaftPass::Composite) {
        sx=vs[24]; sy=vs[25]; bx=vs[27]; by=vs[26];
    } else {
        const float iw=(1.f-ps[14])/3.f,ih=(1.f-ps[15])/3.f;
        if (std::abs(ps[12])>.0001f || std::abs(ps[13])>.0001f ||
            !(iw>0 && iw<.03f && ih>0 && ih<.03f)) return false;
        sx=.5f-iw; sy=ih-.5f; bx=.5f-iw*.5f; by=.5f-ih*.5f;
    }
    const float* scale=ps+(pass==LightShaftPass::Composite?3:4)*4+2;
    screen={sx*scale[0],sy*scale[1],bx*scale[0],by*scale[1]};
    return screen[0]>.1f && screen[0]<2 && screen[1]<-.05f && screen[1]>-2 &&
           std::isfinite(screen[2]) && std::isfinite(screen[3]);
}

inline float LightShaftExtent(const float* source,const std::array<float,4>& screen) {
    return std::max(std::abs((source[0]-screen[2])/screen[0]),
                    std::abs((source[1]-screen[3])/screen[1]));
}

inline float LightShaftSupport(float extent,float start,float end) {
    const float t=std::clamp((end-extent)/(end-start),0.f,1.f);
    return t*t*(3.f-2.f*t);
}

// The matched composite blends its emitted RGB with the destination
// multiplied by its output alpha. c8.x cubed interpolates that alpha
// toward one. Scale both parts of the contribution to keep the underlying
// scene unchanged at zero weight.
inline bool ScaleLightShaftComposite(float* ps,float weight) {
    const float alphaMix=ps[32];
    if (!(alphaMix>=0.f && alphaMix<=1.f) || !std::isfinite(ps[0])) return false;
    ps[0]*=weight;
    ps[32]=std::cbrt(1.f-weight*(1.f-alphaMix*alphaMix*alphaMix));
    return true;
}

inline bool ProjectLightShaft(float* center,const std::array<float,4>& s,const float* guest,const float* eye) {
    using namespace DirectX;
    if (!std::isfinite(center[0]) || !std::isfinite(center[1])) return false;
    if (!std::memcmp(guest,eye,16*sizeof(float))) return true;
    XMVECTOR det;
    const auto inv=XMMatrixInverse(&det,ReceiverCoordinates(guest));
    if (!(std::abs(XMVectorGetX(det))>1e-8f)) return false;
    const auto ray=XMVectorSet((center[0]-s[2])/s[0],(center[1]-s[3])/s[1],1,0);
    XMFLOAT4 clip;
    XMStoreFloat4(&clip,XMVector4Transform(XMVector4Transform(ray,inv),ReceiverCoordinates(eye)));
    if (!std::isfinite(clip.x) || !std::isfinite(clip.y) || !std::isfinite(clip.z)) return false;
    // A sun behind the eye has no forward-image intersection. Keep its radial
    // centre beyond the viewport instead of wrapping it through the centre.
    const float w=std::max(clip.z,.0001f);
    if (clip.z<=0 && std::abs(clip.x)+std::abs(clip.y)<.001f) clip.x=1.f;
    center[0]=s[2]+s[0]*std::clamp(clip.x/w,-1000.f,1000.f);
    center[1]=s[3]+s[1]*std::clamp(clip.y/w,-1000.f,1000.f);
    return std::isfinite(center[0]) && std::isfinite(center[1]);
}
}
