#include "../mod/resolve_backend.hpp"
#include "../mod/vr.hpp"
#include "../mod/stereo_backend.hpp"
#include "../mod/present_write.hpp"
#include "../mod/native_resolution.hpp"
#include "../mod/game_hud.hpp"
#include "../mod/camera.hpp"
#include "../mod/shadow_receiver.hpp"
#include "../mod/material_projection.hpp"
#include "../mod/ao_history.hpp"
#include "../mod/ao_spatial.hpp"
#include "../mod/light_shaft.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>
using namespace xenos::renderer::gpu;
namespace {
bool haveTestEyes{};
VrEye testEyes[2]{};
}
void VrLog(const char*, ...) {}
bool VrGetEyeRenderSize(ID3D12CommandQueue*,uint32_t&,uint32_t&) {return false;}
bool VrBeginFrame(ID3D12CommandQueue*,VrEye (&eyes)[2]) {
    if (haveTestEyes) std::copy_n(testEyes,2,eyes);
    return haveTestEyes;
}
bool VrSubmitFrame(ID3D12Resource*,ID3D12Resource*,D3D12_RESOURCE_STATES,bool,uint64_t,float) {return false;}
void VrCancelFrame() {}
void VrShutdown() {}
namespace {
void check(bool success,const char* why) {
    if (!success) { std::fprintf(stderr,"FAIL %s\n",why); std::exit(1); }
}

void aimHudTests() {
    using namespace cogboxvr;
    GraphicsPipelineDesc p{};
    p.color_count=1;
    p.color_write_masks[0]=15;
    p.color_formats[0]=Format::kR8G8B8A8Unorm;
    p.color_blend[0]={true,BlendFactor::kSrcAlpha,BlendFactor::kInvSrcAlpha};
    constexpr uint64_t g2vs=0xf64e37ff1ec8b042, g2ps=0x258c2eb0ed4dd7c9;
    constexpr uint64_t g3vs=0x2353936a9bc318b7, g3ps=0xb1d2ef7d90f96787;
    check(HudPipelineInput(p,g2vs,g2ps)==CanvasInput::Gears2Canvas &&
          HudPipelineInput(p,g3vs,g3ps)==CanvasInput::Unrestricted,"both titles' separate basic Canvas materials");
    check(HudPipelineInput(p,g3vs,0x50950127c5476137)==CanvasInput::None && HudPipelineInput(p,g2vs,g3ps)==CanvasInput::None,
          "unknown effects and mismatched shader pairs stay native");
    check(HudPipelineInput(p,g3vs,0x090f8c2133c2977d)==CanvasInput::GlyphPage,"shared Gears 3 effect requires a glyph page");
    TextureDesc tex{};
    tex.width=tex.height=512;
    tex.format=Format::kBC3;
    const auto reloadVs=0x3a48a5d20ac178a6ull;
    for (auto ps : {0x7b021a55472f3d73ull,0xc1a36c6705deebedull}) {
        check(HudPipelineInput(p,reloadVs,ps,true)==CanvasInput::ActiveRounds &&
              HudPipelineInput(p,reloadVs,ps,false)==CanvasInput::ActiveRounds,
              "both alpha variants of the G3/Judgment reload material follow the HUD");
    }
    for (auto ps : {0x111039410cf5fc83ull,0xd37190861555230eull}) {
        check(HudPipelineInput(p,0x64e91a614738df85,ps)==CanvasInput::ActiveRounds &&
              HudPipelineInput(p,reloadVs,ps)==CanvasInput::None,
              "Gears 2 uses its own active rounds shader pair");
    }
    check(ActiveRoundsDraw(tex,4) && !ActiveRoundsDraw(tex,18),
          "active ammo overlays use one quad from the weapon HUD atlas");
    tex.format=Format::kBC1;
    check(!ActiveRoundsDraw(tex,4),"Tac-Com beacon texture is excluded from the ammo overlay");
    tex.width=tex.height=256;
    tex.format=Format::kBC3;
    check(!ActiveRoundsDraw(tex,4),"a weapon reticle cannot qualify as the ammo atlas");
    tex.width=tex.height=512;
    tex.format=Format::kR8Unorm;
    TextureView view{};
    view.components[0]=view.components[1]=view.components[2]=0;
    view.components[3]=5;
    check(HudTexture(tex)==CanvasInput::GlyphPage && IsGlyphView(view),"real font draw has a red-channel page and its swizzle");
    view.components[3]=3;
    tex.format=Format::kBC3;
    check(HudTexture(tex)!=CanvasInput::GlyphPage && !IsGlyphView(view),"color damage image cannot qualify as the glyph page");
    tex.height=32;
    check(HudPipelineInput(p,0x64e91a614738df85,0x94ee1e63286362b6)==HudTexture(tex),
          "Gears 2 pause highlight uses captured narrow BC3 strip");
    tex.width=2048; tex.height=256;
    check(!HudDraw(HudPipelineInput(p,g2vs,g2ps),HudTexture(tex),12) &&
          HudDraw(HudPipelineInput(p,g2vs,g2ps),HudTexture(tex),6),"the two full-width G2 letterbox quads retain coverage");
    p.color_blend[0].src=BlendFactor::kDestColor; p.color_blend[0].dst=BlendFactor::kZero;
    check(HudPipelineInput(p,0x51b0fc3cb4c455a2,0x7e8d07b7ec1689fc)==CanvasInput::None,
          "Gears 3 full-screen pause modulation retains native coverage");
    p.color_blend[0].src=BlendFactor::kSrcAlpha; p.color_blend[0].dst=BlendFactor::kInvSrcAlpha;
    const auto menuColor=HudPipelineInput(p,0xe94ca7def9e09503,0xb58c28c842bb1f39);
    check(!HudDraw(menuColor,CanvasInput::None,30,true) && HudDraw(menuColor,CanvasInput::None,72,false) &&
          HudDraw(menuColor,CanvasInput::None,30,false),"G3 full-screen color batch and later menu decoration are separate");
    p.depth_enable=true;
    check(HudPipelineInput(p,g2vs,g2ps)==CanvasInput::None,"scene pipelines excluded even when shaders match");

    const Viewport original{0,0,1280,720,0,1};
    const Rect clip{0,0,1280,720};
    VrEye eye{{{0,0,0,1},{-.032f,0,-.45f}},
              {std::atan(-1.f),std::atan(1.f),std::atan(.7f),std::atan(-1.f)}};
    const auto centered=AimHudRaster(eye,original,clip,.7f);
    const auto centerX=[](const HudRaster& h){return h.viewport.x+h.viewport.width*.5f;};
    const auto centerY=[](const HudRaster& h){return h.viewport.y+h.viewport.height*.5f;};
    check(std::abs(centerX(centered)-640)<.001f && std::abs(centerY(centered)-720*.7/1.7)<.001f &&
          std::abs(centered.viewport.width-896.f)<.001f,"original reticle center projects to native asymmetric optical axis");
    const auto full=AimHudRaster(eye,original,clip,1.f);
    check(std::abs(centerX(full)-centerX(centered))<.001f && std::abs(centerY(full)-centerY(centered))<.001f &&
          full.viewport.width==1280,"HUD size and aim anchoring are independent");
    constexpr float yaw=.314159265f;
    eye.pose.orientation={0,std::sin(yaw/2),0,std::cos(yaw/2)};
    const auto turned=AimHudRaster(eye,original,clip,.7f);
    check(std::abs(centerX(turned)-(1+std::tan(yaw))*640)<.001f && turned.scissor.x1==1280,
          "head turns move original crosshair to the projected game direction and crop to the eye");
    eye.pose.position.x=.032f;
    const auto other=AimHudRaster(eye,original,clip,.7f);
    check(centerX(other)==centerX(turned),"both eyes describe the same aiming ray at infinity");
    const Rect partialClip{160,90,320,180};
    const auto clipped=AimHudRaster(eye,original,partialClip,.7f);
    check(clipped.scissor.x0==int(std::floor(turned.viewport.x+112)) &&
          clipped.scissor.y0==int(std::floor(turned.viewport.y+63)),"partial canvas clipping follows its contents");
    eye.pose.orientation={0,1,0,0};
    const auto behind=AimHudRaster(eye,original,clip,.7f);
    check(behind.scissor.x0==behind.scissor.x1,"aim outside the forward hemisphere cannot mirror behind the player");
}
std::vector<uint8_t> resource(int id) {
    auto h=GetModuleHandleW(nullptr);
    auto res=FindResourceW(h,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    check(bool(res),"stock shader fixture");
    const auto* bytes=static_cast<const uint8_t*>(LockResource(LoadResource(h,res)));
    return {bytes,bytes+SizeofResource(h,res)};
}
struct Call { PipelineHandle pipe; ComputeBindings bindings; };
struct Fake final : Backend {
    BackendStats stats{};
    TextureHandle nextTexture{1},zeroTarget{};
    bool cap{},cleared{},forceSeen{};
    unsigned plays{};
    uint64_t sent{},retired{},waited{},drops{},live{},fills{};
    bool SupportsMixedAttachmentSizes() const override {return cap;}
    bool SupportsStorage(Format) const override {return cap;}
    bool PipelineWaitSupported() const override {return cap;}
    bool HasEarlySubmit() const override {return cap;}
    void NotePlayFrame() override {++plays;}
    uint64_t TextureLoadDrops() const override {return drops;}
    uint64_t LiveJobsLeft() override {return live;}
    uint64_t PipelineFillsLeft() override {return fills;}
    bool ZeroTexture(TextureHandle h,bool force) override {zeroTarget=h;forceSeen=force;return cleared;}
    PipelineHandle CreateComputePipelineMips(ShaderHandle h) override {return h+1000;}
    uint64_t LastSubmittedFence() override {return sent;}
    ShaderHandle nextShader{1};
    PipelineHandle nextGraphics{1};
    std::vector<float> pixelBank, drawnPixelBank, vertexBank, drawnVertexBank;
    std::array<TextureDesc,8> textures{};
    std::vector<Call> calls;
    size_t* dispatchesAtDestruction{};
    ~Fake() override { if (dispatchesAtDestruction) *dispatchesAtDestruction=calls.size(); }
    static constexpr PipelineHandle barrier=9000;
    ShaderHandle CreateShader(ShaderStage,const void*,size_t) override { return nextShader++; }
    PipelineHandle CreateComputePipeline(ShaderHandle h) override { return h+100; }
    void Dispatch(PipelineHandle p,const ComputeBindings& b,uint32_t,uint32_t,uint32_t) override {
        calls.push_back({p,b});
    }
    bool TextureInfo(TextureHandle t,TextureDesc& out) const override {
        if (t>=textures.size()) return false;
        out=textures[t];
        return true;
    }
    void SetViewport(const Viewport&) override { calls.push_back({barrier,{}}); }
    const BackendStats& Stats() const override { return stats; }
    bool Init(const BackendOptions& options, std::string& error) override { return {}; }
    std::string Describe() const override { return {}; }
    ShaderIL GetShaderIL() const override { return {}; }
    bool IsLost(std::string* reason = nullptr) override { return {}; }
    TextureHandle CreateTexture(const TextureDesc& desc) override {return nextTexture++;}
    void DestroyTexture(TextureHandle texture) override {}
    TextureHandle ImportTexture(void* native_resource, Format format, uint32_t state_now) override { return {}; }
    void ReleaseImport(TextureHandle texture, uint32_t final_state) override {}
    PipelineHandle GetGraphicsPipeline(const GraphicsPipelineDesc&, bool = false, bool* = nullptr) override { return nextGraphics++; }
    void UploadGuestMemory(uint32_t guest_physical, const void* data, uint32_t size) override {}
    void SetRenderTargets(uint32_t color_count, const TextureHandle* colors, TextureHandle depth, bool bits_view = false) override {}
    void ClearDepthStencil(TextureHandle depth, bool clear_depth, float depth_value, bool clear_stencil, uint8_t stencil_value, const Rect* rects, uint32_t rect_count) override {}
    void SetScissor(const Rect& scissor) override {}
    void SetStencilRef(uint8_t ref) override {}
    void SetBlendConstant(const float rgba[4]) override {}
    void ClearColor(TextureHandle texture, const float rgba[4], const Rect* rects = nullptr, uint32_t rect_count = 0) override {}
    void SetPipeline(PipelineHandle pipeline) override {}
    void SetConstants(ShaderStage stage, uint32_t slot, const void* data, uint32_t size) override {
        if ((stage==ShaderStage::kPixel || stage==ShaderStage::kVertex) && slot==kCbFloat) {
            check(size%sizeof(float)==0,"float bank is float-aligned");
            auto& bank=stage==ShaderStage::kPixel ? pixelBank : vertexBank;
            bank.resize(size/sizeof(float));
            if (size) std::memcpy(bank.data(),data,size);
        }
    }
    void SetTextures(const TextureView* views96, const SamplerDesc* samplers32, uint32_t view_count = 96, uint32_t sampler_count = 32) override {}
    void UploadTexture(TextureHandle texture, uint32_t mip, uint32_t layer, const void* data, uint32_t row_bytes, uint32_t rows, uint32_t slices) override {}
    void Draw(uint32_t) override { drawnPixelBank=pixelBank; drawnVertexBank=vertexBank; }
    void DrawIndexed(const uint32_t* indices, uint32_t index_count) override {}
    void NextFrame() override {}
    BufferHandle CreateIndexBuffer(const uint32_t* indices, uint32_t index_count) override { return {}; }
    void ReleaseIndexBuffer(BufferHandle buffer) override {}
    void DrawIndexedBuffer(BufferHandle buffer, uint32_t index_count) override {}
    OcclusionHandle BeginOcclusionQuery() override { return {}; }
    void EndOcclusionQuery(OcclusionHandle query) override {}
    bool GetOcclusionResult(OcclusionHandle query, uint64_t* samples) override { return {}; }
    void ReleaseOcclusionQuery(OcclusionHandle query) override {}
    ReadbackHandle ReadbackTexture(TextureHandle texture, const Rect& region) override { return {}; }
    bool IsReadbackReady(ReadbackHandle readback) override { return {}; }
    const uint8_t* ReadbackData(ReadbackHandle readback, uint32_t& row_pitch_bytes) override { return {}; }
    void ReleaseReadback(ReadbackHandle readback) override {}
    uint64_t Submit() override {return ++sent;}
    uint64_t CompletedFence() override {return retired;}
    void WaitForFence(uint64_t fence) override {waited=retired=fence;}
    void BeginEvent(const char* name) override {}
    void EndEvent() override {}
};
// Input to the receiver's multiply-add sequence, independently reconstructed
// from screen position and the reversed scene-depth sample at one world point.
std::array<float,4> receiverInput(const float vp[16],const float point[4],const float* depthParams) {
    float clip[4]{};
    for (int i=0;i<4;++i)
        for (int j=0;j<4;++j) clip[i]+=point[j]*vp[j*4+i];
    const float sample=1.f-clip[2]/clip[3];
    const float depth=1.f/(sample*depthParams[2]-depthParams[3]);
    return {clip[0]/clip[3]*depth,clip[1]/clip[3]*depth,depth,1};
}
float receiverLane(const std::array<float,4>& input,const float* rows,unsigned lane) {
    float result{};
    for (int row=0;row<4;++row) result+=input[row]*rows[row*4+lane];
    return result;
}
void verifyShadowBank(const std::vector<float>& original,const std::vector<float>& drawn,
                      cogboxvr::ReceiverLayout layout,const float guest[16],const VrEye& eye) {
    const unsigned first=layout.first;
    float eyeVp[16]{};
    check(CameraTransform(guest,eye,eyeVp),"stereo geometry fixture qualifies as a game projection");
    check(drawn.size()==original.size() && drawn!=original,"complete, eye-specific receiver bank bound at draw");
    for (size_t i=0;i<drawn.size();++i) {
        const size_t reg=i/4;
        const bool projected=reg>=first && reg<first+4;
        const bool attenuation=layout.attenuation && reg>=8 && reg<12 && i%4!=3;
        if (!projected && !attenuation)
            check(drawn[i]==original[i],"unrelated constants, attenuation W and compacted tail preserved");
    }
    const float points[][4]={{-11,4,90,1},{18,-20,225,1},{130,90,570,1}};
    for (const auto& point:points) {
        const auto nativeInput=receiverInput(guest,point,original.data()+2*4);
        const auto eyeInput=receiverInput(eyeVp,point,original.data()+2*4);
        const auto compare=[&](unsigned reg,unsigned lanes) {
            for (unsigned lane=0;lane<lanes;++lane) {
                const float expected=receiverLane(nativeInput,original.data()+reg*4,lane);
                const float actual=receiverLane(eyeInput,drawn.data()+reg*4,lane);
                check(std::abs(actual-expected)<.0001f*(1.f+std::abs(expected)),
                      "same surface maps to the native light texel, depth and attenuation in both eyes");
            }
        };
        compare(first,4);
        if (layout.attenuation) compare(8,3);
    }
}

// Synthetic SM5.1 instructions with the same operand layouts as the native
// compiler's conditional attenuation branch. The fixture contains no game code.
std::vector<uint32_t> materialFixture(unsigned row=7, unsigned slot=0, unsigned gate=1) {
    std::vector<uint32_t> d={0x43425844,0,0,0,0,1,0,1,36,0x58454853,0,0x51,0};
    const auto ins=[&](std::initializer_list<uint32_t> op) { d.insert(d.end(),op); };
    for (unsigned lane=0;lane<4;++lane)
        ins({0x09000038,0x100072,33,0x100006+0x550*lane,3,0x308346,1,1,row+lane});
    ins({0x09000001,0x100012,29,0x30800a,2,2,1,0x4001,gate});
    ins({0x09000038,0x100032,38,0x100006,0,0x308046,1,1,1});
    ins({0x09000000,0x100032,30,0x100046,36,0x308fb6,1,1,1});
    ins({0x0b000045,0x1000f2,32,0x100046,30,0x207e46,8,slot,0x206000,8,slot});
    d[6]=uint32_t(d.size()*4); d[10]=d[6]-44; d[12]=uint32_t(d.size()-11);
    return d;
}
void materialProjectionTests() {
    using namespace cogboxvr;
    auto sig=materialFixture();
    check(MaterialProjectionRow(sig.data(),sig.size()*4)==7,"native SM5.1 mesh reads mask t0");
    for (auto bad:{materialFixture(7,3),materialFixture(7,0,2)})
        check(!MaterialProjectionRow(bad.data(),bad.size()*4),"unrelated texture or material switch");
    check(!MaterialProjectionRow(sig.data(),sig.size()*4-1),"truncated native shader container");
    auto scheduled=materialFixture();
    scheduled[13+3]=0x100aa6; // Position X was copied into a temporary Z lane.
    // The same scheduling exception requires its exact checksum and an active
    // b128 branch. Unrelated bytecode fingerprints cannot select it.
    auto* id=reinterpret_cast<uint8_t*>(scheduled.data())+4;
    const uint8_t fingerprint[]={0xea,0x06,0xdf,0xe6,0x35,0x6f,0xd7,0x40};
    std::memcpy(id,fingerprint,sizeof(fingerprint));
    check(MaterialProjectionRow(scheduled.data(),scheduled.size()*4)==7,"individually verified split scalar material");
    id[2]^=1;
    check(!MaterialProjectionRow(scheduled.data(),scheduled.size()*4),"unrecognized scheduled shader");
    auto invalid=sig; invalid[13]=0;
    check(!MaterialProjectionRow(invalid.data(),invalid.size()*4),"unterminated shader instruction");
    const AoMatrix guest={1.25f,0,0,0, 0,1.6f,0,0, 0,0,.999f,1, 0,0,-9.99f,0};
    const auto shifted=[&](const AoMatrix& m,std::array<float,3> t) {
        auto out=m;
        for (unsigned j=0;j<4;++j)
            for (unsigned i=0;i<3;++i) out[12+j]+=t[i]*m[4*i+j];
        return out;
    };
    auto left=std::make_unique<Fake>(),right=std::make_unique<Fake>();
    std::array<Fake*,2> backends={left.get(),right.get()};
    auto pair=MakeStereoBackend(std::move(left),std::move(right),true);
    GraphicsPipelineDesc d{};
    d.color_count=1; d.color_write_masks[0]=15;d.color_formats[0]=Format::kR10G10B10A2Unorm;
    d.ps=pair->CreateShader(ShaderStage::kPixel,sig.data(),sig.size()*4);
    const auto material=pair->GetGraphicsPipeline(d);
    d.ps=0;
    const auto ordinary=pair->GetGraphicsPipeline(d);
    TextureView view{}; view.texture=pair->CreateTexture(TextureDesc{});
    pair->SetTextures(&view,nullptr,1,0);
    pair->SetViewport({0,0,1280,720,0,1});
    std::array<uint32_t,40> flags{};flags[4]=1;
    std::array<float,3> origin={-105.f,291.f,74.f};
    auto raw=shifted(guest,origin);
    std::vector<float> bank(16*4,91.f);
    for (unsigned j=0;j<4;++j) raw[4*j+2]=33.f+j; // Independent material lanes must survive.
    std::copy(raw.begin(),raw.end(),bank.begin()+28);
    bank[4]=.5f;bank[5]=-.5f;bank[6]=.50069f;bank[7]=.50039f;
    pair->SetConstantsBoth(kCbBoolLoop,flags.data(),uint32_t(sizeof(flags)));
    haveTestEyes=true;
    for (unsigned f=0;f<2;++f) {
        const float yaw=f?.16f:-.13f;
        for (unsigned i=0;i<2;++i)
            testEyes[i]={{{0,std::sin(yaw),0,std::cos(yaw)},{i?.034f:-.034f,.03f,.11f}},
                         {i?-.76f:-.88f,i?.88f:.76f,.77f,-.69f}};
        const uint32_t prefix=11*16;
        pair->SetConstants(ShaderStage::kVertex,kCbFloat,guest.data(),sizeof(guest));
        pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,bank.data(),prefix,bank.data()+44,uint32_t(bank.size()*4-prefix));
        pair->SetPipeline(material);pair->Draw(777);
        for (unsigned i=0;i<2;++i) {
            AoMatrix eye;
            check(CameraTransform(guest.data(),testEyes[i],eye.data()),"actual per-eye camera");
            const auto expected=shifted(eye,origin);
            const auto& out=backends[i]->drawnPixelBank;
            check(out.size()==bank.size(),"compacted material tail");
            for (unsigned n=0;n<bank.size();++n) {
                const bool active=n>=28 && n<44 && n%4!=2;
                check(active ? std::abs(out[n]-expected[n-28])<.001f : out[n]==bank[n],
                      "eye-projected mask agrees with object and eye world transforms");
            }
        }
        pair->SetPipeline(ordinary);pair->Draw(777);
        check(backends[0]->drawnPixelBank==bank && backends[1]->drawnPixelBank==bank,"next mesh restores original PS bank");
        pair->SetPipeline(material);flags[4]=0;
        pair->SetConstants(ShaderStage::kPixel,kCbBoolLoop,flags.data(),sizeof(flags));pair->Draw(777);
        check(backends[0]->drawnPixelBank==bank,"disabled material attenuation branch");
        flags[4]=1;pair->SetConstantsSplit(ShaderStage::kPixel,kCbBoolLoop,flags.data(),16,flags.data()+4,sizeof(flags)-16);
        pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,bank.data(),prefix-16,bank.data()+40,uint32_t(bank.size()*4-prefix+16));
        pair->Draw(777);
        check(backends[0]->drawnPixelBank==bank,"compacted high registers cannot fill missing fourth projection row");
        pair->NextFrame();
    }
    auto foreign=raw;foreign[1]=.88f;
    check(!MaterialScreenProjection(foreign.data(),guest.data(),guest.data()),"different camera matrix");
    haveTestEyes=false;
    std::puts("PASS Gears 3 mesh attenuation geometry, renderer state and SM5.1 signature");
}

