#pragma once
#include "vr.hpp"
// Place the XR panel and scene cameras relative to the seated recenter origin.
XrPosef PanelPose(const XrVector3f& origin, float yaw, float distanceMeters);
VrEye GameCameraEye(const XrView& view, const XrVector3f& origin, float yaw, float forwardMeters);

// c0..c3 in the native renderer's VS float bank, column-major clip matrix.
bool CameraTransform(const float source[16], const VrEye& eye, float result[16],
                     bool* optical = nullptr, bool allowOptic = true,float ironSightScale=0.f,float nativeCameraWeight=1.f);

// UV homography for a game-aimed optical image. Four floats per shader row.
struct OpticalMapping {
    float row[3][4]{{1,0,0,0},{0,1,0,0},{0,0,1,0}};
};
OpticalMapping ScopeMapping(const VrEye& eye, float tangentX, float tangentY);

struct CameraFrustum {
    float sourceHorizontalDegrees, sourceVerticalDegrees;
    float requiredHorizontalDegrees, requiredVerticalDegrees;
};
// The symmetrical guest FOV needed to enclose the asymmetric eye corners at
// 1 metre and infinity for this tracked pose. A required FOV of 180 means the
// headset reaches behind the game's forward hemisphere.
CameraFrustum CameraCoverage(const float source[16], const VrEye (&eyes)[2]);


// A common projection makes equal screen UVs point in the same direction in
// both eyes. Canted eye axes require a separate projection for each eye.
bool SharedHudFov(const XrView& left, const XrView& right, XrFovf& common);

// Pixel rectangle covering a located eye's rays in a texture rendered with
// a wider common FOV, for runtimes with a fixed composition FOV.
XrRect2Di EyeFovRect(const XrFovf& render, const XrFovf& located, int width, int height);
