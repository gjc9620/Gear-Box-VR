#pragma once
#include "vr.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace cogboxvr {
inline bool HammerburstZoomProjection(const float vp[16]) {
    const float xx=vp[0]*vp[0]+vp[4]*vp[4]+vp[8]*vp[8];
    const float yy=vp[1]*vp[1]+vp[5]*vp[5]+vp[9]*vp[9];
    // Retail TU6's 25-degree first-person view, allowing the end of its blend.
    return xx>4.15f*4.15f && xx<4.75f*4.75f && yy>2.9f*xx && yy<3.4f*xx;
}
class HammerburstAimState {
    unsigned remaining_{},hipObservations_{};
    float hipFocal_{.7813f}, lastFocal_{};
public:
    bool active() const { return remaining_!=0; }
    // UE3 temporarily submits neither the shoulder crosshair nor the aligned
    // foreground gun while it interpolates between the two cameras. Continue
    // only a verified local weapon. A replacement reticle or scene cut drops
    // the evidence, and a stalled, unconfirmed camera times out.
    void next(bool scene,bool verified,bool otherReticle,float focal,float wideReference,bool heldAtHip=false) {
        if (!scene || otherReticle || !(focal>.15f && focal<4.8f)) { remaining_=hipObservations_=0; return; }
        hipObservations_=heldAtHip ? std::min(2u,hipObservations_+1) : 0;
        if (verified) {
            if (!remaining_) hipFocal_=wideReference>.15f ? wideReference : .7813f;
            remaining_=8;
        } else if (hipObservations_==2) {
            if (!remaining_) hipFocal_=focal;
            remaining_=8; // observe the held gun before the first targeting HUD draw
        } else if (remaining_) {
            if (focal<=hipFocal_+.002f) remaining_=std::min(remaining_-1,2u);
            else if (focal<lastFocal_-.003f) remaining_=8; // smooth release toward the known hip view
            else --remaining_;
        }
        lastFocal_=focal;
    }
    float releaseMargin(const float vp[16]) const {
        const float focal=std::sqrt(vp[0]*vp[0]+vp[4]*vp[4]+vp[8]*vp[8]);
        // The native camera may widen more quickly than the scene's visibility
        // updates. Retain up to one frame of the preceding narrower framing.
        return focal>0.f ? std::clamp(lastFocal_/focal,1.f,1.4f) : 1.f;
    }
    float blend(const float vp[16]) const {
        if (!remaining_) return 0;
        const float xx=vp[0]*vp[0]+vp[4]*vp[4]+vp[8]*vp[8];
        const float yy=vp[1]*vp[1]+vp[5]*vp[5]+vp[9]*vp[9];
        if (!(xx<4.8f*4.8f && yy>2.9f*xx && yy<3.4f*xx)) return 0;
        // During the long 25-to-104 degree release, keep the culled geometry
        // in view and return continuously to the usual FOV and camera advance.
        const float t=std::clamp((std::sqrt(xx)-hipFocal_)/(.5f*hipFocal_),0.f,1.f);
        return t*t*(3.f-2.f*t);
    }
};

inline bool HammerburstHeldAtHip(const float vp[16],const float object[16],float wideReference) {
    const float xx=vp[0]*vp[0]+vp[4]*vp[4]+vp[8]*vp[8];
    const float yy=vp[1]*vp[1]+vp[5]*vp[5]+vp[9]*vp[9];
    if (!(wideReference>.15f && std::abs(std::sqrt(xx)-wideReference)<.025f &&
          yy>2.9f*xx && yy<3.4f*xx && std::abs(object[15]-1.f)<.01f)) return false;
    // c7..c10 are the weapon component's three local axes and origin in
    // camera-relative world space. A holstered rifle uses the same triangles.
    const auto along=[&](int row,int col) {
        const float x=vp[col],y=vp[4+col],z=vp[8+col];
        return (object[4*row]*x+object[4*row+1]*y+object[4*row+2]*z)/std::sqrt(x*x+y*y+z*z);
    };
    const float side=std::abs(along(3,0)),up=along(3,1),forward=along(3,3);
    // Hanover captures gave (26.8,-49.5,163.1), and basis (-.89,.88,.99):
    // barrel forward, grip up, in the local character's low ready position.
    return side>9.f && side<52.f && up>-72.f && up<-30.f && forward>110.f && forward<220.f &&
           along(0,0)<-.66f && along(1,3)>.65f && along(2,1)>.8f;
}

// The four expanding crosshair marks for this weapon. Checking two BC3
// words before the full hash keeps nonmatching 256x256 uploads inexpensive.
inline bool HammerburstShoulderArt(const void* data,bool tiled) {
    if (!data) return false;
    const auto* bytes=static_cast<const uint8_t*>(data);
    const auto word=[&](size_t offset) { uint64_t v; std::memcpy(&v,bytes+offset,sizeof(v)); return v; };
    if (tiled) {
        if (word(0x6060)!=0x0227244d49f21800ull || word(0x9f20)!=0x900100040024fdb3ull) return false;
    } else if (word(0x28b0)!=0x3a03a03e0273089full || word(0xd740)!=0x5390f10ef0ef14d9ull) return false;
    uint64_t hash=14695981039346656037ull;
    for (size_t i=0;i<65536;++i) hash=(hash^bytes[i])*1099511628211ull;
    return hash==(tiled ? 0x4cdb3abc3f00127bull : 0x0de4d816c9d79637ull);
}

inline bool HammerburstOwnerSight(const float vp[16],const float origin[4]) {
    if (!HammerburstZoomProjection(vp) || std::abs(origin[3]-1.f)>.01f) return false;
    const auto axis=[&](int c) {
        const float x=vp[c],y=vp[c+4],z=vp[c+8];
        return (x*origin[0]+y*origin[1]+z*origin[2])/std::sqrt(x*x+y*y+z*z);
    };
    // R3 creates a foreground copy of the weapon at ScopeOffset=(66,0,-24),
    // with the component translated by (-50,0,0). Its forward offset blends
    // from -23 to +16 game units. Ordinary shoulder and remote guns have
    // independent origins (the captured shoulder gun was at -21,-32,+81).
    return std::abs(axis(0))<1.5f && std::abs(axis(1)+24.5f)<2.f &&
           axis(3)>-26.f && axis(3)<19.f;
}

// Fit both eye frusta inside the source camera's visible geometry.
// Apply this angular scale to the scene before the physical eye pose so a
// metre of depth still has a metre's binocular disparity in the headset.
inline float HammerburstZoomScale(const float vp[16],const VrEye (&eyes)[2]) {
    const float sx=std::sqrt(vp[0]*vp[0]+vp[4]*vp[4]+vp[8]*vp[8]);
    const float sy=std::sqrt(vp[1]*vp[1]+vp[5]*vp[5]+vp[9]*vp[9]);
    float scale=1.f;
    for (const auto& eye:eyes) {
        const auto& f=eye.fov;
        scale=std::max({scale,-sx*std::tan(f.angleLeft),sx*std::tan(f.angleRight),
                        -sy*std::tan(f.angleDown),sy*std::tan(f.angleUp)});
    }
    // Leave a small fixed margin at the edges. Turning the head rotates the
    // image through the tracked pose and must never change its magnification.
    return scale*1.08f;
}
}