void directionalLightShaftTests() {
    using namespace cogboxvr;
    constexpr uint64_t extractVs=0x8e485b68e28012f8ull, extractPs=0x9ef4122e9cb31d8dull;
    constexpr uint64_t blurVs=0x9370847cbef07c60ull, blurPs=0x511cfa6d3b45e7afull;
    constexpr uint64_t compositeVs=0xd56d5744d53b1e72ull, compositePs=0x91fcbd6ef73e47c8ull;
    check(DirectionalLightShaft(blurVs,0x4406a4beb8989ef4ull)==LightShaftPass::Blur &&
          DirectionalLightShaft(blurVs,extractPs)==LightShaftPass::None,"matched compiled light-shaft shaders only");
    auto left=std::make_unique<Fake>(), right=std::make_unique<Fake>();
    const std::array<Fake*,2> backends{left.get(),right.get()};
    auto pair=MakeStereoBackend(std::move(left),std::move(right),true);
    const auto pipeline=[&](uint64_t vs,uint64_t ps,bool writesDepth=false) {
        const auto shader=[&](ShaderStage stage,uint64_t id) {
            std::array<uint8_t,32> code{'D','X','B','C'};
            for (unsigned i=0;i<8;++i) code[4+i]=uint8_t(id>>(56-8*i));
            return pair->CreateShader(stage,code.data(),code.size());
        };
        GraphicsPipelineDesc d{};
        d.vs=shader(ShaderStage::kVertex,vs);
        d.ps=shader(ShaderStage::kPixel,ps);
        d.color_count=1;
        d.color_write_masks[0]=15;
        d.depth_enable=d.depth_write=writesDepth;
        return pair->GetGraphicsPipeline(d);
    };
    const auto landscape=pipeline(0x100f,0x1000,true), ordinary=pipeline(0x9000,0x2000);
    const auto extract=pipeline(extractVs,extractPs), blur=pipeline(blurVs,blurPs), composite=pipeline(compositeVs,compositePs);
    const float guest[16]={1.3f,0,0,0, 0,2.1f,0,0, 0,0,.999f,1, 0,0,-9.99f,0};
    const auto color=pair->CreateTexture({}),depth=pair->CreateTexture({});
    pair->SetRenderTargets(1,&color,depth);
    pair->SetViewport({0,0,1280,720,0,1});
    for (unsigned eye=0;eye<2;++eye) {
        const float yaw=.14f;
        testEyes[eye]={{{0,std::sin(yaw),0,std::cos(yaw)},
                        {eye?.066f:-.066f,.04f,-.3f}},
                       {eye?-.82f:-.98f,eye?.98f:.82f,.72f,-.8f}};
    }
    haveTestEyes=true;
    const auto drawLandscape=[&]() {
        pair->SetPipeline(landscape);
        pair->SetConstants(ShaderStage::kVertex,kCbFloat,guest,sizeof(guest));
        pair->Draw(120);
    };
    drawLandscape();

    std::array<float,28> vs{};
    const float invWidth=1.f/322.f,invHeight=1.f/182.f;
    vs[24]=.5f-invWidth;vs[25]=invHeight-.5f;vs[26]=.5f-invHeight*.5f;vs[27]=.5f-invWidth*.5f;
    const float xScale=1.00625f,yScale=.5715f;
    const std::array<float,4> screen={vs[24]*xScale,vs[25]*yScale,vs[27]*xScale,vs[26]*yScale};
    const auto extent=[&](float x,float y) {
        const float p[2]={screen[2]+screen[0]*x,screen[3]+screen[1]*y};
        return LightShaftExtent(p,screen);
    };
    check(LightShaftSupport(extent(.9f,.97f),1.f,1.12f)==1.f &&
          LightShaftSupport(extent(.2f,1.17f),1.f,1.12f)==0.f,
          "visible sunlight keeps full strength and beyond the edge uses a stable reference");
    const float gain=LightShaftSupport(extent(.8f,1.426f),1.04f,1.60f);
    check(gain>.22f && gain<.24f && LightShaftSupport(1.05f,1.f,1.12f)>
          LightShaftSupport(1.08f,1.f,1.12f),"sunlight strength recovers continuously into the viewport");
    for (const float nativeMix : {0.f,.4f,1.f}) {
        for (const float weight : {0.f,gain,1.f}) {
            std::array<float,36> c{};
            c[0]=8.f;c[32]=nativeMix;
            check(ScaleLightShaftComposite(c.data(),weight),"matched composite alpha constants");
            const float nativeA=.32f+.68f*nativeMix*nativeMix*nativeMix;
            const float correctedA=.32f+.68f*c[32]*c[32]*c[32];
            check(std::abs(c[0]-8.f*weight)<.00001f &&
                  std::abs(correctedA-(1.f-weight+weight*nativeA))<.00001f,
                  "weight scales both emitted light and alpha modulation");
        }
    }
    const std::array<float,4> source={-.08f,.25f,1,0};
    const auto projection=[&](const float* matrix) {
        const float w=receiverLane(source,matrix,3);
        return std::array<float,2>{xScale*(vs[27]+vs[24]*receiverLane(source,matrix,0)/w),
                                   yScale*(vs[26]+vs[25]*receiverLane(source,matrix,1)/w)};
    };
    const auto center=projection(guest);
    std::vector<float> bank(44,34.f);
    bank[12]=0; bank[13]=0; bank[14]=1.f-3.f*invWidth; bank[15]=1.f-3.f*invHeight;
    bank[18]=xScale; bank[19]=yScale;
    bank[28]=center[0]; bank[29]=center[1]; bank[30]=0; bank[31]=1;
    const auto writeBank=[&]() {
        pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,bank.data(),8*16,bank.data()+32,uint32_t(bank.size()*4-8*16));
    };
    const auto verify=[&]() {
        for (unsigned i=0;i<2;++i) {
            const auto& drawn=backends[i]->drawnPixelBank;
            float eyeVp[16]{};
            check(CameraTransform(guest,testEyes[i],eyeVp),"light-shaft camera fixture");
            const auto projected=projection(eyeVp);
            check(drawn.size()==bank.size(),"complete light-shaft constant bank");
            for (size_t n=0;n<bank.size();++n) {
                if (n==28 || n==29) check(std::abs(drawn[n]-projected[n-28])<.00001f,"directional source projects to the same pixel as the world ray");
                else check(drawn[n]==bank[n],"unrelated light-shaft constants unchanged");
            }
        }
    };
    // Only the final pass reads VS c6. The full-screen blur shaders run with
    // no float vertex constants, and the extractor also does not require c6.
    pair->SetConstants(ShaderStage::kVertex,kCbFloat,vs.data(),0);
    writeBank();
    pair->SetPipeline(blur);pair->Draw(6);
    check(backends[0]->drawnPixelBank==bank,"blur without extraction is untouched");
    pair->SetPipeline(extract);pair->Draw(6);verify();
    pair->SetPipeline(blur);pair->Draw(6);verify();
    pair->SetPipeline(blur);pair->Draw(6);verify();
    bank[14]=xScale;bank[15]=yScale;
    writeBank();
    pair->SetPipeline(composite);pair->Draw(6);
    check(backends[0]->drawnPixelBank==bank,"composite requires its own UV transform");
    pair->SetConstants(ShaderStage::kVertex,kCbFloat,vs.data(),sizeof(vs));
    pair->Draw(6);verify();
    pair->SetPipeline(ordinary);pair->Draw(6);
    check(backends[0]->drawnPixelBank==bank && backends[1]->drawnPixelBank==bank,"ordinary draw restores guest PS constants");
    pair->NextFrame();
    drawLandscape();
    pair->SetPipeline(composite);pair->Draw(6);
    check(backends[0]->drawnPixelBank==bank,"composite cannot reuse a prior frame's shaft source");
    const std::array<float,4> farSun={.65f,2.f,1,0};
    const float w=receiverLane(farSun,guest,3);
    bank[28]=screen[2]+screen[0]*receiverLane(farSun,guest,0)/w;
    bank[29]=screen[3]+screen[1]*receiverLane(farSun,guest,1)/w;
    bank[14]=1.f-3.f*invWidth;bank[15]=1.f-3.f*invHeight;
    bank[0]=8.f;bank[32]=0.f;
    writeBank();
    pair->SetPipeline(extract);pair->Draw(6);
    check(backends[0]->drawnPixelBank[0]==8.f && backends[1]->drawnPixelBank[0]==8.f &&
          backends[0]->drawnPixelBank[28]!=bank[28] && backends[1]->drawnPixelBank[28]!=bank[28],
          "offscreen extraction still projects the real direction");
    pair->SetPipeline(blur);pair->Draw(6);
    check(backends[0]->drawnPixelBank[0]==8.f && backends[1]->drawnPixelBank[0]==8.f,
          "offscreen blur does not change composite controls");
    bank[14]=xScale;bank[15]=yScale;
    bank[39]=1.f;
    pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,bank.data(),9*16,bank.data()+36,2*16);
    pair->SetConstants(ShaderStage::kVertex,kCbFloat,vs.data(),sizeof(vs));
    pair->SetPipeline(composite);pair->Draw(6);
    check(backends[0]->drawnPixelBank[0]==0.f && backends[1]->drawnPixelBank[0]==0.f &&
          backends[0]->drawnPixelBank[32]==1.f && backends[1]->drawnPixelBank[32]==1.f,
          "a very remote source uses neutral composition in both eyes");
    pair->SetPipeline(ordinary);pair->Draw(6);
    check(backends[0]->drawnPixelBank==bank && backends[1]->drawnPixelBank==bank,
          "ordinary draw restores the alpha and color controls");
    haveTestEyes=false;
}

