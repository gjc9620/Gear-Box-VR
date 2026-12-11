#include "hud_plane.hpp"
#include "game_hud.hpp"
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
void tacComBatches() {
    gpu::GraphicsPipelineDesc draw{};
    draw.color_count=1; draw.color_write_masks[0]=15; draw.color_formats[0]=gpu::Format::kR8G8B8A8Unorm;
    draw.color_blend[0]={true,gpu::BlendFactor::kSrcAlpha,gpu::BlendFactor::kInvSrcAlpha};
    constexpr uint64_t vs=0x3a48a5d20ac178a6, ps=0xc5a3deaf40ef1164, alt=0x3860f89a593862f1;
    const auto beacon=CanvasInput::Gears3TacCom, glyph=CanvasInput::GlyphPage, art=CanvasInput::Unrestricted;
    check(CanvasPositionRegister(vs)==0 && HudPipelineInput(draw,vs,ps,true)==beacon &&
          HudPipelineInput(draw,vs,alt,true)==beacon,"both TU6 Tac-Com translations use orthographic c0");
    check(HudPipelineInput(draw,vs,ps,false)==CanvasInput::None && HudPipelineInput(draw,vs,ps+1,true)==CanvasInput::None,
          "same shader in another title and unrelated materials stay untouched");
    draw.depth_enable=true;
    check(HudPipelineInput(draw,vs,ps,true)==CanvasInput::None,"scene draws cannot become Tac-Com beacons");
    gpu::TextureDesc tex{}; tex.width=tex.height=128; tex.format=gpu::Format::kBC1;
    check(HudTexture(tex)==beacon && HudDraw(beacon,beacon,4) && HudDraw(beacon,beacon,6) &&
          !HudDraw(beacon,beacon,18) && !HudDraw(beacon,glyph,4),"only a marker quad with its BC1 texture qualifies");
    bool linked=TacComDirectionDraw(false,beacon,beacon,4,false);
    for (int i=0;i<15;++i) linked=TacComDirectionDraw(linked,glyph,glyph,6,true);
    check(linked && !TacComDirectionDraw(linked,glyph,glyph,6,false),"adjacent native name glyphs retain marker bearing");
    linked=TacComDirectionDraw(linked,art,CanvasInput::SquareBC3,18,false);
    check(!linked && !TacComDirectionDraw(linked,glyph,glyph,6,true),"separate objective banner and its text use HUD plane");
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
    const auto dot=[&](ReticleArt type) { return cache.centered(c,system.data(),address|3,0x80000000u|bytes,indices,6,type,aspect); };
    cache.directLists(5,6);
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::Atlas),"an unrecognized large HUD tile keeps the finite plane");
    check(dot(ReticleArt::VerifiedDot) && dot(ReticleArt::CompanionDot),"the verified full-UV Lancer Dot and its measured paired draw follow aim");
    cache.directLists(5,7);
    check(!dot(ReticleArt::VerifiedDot),"one eye submitting a new list invalidates old direct vertices");
    vertices[1][4]=vertices[3][4]=.5f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::CompanionDot) && !dot(ReticleArt::VerifiedDot) && !dot(ReticleArt::WholeTile),"a cropped UV tile is not the full reticle");
    vertices[1][4]=vertices[3][4]=1.f;
    for (auto& v:vertices) v[0]+=.12f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::CompanionDot) && !dot(ReticleArt::VerifiedDot) && !dot(ReticleArt::WholeTile),"off-axis primary-HUD decorations stay on their plane");
    for (auto& v:vertices) { v[0]-=.12f; v[1]*=.5f; }
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::CompanionDot) && !dot(ReticleArt::WholeTile),"an unrelated centered wide label cannot inherit the reticle");
    for (auto& v:vertices) { v[0]*=.7f; v[1]*=1.4f; }
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::Atlas) && dot(ReticleArt::WholeTile),"the full Gears 2 shotgun texture projects at infinity");
    for (size_t i=0;i<vertices.size();++i) {
        vertices[i][0]=(i%2 ? 1.f : -1.f)*.0125f;
        vertices[i][1]=(i/2 ? 1.f : -1.f)*.0125f*aspect;
    }
    cache.upload(true,address,vertices.data(),bytes);
    check(dot(ReticleArt::HammerburstDot),"small centered full-art iron sight dot follows the game ray");
    for (auto& v:vertices) v[0]+=.09f;
    cache.upload(true,address,vertices.data(),bytes);
    check(!dot(ReticleArt::HammerburstDot),"same-sized status icon away from center retains its HUD depth");
    cache.forgetDirect();
    check(!dot(ReticleArt::VerifiedDot),"diverging native upload rings invalidate their previous shared offsets");
}
}
int main() {
    reticleGeometry();
    tacComBatches();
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
            // Native Hanover Sam marker and adjacent label (1100x619 reference).
            // Unproject the rendered eye pixel independently back to the guest
            // camera's local bearing and verify the original angular separation.
            const auto directions=TacComDirectionMap(eye,104.f,71.5f);
            for (const auto pixel : {std::array{966.f,122.f},std::array{924.f,130.f},std::array{940.f,294.f}}) {
                const float x=2*pixel[0]/1100-1, y=1-2*pixel[1]/619;
                const auto ndc=project(directions,x,y);
                const auto f=eye.fov;
                const auto ray=rotate(eye.pose.orientation,{std::lerp(std::tan(f.angleLeft),std::tan(f.angleRight),(ndc[0]+1)*.5f),
                        std::lerp(std::tan(f.angleDown),std::tan(f.angleUp),(ndc[1]+1)*.5f),-1});
                check(std::abs(ray.x/-ray.z - x*std::tan(52*pi/180))<.00002f &&
                      std::abs(ray.y/-ray.z - y*std::tan(35.75f*pi/180))<.00002f,
                      "game marker and label retain their own world bearings in both turned/canted eyes");
            }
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
