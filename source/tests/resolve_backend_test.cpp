#include "../mod/resolve_backend.hpp"
#include "../mod/vr.hpp"
#include "../mod/stereo_backend.hpp"
#include "../mod/present_write.hpp"
#include "../mod/native_resolution.hpp"
#include "../mod/game_hud.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace xenos::renderer::gpu;
void VrLog(const char*, ...) {}
bool VrGetEyeRenderSize(ID3D12CommandQueue*,uint32_t&,uint32_t&) {return false;}
bool VrBeginFrame(ID3D12CommandQueue*,VrEye (&)[2]) {return false;}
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
    PipelineHandle GetGraphicsPipeline(const GraphicsPipelineDesc& desc, bool async = false, bool* pending = nullptr) override { return {}; }
    void UploadGuestMemory(uint32_t guest_physical, const void* data, uint32_t size) override {}
    void SetRenderTargets(uint32_t color_count, const TextureHandle* colors, TextureHandle depth, bool bits_view = false) override {}
    void ClearDepthStencil(TextureHandle depth, bool clear_depth, float depth_value, bool clear_stencil, uint8_t stencil_value, const Rect* rects, uint32_t rect_count) override {}
    void SetScissor(const Rect& scissor) override {}
    void SetStencilRef(uint8_t ref) override {}
    void SetBlendConstant(const float rgba[4]) override {}
    void ClearColor(TextureHandle texture, const float rgba[4], const Rect* rects = nullptr, uint32_t rect_count = 0) override {}
    void SetPipeline(PipelineHandle pipeline) override {}
    void SetConstants(ShaderStage stage, uint32_t slot, const void* data, uint32_t size) override {}
    void SetTextures(const TextureView* views96, const SamplerDesc* samplers32, uint32_t view_count = 96, uint32_t sampler_count = 32) override {}
    void UploadTexture(TextureHandle texture, uint32_t mip, uint32_t layer, const void* data, uint32_t row_bytes, uint32_t rows, uint32_t slices) override {}
    void Draw(uint32_t vertex_count) override {}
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
int main() {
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

