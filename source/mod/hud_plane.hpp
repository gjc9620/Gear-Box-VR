#pragma once
#include "vr.hpp"
#include <xenos/renderer/gpu.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace cogboxvr {

// Transforms native homogeneous clip (x,y,w) to eye clip (x,y,w).
// The plane's axes follow the original game camera. The XR pose is only the observer.
struct HudPlaneMap {
    float row[3][3]{};
};

inline HudPlaneMap ProjectHudPlane(const VrEye& eye,float halfWidth,float halfHeight,float depthMeters,bool aimRay) {
    const auto& q = eye.pose.orientation;
    const auto& f = eye.fov;
    const float l = std::tan(f.angleLeft), r = std::tan(f.angleRight);
    const float b = std::tan(f.angleDown), t = std::tan(f.angleUp);
    HudPlaneMap map{};
    if (!(depthMeters > 0 && halfWidth > 0 && halfHeight > 0 && r > l && t > b)) return map;
    const auto& p = eye.pose.position;
    // GameCameraEye includes the third-person dolly. The same dolly applies to
    // the UI plane and cancels out here. Tracked translations, including IPD,
    // remain. A weapon's aiming direction has no target-distance information.
    const float px = aimRay ? 0.f : p.x;
    const float py = aimRay ? 0.f : p.y;
    const float pz = aimRay ? 0.f : p.z + eye.forwardMeters;
    for (int col = 0; col < 3; ++col) {
        const float x = col == 0 ? halfWidth : col == 2 ? -px : 0.f;
        const float y = col == 1 ? halfHeight : col == 2 ? -py : 0.f;
        const float z = col == 2 ? -depthMeters-pz : 0.f;
        // Inverse eye rotation takes a game-camera-relative point to eye space.
        const float ex = (1-2*(q.y*q.y+q.z*q.z))*x + 2*(q.x*q.y+q.w*q.z)*y + 2*(q.x*q.z-q.w*q.y)*z;
        const float ey = 2*(q.x*q.y-q.w*q.z)*x + (1-2*(q.x*q.x+q.z*q.z))*y + 2*(q.y*q.z+q.w*q.x)*z;
        const float ew = -(2*(q.x*q.z+q.w*q.y)*x + 2*(q.y*q.z-q.w*q.x)*y + (1-2*(q.x*q.x+q.y*q.y))*z);
        map.row[0][col] = (2*ex-(r+l)*ew)/(r-l);
        map.row[1][col] = (2*ey-(t+b)*ew)/(t-b);
        map.row[2][col] = ew;
    }
    return map;
}

inline HudPlaneMap MakeHudPlaneMap(const VrEye& eye,float scale,float depthMeters,bool aimRay,float aspect) {
    if (!(aspect>0)) return {};
    // The default HUD spans about +/-22 degrees horizontally and +/-13 vertically.
    const float halfWidth=depthMeters*scale*.5773502692f;
    return ProjectHudPlane(eye,halfWidth,halfWidth/aspect,depthMeters,aimRay);
}

inline HudPlaneMap TacComDirectionMap(const VrEye& eye,float horizontalDegrees,float verticalDegrees) {
    // TU6 provides orthographic Canvas coordinates, with no target distance.
    // Reconstruct the original game-camera ray from its current perspective
    // FOV. HUDScale, the third-person dolly and IPD must not shift that bearing.
    if (!(horizontalDegrees>0 && horizontalDegrees<180 && verticalDegrees>0 && verticalDegrees<180)) return {};
    constexpr float halfRadians=0.00872664626f;
    return ProjectHudPlane(eye,std::tan(horizontalDegrees*halfRadians),std::tan(verticalDegrees*halfRadians),1.f,true);
}

inline xenos::renderer::gpu::Rect HudPlaneClip(const HudPlaneMap& map,
        const xenos::renderer::gpu::Viewport& viewport, const xenos::renderer::gpu::Rect& clip) {
    const auto& v = viewport;
    if (!(v.width > 0 && v.height > 0 && clip.x1 > clip.x0 && clip.y1 > clip.y0)) return {};
    const auto point = [&](float sx, float sy) {
        const float u = 2*(sx-v.x)/v.width-1, w = 1-2*(sy-v.y)/v.height;
        std::array<float,3> p{};
        for (int i=0; i<3; ++i) p[i] = map.row[i][0]*u+map.row[i][1]*w+map.row[i][2];
        return p;
    };
    const float x0 = std::clamp(float(clip.x0),v.x,v.x+v.width);
    const float x1 = std::clamp(float(clip.x1),v.x,v.x+v.width);
    const float y0 = std::clamp(float(clip.y0),v.y,v.y+v.height);
    const float y1 = std::clamp(float(clip.y1),v.y,v.y+v.height);
    if (x1<=x0 || y1<=y0) return {};
    const std::array corners{point(x0,y0),point(x1,y0),point(x1,y1),point(x0,y1)};
    float left=1.f, right=-1.f, bottom=1.f, top=-1.f;
    const auto include = [&](float x,float y,float w) {
        left=std::min(left,x/w); right=std::max(right,x/w);
        bottom=std::min(bottom,y/w); top=std::max(top,y/w);
    };
    constexpr float nearW = .0001f;
    for (size_t i=0; i<corners.size(); ++i) {
        const auto& a=corners[i]; const auto& b=corners[(i+1)%corners.size()];
        if (a[2]>=nearW) include(a[0],a[1],a[2]);
        if ((a[2]>=nearW)!=(b[2]>=nearW)) {
            const float k=(nearW-a[2])/(b[2]-a[2]);
            include(a[0]+k*(b[0]-a[0]),a[1]+k*(b[1]-a[1]),nearW);
        }
    }
    left=std::max(left,-1.f); right=std::min(right,1.f);
    bottom=std::max(bottom,-1.f); top=std::min(top,1.f);
    if (!(left<right && bottom<top)) return {};
    return {int(std::floor(v.x+(left+1)*.5f*v.width)),int(std::floor(v.y+(1-top)*.5f*v.height)),
            int(std::ceil(v.x+(right+1)*.5f*v.width)),int(std::ceil(v.y+(1-bottom)*.5f*v.height))};
}

}
