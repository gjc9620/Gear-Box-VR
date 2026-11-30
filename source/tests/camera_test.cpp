#include "../mod/scope_evidence.hpp"
#include "../mod/camera.hpp"
#include <cmath>
#include <initializer_list>
#include <cstdio>
#include <limits>
#include <cstdlib>

void check(bool ok, const char* description) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", description); std::exit(1); }
}

void viewDistanceTests(const float perspective[16], XrFovf fov) {
    constexpr float tolerance = .00001f;
    const XrVector3f origin{2.f, 1.f, -3.f};
    constexpr float quarterTurn = 1.570796327f;
    const auto panel = PanelPose(origin, quarterTurn, 1.35f);
    check(std::abs(panel.position.x - (origin.x-1.35f)) < tolerance && panel.position.y == origin.y &&
          std::abs(panel.position.z-origin.z) < tolerance &&
          std::abs(panel.orientation.y-.70710678f) < tolerance, "panel stays centered after turning and recentering");
    const auto legacyPanel = PanelPose(origin, 0, 2.f);
    check(legacyPanel.position.x == origin.x && legacyPanel.position.z == origin.z-2.f,
          "legacy panel distance remains available");

    float horizontal[2]{};
    for (int i = 0; i < 2; ++i) {
        XrView physical{XR_TYPE_VIEW};
        const float eyeX = i ? .032f : -.032f;
        // Recenter facing room -X. Eye offsets are then along room -Z.
        physical.pose = {{0,.70710678f,0,.70710678f},{origin.x,origin.y,origin.z-eyeX}};
        physical.fov = fov;
        const auto original = GameCameraEye(physical, origin, quarterTurn, 0.f);
        const auto close = GameCameraEye(physical, origin, quarterTurn, .45f);
        check(std::abs(original.pose.position.x-eyeX) < tolerance && std::abs(original.pose.position.z) < tolerance &&
              std::abs(original.pose.orientation.w-1.f) < tolerance, "zero forward restores the recentered physical pose");
        check(std::abs(close.pose.position.z+.45f) < tolerance && close.pose.position.x == original.pose.position.x &&
              close.pose.position.y == original.pose.position.y && close.pose.orientation.w == original.pose.orientation.w &&
              close.fov.angleLeft == original.fov.angleLeft && close.fov.angleRight == original.fov.angleRight,
              "forward translation preserves IPD, orientation and FOV");
        float matrix[16]{};
        check(CameraTransform(perspective,close,matrix), "closer eye pose accepted by renderer");
        const float depth = 200.f*matrix[11] + matrix[15];
        check(std::abs(depth-155.f)<.001f, "point at two metres appears at 1.55 metres");
        horizontal[i] = (200.f*matrix[8] + matrix[12])/depth;

        // Looking back without translating must not swing the entire rig in an arc.
        physical.pose.orientation = {0,1,0,0};
        const auto turned = GameCameraEye(physical, origin, quarterTurn, .45f);
        check(turned.pose.position.z == close.pose.position.z && turned.pose.position.x == close.pose.position.x &&
              std::abs(turned.pose.orientation.y-.70710678f) < tolerance, "head rotation is independent of camera advance");
    }
    check(std::abs(horizontal[0]+horizontal[1]) < tolerance &&
          std::abs(horizontal[0]-horizontal[1]-.064f/1.55f) < tolerance,
          "centerline remains centered between eyes with correct stereo disparity at new depth");
}

