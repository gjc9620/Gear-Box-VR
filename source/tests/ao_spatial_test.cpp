#include "ao_spatial.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using Vec=std::array<double,3>;
using Matrix=std::array<float,16>;
using Bank=std::array<float,48>;
struct View { Vec right,up,forward,position; double l,r,b,t; };
void check(bool valid,const char* message) {
    if (!valid) { std::fprintf(stderr,"%s\n",message); std::exit(1); }
}
void near(double a,double b,const char* message) { check(std::abs(a-b)<3.e-5,message); }
double dot(Vec a,Vec b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
Matrix matrix(const View& e) {
    Matrix p{};
    for (int i=0;i<3;++i) {
        p[4*i]=float((2*e.right[i]-(e.r+e.l)*e.forward[i])/(e.r-e.l));
        p[4*i+1]=float((2*e.up[i]-(e.t+e.b)*e.forward[i])/(e.t-e.b));
        p[4*i+3]=float(e.forward[i]); p[4*i+2]=.999f*p[4*i+3];
    }
    for (int j=0;j<4;++j) p[12+j]=float(-dot(e.position,{p[j],p[4+j],p[8+j]}));
    p[14]-=9.99f;
    return p;
}
std::array<double,2> nativeUv(double x,double y,double depth,double dx,double dy,const Bank& vs,const Bank& ps) {
    const double vx=depth*(x*vs[24]+y*vs[28]+vs[32]);
    const double vy=depth*(x*vs[25]+y*vs[29]+vs[33]);
    return {ps[30]+ps[16]*(vx+dx)/depth,ps[31]+ps[17]*(vy+dy)/depth};
}
void run(const View& view,bool native) {
    // The raw pass of Hanover f2460 uses a 640x360 linear-depth input, guest
    // ray scales 1.28/.72, a 40-unit AO radius, and half-texel offsets.
    Bank vs{},ps{};
    vs[24]=1.28f;vs[29]=.72f;vs[34]=1.f;
    ps[16]=.5f/vs[24];ps[17]=-.5f/vs[29];
    ps[30]=.5f+.5f/640;ps[31]=.5f+.5f/360;
    ps[12]=20;ps[13]=11.25f;ps[18]=15.93f;ps[19]=1593;ps[20]=40;
    const Bank gv=vs,gp=ps;
    auto vp=matrix(view);
    check(cogboxvr::CorrectSpatialAo(vs.data(),sizeof(vs),ps.data(),sizeof(ps),vp.data()),"valid raw AO draw rejected");
    for (int n=0;n<48;++n) {
        if (native || (n!=24 && n!=29 && n!=32 && n!=33)) near(vs[n],gv[n],"native or unrelated VS constant changed");
        if (native || (n!=16 && n!=17 && n!=30 && n!=31)) near(ps[n],gp[n],"native or unrelated PS constant changed");
    }
    const double du=.5/640,dv=.5/360;
    for (const double depth : {90.,200.,900.}) for (const double xn : {-.66,.07,.57}) for (const double yn : {-.51,.0,.74}) {
        // Build the world position independently from the headset's logged
        // tangent bounds and a rigid rotation, then project that point plus
        // each of eight view-space offsets through the real camera matrix.
        const double vx=(view.l+(xn+1)*.5*(view.r-view.l))*depth;
        const double vy=(view.b+(yn+1)*.5*(view.t-view.b))*depth;
        for (int k=-1;k<8;++k) {
            const double dx=k<0?0:18*std::cos(k*.7853981633974483);
            const double dy=k<0?0:18*std::sin(k*.7853981633974483);
            Vec point{};
            for (int i=0;i<3;++i) point[i]=view.position[i]+(vx+dx)*view.right[i]+(vy+dy)*view.up[i]+depth*view.forward[i];
            const auto clip=[&](int i) {return point[0]*vp[i]+point[1]*vp[4+i]+point[2]*vp[8+i]+vp[12+i];};
            const auto uv=nativeUv(xn,yn,depth,dx,dy,vs,ps);
            near(uv[0],.5+.5*clip(0)/clip(3)+du,"AO horizontal tap missed the projected world point");
            near(uv[1],.5-.5*clip(1)/clip(3)+dv,"AO vertical tap missed the projected world point");
            if (k<0) {
                auto before=nativeUv(xn,yn,depth,0,0,gv,gp);
                near(uv[0],before[0],"center shifted horizontally");
                near(uv[1],before[1],"center shifted vertically");
            }
        }
    }
    if (!native) {
        // A depth discontinuity between the original and physical sample
        // positions falsifies the original angular radius even though the
        // central depth pixel was correct. t0 is the 360-row guest texture.
        auto before=nativeUv(0,0,200,0,18,gv,gp),after=nativeUv(0,0,200,0,18,vs,ps);
        check(std::abs(before[1]-after[1])*360>4,"fixture does not expose a visible spatial-kernel mismatch");
        const double edge=(before[1]+after[1])*.5;
        check((before[1]<edge)!=(after[1]<edge),"synthetic depth edge sampled on same side");
    }
    vs=gv;ps=gp;
    vp[0]=vp[4]=vp[8]=0;
    check(!cogboxvr::CorrectSpatialAo(vs.data(),sizeof(vs),ps.data(),sizeof(ps),vp.data()) && vs==gv && ps==gp,"invalid projection mutated a buffer");
}
}
int main() {
    using cogboxvr::IsAoSpatialShader;
    check(IsAoSpatialShader(0x4C415E911BB8A65C,0xC387502BA72722AE) && IsAoSpatialShader(0x4C415E911BB8A65C,0xF2F4AC99F09DAB6E) &&
          !IsAoSpatialShader(0x4C415E911BB8A65C,0x48F48375542A55A9) && !IsAoSpatialShader(0,0xC387502BA72722AE),"raw/history shader gating");
    run({{1,0,0},{0,1,0},{0,0,1},{0,0,0},-1.28,1.28,-.72,.72},true);
    // Different horizontal optical centers for the two eyes, +18 yaw, -11
    // pitch, +9 roll and a tracked translation (centimeters).
    constexpr double yaw=.3141592654,pitch=-.1919862177,roll=.1570796327;
    const Vec f{std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch)};
    const Vec rr{std::cos(yaw),0,-std::sin(yaw)};
    const Vec uu{-std::sin(yaw)*std::sin(pitch),std::cos(pitch),-std::cos(yaw)*std::sin(pitch)};
    Vec r{},u{};
    for (int i=0;i<3;++i) { r[i]=std::cos(roll)*rr[i]+std::sin(roll)*uu[i];u[i]=std::cos(roll)*uu[i]-std::sin(roll)*rr[i]; }
    run({r,u,f,{-3.2,7,-45},-1.45,1.14,-1.389,.965},false);
    run({r,u,f,{3.2,7,-45},-1.11,1.49,-1.35,1.01},false);
}
