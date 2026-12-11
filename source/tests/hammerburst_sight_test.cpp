#include "../mod/hammerburst_sight.hpp"
#include "../mod/camera.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool success,const char* reason) {
    if (!success) { std::fprintf(stderr,"FAIL %s\n",reason); std::exit(1); }
}
float component(const float m[16],float x,float z,unsigned lane) {
    return x*m[lane]+z*m[8+lane]+m[12+lane];
}
}
int main() {
    using namespace cogboxvr;
    // Actual TU6 constant bank from the first and second R3 presses in Hanover.
    const float capture[16]={-.535f,.03054f,-.9919f,-.9929f, -4.479f,-.003647f,.1185f,.1186f,
                             0,8.019f,.003831f,.003835f, -.00881f,-.0003671f,-9.988f,.001953f};
    const float origin[]={-15.98f,1.904f,-23.94f,1};
    const float shoulderOrigin[]={-77.61f,31.5f,-31.51f,1};
    check(HammerburstOwnerSight(capture,origin),"actual 25 degree foreground sight");
    check(!HammerburstOwnerSight(capture,shoulderOrigin),"same LOD held at shoulder cannot identify an iron sight");
    const float second[16]={-.523f,.02444f,-.9923f,-.9933f, -4.48f,-.002852f,.1158f,.1159f,
                            0,8.019f,.003065f,.003068f, 0,-.0003977f,-9.99f,0};
    const float secondOrigin[]={-15.96f,1.863f,-23.95f,1};
    check(HammerburstOwnerSight(second,secondOrigin),"second R3 press with different orientation");
    const float shoulder[16]={2.41421f,0,0,0,0,4.291f,0,0,0,0,.999f,1,0,0,-9.99f,0};
    HammerburstAimState state;
    check(state.blend(shoulder)==0 && !HammerburstZoomProjection(shoulder),
          "a 45 degree pistol or camera alone cannot identify the Hammerburst");
    state.next(true,true,false,2.41421f,.7813f);
    check(state.blend(shoulder)==1,"verified 45 degree shoulder view");
    float matrix[16];
    std::copy_n(shoulder,16,matrix);
    const auto atFov=[&](float degrees) {
        matrix[0]=1.f/std::tan(degrees*.00872664626f);
        matrix[5]=matrix[0]*16.f/9.f;
        return matrix[0];
    };
    const float hip[]={-.1051f,0,-.9899f,-.9909f, -.7742f,0,.1344f,.1346f,
                       0,1.389f,0,0,-.001526f,-.00004239f,-9.988f,.001953f};
    const float held[]={.5646f,.8244f,.03969f,0,-.8112f,.5632f,-.1573f,0,
                        -.152f,.0566f,.9868f,0,-158.f,48.45f,-49.54f,1};
    const float boltok[]={-.4786f,-.6124f,-.1895f,0,.2514f,.03821f,-.7585f,0,
                          .5897f,-.5133f,.1696f,0,-154.4f,92.31f,2.635f,1};
    const float lancer[]={-.3074f,-.7292f,-.1171f,0,.08609f,.09055f,-.7902f,0,
                          .7335f,-.3162f,.04368f,0,-151.3f,91.14f,2.627f,1};
    const float npc[]={-.04412f,-.02161f,.9988f,0,.09686f,-.9951f,-.01726f,0,
                       .9943f,.09598f,.046f,0,-681.8f,55.47f,-147.f,1};
    const float hipFocal=std::hypot(hip[0],hip[4]);
    check(HammerburstHeldAtHip(hip,held,hipFocal) && !HammerburstHeldAtHip(hip,boltok,hipFocal) &&
          !HammerburstHeldAtHip(hip,lancer,hipFocal) && !HammerburstHeldAtHip(hip,npc,hipFocal),
          "captured local hand, holstered rifle behind two other weapons and a distant rifle");
    HammerburstAimState firstAim;
    firstAim.next(true,false,false,hipFocal,hipFocal,true);
    check(!firstAim.active(),"a single hip mesh does not establish the held weapon");
    firstAim.next(true,false,false,hipFocal,hipFocal,true);
    check(firstAim.active() && firstAim.blend(hip)<.00001f,"armed at hip without changing the normal view");
    for (float fov : {59.97f,48.799f,45.963f,45.244f}) {
        const float focal=atFov(fov);
        check(firstAim.blend(matrix)>.999f,"first LT frames use the current camera before the first targeting HUD draw");
        firstAim.next(true,false,false,focal,hipFocal);
    }
    for (float fov : {43.70f,29.28f,26.02f,25.f}) {
        const float focal=atFov(fov);
        check(state.blend(matrix)==1,"R3 animation retains both-eye correction across a missing sight draw");
        state.next(true,fov==25.f,false,focal,.7813f);
    }
    atFov(30.896f);
    check(state.releaseMargin(matrix)>1.2f,"native visibility receives one frame to catch up to an abrupt widening");
    float last=1.f;
    for (int fov=26;fov<=104;++fov) {
        const float focal=atFov(float(fov));
        const float blend=state.blend(matrix);
        check(blend<=last && last-blend<.12f,"smooth zoom and camera return all the way to the hip view");
        last=blend;
        state.next(true,false,false,focal,.7813f);
    }
    check(last<.001f,"original third-person position after releasing aim");
    state.next(true,true,false,2.41421f,.7813f);
    state.next(true,false,true,2.41421f,.7813f);
    check(state.blend(shoulder)==0,"a new weapon reticle immediately cancels prior evidence");
    state.next(true,true,false,2.41421f,.7813f);
    for (int i=0;i<12;++i) state.next(true,false,false,2.41421f,.7813f);
    check(!state.active(),"stalled unconfirmed camera cannot retain the weapon identity");
    state.next(true,true,false,2.41421f,.7813f);
    state.next(false,false,false,2.41421f,.7813f);
    check(!state.active(),"menus and scene boundaries discard inherited aim state");

    const float projection[16]={4.51071f,0,0,0,0,8.019f,0,0,0,0,.999f,1,0,0,-9.99f,0};
    VrEye eyes[2]{};
    for (int i=0;i<2;++i) {
        eyes[i].pose={{0,0,0,1},{i ? .032f : -.032f,0,-.45f}};
        eyes[i].fov={-.942478f,.942478f,.767596f,-.947190f};
        eyes[i].forwardMeters=.45f;
    }
    const float scale=HammerburstZoomScale(projection,eyes);
    check(std::abs(scale/HammerburstZoomScale(shoulder,eyes)-4.51071f/2.41421f)<.002f,
          "native 45 degree to 25 degree magnification is preserved");
    const float rightEdge=eyes[1].fov.angleRight;
    eyes[1].fov.angleRight=1.28f;
    const float asymmetricScale=HammerburstZoomScale(projection,eyes);
    std::swap(eyes[0],eyes[1]);
    check(asymmetricScale>scale && HammerburstZoomScale(projection,eyes)==asymmetricScale,
          "both eyes use one magnification on a headset with different recommended eye frusta");
    std::swap(eyes[0],eyes[1]);
    eyes[1].fov.angleRight=rightEdge;
    const float tanX=std::tan(eyes[0].fov.angleRight);
    check(scale>=tanX*projection[0] && scale>=-std::tan(eyes[0].fov.angleDown)*projection[5],
          "neutral eye rectangles fit the source's 25 by 14.2 degree visibility");
    for (float yaw : {0.f,.3141593f,-.3141593f,0.f}) {
        float tangent[2]{};
        for (int i=0;i<2;++i) {
            eyes[i].pose.orientation={0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)};
            float m[16],normal[16];bool lens{};
            check(CameraTransform(projection,eyes[i],m,&lens,false,scale) && !lens,
                  "iron sight is tracked geometry without the Longshot aperture");
            check(CameraTransform(projection,eyes[i],normal),"default third-person reference");
            if (yaw==0) {
                check(component(m,0,16,3)>9.99f && component(normal,0,16,3)<0,
                      "foreground sight is beyond the near plane with a 45 cm third-person advance");
            }
            // Invert the eye's projected ray to the unturned game direction.
            const float x=component(m,0,100,0)/component(m,0,100,3)*tanX;
            tangent[i]=std::tan(std::atan(x)-yaw);
        }
        check(std::abs(tangent[0]-.032f)<.0001f && std::abs(tangent[1]+.032f)<.0001f,
              "100 cm point has physical 64 mm IPD after either tracked head turn");
        check(HammerburstZoomScale(projection,eyes)==scale,"angular magnification remains fixed through yaw and return");
    }
    std::puts("PASS Hammerburst R3 camera pose, near plane, binocular disparity and tracked magnification");
}