int main() {
    VrEye eye{};
    eye.pose.orientation.w = 1.f;
    eye.fov = {-0.78539816f,0.78539816f,0.78539816f,-0.78539816f};
    // Measured in CogBox upstream's tests/layer0_ao_test.cpp.
    const float gears2[] = {.067059f,0,-.996321f,-.997319f,-.913874f,0,-.0731089f,-.0731821f,
                            0,1.62903f,0,0,0,-.0000248571f,-9.99195f,-.00195312f};
    const float reflection[] = {1.19175f,.00000037f,-.00000018f,0, 0,0,0,-1,
                                .00000021f,-2.11867f,2.05673f,0, 0,-.0001161f,-292.056f,0};
    const float ortho[] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float perspective[] = {1,0,0,0,0,1,0,0,0,0,.999f,1,0,0,-9.99f,0};
    {
        // Both TU6 Longshots at full native zoom, after the game reports 45-degree ADS.
        const float scoped[] = {11.43005f,0,0,0,0,20.3201f,0,0,0,0,.999f,1,0,0,-9.99f,0};
        float a[16], b[16];
        bool optical{};
        check(CameraTransform(scoped,eye,a,&optical) && optical, "narrow Longshot camera remains a scene");
        for (int i=0;i<16;++i) check(a[i]==scoped[i], "neutral source preserves original game zoom");
        VrEye turned=eye;
        constexpr float yaw=.31415926f;
        turned.pose.orientation={0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)};
        check(CameraTransform(scoped,turned,b,&optical) && optical && b[8]==a[8] && b[11]==a[11],
              "head orientation is applied after native post-processing");
        ScopeEvidence proof;
        check(CameraTransform(scoped,turned,b,&optical,proof.allowNativeSource()) && !optical &&
              !proof.presentOptic(true) && std::abs(b[8]/b[11]-std::tan(yaw))<.00001f,
              "narrow scripted camera stays ordinary tracked stereo without a sight");
        check(ScopeOverlayProgram(0x64e91a614738df85,0x4ac7db891575477d,true,false) &&
              ScopeOverlayProgram(0x3a48a5d20ac178a6,0xe5f53de0d1c09a98,true,false) &&
              !ScopeOverlayProgram(0x64e91a614738df85,0x4ac7db891575477d,false,false) &&
              !ScopeOverlayProgram(0x3a48a5d20ac178a6,0xe5f53de0d1c09a98,true,true) &&
              ScopeOverlaySize(128,128) && !ScopeOverlaySize(128,256),
              "real Gears 2 and Judgment scope materials and textured additive state");
        proof.record(); proof.nextFrame(); proof.record();
        check(CameraTransform(scoped,turned,b,&optical,proof.allowNativeSource()) &&
              optical && proof.presentOptic(optical), "same-frame native sight supports optical presentation");
        proof.nextFrame();
        check(!proof.presentOptic(true),"scope disappears on first frame without the sight");
        proof.nextFrame();
        check(!proof.allowNativeSource(),"new scene cannot inherit an earlier scope source");
        const auto mapping=ScopeMapping(turned,1.f,.5625f);
        const float destU=.5f*(1.f+std::tan(yaw)), destV=.5f;
        const auto at=[&](int row) {
            return mapping.row[row][0]*destU+mapping.row[row][1]*destV+mapping.row[row][2];
        };
        check(std::abs(at(0)/at(2)-.5f)<.00001f && std::abs(at(1)/at(2)-.5f)<.00001f,
              "complete reticle and optical image project along game aim after head turn");
        VrEye left=eye, right=eye;
        left.pose.position={-.032f,0,-.45f}; right.pose.position={.032f,0,-.45f};
        left.forwardMeters=right.forwardMeters=.45f;
        check(CameraTransform(scoped,left,a) && CameraTransform(scoped,right,b) &&
              std::abs((a[12]-b[12]) / 200.f - scoped[0]*.032f)<.00001f && a[15]==0.f && b[15]==0.f,
              "scoped source pair keeps native world scale, 64 mm IPD, seated eyepiece");
        check(CameraTransform(perspective,eye,a,&optical) && !optical,
              "ordinary scene after scope restores headset frustum");
        check(!CameraTransform(ortho,eye,a,&optical) && !CameraTransform(reflection,eye,a,&optical),
              "optics exclude orthographic and oblique shadow/reflection passes");
    }
    viewDistanceTests(perspective,eye.fov);
    float c[16]{};
    check(CameraTransform(gears2,eye,c), "Gears 2 measured camera");
    check(!CameraTransform(reflection,eye,c), "Gears 3 Raven's Nest reflection excluded");
    check(!CameraTransform(ortho,eye,c), "orthographic overlay excluded");
    check(CameraTransform(perspective,eye,c), "synthetic camera accepted");
    for (int i = 0; i < 16; ++i)
        check(std::abs(c[i] - perspective[i]) < .00001f, "same neutral FOV and pose preserve matrix");

    // A centreline point at 2 m is shifted by IPD / depth in NDC.
    eye.pose.position.x = -.032f;
    check(CameraTransform(perspective,eye,c), "left eye perspective");
    const float left = c[12]/200;
    eye.pose.position.x = .032f;
    check(CameraTransform(perspective,eye,c), "right eye perspective");
    check(std::abs((left-c[12]/200) - .032f) < .00001f, "64 mm eye separation at 2 m");
    check(std::abs((left-c[12]/200)/2 - .016f) < .00001f, "half disparity at 4 m");

    eye.pose.position = {};
    eye.fov.angleLeft = std::atan(-.5f);
    check(CameraTransform(perspective,eye,c), "asymmetric eye");
    check(std::abs(c[8] + 1.f/3.f) < .0001f, "asymmetric optical centre");
    eye.fov.angleLeft = -.78539816f;
    eye.pose.orientation = {0,.70710678f,0,.70710678f};
    check(CameraTransform(perspective,eye,c), "90-degree yaw");
    check(std::abs(c[3]+1.f)<.00001f && std::abs(c[11])<.00001f,
          "looking left rotates negative game X onto forward axis");
    eye.pose = {{0,0,0,1},{0,0,0}};
    VrEye eyes[]{eye,eye};
    const auto base = CameraCoverage(perspective,eyes);
    check(std::abs(base.sourceHorizontalDegrees - 90.f) < .001f &&
          std::abs(base.requiredVerticalDegrees - 90.f) < .001f,"neutral headset frustum");
    float wide[16];
    for (int i=0; i<16; ++i) wide[i] = perspective[i];
    wide[0] = .56f;
    wide[5] = .89f;
    check(CameraTransform(wide,eye,c), "expanded CPU-culling source remains eligible");
    const auto open = CameraCoverage(wide,eyes);
    check(open.sourceHorizontalDegrees>120 && open.sourceVerticalDegrees>96 &&
          std::abs(open.requiredHorizontalDegrees-90.f)<.001f, "wide guest keeps headset projection");
    eyes[0].pose.position.x = -.032f;
    eyes[1].pose.position.x = .032f;
    check(CameraCoverage(wide,eyes).requiredHorizontalDegrees > 91.f, "metre-near margin encloses IPD");
    // Measured Pimax Dream Air FOV. The same UV on the original eyes' image
    // planes differed by about 216 pixels at width 1280.
    XrView located[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    located[0].pose = {{0,0,0,1},{-.035f,0,0}};
    located[1].pose = {{0,0,0,-1},{.035f,0,0}};
    located[0].fov = {-.961276889f,.794825256f,.777481854f,-.777481854f};
    located[1].fov = {-.794825256f,.961276889f,.777481854f,-.777481854f};
    XrFovf shared{};
    check(SharedHudFov(located[0],located[1],shared),"parallel optics including equivalent quaternion signs");
    check(shared.angleLeft == located[0].fov.angleLeft && shared.angleRight == located[1].fov.angleRight,
          "common FOV encloses both optical fields");
    VrEye sharedEyes[] = {{located[0].pose,shared},{located[1].pose,shared}};
    float proj[2][16]{};
    for (int i=0; i<2; ++i)
        check(CameraTransform(perspective,sharedEyes[i],proj[i]),"common FOV accepted by geometry");
    check(std::abs(proj[0][8]-proj[1][8]) < .000001f, "identical projection centre at infinite depth");
    check(proj[0][12] > 0 && proj[1][12] < 0, "physical left and right eye offsets still apply");
    for (unsigned i=0; i<2; ++i) {
        const auto roi = EyeFovRect(shared,located[i].fov,1280,720);
        check(roi.extent.width < 1280 && roi.extent.height == 720 && roi.offset.y == 0,
              "fixed-FOV runtime receives native eye crop");
        check(i ? roi.offset.x + roi.extent.width == 1280 : roi.offset.x == 0,
              "outer edge of display preserved");
        const float pixels = 1280.f;
        // Convert several HUD positions to display rays using the actual
        // subimage geometry. Cropped and union submissions agree to pixel
        // rounding, and both eyes see the same ray at each point.
        for (float uv : {.35f,.5f,.65f}) {
            const auto native = located[i].fov;
            const float u = (uv*pixels-roi.offset.x)/roi.extent.width;
            const float nativeRay = std::tan(native.angleLeft) + u*(std::tan(native.angleRight)-std::tan(native.angleLeft));
            const float commonRay = std::tan(shared.angleLeft) + uv*(std::tan(shared.angleRight)-std::tan(shared.angleLeft));
            const float rayPerPixel = (std::tan(shared.angleRight)-std::tan(shared.angleLeft))/pixels;
            check(std::abs(nativeRay-commonRay) < rayPerPixel, "HUD ray matches both native compositor crops");
        }
    }
    const XrFovf shorter{shared.angleLeft,shared.angleRight,.6f,-.3f};
    const auto crop = EyeFovRect(shared,shorter,1280,720);
    check(crop.offset.y>0 && crop.offset.y+crop.extent.height<720 && crop.offset.y < 720-(crop.offset.y+crop.extent.height),
          "asymmetric vertical crop starts from the top");
    located[1].pose.orientation = {0,.0436194f,0,.9990482f};
    check(!SharedHudFov(located[0],located[1],shared), "canted optics retain individual FOV");
    located[1].pose.orientation = located[0].pose.orientation;
    located[1].fov.angleLeft = std::numeric_limits<float>::quiet_NaN();
    check(!SharedHudFov(located[0],located[1],shared), "invalid optical field rejected");
    eye.pose.orientation.w = std::numeric_limits<float>::quiet_NaN();
    check(!CameraTransform(perspective,eye,c), "non-finite tracking rejected");
    std::puts("PASS camera regression: measured scene/false positive, neutral, IPD, common HUD rays, fixed-FOV crop, cant, yaw and invalid tracking");
}

