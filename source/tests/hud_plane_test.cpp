#include "hud_plane.hpp"
#include "native_canvas.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace cogboxvr;

namespace {
void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr,"%s\n",message); std::exit(1); }
}
XrQuaternionf product(XrQuaternionf a, XrQuaternionf b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y, a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w, a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
XrVector3f rotate(XrQuaternionf q, XrVector3f p) {
    const auto v=product(product(q,{p.x,p.y,p.z,0}),{-q.x,-q.y,-q.z,q.w});
    return {v.x,v.y,v.z};
}
std::array<float,2> project(const HudPlaneMap& m,float x,float y) {
    const auto clip=[&](int i) { return m.row[i][0]*x+m.row[i][1]*y+m.row[i][2]; };
    return {clip(0)/clip(2),clip(1)/clip(2)};
}
// Independent inverse: trace the eye's ray through the lens to the game plane.
XrVector3f hit(const VrEye& eye,std::array<float,2> ndc) {
    const auto f=eye.fov;
    const float u=(ndc[0]+1)*.5f, v=(ndc[1]+1)*.5f;
    const auto ray=rotate(eye.pose.orientation,{std::lerp(std::tan(f.angleLeft),std::tan(f.angleRight),u),
                            std::lerp(std::tan(f.angleDown),std::tan(f.angleUp),v),-1});
    auto origin=eye.pose.position; origin.z+=eye.forwardMeters;
    const float distance=(-2-origin.z)/ray.z;
    return {origin.x+distance*ray.x,origin.y+distance*ray.y,origin.z+distance*ray.z};
}
void nativeCoordinates(const HudPlaneMap& map) {
    std::array<uint32_t,24> sys{};
    sys[4]=std::bit_cast<uint32_t>(.8f); sys[5]=std::bit_cast<uint32_t>(-.6f); sys[6]=std::bit_cast<uint32_t>(1.f);
    sys[8]=std::bit_cast<uint32_t>(.12f); sys[9]=std::bit_cast<uint32_t>(-.07f);
    const CanvasMatrix native{{{.53f,.10f,0,0},{-.17f,.62f,0,0},{0,0,1,0},{.2f,-.3f,0,2.f}}};
    for (uint32_t flags=0;flags<8;++flags) {
        sys[0]=flags;
        CanvasCoordinates coords;
        check(coords.read(reinterpret_cast<const uint8_t*>(native.data()),sys.data()), "decode ortho shader coordinates");
        const auto m=coords.project(map);
        const auto dot=[](const CanvasMatrix& a,int j) { return .24f*a[0][j]-.63f*a[1][j]+a[3][j]; };
        const float origW=(flags&1) ? 2.f : .5f;
        const float factor=(flags&2) ? origW : 1.f;
        const auto expected=project(map,.8f*factor*dot(native,0)/origW+.12f,-.6f*factor*dot(native,1)/origW-.07f);
        check(std::abs(.8f*dot(m,0)/dot(m,3)+.12f-expected[0])<1e-5f &&
              std::abs(-.6f*dot(m,1)/dot(m,3)-.07f-expected[1])<1e-5f,
              "stock Canvas and system NDC produce the intended projective result");
    }
}
void reticleGeometry() {
    CanvasCoordinates c{};
    c.nativeClip[0][0]=c.nativeClip[1][1]=c.nativeClip[3][3]=1;
    std::array<uint32_t,24> system{};
    system[21]=3;
    std::array<std::array<float,12>,4> vertices{};
    const uint32_t indices[]{0,1,2,2,1,3};
    CanvasQuadCache cache;
    for (size_t i=0;i<vertices.size();++i) {
        vertices[i][0]=i%2 ? .04f : -.04f; vertices[i][1]=i/2 ? .04f : -.04f; vertices[i][3]=1;
    }
    constexpr uint32_t address=8192, bytes=sizeof(vertices);
    cache.upload(true,address,vertices.data(),bytes);
    check(cache.centered(c,system.data(),address|3,0x80000000u|bytes,indices,6),"center mark follows gun ray");
    cache.upload(false,address,vertices.data(),bytes);
    check(cache.centered(c,system.data(),(address+0x20000000u)|3,bytes,indices,6),"mirrored guest reticle");
    for (auto& v : vertices) v[1]-=.8f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!cache.centered(c,system.data(),address|3,0x80000000u|bytes,indices,6),"off-center atlas text stays on HUD plane");
    cache.clear();
    check(!cache.centered(c,system.data(),address|3,bytes,indices,6),"next frame cannot use a stale atlas draw");
    // Retail Lancer Dot uses a 25.6x25.6 quad on a 128x72 Canvas and all
    // four UV corners. The actual marks occupy only its center 39x37 texels.
    for (size_t i=0;i<vertices.size();++i) {
        vertices[i][0]=i%2 ? .2f : -.2f; vertices[i][1]=i/2 ? .35556f : -.35556f;
        vertices[i][4]=float(i%2); vertices[i][5]=float(i/2);
    }
    constexpr float aspect=16.f/9.f;
    const auto dot=[&](DotArt type) { return cache.centered(c,system.data(),address|3,0x80000000u|bytes,indices,6,type,aspect); };
    cache.directLists(5,6);
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(DotArt::None),"an unrecognized large HUD tile keeps the finite plane");
    check(dot(DotArt::Verified) && dot(DotArt::Companion),"the verified full-UV Lancer Dot and its measured paired draw follow aim");
    cache.directLists(5,7);
    check(!dot(DotArt::Verified),"one eye submitting a new list invalidates old direct vertices");
    vertices[1][4]=vertices[3][4]=.5f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(DotArt::Companion) && !dot(DotArt::Verified),"a cropped UV tile is not the full reticle");
    vertices[1][4]=vertices[3][4]=1.f;
    for (auto& v:vertices) v[0]+=.12f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(DotArt::Companion) && !dot(DotArt::Verified),"off-axis primary-HUD decorations stay on their plane");
    for (auto& v:vertices) { v[0]-=.12f; v[1]*=.5f; }
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(DotArt::Companion),"an unrelated centered wide label cannot inherit the reticle");
    cache.forgetDirect();
    check(!dot(DotArt::Verified),"diverging native upload rings invalidate their previous shared offsets");
}
}
int main() {
    reticleGeometry();
    constexpr float pi=3.14159265359f;
    constexpr float aspect=16.f/9.f, halfWidth=2.f*.7f*.5773502692f;
    const auto axis=[](float x,float y,float z,float degrees) {
        const float a=degrees*pi/360.f;
        return XrQuaternionf{x*std::sin(a),y*std::sin(a),z*std::sin(a),std::cos(a)};
    };
    // Both a console subtitle and a peripheral widget must stay on the same
    // game-horizontal plane for unequal lens FOVs and oppositely canted eyes.
    for (float roll : {0.f,25.f,-30.f}) for (float yaw : {0.f,18.f}) {
        const auto head=product(axis(0,1,0,yaw),product(axis(1,0,0,-10.f),axis(0,0,1,roll)));
        for (int side : {-1,1}) {
            const auto offset=rotate(head,{.0352f*side,0,0});
            VrEye eye{};
            eye.forwardMeters=.45f;
            eye.pose={product(head,axis(0,1,0,float(side)*6)),{.05f+offset.x,-.023f+offset.y,offset.z-.45f}};
            eye.fov=side<0 ? XrFovf{-.93f,.79f,.76f,-.91f} : XrFovf{-.76f,.97f,.82f,-.87f};
            const auto m=MakeHudPlaneMap(eye,.7f,2.f,false,aspect);
            for(const float x : {-.92f,0.f,.92f}) for(const float y : {-.82f,.83f}) {
                const auto point=hit(eye,project(m,x,y));
                check(std::abs(point.x-x*halfWidth)<.00002f && std::abs(point.y-y*halfWidth/aspect)<.00002f,
                      "two eyes, yaw, roll and pitch reconstruct one horizon-fixed canvas");
            }
            const auto line=project(MakeHudPlaneMap(eye,.7f,2.f,true,aspect),0,0);
            eye.pose.position={-.18f,.11f,.34f};
            const auto translated=project(MakeHudPlaneMap(eye,.7f,2.f,true,aspect),0,0);
            check(line==translated,"aiming ray is independent of translation and convergence");
        }
    }
    VrEye neutral{{{0,0,0,1},{-.032f,0,-.45f}},{-pi/4,pi/4,pi/4,-pi/4},.45f};
    const auto left=MakeHudPlaneMap(neutral,.7f,2,false,aspect);
    nativeCoordinates(left);
    neutral.pose.position.x=.032f;
    const auto right=MakeHudPlaneMap(neutral,.7f,2,false,aspect);
    check(std::abs(project(left,0,-.8f)[0]-project(right,0,-.8f)[0]-.032f)<.00001f,
          "64mm stereo subtitle converges at 2 m");
    const auto upper=project(right,0,1);
    check(std::atan(upper[1])*180/pi < 13.f,"top of default HUD is within 13 degrees");
    const xenos::renderer::gpu::Viewport vp{0,0,1280,720,0,1};
    const xenos::renderer::gpu::Rect full{0,0,1280,720};
    const auto clip=HudPlaneClip(right,vp,full);
    const auto vertex=project(right,-1,1);
    check(clip.x0==int(std::floor((vertex[0]+1)*640)) && clip.y0==int(std::floor((1-vertex[1])*360)),
          "visible scissor encloses projected corners");
    neutral.pose.orientation=axis(0,1,0,180.f);
    const auto behind=HudPlaneClip(MakeHudPlaneMap(neutral,.7f,2,false,aspect),vp,full);
    check(behind.x0==behind.x1,"canvas behind the player is clipped");
}
