#include "camera.hpp"
#include <algorithm>
#include <cmath>

XrPosef PanelPose(const XrVector3f& origin, float yaw, float distanceMeters) {
    return {{0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)},
            {origin.x-distanceMeters*std::sin(yaw), origin.y, origin.z-distanceMeters*std::cos(yaw)}};
}

VrEye GameCameraEye(const XrView& view, const XrVector3f& origin, float yaw, float forwardMeters) {
    const auto& q = view.pose.orientation;
    const float c = std::cos(-yaw*.5f), s = std::sin(-yaw*.5f);
    const XrQuaternionf orientation{c*q.x+s*q.z, c*q.y+s*q.w, c*q.z-s*q.x, c*q.w-s*q.y};
    const auto& p = view.pose.position;
    const float x = p.x-origin.x, z = p.z-origin.z;
    // Both eyes advance along the game's camera axis, independent of head turns.
    const XrVector3f position{std::cos(yaw)*x-std::sin(yaw)*z, p.y-origin.y,
                              std::sin(yaw)*x+std::cos(yaw)*z-forwardMeters};
    return {{orientation,position}, view.fov,forwardMeters};
}

// Camera-relative game coordinates first go through the original orthonormal
// game view. Recentered OpenXR has right +X, up +Y, and forward -Z.
bool CameraTransform(const float in[16], const VrEye& eye, float out[16], bool* optical, bool allowOptic,float ironSightScale,float nativeCameraWeight) {
    if (optical) *optical = false;
    for (unsigned i = 0; i < 16; ++i) if (!std::isfinite(in[i])) return false;
    const auto dot = [&](int a, int b) {
        return in[a] * in[b] + in[4+a] * in[4+b] + in[8+a] * in[8+b];
    };
    const float xScale = std::sqrt(dot(0,0)), yScale = std::sqrt(dot(1,1));
    const float wScale = std::sqrt(dot(3,3));
    // COGBox notes/80: the actual scene camera has unit clip-w direction and
    // clip-z = k * clip-w + b. This rejects UI, ortho shadows and Gears 3's
    // oblique near-plane reflection. UE3 has small floating-origin residuals.
    if (!(wScale > .99f && wScale < 1.01f && xScale > .15f && xScale < 32.f &&
          yScale > .15f && yScale < 64.f)) return false;
    if (std::abs(dot(0,1)) > .005f*xScale*yScale ||
        std::abs(dot(0,3)) > .005f*xScale || std::abs(dot(1,3)) > .005f*yScale)
        return false;
    const float k = dot(2,3) / (wScale*wScale);
    const float b = in[14] - k*in[15];
    if (!(k > .97f && k < 1.03f && b < -.1f && b > -100.f)) return false;
    for (unsigned i = 0; i < 12; i += 4)
        if (std::abs(in[i+2] - k*in[i+3]) > .0011f) return false;
    if (std::abs(in[12]) > 2.f || std::abs(in[13]) > 2.f || std::abs(in[15]) > 2.f)
        return false;

    const auto p = eye.pose.position;
    const auto q = eye.pose.orientation;
    const float norm = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w;
    if (!(norm > .99f && norm < 1.01f && std::isfinite(p.x) &&
          std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(eye.forwardMeters))) return false;
    const float l = std::tan(eye.fov.angleLeft), r = std::tan(eye.fov.angleRight);
    const float u = std::tan(eye.fov.angleUp), d = std::tan(eye.fov.angleDown);
    if (!(r-l > .05f && u-d > .05f && std::isfinite(r-l) && std::isfinite(u-d)))
        return false;
    // Both TU6 Longshots have axis lengths (11.430,20.320) at 10 degrees.
    // Allow their measured transition while retaining the scene-vs-shadow
    // orthogonality/depth checks above for every draw.
    const bool narrowCandidate = xScale >= 7.f && yScale/xScale > 1.5f && yScale/xScale < 2.f;
    if (!narrowCandidate && (xScale >= 12.f || yScale >= 16.f)) return false;
    const bool nativeOptic = narrowCandidate && allowOptic;
    if (optical) *optical = nativeOptic;
    constexpr float unitsPerMetre = 100.f;
    if (nativeOptic) {
        // Finish each source eye in the original game optics. A source post-effect
        // may contain the actual engraved reticle, so rotate the complete image
        // only once, when mapping it into the OpenXR eye. The scope itself has
        // already placed the camera at the eyepiece; omit the third-person dolly.
        std::copy_n(in,16,out);
        out[12] -= p.x*unitsPerMetre*xScale;
        out[13] -= p.y*unitsPerMetre*yScale;
        const float dw = (p.z + eye.forwardMeters)*unitsPerMetre*wScale;
        out[14] += k*dw;
        out[15] += dw;
        return true;
    }
    // Columns of the eye's rotation matrix in the recentered XR space.
    const float R[] = {1-2*(q.y*q.y+q.z*q.z), 2*(q.x*q.y+q.w*q.z), 2*(q.x*q.z-q.w*q.y)};
    const float U[] = {2*(q.x*q.y-q.w*q.z), 1-2*(q.x*q.x+q.z*q.z), 2*(q.y*q.z+q.w*q.x)};
    const float Z[] = {2*(q.x*q.z+q.w*q.y), 2*(q.y*q.z-q.w*q.x), 1-2*(q.x*q.x+q.y*q.y)};

    const float zoom=ironSightScale>0 ? ironSightScale : 1.f;
    // The game already placed the camera at the iron sight. Keep physical
    // headset translation and IPD, cancelling only the third-person advance.
    const float eyeZ=p.z+(ironSightScale>0 ? nativeCameraWeight*eye.forwardMeters : 0.f);
    for (unsigned i = 0; i < 16; i += 4) {
        const float x = zoom*in[i]/xScale - (i == 12 ? p.x*unitsPerMetre : 0.f);
        const float y = zoom*in[i+1]/yScale - (i == 12 ? p.y*unitsPerMetre : 0.f);
        const float z = -in[i+3]/wScale - (i == 12 ? eyeZ*unitsPerMetre : 0.f);
        const float xr = R[0]*x + R[1]*y + R[2]*z;
        const float yr = U[0]*x + U[1]*y + U[2]*z;
        const float w = -(Z[0]*x + Z[1]*y + Z[2]*z) * wScale;
        out[i]   = (2*wScale*xr - (r+l)*w) / (r-l);
        out[i+1] = (2*wScale*yr - (u+d)*w) / (u-d);
        out[i+2] = k*w + (i == 12 ? b : 0.f);
        out[i+3] = w;
    }
    return true;
}

