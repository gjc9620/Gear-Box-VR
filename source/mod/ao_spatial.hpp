#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace cogboxvr {

inline bool IsAoSpatialShader(uint64_t vs,uint64_t ps) {
    return vs==0x4C415E911BB8A65Cull &&
           (ps==0xC387502BA72722AEull || ps==0xF2F4AC99F09DAB6Eull);
}

// Gears 3's raw AO draw uses a fullscreen triangle list. The VS reconstructs
// a view ray from NDC with c6..8. The PS multiplies it by linear scene depth,
// adds the game's view-space kernel, then projects each sample into the depth
// image with c4.xy/depth + c7.zw. Change both sides of that projection.
inline bool CorrectSpatialAo(float* vs,size_t vsBytes,float* ps,size_t psBytes,const float eyeVP[16]) {
    if (!vs || !ps || !eyeVP || vsBytes<9*16 || psBytes<8*16) return false;
    const auto dot=[&](int a,int b) {
        return double(eyeVP[a])*eyeVP[b]+double(eyeVP[4+a])*eyeVP[4+b]+double(eyeVP[8+a])*eyeVP[8+b];
    };
    // W is linear eye depth. Its contribution to clip X/Y locates the optical
    // center, independently of world orientation, IPD and camera translation.
    const double ww=dot(3,3);
    if (!(ww>.98 && ww<1.02)) return false;
    const double cx=dot(0,3)/ww, cy=dot(1,3)/ww;
    const double xx=dot(0,0)/ww-cx*cx, yy=dot(1,1)/ww-cy*cy;
    const double xy=dot(0,1)/ww-cx*cy;
    if (!(xx>1.e-6 && yy>1.e-6 && std::abs(xy)<.001*std::sqrt(xx*yy))) return false;
    // A skewed zoom projection cannot be represented by these two independent
    // scale factors. The checks above leave the native draw intact in that case.
    const float sx=float(std::sqrt(xx)), sy=float(std::sqrt(yy));
    const float rayX=1.f/sx, rayY=1.f/sy;
    const float originX=float(-cx/sx), originY=float(-cy/sy);
    const float* rx=vs+6*4;
    const float* ry=vs+7*4;
    float* origin=vs+8*4;
    float* scale=ps+4*4;
    float* offset=ps+7*4;
    if (!(rx[0]>0 && ry[1]>0 && std::abs(rx[1])+std::abs(rx[2])<.002f &&
          std::abs(ry[0])+std::abs(ry[2])<.002f && std::abs(origin[2]-1.f)<.002f &&
          scale[0]>0 && scale[1]<0)) return false;
    // Preserve the guest mapping from NDC to the texture rectangle, including
    // its measured half-texel offset. A zero-radius tap must remain on the
    // identical texel even when the headset has an asymmetric frustum.
    const float fx=scale[0]*rx[0]*sx, fy=scale[1]*ry[1]*sy;
    const float u=offset[2]+scale[0]*origin[0]-fx*originX;
    const float v=offset[3]+scale[1]*origin[1]-fy*originY;
    if (!(std::isfinite(fx) && std::isfinite(fy) && std::isfinite(u) && std::isfinite(v))) return false;
    vs[6*4]=rayX; vs[7*4+1]=rayY;
    origin[0]=originX; origin[1]=originY;
    scale[0]=fx; scale[1]=fy; offset[2]=u; offset[3]=v;
    return true;
}
}