void aoBackendTests() {
    using namespace cogboxvr;
    const AoMatrix guest={1.25f,0,0,0, 0,1.6f,0,0, 0,0,.999f,1, 0,0,-9.99f,0};
    auto left=std::make_unique<Fake>(),right=std::make_unique<Fake>();
    const std::array<Fake*,2> backends={left.get(),right.get()};
    auto pair=MakeStereoBackend(std::move(left),std::move(right),true);
    auto shader=[&](ShaderStage stage,uint64_t id) {
        std::array<uint8_t,32> code{'D','X','B','C'};
        for (int i=0;i<8;++i) code[i+4]=uint8_t(id>>(56-8*i));
        return pair->CreateShader(stage,code.data(),code.size());
    };
    auto pipeline=[&](uint64_t ps,Format format) {
        GraphicsPipelineDesc d{};
        d.vs=shader(ShaderStage::kVertex,0x4C415E911BB8A65C);
        d.ps=shader(ShaderStage::kPixel,ps);
        d.color_count=1; d.color_write_masks[0]=15; d.color_formats[0]=format;
        return pair->GetGraphicsPipeline(d);
    };
    const auto spatial=pipeline(0xC387502BA72722AE,Format::kR16G16Float);
    const auto history=pipeline(0x48F48375542A55A9,Format::kR16G16Float);
    const auto ordinary=pipeline(0x48F48375542A55A9,Format::kR8G8B8A8Unorm);
    pair->SetViewport({0,0,640,360,0,1});
    std::vector<float> vs(12*4,0),ps(15*4,.27f);
    std::copy(guest.begin(),guest.end(),vs.begin());
    vs[6*4]=.8f; vs[7*4+1]=.625f; vs[8*4+2]=1.f; vs.back()=833.f;
    ps[4*4]=.625f; ps[4*4+1]=-.8f;
    std::copy(guest.begin(),guest.end(),ps.begin()+8*4); ps.back()=977.f;
    haveTestEyes=true;
    std::array<AoMatrix,2> previousEyes{};
    for (int frame=0;frame<3;++frame) {
        if (frame==2) pair->NextFrame(); // Missed gameplay / AO frame.
        const float yaw=frame*.12f;
        std::array<AoMatrix,2> currentEyes;
        for (int i=0;i<2;++i) {
            testEyes[i]={{{0,std::sin(yaw),0,std::cos(yaw)},{i ? .032f:-.032f,.01f,.06f}},
                         {i ? -.68f:-.85f,i ? .85f:.68f,.76f,-.71f}};
            check(CameraTransform(guest.data(),testEyes[i],currentEyes[i].data()),"AO fixture camera");
        }
        pair->SetConstantsSplit(ShaderStage::kVertex,kCbFloat,vs.data(),9*16,vs.data()+9*4,3*16);
        pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,ps.data(),12*16,ps.data()+12*4,3*16);
        pair->SetPipeline(spatial); pair->Draw(6);
        for (int i=0;i<2;++i) {
            auto v=vs,p=ps;
            check(CorrectSpatialAo(v.data(),9*16,p.data(),8*16,currentEyes[i].data()),"valid spatial fixture");
            check(backends[i]->drawnVertexBank==v && backends[i]->drawnPixelBank==p,
                  "both spatial banks corrected per eye, compact tails preserved");
        }
        pair->SetPipeline(history); pair->Draw(6); // Native bank not re-uploaded.
        for (int i=0;i<2;++i) {
            auto p=ps;
            if (frame==1) check(AoHistoryProjection(vs.data()+6*4,ps.data()+8*4,guest,currentEyes[i],
                                guest,previousEyes[i],p.data()+8*4),"AO history fixture");
            else p[3*4]=0;
            check(backends[i]->drawnPixelBank==p,"consecutive guest frames use each eye's own previous view");
            check(std::equal(vs.begin()+16,vs.end(),backends[i]->drawnVertexBank.begin()+16),
                  "spatial ray constants restored before temporal sampling");
        }
        pair->SetPipeline(ordinary); pair->Draw(6);
        for (int i=0;i<2;++i) {
            auto v=vs; std::copy(currentEyes[i].begin(),currentEyes[i].end(),v.begin());
            check(backends[i]->drawnVertexBank==v && backends[i]->drawnPixelBank==ps,
                  "ordinary draw after AO uses its stereo geometry bank and untouched pixel bank");
        }
        previousEyes=currentEyes;
        pair->NextFrame();
    }
    haveTestEyes=false;
}
void shadowReceiverTests() {
    using namespace cogboxvr;
    constexpr uint64_t ids[3][4]={
        {0x25A70E84F0C582A7,0x451729C63B228C6A,0x0AC35A010A585C77,0x19154EABBCE24617},
        {0x1D78E5DCBDF45C55,0xD440AE0327076CD2,0xDAB46455FB5DE9A7,0x7D05364B407BD361},
        {0xE605C456726F627E,0xCB0C3E6B6D474909,0x86AECFFE1FF53923,0xDC7523D01D0D208C}};
    constexpr unsigned firstRows[]={8,13,15};
    for (int i=0;i<3;++i)
        for (auto id:ids[i]) check(ShadowReceiverLayout(id).first==firstRows[i] && ShadowReceiverLayout(id).attenuation==(i!=0),
                                  "stock and PCSS receiver layouts");
    check(!ShadowReceiverLayout(ids[0][0]^1).first,"unknown program stays native");

    const float guest[]={1.25f,0,0,0, 0,1.6f,0,0, 0,0,.999f,1, 0,0,-9.99f,0};
    const float identity[]={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::vector<float> original(24*4);
    for (size_t i=0;i<original.size();++i) original[i]=float((i*i+3*i)%31+1)/17.f;
    original[8]=9.99f;original[9]=.001f;
    original[10]=1.f/9.99f;original[11]=(1.f-.999f)/9.99f;
    const uint32_t bytes=uint32_t(original.size()*sizeof(float));
    float singular[16]{};
    auto bad=original;
    check(!CorrectShadowReceiver(bad.data(),bytes,{8},guest,singular) &&
          !CorrectShadowReceiver(bad.data(),(13+4)*16-1,{13,true},guest,guest) &&
          !CorrectShadowReceiver(bad.data(),bytes,{},guest,guest) && bad==original,
          "singular eye, truncated register and unknown layout leave guest bytes intact");

    struct Example { uint64_t ps; uint8_t first; bool attenuation; };
    constexpr Example passes[]={
        {ids[0][0],8,false}, {ids[1][1],13,true}, {ids[2][2],15,true},
        {0x2DFE551A94B0CCF7,8,false}, {0x978693CE1EE9783C,9,false},
        {0xD7CC4C08077D5823,10,false}, {0xC43F563386A908D8,11,false},
        {0x8CB60926B7C193DE,12,false}, {0x8E9267C8248020DF,14,true}
    };
    for (auto pass:passes) {
        const auto layout=ShadowReceiverLayout(pass.ps);
        check(layout.first==pass.first && layout.attenuation==pass.attenuation,"screen-to-light layout and live material constants");
        // Pure lateral motion changes the light lookup even at zero head yaw.
        // Check it independently from rotation, at several surface depths.
        for (float x:{-.20f,.20f}) for (float halfYaw:{0.f,-.13f,.13f}) {
            for (float ipd:{-.032f,.032f}) {
                VrEye eye{{{0,std::sin(halfYaw),0,std::cos(halfYaw)},{x+ipd,.01f,-.45f}},
                          {-1.f,.73f,.76f,-.71f},.45f};
                float eyeVp[16]{};
                check(CameraTransform(guest,eye,eyeVp),"sway fixture projection");
                auto corrected=original;
                check(CorrectShadowReceiver(corrected.data(),bytes,layout,guest,eyeVp),"reproject the receiver after sway");
                verifyShadowBank(original,corrected,layout,guest,eye);
            }
        }
    }
    for (int i=0;i<2;++i) {
        const float halfYaw=.085f;
        testEyes[i]={{{0,std::sin(halfYaw),0,std::cos(halfYaw)},
                      {i ? .032f : -.032f,.012f,-.37f}},
                     {i ? -.68f : -.85f,i ? .85f : .68f,.76f,-.71f}};
    }
    haveTestEyes=true;
    auto left=std::make_unique<Fake>(),right=std::make_unique<Fake>();
    auto* l=left.get();auto* r=right.get();
    auto pair=MakeStereoBackend(std::move(left),std::move(right),true);
    const auto pipeline=[&](uint64_t id,bool depthWrite=false,uint64_t vertexId=0x08C2D8CCE43A9410ull) {
        // The fake accepts an opaque program; the renderer reads its DXBC checksum.
        std::array<uint8_t,32> shader{'D','X','B','C'};
        for (unsigned i=0;i<8;++i) shader[4+i]=uint8_t(id>>(56-8*i));
        GraphicsPipelineDesc d{};
        d.ps=pair->CreateShader(ShaderStage::kPixel,shader.data(),shader.size());
        for (unsigned i=0;i<8;++i) shader[4+i]=uint8_t(vertexId>>(56-8*i));
        d.vs=pair->CreateShader(ShaderStage::kVertex,shader.data(),shader.size());
        d.color_count=1;d.color_write_masks[0]=15;
        d.depth_enable=d.depth_write=depthWrite;
        return pair->GetGraphicsPipeline(d);
    };
    const auto material=pipeline(ids[0][0]^1,true);
    const auto target=pair->CreateTexture({});
    const auto depth=pair->CreateTexture({});
    pair->SetRenderTargets(1,&target,depth);
    pair->SetViewport({0,0,3840,2160,0,1});
    pair->SetPipeline(material);
    pair->SetConstants(ShaderStage::kVertex,kCbFloat,guest,sizeof(guest));
    pair->Draw(3);
    for (auto vertexId : {0x08C2D8CCE43A9410ull,0x86C7F9391BCAF77Aull,0x12345678ull}) {
        const auto ps=vertexId==0x86C7F9391BCAF77Aull ? 0x19154EABBCE24617ull : 0x25A70E84F0C582A7ull;
        pair->SetPipeline(pipeline(ps,false,vertexId));
        pair->SetConstants(ShaderStage::kPixel,kCbFloat,original.data(),bytes);
        pair->Draw(36);
        const bool product=vertexId!=0x12345678ull;
        check((l->drawnPixelBank!=original)==product && (r->drawnPixelBank!=original)==product,
              "runtime Warehouse stock and Ultra light-volume variants and unrelated VS");
    }
    for (auto pass:passes) {
        const auto layout=ShadowReceiverLayout(pass.ps);
        const unsigned first=layout.first;
        const auto shadow=pipeline(pass.ps);
        const uint32_t low=(first+4)*16;
        for (bool split:{false,true}) {
            // A fullscreen receiver uses the main geometry camera from earlier in this frame.
            const float* matrix=split ? identity : guest;
            pair->SetConstants(ShaderStage::kVertex,kCbFloat,matrix,sizeof(guest));
            if (split) pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,original.data(),low,
                                               original.data()+low/sizeof(float),bytes-low);
            else pair->SetConstants(ShaderStage::kPixel,kCbFloat,original.data(),bytes);
            pair->SetPipeline(shadow);
            pair->Draw(3);
            verifyShadowBank(original,l->drawnPixelBank,layout,guest,testEyes[0]);
            verifyShadowBank(original,r->drawnPixelBank,layout,guest,testEyes[1]);
            check(l->drawnPixelBank!=r->drawnPixelBank,"opposite eye offsets yield distinct receiver constants");
            pair->SetPipeline(material);
            pair->Draw(3);
            check(l->drawnPixelBank==original && r->drawnPixelBank==original,
                  "ordinary material sees original bank after shader switch without a PS upload");
        }
        // Bytes in the high block represent other guest registers and cannot complete a partial matrix.
        pair->SetPipeline(shadow);
        pair->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,original.data(),low-16,
                                original.data()+low/sizeof(float)-4,bytes-low+16);
        pair->Draw(3);
        check(l->drawnPixelBank==original && r->drawnPixelBank==original,
              "split compacted high registers cannot impersonate the final receiver row");
    }
    pair->SetConstants(ShaderStage::kPixel,kCbFloat,original.data(),bytes);
    pair->NextFrame();
    pair->Draw(3);
    check(l->drawnPixelBank==original && r->drawnPixelBank==original,"no geometry camera inherited into next frame");
    haveTestEyes=false;
    std::puts("PASS Gears 3 shadow receivers: native light coordinates in both eyes, full and split PS banks, material and frame switches");
}
void centerSequenceTests() {
    SetEnvironmentVariableW(L"COGBOX_VR_CENTER_RESOLVE",L"1");
    SetEnvironmentVariableW(L"COGBOX_VR_DUAL_RESOLVE",L"1");
    SetEnvironmentVariableW(L"COGBOX_VR_UHD_KERNELS",nullptr);
    auto fake=std::make_unique<Fake>();
    auto* raw=fake.get();
    auto gpu=WithDualOutputResolve(std::move(fake));
    auto pipeline=[&](int id,bool change=false) {
        auto data=resource(id); if(change)data.back()^=1;
        return gpu->CreateComputePipeline(gpu->CreateShader(ShaderStage::kCompute,data.data(),data.size()));
    };
    const auto color=pipeline(101),depth=pipeline(102),window=pipeline(103),guest=pipeline(112),unknown=pipeline(112,true);
    for(auto& tex:raw->textures) {
        tex.width=tex.height=64;tex.format=Format::kR32Uint;tex.usage=kUsageStorage|kUsageSampled;
    }
    raw->textures[1].width=raw->textures[1].height=192;
    raw->textures[1].format=Format::kR8G8B8A8Unorm;
    raw->textures[2]=raw->textures[1];raw->textures[2].format=Format::kD24UnormS8;
    raw->textures[3].width=raw->textures[3].height=192;
    raw->textures[4].width=16384;raw->textures[4].height=4608;raw->textures[5]=raw->textures[4];
    for(bool d:{false,true}) {
        const auto pipe=d?depth:color;
        ComputeBindings one{},full{},win{},mem{};
        one.constant_count=16;one.constants[0]=1;one.constants[1]=2;one.constants[2]=24;one.constants[3]=16;
        one.constants[4]=8;one.constants[5]=8;one.constants[7]=d?0u:(6u<<7);one.constants[8]=d?0u:1u;
        one.constants[10]=d?0u:1u;one.constants[12]=3;
        one.srv[0]=d?2:1;one.srv[1]=d?2:0;one.srv_plane[1]=d?1:0;one.uav_texture=6;
        full=one;full.constants[13]=1;full.uav_texture=3;
        win.constant_count=12;win.constants[0]=0x100000;win.constants[1]=64;win.constants[2]=8;win.constants[3]=8;
        win.constants[4]=24;win.constants[5]=16;win.constants[6]=2;win.constants[7]=2;win.constants[8]=3;
        win.constants[10]=16384;win.constants[11]=32u<<20;win.srv[0]=3;win.uav_texture=4;
        mem.constant_count=8;std::copy_n(win.constants,8,mem.constants);mem.guest_u0=true;mem.srv[0]=6;
        auto prepare=[&](int count) {
            gpu->Dispatch(pipe,one,3,2,1);
            if(count>1)gpu->Dispatch(pipe,full,9,6,1);
            if(count>2)gpu->Dispatch(window,win,9,6,1);
        };
        auto checkPipes=[&](std::initializer_list<PipelineHandle> expected) {
            check(raw->calls.size()==expected.size(),"center dispatch count");
            size_t i=0;for(auto p:expected)check(raw->calls[i++].pipe==p,"center dispatch order");
            raw->calls.clear();
        };
        prepare(3);check(raw->calls.empty(),"center transaction bounded, no early GPU write");
        gpu->Dispatch(guest,mem,3,2,1);
        check(raw->calls.size()==2 && raw->calls[0].bindings.uav_texture==3 && raw->calls[0].bindings.uav2_texture==4,
              "full linear and tiled outputs retained");
        const auto& b=raw->calls[1].bindings;
        check(b.guest_u0 && b.srv[0]==3 && b.uav2_texture==6 && std::equal(mem.constants,mem.constants+8,b.constants),
              "unscaled linear and independent guest mirror retain address and destination");
        checkPipes({pipe+1,guest+1});
        for(int n:{1,2,3}) {
            prepare(n);check(raw->calls.empty(),"no intermediate execution");
            gpu->ReadbackTexture(6,{});
            if(n==1)checkPipes({pipe});
            if(n==2)checkPipes({pipe,pipe});
            if(n==3)checkPipes({pipe,pipe+1});
        }
        prepare(3);gpu->UploadGuestMemory(0,nullptr,0);gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        prepare(3);gpu->DescribeTexture(6);gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        prepare(3);gpu->SubmitEarly();gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        prepare(3);gpu->ReleaseImport(6,0);gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        prepare(3);auto other=win;other.uav_texture=5;gpu->Dispatch(window,other,9,6,1);
        gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,window,guest});
        prepare(3);gpu->Dispatch(unknown,mem,3,2,1);checkPipes({pipe,pipe+1,unknown});
        for(int i=0;i<8;++i) {
            auto different=mem;different.constants[i]^=1;
            prepare(3);gpu->Dispatch(guest,different,3,2,1);checkPipes({pipe,pipe+1,guest});
        }
        prepare(3);auto through=mem;through.uav2_texture=7;gpu->Dispatch(guest,through,3,2,1);checkPipes({pipe,pipe+1,guest});
        prepare(3);gpu->Dispatch(guest,mem,2,2,1);checkPipes({pipe,pipe+1,guest});
        auto mismatch=full;mismatch.constants[0]++;
        prepare(1);gpu->Dispatch(pipe,mismatch,9,6,1);gpu->Dispatch(window,win,9,6,1);gpu->Dispatch(guest,mem,3,2,1);
        checkPipes({pipe,pipe+1,guest});
        one.uav_texture=4;prepare(3);gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        one.uav_texture=6;raw->textures[6].samples=2;prepare(3);gpu->Dispatch(guest,mem,3,2,1);checkPipes({pipe,pipe+1,guest});
        raw->textures[6].samples=1;
    }
    SetEnvironmentVariableW(L"COGBOX_VR_CENTER_RESOLVE",nullptr);
}
}
static void paired069(bool decorator) {
    SetEnvironmentVariableW(L"COGBOX_VR_DUAL_RESOLVE",decorator?L"1":L"0");
    auto left=std::make_unique<Fake>(),right=std::make_unique<Fake>();
    auto* l=left.get();auto* r=right.get();
    l->cap=true;l->live=2;r->live=5;l->fills=1;r->fills=3;l->drops=7;r->drops=4;
    r->nextTexture=31;r->nextShader=81;r->cleared=true;
    auto pair=MakeStereoBackend(std::move(left),std::move(right));
    check(!pair->SupportsStorage(Format::kR32Uint)&&!pair->SupportsMixedAttachmentSizes()&&!pair->PipelineWaitSupported()&&!pair->HasEarlySubmit(),"capability intersection");
    r->cap=true;
    check(pair->SupportsStorage(Format::kR32Uint)&&pair->SupportsMixedAttachmentSizes()&&pair->PipelineWaitSupported()&&pair->HasEarlySubmit(),"D3D12 capabilities");
    pair->NotePlayFrame();
    check(l->plays==1&&r->plays==1&&pair->TextureLoadDrops()==11&&pair->LiveJobsLeft()==7&&pair->PipelineFillsLeft()==4,"report both eyes");
    TextureDesc desc;auto t=pair->CreateTexture(desc);
    check(pair->ZeroTexture(t,true)&&l->zeroTarget==1&&r->zeroTarget==31&&l->forceSeen&&r->forceSeen,"both clears with remapped handles");
    const char blob[]="unmatched probe shader";
    auto sh=pair->CreateShader(ShaderStage::kCompute,blob,sizeof(blob));
    auto pipe=pair->CreateComputePipelineMips(sh);
    ComputeBindings b;b.srv[0]=t;b.uav_mips_texture=t;b.uav_mip_count=5;
    pair->Dispatch(pipe,b,1,1,1);
    check(l->calls.back().pipe==1001&&r->calls.back().pipe==1081&&r->calls.back().bindings.srv[0]==31&&r->calls.back().bindings.uav_mips_texture==31&&r->calls.back().bindings.uav_mip_count==5,"mip pipeline and UAV remap");
    check(!pair->LastSubmittedFence()&&!pair->CompletedFence(),"initial fences");
    l->sent=3;r->sent=7;
    auto a=pair->LastSubmittedFence();check(a==1&&pair->LastSubmittedFence()==a,"stable paired token");
    l->retired=3;r->retired=6;check(!pair->CompletedFence(),"incomplete right eye");
    r->retired=7;check(pair->CompletedFence()==a,"both completed");
    r->sent=19;auto bFence=pair->LastSubmittedFence();check(bFence==a+1,"independent internal submit");
    pair->WaitForFence(bFence);check(l->waited==3&&r->waited==19&&pair->CompletedFence()==bFence,"wait exact backend tokens");
    auto c=pair->SubmitEarly();check(c==bFence+1&&pair->LastSubmittedFence()==c,"explicit submit token stable");
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--gears3-shadows") {
        shadowReceiverTests();
        return 0;
    }
    if (argc==2 && std::string_view(argv[1])=="--gears3-material") {
        materialProjectionTests();return 0;
    }
    if (argc==2 && std::string_view(argv[1])=="--gears3-light-shafts") {
        directionalLightShaftTests();return 0;
    }
    if (argc==2 && std::string_view(argv[1])=="--gears3-ao") {
        aoBackendTests();
        return 0;
    }
    aimHudTests();
    check(cogboxvr::NativeSceneTier(2560,2880)==3 &&
          cogboxvr::NativeSceneTier(1280,1440)==1, "scaled headset reduces native scene tier");
    check(cogboxvr::NativeSceneTier(1,1)==1 &&
          cogboxvr::NativeSceneTier(12288,12288)==4, "native scene tier bounded");
    ComputeBindings present{};
    present.uav_texture=12;present.uav2_texture=29;
    check(cogboxvr::presenterUav(present,12)==1 && cogboxvr::presenterUav(present,29)==2,"0.6.9 unpack and folded final UAV");
    check(!cogboxvr::presenterUav(present,0)&&!cogboxvr::presenterUav(present,31),"no unrelated output");
    present.guest_u0=true;check(!cogboxvr::presenterUav(present,12),"guest mirror at u0");
    present.guest_u0=false;present.scratch_u0=true;check(!cogboxvr::presenterUav(present,12),"scratch at u0");
    present.scratch_u0=false;present.uav_mip=1;check(!cogboxvr::presenterUav(present,12),"only base level is the output");
    present.uav_mip_count=5;present.uav_mips_texture=41;
    check(!cogboxvr::presenterUav(present,29),"multi-mip dispatch does not write regular u1");
    paired069(false);paired069(true);
    centerSequenceTests();
    SetEnvironmentVariableW(L"COGBOX_VR_UHD_KERNELS",nullptr);
    SetEnvironmentVariableW(L"COGBOX_VR_DUAL_RESOLVE",L"1");
    auto underlying=std::make_unique<Fake>();
    Fake* raw=underlying.get();
    auto backend=WithDualOutputResolve(std::move(underlying));
    auto pipeline=[&](int id,bool mutate=false) {
        auto bytes=resource(id);
        if (mutate) bytes.back()^=1;
        auto s=backend->CreateShader(ShaderStage::kCompute,bytes.data(),bytes.size());
        return backend->CreateComputePipeline(s);
    };
    auto colour=pipeline(101),depth=pipeline(102),copy=pipeline(103),unknown=pipeline(101,true);
    for (unsigned i:{1u,2u,3u,4u,5u,6u}) {
        auto& t=raw->textures[i]; t.width=96; t.height=64; t.usage=kUsageStorage|kUsageSampled; t.format=Format::kR32Uint;
    }
    raw->textures[1].format=Format::kR8G8B8A8Unorm;
    raw->textures[2].format=Format::kD24UnormS8;
    raw->textures[3].width=192; raw->textures[3].height=192;
    raw->textures[4].width=16384; raw->textures[4].height=4608;
    raw->textures[5]=raw->textures[4];
    ComputeBindings resolve{},window{};
    resolve.constant_count=16; resolve.constants[2]=24; resolve.constants[3]=16;
    resolve.constants[4]=8;resolve.constants[5]=8;resolve.constants[7]=6u<<7;resolve.constants[12]=3;resolve.constants[13]=1;
    resolve.srv[0]=1;resolve.uav_texture=3;
    window.constant_count=12;window.constants[0]=0x1000000;window.constants[1]=64;window.constants[2]=8;window.constants[3]=8;
    window.constants[4]=24;window.constants[5]=16;window.constants[6]=2;window.constants[7]=1;window.constants[8]=3;
    window.constants[9]=0;window.constants[10]=16384;window.constants[11]=32u<<20;window.srv[0]=3;window.uav_texture=4;
    auto send=[&](PipelineHandle p,const ComputeBindings& b){backend->Dispatch(p,b,9,6,1);};
    auto verify=[&](std::initializer_list<PipelineHandle> expected) {
        check(raw->calls.size()==expected.size(),"call count");
        size_t i=0; for (auto p:expected) check(raw->calls[i++].pipe==p,"call order/pipeline");
        raw->calls.clear();
    };
    // Original shaders 1/3, dual shaders 2/4 are created immediately after the matching pipeline.
    const auto dualColour=colour+1,dualDepth=depth+1;
    send(colour,resolve); send(copy,window);
    check(raw->calls.size()==1 && raw->calls[0].bindings.uav_texture==3 && raw->calls[0].bindings.uav2_texture==4 &&
        raw->calls[0].bindings.constants[10]==window.constants[0] && raw->calls[0].bindings.constants[15]==33,"dual UAV bindings");
    verify({dualColour});
    send(unknown,resolve);send(copy,window);verify({unknown,copy});
    send(colour,resolve);backend->SetViewport({});send(copy,window);verify({colour,Fake::barrier,copy});
    send(colour,resolve);backend->Stats();send(copy,window);verify({colour,copy});
    send(colour,resolve);backend->IsLost();send(copy,window);verify({colour,copy});
    auto w=window;w.constants[2]+=8;send(colour,resolve);send(copy,w);verify({colour,copy});
    w=window;w.uav_texture=3;send(colour,resolve);send(copy,w);verify({colour,copy});
    w=window;w.constants[6]=3;send(colour,resolve);send(copy,w);verify({colour,copy});
    raw->textures[1].samples=2;send(colour,resolve);send(copy,window);verify({colour,copy});raw->textures[1].samples=1;
    auto d=resolve;d.srv[0]=d.srv[1]=2;d.srv_plane[1]=1;
    send(depth,d);send(copy,window);w=window;w.uav_texture=5;send(copy,w);verify({dualDepth,copy});
    d.constants[13]=0;send(depth,d);send(copy,window);verify({depth,copy});
    d=resolve;d.constants[7]=21u<<7;raw->textures[3].width=384;w=window;w.constants[6]=3;
    send(colour,d);send(copy,w);verify({dualColour});
    raw->textures[3].width=32;send(colour,d);send(copy,w);verify({colour,copy});
    send(colour,resolve); backend->NextFrame();verify({colour});
    size_t atDestruction{};
    raw->dispatchesAtDestruction=&atDestruction;
    send(colour,resolve);
    backend.reset();
    check(atDestruction==1,"pending original dispatched before underlying backend destruction");
    SetEnvironmentVariableW(L"COGBOX_VR_DUAL_RESOLVE",nullptr);
    SetEnvironmentVariableW(L"COGBOX_VR_UHD_KERNELS",L"1");
    auto fast=std::make_unique<Fake>();
    raw=fast.get();
    backend=WithDualOutputResolve(std::move(fast));
    const auto fc=pipeline(101),fd=pipeline(102),fw=pipeline(103),fl=pipeline(106),unrelated=pipeline(106,true);
    send(fc,resolve); verify({fc+1});
    send(fd,resolve); verify({fd+1});
    send(fw,window); verify({fw+1});
    auto loader=window;
    loader.constant_count=16;loader.constants[10]=3;loader.constants[12]=16384;loader.constants[13]=32u<<20;
    send(fl,loader); verify({fl+1});
    send(unrelated,loader);verify({unrelated});
    for(auto i:{12,13,14}) {
        auto different=resolve; ++different.constants[i];
        send(fc,different);verify({fc});
        send(fd,different);verify({fd});
    }
    for(auto i:{8,10,11}) {
        auto different=window; ++different.constants[i];
        send(fw,different);verify({fw});
    }
    for(auto i:{10,12,13}) {
        auto different=loader; ++different.constants[i];
        send(fl,different);verify({fl});
    }
    loader.constant_count=13; send(fl,loader);verify({fl});
    window.constant_count=11; send(fw,window);verify({fw});
    resolve.constant_count=14; send(fc,resolve);verify({fc});
    std::puts("PASS exact DXIL pairing, two outputs, ordering boundaries, overlapping windows and unsupported layouts");
}