OpticalMapping ScopeMapping(const VrEye& eye, float tangentX, float tangentY) {
    const auto& q = eye.pose.orientation;
    const auto& f = eye.fov;
    const float l=std::tan(f.angleLeft), r=std::tan(f.angleRight);
    const float u=std::tan(f.angleUp), d=std::tan(f.angleDown);
    OpticalMapping mapping{};
    for (int column=0; column<3; ++column) {
        const float x=column==0 ? r-l : column==2 ? l : 0.f;
        const float y=column==1 ? d-u : column==2 ? u : 0.f;
        const float z=column==2 ? -1.f : 0.f;
        const float tx=2.f*(q.y*z-q.z*y), ty=2.f*(q.z*x-q.x*z), tz=2.f*(q.x*y-q.y*x);
        const float rx=x+q.w*tx+q.y*tz-q.z*ty;
        const float ry=y+q.w*ty+q.z*tx-q.x*tz;
        const float forward=-(z+q.w*tz+q.x*ty-q.y*tx);
        mapping.row[0][column]=.5f*(forward+rx/tangentX);
        mapping.row[1][column]=.5f*(forward-ry/tangentY);
        mapping.row[2][column]=forward;
    }
    return mapping;
}

CameraFrustum CameraCoverage(const float source[16], const VrEye (&eyes)[2]) {
    const auto axisLength = [&](int row) {
        return std::sqrt(source[row]*source[row] + source[row+4]*source[row+4] + source[row+8]*source[row+8]);
    };
    constexpr float degreesPerRadian = 57.295779513f;
    const float w = axisLength(3);
    CameraFrustum f{2*degreesPerRadian*std::atan2(w,axisLength(0)),
                    2*degreesPerRadian*std::atan2(w,axisLength(1)),0,0};
    for (const VrEye& eye : eyes) {
        const auto q = eye.pose.orientation;
        const auto p = eye.pose.position;
        for (const float x : {std::tan(eye.fov.angleLeft),std::tan(eye.fov.angleRight)}) {
            for (const float y : {std::tan(eye.fov.angleDown),std::tan(eye.fov.angleUp)}) {
                // Rotate the eye-space corner (x,y,-1) into game-camera space.
                const float tx = 2*(-q.y-q.z*y);
                const float ty = 2*(q.z*x+q.x);
                const float tz = 2*(q.x*y-q.y*x);
                const float rx = x + q.w*tx + q.y*tz-q.z*ty;
                const float ry = y + q.w*ty + q.z*tx-q.x*tz;
                const float rz = -1 + q.w*tz + q.x*ty-q.y*tx;
                for (const float inverseMetres : {0.f,1.f}) {
                    const float forward = -rz-inverseMetres*p.z;
                    const float hx = forward <= 0 ? 180.f :
                        2*degreesPerRadian*std::atan2(std::abs(rx+inverseMetres*p.x),forward);
                    const float vy = forward <= 0 ? 180.f :
                        2*degreesPerRadian*std::atan2(std::abs(ry+inverseMetres*p.y),forward);
                    f.requiredHorizontalDegrees = std::max(f.requiredHorizontalDegrees,hx);
                    f.requiredVerticalDegrees = std::max(f.requiredVerticalDegrees,vy);
                }
            }
        }
    }
    return f;
}

bool SharedHudFov(const XrView& left, const XrView& right, XrFovf& common) {
    const auto valid = [](const XrFovf& f) {
        constexpr float limit = 1.57079f;
        return -limit < f.angleLeft && f.angleLeft < f.angleRight && f.angleRight < limit &&
               -limit < f.angleDown && f.angleDown < f.angleUp && f.angleUp < limit;
    };
    if (!valid(left.fov) || !valid(right.fov)) return false;
    const auto& a = left.pose.orientation;
    const auto& b = right.pose.orientation;
    const auto dot = [](const XrQuaternionf& p, const XrQuaternionf& r) {
        return double(p.x)*r.x + double(p.y)*r.y + double(p.z)*r.z + double(p.w)*r.w;
    };
    const double a2 = dot(a,a), b2 = dot(b,b);
    if (!(a2 > .99 && a2 < 1.01 && b2 > .99 && b2 < 1.01)) return false;
    // 0.05 degrees of inter-eye cant at most, including quaternion sign flips.
    constexpr double minCosHalfAngle = .999999904807;
    if (std::abs(dot(a,b)) < minCosHalfAngle * std::sqrt(a2*b2)) return false;
    common = {std::min(left.fov.angleLeft, right.fov.angleLeft),
              std::max(left.fov.angleRight, right.fov.angleRight),
              std::max(left.fov.angleUp, right.fov.angleUp),
              std::min(left.fov.angleDown, right.fov.angleDown)};
    return true;
}

XrRect2Di EyeFovRect(const XrFovf& render, const XrFovf& located, int width, int height) {
    if (width <= 0 || height <= 0) return {};
    const double l = std::tan(render.angleLeft), r = std::tan(render.angleRight);
    const double u = std::tan(render.angleUp), d = std::tan(render.angleDown);
    const auto edge = [](double shift, double span, int pixels, int low, int high) {
        return std::clamp(static_cast<int>(std::lround(pixels*shift/span)),low,high);
    };
    const int x0 = edge(std::tan(located.angleLeft)-l,r-l,width,0,width-1);
    const int x1 = edge(std::tan(located.angleRight)-l,r-l,width,x0+1,width);
    // OpenXR imageRect offsets start at the top-left of these D3D textures.
    const int y0 = edge(u-std::tan(located.angleUp),u-d,height,0,height-1);
    const int y1 = edge(u-std::tan(located.angleDown),u-d,height,y0+1,height);
    return {{x0,y0},{x1-x0,y1-y0}};
}
