#include "stereo_backend.hpp"
#include "resolve_backend.hpp"
#include "index_ring_pair.hpp"
#include "optics_mesh.hpp"
#include "hammerburst_sight.hpp"
#include "scope_evidence.hpp"
#include "camera.hpp"
#include "present_write.hpp"
#include "native_resolution.hpp"
#include "vr_resolution.hpp"
#include "game_hud.hpp"
#include "native_canvas.hpp"
#include "shadow_receiver.hpp"
#include "material_projection.hpp"
#include "light_shaft.hpp"
#include "ao_history.hpp"
#include "ao_spatial.hpp"
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <new>
#include <string_view>
#include <utility>

namespace {
using namespace xenos::renderer::gpu;
using Microsoft::WRL::ComPtr;

void configureNativeResolution(ID3D12CommandQueue* queue) {
    // The pinned Windows COGBox runtimes export this public rex::cvar API.
    // ShadowRenderer::Init reads the flag after the backend's Init returns.
    // This affects only this game process, regardless of its launcher.
    using SetFlag = bool (*)(std::string_view, std::string_view);
    const auto runtime = GetModuleHandleW(L"rexruntime.dll");
    const auto setFlag = runtime ? reinterpret_cast<SetFlag>(GetProcAddress(runtime,
        "?SetFlagByName@cvar@rex@@YA_NV?$basic_string_view@DU?$char_traits@D@std@@@std@@0@Z")) : nullptr;
    if (!setFlag) {
        VrLog("Native eye resolution: unavailable COGBox CVar interface; keeping launcher tier");
        return;
    }
    uint32_t width{}, height{};
    const bool haveHeadset = VrGetEyeRenderSize(queue,width,height);
    if (!haveHeadset) {
        const auto fallback = cogboxvr::ScaleEye(3840,2160,cogboxvr::ReadResolutionScale(),5120,2880);
        width = fallback.width;
        height = fallback.height;
    }
    const auto tier = cogboxvr::NativeSceneTier(width,height);
    const char digit = static_cast<char>('0' + tier);
    if (!setFlag("gow2_renderer_resolution_scale",std::string_view(&digit,1))) {
        VrLog("Native eye resolution: COGBox rejected tier %u; keeping launcher tier",tier);
        return;
    }
    VrLog("Native eye resolution: %s budget %ux%u -> COGBox tier %ux (main scene %ux%u)",
          haveHeadset ? "headset" : "no headset at startup; scaled fallback",
          width,height,tier,tier*1280,tier*720);
}

// The frontend's handles are the left backend's handles. Resources may have
// different handles on the right (imports, failed allocations, async PSOs).
class HandleMap {
    std::vector<uint32_t> right_{0};
    bool identical_{true};
public:
    bool identical() const { return identical_; }
    uint32_t lookup(uint32_t left) const {
        return left < right_.size() ? right_[left] : 0;
    }
    uint32_t associate(uint32_t l, uint32_t r) {
        if (!l || !r) return 0;
        if (right_.size() <= l) right_.resize(size_t(l)+1);
        right_[l] = r;
        if (l != r) identical_ = false;
        return l;
    }
    void erase(uint32_t l) { if (l < right_.size()) right_[l] = 0; }
};

class StereoBackend final : public Backend {
    std::unique_ptr<Backend> l_, r_;
    std::unique_ptr<IndexRingPair> indexRing_;
    HandleMap textures_, shaders_, pipelines_, indices_;
    std::vector<uint8_t> depthWrite_, scopeIndices_, scopeOverlayPipelines_;
    ScopeEvidence scopeEvidence_;
    cogboxvr::HammerburstAimState hammerburstAim_;
    bool sawHammerburstSight_{}, sawHeldHammerburst_{}, sawNearHammerburst_{}, sawHammerburstArt_{}, sawOtherReticle_{}, frameHammerburstSight_{};
    float frameFocal_{};
    uint64_t lastBarrelLog_{}, lastLensLog_{};
    std::vector<uint64_t> shaderIds_;
    std::vector<uint8_t> finalColor_;
    std::vector<cogboxvr::CanvasInput> hudPipeline_, hudTextures_;
    struct CanvasProgram { int position{-1}; bool basicArt{}, tacComName{}; };
    std::vector<CanvasProgram> canvasPrograms_;
    struct CanvasIndexRange { uint8_t count{}, vertices{}; };
    std::vector<CanvasIndexRange> canvasIndexRanges_;
    cogboxvr::CanvasQuadCache canvasQuads_;
    enum class DotTexture : uint8_t { Other, Candidate256, Verified, Different, Hammerburst };
    std::vector<DotTexture> dotTextures_;
    uint32_t dotGuestAddress_{UINT32_MAX};
    uint32_t hammerburstGuestAddress_{UINT32_MAX};
    DotTexture scratchArt_{DotTexture::Candidate256};
    struct PrimaryReticle { uint64_t frame{}; PipelineHandle pipeline{}; TextureHandle texture{}; };
    PrimaryReticle precedingReticle_{};
    std::array<uint32_t,64> hudSystem_{};
    uint32_t hudSystemBytes_{}, hudFetch_[2]{};
    bool hudSystemShared_{};
    std::array<std::array<cogboxvr::HudPlaneMap,2>,2> hudMaps_{};
    std::array<cogboxvr::HudPlaneMap,2> tacComMaps_{};
    bool tacComDirection_{};
    uint64_t tacComFrame_{};
    uint64_t hudMapFrame_{}, lastAimPlaneLog_{}, lastDotLog_{}, lastPlaneFallbackLog_{};
    float hudMapAspect_{};
    cogboxvr::CanvasInput boundHudTexture_{};
    struct DrawMaterial { uint64_t vs{}, ps{}; unsigned flags{}; bool observedReceiver{}; };
    std::vector<DrawMaterial> drawMaterials_;
    TextureHandle firstTexture_{}, previousHudTexture_{};
    PipelineHandle previousHudPipe_{};
    uint64_t materialLogFrame_{};
    bool finalTarget_{}, traceHud_{};
    float hudScale_{1.f}, aimReference_{}, wideReference_{}, previousFocal_{}, frameGain_{};
    unsigned stableFocalFrames_{};
    bool cachedOptical_{}, frameOptical_{};
    bool lastOptical_{};
    uint64_t lastHudLog_{};
    uint64_t menuColorFrame_{};
    PipelineHandle boundPipeline_{};
    Viewport viewport_{};
    Rect scissor_{};
    bool depthBound_{}, triedFrame_{}, activeFrame_{}, scene_{}, bankDirty_{}, camera_{};
    unsigned geometryDraws_{};
    uint64_t frameId_{1}, submitted_{}, completed_{}, pairedScenes_{};
    uint64_t startLeftDraws_{}, startRightDraws_{};
    uint64_t lastLeftFence_{}, lastRightFence_{};
    bool wroteOutput_{}, notedPresenter_{}, notedCancelled_{};
    struct Fences { uint64_t id, left, right; };
    std::deque<Fences> fences_;
    VrEye eyes_[2]{};
    CameraFrustum coverage_{};
    std::vector<uint8_t> vs_;
    uint32_t lowVsBytes_{};
    std::array<float,16> sourceMatrix_{};
    std::array<std::array<float,16>,2> eyeMatrices_{};
    bool hasMatrix_{}, cachedMatrix_{}, cachedPerspective_{};
    bool gears3_{}, pixelBankPatched_{};
    uint32_t lowPsBytes_{}, reportedShadows_{};
    std::vector<uint8_t> ps_;
    std::vector<cogboxvr::ReceiverLayout> shadowLayouts_;
    std::vector<uint8_t> materialShaderRows_, materialPipelineRows_;
    std::vector<uint8_t> materialLogged_;
    bool attenuationEnabled_{};
    std::vector<cogboxvr::LightShaftPass> shaftPipelines_;
    std::array<float,2> shaftCenter_{};
    bool shaftExtracted_{};
    float shaftCompositeWeight_{1.f};
    uint32_t shaftLogged_{};
    void rememberAttenuationFlag(const void* a,uint32_t an,const void* b=nullptr,uint32_t bn=0) {
        // Guest boolean 128 is CB2[1].x bit zero. Only the conditional branch
        // that actually samples the resolved light attenuation needs new rows.
        constexpr unsigned off=4*sizeof(uint32_t);
        const auto* data=off<an ? static_cast<const uint8_t*>(a) : static_cast<const uint8_t*>(b);
        const unsigned in=off<an ? off : off-an;
        attenuationEnabled_=data && uint64_t(an)+bn>off && (data[in]&1);
    }
    enum class AoPass : uint8_t { None, Spatial, History };
    std::vector<AoPass> aoPipelines_;
    cogboxvr::AoHistory aoHistory_;
    bool loggedAoSpatial_{}, loggedAoHistory_{};
    std::array<float,16> sceneGuest_{};
    std::array<std::array<float,16>,2> sceneEyes_{};
    bool directVertices_{true};
    unsigned directBackoff_{};
    uint64_t directHits_{}, directFallbacks_{}, directPadBytes_{};
    mutable BackendStats stereoStats_{};
    bool fastBindings_{};
    mutable uint64_t statsLeft_{}, statsRight_{}, listGeneration_{};
    std::array<TextureView,96> rightViews_{};
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Resource> desktop_, rightOutput_;
    TextureHandle import_{};
    bool traceStalls_{};
    double releaseLeftMs_{}, releaseRightMs_{};
    std::array<double,4> outputMs_{};
    unsigned outputSamples_{};
    using Clock = std::chrono::steady_clock;
    static double ms(Clock::time_point start,Clock::time_point end) {
        return std::chrono::duration<double,std::milli>(end-start).count();
    }
    bool outputReleased_{};
    D3D12_RESOURCE_STATES rightState_{}, finalState_{};
    GraphicsPipelineDesc rightDesc(GraphicsPipelineDesc d) const {
        d.vs = shaders_.lookup(d.vs);
        d.ps = shaders_.lookup(d.ps);
        d.gs = shaders_.lookup(d.gs);
        return d;
    }
    void beginFrame() {
        if (triedFrame_) return;
        triedFrame_ = true;
        startLeftDraws_ = l_->Stats().draws;
        startRightDraws_ = r_->Stats().draws;
        activeFrame_ = VrBeginFrame(queue_.Get(), eyes_);
        cachedMatrix_ = false;
        bankDirty_ = true;
    }
    struct DrawRaster {
        StereoBackend* stereo;
        bool restoreFloat{}, restoreSystem{};
        ~DrawRaster() {
            if (!stereo) return;
            for (int i=0;i<2;++i) {
                auto* backend=i ? stereo->r_.get() : stereo->l_.get();
                if (restoreSystem) {
                    if (stereo->hudSystemShared_) backend->SetConstantsBoth(kCbSystem,stereo->hudSystem_.data(),stereo->hudSystemBytes_);
                    else backend->SetConstants(ShaderStage::kVertex,kCbSystem,stereo->hudSystem_.data(),stereo->hudSystemBytes_);
                }
                if (restoreFloat) {
                    const auto bytes=uint32_t(stereo->vs_.size());
                    if (stereo->camera_) {
                        constexpr uint32_t prefix=sizeof(stereo->sourceMatrix_);
                        backend->SetConstantsSplit(ShaderStage::kVertex,kCbFloat,stereo->eyeMatrices_[i].data(),prefix,
                                                   stereo->vs_.data()+prefix,bytes-prefix);
                    } else backend->SetConstants(ShaderStage::kVertex,kCbFloat,stereo->vs_.data(),bytes);
                }
                backend->SetViewport(stereo->viewport_);
                backend->SetScissor(stereo->scissor_);
            }
        }
    };
    // Some callers compact a constant bank into two adjacent spans. Capture
    // only the vertex-system bytes and the one fetch descriptor these known
    // shaders read. The normal game draw still receives the entire bank.
    void rememberCanvasBank(uint32_t slot,const void* a,uint32_t an,const void* b=nullptr,uint32_t bn=0) {
        if (slot!=kCbSystem && slot!=kCbFetch) return;
        const uint64_t length=uint64_t(an)+bn;
        const auto copyRange=[&](uint32_t offset,uint8_t* dst,uint32_t bytes) {
            const uint32_t first=offset<an ? std::min(bytes,an-offset) : 0;
            if (first) std::memcpy(dst,static_cast<const uint8_t*>(a)+offset,first);
            if (first<bytes) std::memcpy(dst+first,static_cast<const uint8_t*>(b)+(offset+first-an),bytes-first);
        };
        if (slot==kCbSystem) {
            hudSystemBytes_=length>=12*sizeof(uint32_t) && length<=sizeof(hudSystem_) ? uint32_t(length) : 0;
            if (hudSystemBytes_) copyRange(0,reinterpret_cast<uint8_t*>(hudSystem_.data()),hudSystemBytes_);
        } else {
            constexpr uint32_t byteOffset=190*sizeof(uint32_t); // CB3[47].zw
            if (length>=byteOffset+sizeof(hudFetch_)) copyRange(byteOffset,reinterpret_cast<uint8_t*>(hudFetch_),sizeof(hudFetch_));
            else hudFetch_[0]=hudFetch_[1]=0;
        }
    }
    void rememberPixelFloats(const void* a,uint32_t an,const void* b=nullptr,uint32_t bn=0) {
        lowPsBytes_=an;
        ps_.resize(size_t(an)+bn);
        if (an) std::memcpy(ps_.data(),a,an);
        if (bn) std::memcpy(ps_.data()+an,b,bn);
        pixelBankPatched_=false; // The caller forwards the new native bank to both eyes.
    }
    void prepareShadowReceiver() {
        const auto layout=boundPipeline_<shadowLayouts_.size() ? shadowLayouts_[boundPipeline_] : cogboxvr::ReceiverLayout{};
        const uint32_t first=layout.first;
        if (first && activeFrame_ && (camera_ || geometryDraws_) && lowPsBytes_>=(first+4)*16) {
            const auto& guest=camera_ ? sourceMatrix_ : sceneGuest_;
            const auto& eyes=camera_ ? eyeMatrices_ : sceneEyes_;
            const uint32_t prefix=(first+4)*16;
            std::array<std::array<float,19*4>,2> corrected;
            bool valid=true;
            for (int i=0;i<2;++i) {
                std::memcpy(corrected[i].data(),ps_.data(),prefix);
                valid &= cogboxvr::CorrectShadowReceiver(corrected[i].data(),prefix,layout,guest.data(),eyes[i].data());
            }
            if (valid) {
                for (int i=0;i<2;++i)
                    (i ? r_ : l_)->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,corrected[i].data(),prefix,
                                                     ps_.data()+prefix,uint32_t(ps_.size())-prefix);
                pixelBankPatched_=true;
                if (traceHud_ && !drawMaterials_[boundPipeline_].observedReceiver) {
                    auto& material=drawMaterials_[boundPipeline_];
                    material.observedReceiver=true;
                    VrLog("Gears 3 projected light frame=%llu pipe=%u VS=%016llX PS=%016llX c%u attenuation=%d "
                          "viewport=%.0f,%.0f,%.0f,%.0f scissor=%d,%d,%d,%d",frameId_,boundPipeline_,
                          material.vs,material.ps,first,layout.attenuation,viewport_.x,viewport_.y,
                          viewport_.width,viewport_.height,scissor_.x0,scissor_.y0,scissor_.x1,scissor_.y1);
                }
                if (!(reportedShadows_ & (1u<<first))) {
                    VrLog("Gears 3 stereo shadow receiver frame=%llu pipe=%u c%u corrected both eyes, camera=%s",
                          frameId_,boundPipeline_,first,camera_ ? "draw" : "scene");
                    reportedShadows_|=1u<<first;
                }
                return;
            }
        }
        // Native reuses PS banks across PSO changes. A subsequent ordinary
        // draw can arrive without another SetConstants or SetConstantsSplit.
        if (pixelBankPatched_) {
            for (auto* backend : {l_.get(),r_.get()})
                backend->SetConstants(ShaderStage::kPixel,kCbFloat,ps_.data(),uint32_t(ps_.size()));
            pixelBankPatched_=false;
        }
    }
    bool prepareLightShaft(uint32_t elements) {
        using cogboxvr::LightShaftPass;
        if (!activeFrame_ || !geometryDraws_ || elements!=6 || boundPipeline_>=shaftPipelines_.size() ||
            lowPsBytes_<8*16) return false;
        const auto pass=shaftPipelines_[boundPipeline_];
        // The radial blur VS is a passthrough with no float constant upload.
        // Only compositing reads its VS c6 screen-to-texture transform.
        if (pass==LightShaftPass::None || (pass==LightShaftPass::Composite && lowVsBytes_<7*16)) return false;
        const auto* native=reinterpret_cast<const float*>(ps_.data());
        if (pass==LightShaftPass::Extract) {
            shaftCenter_={native[28],native[29]}; shaftExtracted_=false;
        } else if (!shaftExtracted_ || native[28]!=shaftCenter_[0] || native[29]!=shaftCenter_[1]) return false;
        if (native[30]!=0 || native[31]!=1) return false;
        std::array<float,4> screen;
        if (!cogboxvr::LightShaftScreen(pass,reinterpret_cast<const float*>(vs_.data()),native,screen)) return false;
        float alphaReference=0.f;
        if (pass==LightShaftPass::Composite && lowPsBytes_>=9*16 &&
            (ps_.size()==256*16 || ps_.size()>=size_t(lowPsBytes_)+2*16)) {
            // The native constant upload may compact the high registers into
            // a suffix. c254.w is the fourth lane in its penultimate row.
            std::memcpy(&alphaReference,ps_.data()+ps_.size()-2*16+3*4,sizeof(alphaReference));
        }
        const bool scaleComposite=std::abs(alphaReference-1.f)<.00001f && shaftCompositeWeight_<1.f;
        const uint32_t prefix=(scaleComposite?9u:8u)*16u;
        std::array<std::array<float,36>,2> adjusted;
        for (unsigned i=0;i<2;++i) {
            std::memcpy(adjusted[i].data(),native,prefix);
            if (!cogboxvr::ProjectLightShaft(adjusted[i].data()+28,screen,sceneGuest_.data(),sceneEyes_[i].data())) return false;
            if (scaleComposite) cogboxvr::ScaleLightShaftComposite(adjusted[i].data(),shaftCompositeWeight_);
        }
        if (pass==LightShaftPass::Extract) {
            // Out-of-image radial taps repeat border texels. Set a shared
            // contribution from the unrotated game view so yaw alone cannot
            // rapidly modulate it. Restore full strength as either eye sees
            // the source. Every pass still projects the real direction.
            const float extent=std::min(cogboxvr::LightShaftExtent(adjusted[0].data()+28,screen),
                                        cogboxvr::LightShaftExtent(adjusted[1].data()+28,screen));
            shaftCompositeWeight_=cogboxvr::LightShaftSupport(extent,1.f,1.12f);
            for (unsigned i=0;i<2 && shaftCompositeWeight_<1.f;++i) {
                VrEye eye=eyes_[i];
                eye.pose={{0,0,0,1},{0,0,0}};
                eye.forwardMeters=0.f;
                float neutral[16];
                float center[2]={native[28],native[29]};
                if (!CameraTransform(sceneGuest_.data(),eye,neutral,nullptr,false) ||
                    !cogboxvr::ProjectLightShaft(center,screen,sceneGuest_.data(),neutral)) {
                    shaftCompositeWeight_=1.f;
                    break;
                }
                shaftCompositeWeight_=std::max(shaftCompositeWeight_,
                    cogboxvr::LightShaftSupport(cogboxvr::LightShaftExtent(center,screen),1.04f,1.60f));
            }
        }
        for (unsigned i=0;i<2;++i)
            (i?r_:l_)->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,adjusted[i].data(),prefix,ps_.data()+prefix,uint32_t(ps_.size())-prefix);
        shaftExtracted_=pass!=LightShaftPass::Composite;
        pixelBankPatched_=true;
        const uint32_t bit=1u<<unsigned(pass);
        if (traceHud_ && (!(shaftLogged_&bit) || frameId_%120==60)) {
            shaftLogged_|=bit;
            VrLog("Gears 3 directional light shaft pass=%u frame=%llu original=(%.5f,%.5f) left=(%.5f,%.5f) right=(%.5f,%.5f) strength=%.4f blendReference=%.4f",
                  unsigned(pass),frameId_,native[28],native[29],adjusted[0][28],adjusted[0][29],adjusted[1][28],adjusted[1][29],
                  shaftCompositeWeight_,alphaReference);
        }
        return true;
    }
    bool prepareMaterialProjection() {
        if (!camera_ || !activeFrame_ || !attenuationEnabled_ || !firstTexture_ ||
            boundPipeline_>=materialPipelineRows_.size()) return false;
        const uint32_t first=materialPipelineRows_[boundPipeline_];
        const uint32_t prefix=(first+4)*16;
        if (!first || lowPsBytes_<prefix) return false;
        const auto* native=reinterpret_cast<const float*>(ps_.data());
        // UE3's scene texture transform includes its half-texel offsets.
        if (std::abs(native[4]-.5f)>.005f || std::abs(native[5]+.5f)>.005f ||
            std::abs(native[6]-.5f)>.01f || std::abs(native[7]-.5f)>.01f) return false;
        std::array<std::array<float,(cogboxvr::material_projection::maxRow+1)*4>,2> corrected;
        for (unsigned i=0;i<2;++i) {
            std::memcpy(corrected[i].data(),native,prefix);
            if (!cogboxvr::MaterialScreenProjection(corrected[i].data()+first*4,sourceMatrix_.data(),eyeMatrices_[i].data())) return false;
        }
        for (unsigned i=0;i<2;++i)
            (i ? r_ : l_)->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,corrected[i].data(),prefix,
                                            ps_.data()+prefix,uint32_t(ps_.size())-prefix);
        pixelBankPatched_=true;
        if (traceHud_ && !materialLogged_[boundPipeline_]) {
            materialLogged_[boundPipeline_]=true;
            VrLog("Gears 3 material attenuation sampled per eye frame=%llu pipe=%u VS=%016llX PS=%016llX c%u",
                  frameId_,boundPipeline_,drawMaterials_[boundPipeline_].vs,drawMaterials_[boundPipeline_].ps,first);
        }
        return true;
    }
    bool prepareAo(uint32_t elements) {
        const auto pass=boundPipeline_<aoPipelines_.size() ? aoPipelines_[boundPipeline_] : AoPass::None;
        if (pass==AoPass::None || elements!=6 || !activeFrame_ || lowVsBytes_<9*16 ||
            (!camera_ && !geometryDraws_)) return false;
        const auto& guest=camera_ ? sourceMatrix_ : sceneGuest_;
        const auto& eyes=camera_ ? eyeMatrices_ : sceneEyes_;
        if (pass==AoPass::Spatial) {
            constexpr uint32_t vsPrefix=9*16, psPrefix=8*16;
            if (lowPsBytes_<psPrefix) return false;
            std::array<std::array<float,9*4>,2> v;
            std::array<std::array<float,8*4>,2> p;
            for (int i=0;i<2;++i) {
                std::memcpy(v[i].data(),vs_.data(),vsPrefix);
                std::memcpy(p[i].data(),ps_.data(),psPrefix);
                if (!cogboxvr::CorrectSpatialAo(v[i].data(),vsPrefix,p[i].data(),psPrefix,eyes[i].data()))
                    return false;
            }
            for (int i=0;i<2;++i) {
                auto* backend=i ? r_.get() : l_.get();
                backend->SetConstantsSplit(ShaderStage::kVertex,kCbFloat,v[i].data(),vsPrefix,
                                           vs_.data()+vsPrefix,uint32_t(vs_.size())-vsPrefix);
                backend->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,p[i].data(),psPrefix,
                                           ps_.data()+psPrefix,uint32_t(ps_.size())-psPrefix);
            }
            bankDirty_=true; // Rebuild the next draw's native or stereo vertex bank.
            pixelBankPatched_=true;
            if (traceHud_ && !loggedAoSpatial_) {
                loggedAoSpatial_=true;
                VrLog("Gears 3 spatial AO frame=%llu per-eye rays and sample projection active",frameId_);
            }
            return true;
        }
        const int w=int(viewport_.width), h=int(viewport_.height);
        const auto& prev=aoHistory_.previous;
        constexpr uint32_t prefix=12*16;
        if (lowPsBytes_<prefix) return false;
        std::array<std::array<float,12*4>,2> corrected;
        std::array<float,12> rays;
        std::memcpy(rays.data(),vs_.data()+6*16,sizeof(rays));
        std::memcpy(corrected[0].data(),ps_.data(),prefix);
        corrected[1]=corrected[0];
        bool continuous=aoHistory_.continuous(w,h,corrected[0].data()+8*4);
        for (int i=0;i<2;++i) {
            if (continuous)
                continuous=cogboxvr::AoHistoryProjection(rays.data(),
                    corrected[i].data()+8*4,guest,eyes[i],prev.guest,prev.eyes[i],corrected[i].data()+8*4);
        }
        for (int i=0;i<2;++i) {
            // A fresh history starts with the current AO. The native temporal
            // shader multiplies the previous-frame contribution by c3.x.
            if (!continuous) corrected[i][3*4]=0.f;
            (i ? r_ : l_)->SetConstantsSplit(ShaderStage::kPixel,kCbFloat,corrected[i].data(),prefix,
                                             ps_.data()+prefix,uint32_t(ps_.size())-prefix);
        }
        pixelBankPatched_=true;
        aoHistory_.current={guest,eyes,w,h};
        if (traceHud_ && continuous && !loggedAoHistory_) {
            loggedAoHistory_=true;
            VrLog("Gears 3 temporal AO frame=%llu previous-eye reprojection active in both eyes",frameId_);
        }
        return true;
    }
    [[nodiscard]] DrawRaster prepareDraw(uint32_t elements, SightMesh mesh=SightMesh::None,
                                         const uint32_t* indices=nullptr,bool indicesAvailable=true,uint32_t vertexRange=0) {
        const auto preceding=std::exchange(precedingReticle_,PrimaryReticle{});
        beginFrame();
        if (bankDirty_ && !vs_.empty()) {
            camera_ = false;
            if (activeFrame_ && hasMatrix_) {
                // Constants following c0..c3 often change for each object while
                // the scene projection and the frame's two eye poses stay fixed.
                constexpr uint32_t prefix = sizeof(sourceMatrix_);
                if (!cachedMatrix_ || std::memcmp(sourceMatrix_.data(),vs_.data(),prefix)) {
                    std::memcpy(sourceMatrix_.data(),vs_.data(),prefix);
                    const float cameraWeight=hammerburstAim_.blend(sourceMatrix_.data());
                    const float ironScale=cameraWeight>0 ?
                        1.f+cameraWeight*(cogboxvr::HammerburstZoomScale(sourceMatrix_.data(),eyes_)*
                                          hammerburstAim_.releaseMargin(sourceMatrix_.data())-1.f) : 0.f;
                    cachedPerspective_ = CameraTransform(sourceMatrix_.data(),eyes_[0],eyeMatrices_[0].data(),&cachedOptical_,scopeEvidence_.allowNativeSource(),ironScale,cameraWeight) &&
                                         CameraTransform(sourceMatrix_.data(),eyes_[1],eyeMatrices_[1].data(),nullptr,scopeEvidence_.allowNativeSource(),ironScale,cameraWeight);
                    cachedMatrix_ = true;
                }
                camera_ = cachedPerspective_;
                if (camera_) {
                    for (int i = 0; i < 2; ++i) {
                        (i ? r_ : l_)->SetConstantsSplit(ShaderStage::kVertex,kCbFloat,
                            eyeMatrices_[i].data(),prefix,vs_.data()+prefix,uint32_t(vs_.size())-prefix);
                    }
                }
            }
            if (!camera_) {
                l_->SetConstants(ShaderStage::kVertex,kCbFloat,vs_.data(),uint32_t(vs_.size()));
                r_->SetConstants(ShaderStage::kVertex,kCbFloat,vs_.data(),uint32_t(vs_.size()));
            }
            bankDirty_ = false;
        }
        if (camera_ && depthBound_ && viewport_.width >= 320 && viewport_.height >= 180 &&
            boundPipeline_ < depthWrite_.size() && depthWrite_[boundPipeline_]) {
            if (geometryDraws_ == 0) {
                if (gears3_) {
                    sceneGuest_=sourceMatrix_;
                    sceneEyes_=eyeMatrices_;
                }
                float original[16];
                std::memcpy(original,vs_.data(),sizeof(original));
                coverage_ = CameraCoverage(original,eyes_);
                const float focal = std::sqrt(original[0]*original[0]+original[4]*original[4]+original[8]*original[8]);
                // A few consecutive equal focal lengths distinguish the normal
                // game camera and held ADS from their short animation ramps.
                if (std::abs(focal-previousFocal_) > .005f) stableFocalFrames_=0;
                previousFocal_=focal;
                if (stableFocalFrames_<6) ++stableFocalFrames_;
                if (stableFocalFrames_>=6) {
                    if (focal>.45f && focal<1.2f) wideReference_=focal;
                    if (focal>=1.7f && focal<=2.45f) aimReference_=focal;
                }
                frameOptical_ = cachedOptical_;
                frameFocal_=focal;
                frameHammerburstSight_=hammerburstAim_.active() && cogboxvr::HammerburstZoomProjection(original);
                if (hammerburstAim_.blend(original)>0.f && traceHud_ && frameId_%120==60)
                    VrLog("Gears 3 Hammerburst %s frame=%llu guestFov=%.2f stereoScale=%.3f",
                          frameHammerburstSight_ ? "iron sight" : "shoulder aim",
                          frameId_,coverage_.sourceHorizontalDegrees,cogboxvr::HammerburstZoomScale(original,eyes_));
                frameGain_ = aimReference_>0 ? focal/aimReference_ : 0.f;
            }
            if (++geometryDraws_ >= 2) scene_ = true;
        }
        if (gears3_ && !prepareAo(elements) && !prepareLightShaft(elements) && !prepareMaterialProjection()) prepareShadowReceiver();
        if (mesh==SightMesh::Hammerburst && camera_ && lowVsBytes_>=11*16) {
            std::array<float,16> object;
            std::memcpy(object.data(),vs_.data()+7*16,sizeof(object));
            const float* origin=object.data()+12;
            if (cogboxvr::HammerburstOwnerSight(sourceMatrix_.data(),origin)) sawHammerburstSight_=true;
            if (cogboxvr::HammerburstHeldAtHip(sourceMatrix_.data(),object.data(),wideReference_)) sawHeldHammerburst_=true;
            const float radiusSq=origin[0]*origin[0]+origin[1]*origin[1]+origin[2]*origin[2];
            if (radiusSq<160.f*160.f && std::abs(origin[3]-1.f)<.01f) sawNearHammerburst_=true;
        }
        if (mesh==SightMesh::Scope) scopeEvidence_.record();
        if (finalTarget_ && firstTexture_ && boundPipeline_<scopeOverlayPipelines_.size() &&
            scopeOverlayPipelines_[boundPipeline_]) {
            TextureDesc image{};
            if (l_->TextureInfo(firstTexture_,image) && ScopeOverlaySize(image.width,image.height))
                scopeEvidence_.record();
        }
        if (mesh==SightMesh::Scope && camera_ && cachedOptical_) {
            // A rifle has one eyepiece. Keep the rifle's native mesh centered
            // in both source images while the scenery behind it retains IPD.
            for (auto* backend : {l_.get(),r_.get()})
                backend->SetConstants(ShaderStage::kVertex,kCbFloat,vs_.data(),uint32_t(vs_.size()));
            bankDirty_ = true;
            auto& lastLog = elements>300 ? lastBarrelLog_ : lastLensLog_;
            if (traceHud_ && (!lastLog || frameId_>=lastLog+120)) {
                VrLog("Native scope mesh frame=%llu elements=%u pipe=%u",frameId_,elements,boundPipeline_);
                lastLog=frameId_;
            }
        }
        if (traceHud_ && activeFrame_ && finalTarget_ && frameId_%120==60 &&
            boundPipeline_ < drawMaterials_.size() &&
            (materialLogFrame_!=frameId_ || boundPipeline_!=previousHudPipe_ || firstTexture_!=previousHudTexture_)) {
            materialLogFrame_=frameId_; previousHudPipe_=boundPipeline_; previousHudTexture_=firstTexture_;
            const auto& m=drawMaterials_[boundPipeline_];
            TextureDesc tex{};
            if (firstTexture_) l_->TextureInfo(firstTexture_,tex);
            VrLog("Canvas material frame=%llu scene=%d pipe=%u VS=%016llX PS=%016llX state=%08X t0=%u %ux%u fmt=%u",
                  frameId_,scene_,boundPipeline_,m.vs,m.ps,m.flags,firstTexture_,tex.width,tex.height,unsigned(tex.format));
        }
        const auto requirement = boundPipeline_ < hudPipeline_.size() ? hudPipeline_[boundPipeline_] : cogboxvr::CanvasInput::None;
        if (!activeFrame_ || !scene_ || !finalTarget_ || viewport_.width < 320 || viewport_.height < 180) {
            tacComDirection_=false;
            return {nullptr};
        }
        const bool tacComName=boundPipeline_<canvasPrograms_.size() && canvasPrograms_[boundPipeline_].tacComName;
        tacComDirection_=gears3_ && cogboxvr::TacComDirectionDraw(tacComDirection_,requirement,boundHudTexture_,elements,tacComName);
        const bool firstMenuColor = requirement == cogboxvr::CanvasInput::Gears3MenuColor && menuColorFrame_ != frameId_;
        if (firstMenuColor) menuColorFrame_ = frameId_;
        if (requirement==cogboxvr::CanvasInput::ActiveRounds) {
            TextureDesc atlas{};
            if (!l_->TextureInfo(firstTexture_,atlas) || !cogboxvr::ActiveRoundsDraw(atlas,elements)) return {nullptr};
        } else if (!cogboxvr::HudDraw(requirement,boundHudTexture_,elements,firstMenuColor)) return {nullptr};
        const bool log = traceHud_ && (!lastHudLog_ || frameId_ >= lastHudLog_+30);
        const auto& program=canvasPrograms_[boundPipeline_];
        if (program.basicArt && elements==24 && firstTexture_<dotTextures_.size() &&
            dotTextures_[firstTexture_]==DotTexture::Hammerburst) sawHammerburstArt_=true;
        const uint32_t pos=uint32_t(std::max(0,program.position))*16;
        const uint32_t end=pos+sizeof(cogboxvr::CanvasMatrix);
        cogboxvr::CanvasCoordinates canvas;
        if (!frameOptical_ && program.position>=0 && hudSystemBytes_ && lowVsBytes_>=end &&
            canvas.read(vs_.data()+pos,hudSystem_.data())) {
            const float aspect=viewport_.width/viewport_.height;
            bool aim=false;
            bool hammerburstDot=false;
            if (frameHammerburstSight_ && program.basicArt && elements==6) {
                TextureDesc dot{};
                hammerburstDot=l_->TextureInfo(firstTexture_,dot) && dot.width==16 && dot.height==16 && dot.format==Format::kBC3;
            }
            auto reticleArt=cogboxvr::ReticleArt::Atlas;
            const bool squareAtlas=boundHudTexture_==cogboxvr::CanvasInput::SquareBC3;
            const bool gears2Tile=requirement==cogboxvr::CanvasInput::Gears2Canvas && elements==6 &&
                (squareAtlas || boundHudTexture_==cogboxvr::CanvasInput::SmallSquareBC3);
            if (program.basicArt && (squareAtlas || gears2Tile || hammerburstDot) &&
                indicesAvailable && hudSystemBytes_>=22*sizeof(uint32_t)) {
                if (hudFetch_[1]&0x80000000u) canvasQuads_.directLists(l_->Stats().submits,r_->Stats().submits);
                const auto art=firstTexture_<dotTextures_.size() ? dotTextures_[firstTexture_] : DotTexture::Other;
                const bool companion=preceding.frame==frameId_ && preceding.pipeline==boundPipeline_ &&
                    preceding.texture!=firstTexture_;
                if (hammerburstDot) reticleArt=cogboxvr::ReticleArt::HammerburstDot;
                else if (elements==6 && art==DotTexture::Verified) reticleArt=cogboxvr::ReticleArt::VerifiedDot;
                else if (elements==6 && art==DotTexture::Candidate256 && companion) reticleArt=cogboxvr::ReticleArt::CompanionDot;
                else if (gears2Tile) reticleArt=cogboxvr::ReticleArt::WholeTile;
                const auto n=vertexRange ? vertexRange : elements;
                aim=canvasQuads_.centered(canvas,hudSystem_.data(),hudFetch_[0],hudFetch_[1],indices,n,reticleArt,aspect);
                if (!aim && squareAtlas && (reticleArt==cogboxvr::ReticleArt::CompanionDot ||
                                            reticleArt==cogboxvr::ReticleArt::WholeTile))
                    aim=canvasQuads_.centered(canvas,hudSystem_.data(),hudFetch_[0],hudFetch_[1],indices,n);
                if (aim && elements==24 && art!=DotTexture::Other && program.position==6) {
                    precedingReticle_={frameId_,boundPipeline_,firstTexture_};
                    if (art==DotTexture::Different || art==DotTexture::Verified) sawOtherReticle_=true;
                }
            }
            if (hudMapFrame_!=frameId_ || hudMapAspect_!=aspect) {
                for (int ray=0;ray<2;++ray)
                    for (int i=0;i<2;++i) hudMaps_[ray][i]=cogboxvr::MakeHudPlaneMap(eyes_[i],hudScale_,2.f,ray!=0,aspect);
                hudMapFrame_=frameId_; hudMapAspect_=aspect;
            }
            if (tacComDirection_ && tacComFrame_!=frameId_) {
                for (int i=0;i<2;++i)
                    tacComMaps_[i]=cogboxvr::TacComDirectionMap(eyes_[i],coverage_.sourceHorizontalDegrees,
                                                               coverage_.sourceVerticalDegrees);
                if (traceHud_ && (!tacComFrame_ || frameId_%120==60))
                    VrLog("Gears 3 Tac-Com bearing frame=%llu pipe=%u c%d gameFov=%.2f,%.2f",frameId_,boundPipeline_,
                          program.position,coverage_.sourceHorizontalDegrees,coverage_.sourceVerticalDegrees);
                tacComFrame_=frameId_;
            }
            const auto flags=hudSystem_[0];
            for (int i=0;i<2;++i) {
                auto* backend=i ? r_.get() : l_.get();
                if (canvas.canonicalizeFlags) {
                    // Native SetConstantsBoth can make the pixel CB point to
                    // the vertex CB. Detach first; the PS must keep its flags.
                    if (hudSystemShared_) backend->SetConstants(ShaderStage::kPixel,kCbSystem,hudSystem_.data(),hudSystemBytes_);
                    hudSystem_[0]=(flags&~7u)|1u;
                    backend->SetConstants(ShaderStage::kVertex,kCbSystem,hudSystem_.data(),hudSystemBytes_);
                    hudSystem_[0]=flags;
                }
                const auto& map=tacComDirection_ ? tacComMaps_[i] : hudMaps_[aim?1:0][i];
                const auto matrix=canvas.project(map);
                std::array<uint8_t,10*16> prefix{}; // highest known position matrix is c6..c9
                std::memcpy(prefix.data(),vs_.data(),pos);
                std::memcpy(prefix.data()+pos,matrix.data(),sizeof(matrix));
                backend->SetConstantsSplit(ShaderStage::kVertex,kCbFloat,prefix.data(),end,vs_.data()+end,uint32_t(vs_.size()-end));
                backend->SetScissor(cogboxvr::HudPlaneClip(map,viewport_,scissor_));
            }
            const bool logDot=aim && reticleArt!=cogboxvr::ReticleArt::Atlas && traceHud_ && (!lastDotLog_ || frameId_>=lastDotLog_+60);
            if (log || logDot || (aim && traceHud_ && (!lastAimPlaneLog_ || frameId_>=lastAimPlaneLog_+60))) {
                VrLog("Gameplay Canvas plane frame=%llu pipe=%u c%d scale=%.3f aimRay=%d flags=%X indices=%u dotArt=%u",
                      frameId_,boundPipeline_,program.position,hudScale_,aim,flags,elements,unsigned(reticleArt));
                lastHudLog_=frameId_;
                if (aim) lastAimPlaneLog_=frameId_;
                if (logDot) lastDotLog_=frameId_;
            }
            return {this,true,canvas.canonicalizeFlags};
        }
        if (!frameOptical_ && traceHud_ && (!lastPlaneFallbackLog_ || frameId_>=lastPlaneFallbackLog_+120)) {
            VrLog("Gameplay Canvas viewport fallback frame=%llu pipe=%u c%d lowBytes=%u systemBytes=%u flags=%X",
                  frameId_,boundPipeline_,program.position,lowVsBytes_,hudSystemBytes_,hudSystem_[0]);
            lastPlaneFallbackLog_=frameId_;
        }
        for (int i=0; i<2; ++i) {
            auto* backend = i ? r_.get() : l_.get();
            const VrEye nativeCanvas{{{0,0,0,1},{}},{-.7853982f,.7853982f,.7853982f,-.7853982f}};
            const auto raster = cogboxvr::AimHudRaster(frameOptical_ ? nativeCanvas : eyes_[i], viewport_, scissor_, hudScale_);
            backend->SetViewport(raster.viewport);
            backend->SetScissor(raster.scissor);
            if (log) VrLog("Gameplay Canvas frame=%llu eye=%d pipe=%u scale=%.3f original=(%.1f,%.1f,%.1f,%.1f) "
                           "viewport=(%.1f,%.1f,%.1f,%.1f) clip=(%d,%d,%d,%d)",frameId_,i,boundPipeline_,hudScale_,
                           viewport_.x,viewport_.y,viewport_.width,viewport_.height,raster.viewport.x,raster.viewport.y,
                           raster.viewport.width,raster.viewport.height,raster.scissor.x0,raster.scissor.y0,
                           raster.scissor.x1,raster.scissor.y1);
        }
        if (log) lastHudLog_ = frameId_;
        return {this};
    }
    uint64_t trackedLeft_{}, trackedRight_{};
    uint64_t recordFences(uint64_t left,uint64_t right) {
        // Ring pressure can submit one backend alone. Every token tracks both
        // actual fence values, including those recorded outside Submit().
        left=std::max(left,trackedLeft_); right=std::max(right,trackedRight_);
        if (left==trackedLeft_ && right==trackedRight_) return submitted_;
        trackedLeft_=left; trackedRight_=right;
        fences_.push_back({++submitted_,left,right});
        return submitted_;
    }
    uint64_t submitPair(bool early) {
        // A submitted job always has two fences, including early submissions.
        // Do not compare unrelated native fence counters.
        const auto beforeSubmit = traceStalls_ ? Clock::now() : Clock::time_point{};
        const auto a = early ? l_->SubmitEarly() : l_->Submit();
        const auto betweenSubmits = traceStalls_ ? Clock::now() : Clock::time_point{};
        const auto b = early ? r_->SubmitEarly() : r_->Submit();
        const auto afterSubmit = traceStalls_ ? Clock::now() : Clock::time_point{};
        const auto id = recordFences(a,b);
        const bool fresh = a > lastLeftFence_ && b > lastRightFence_;
        lastLeftFence_ = a;
        lastRightFence_ = b;

        if (outputReleased_ && !early) {
            if (activeFrame_ && wroteOutput_ && fresh && !IsLost(nullptr)) {
                const uint64_t leftDraws = l_->Stats().draws - startLeftDraws_;
                const uint64_t rightDraws = r_->Stats().draws - startRightDraws_;
                const bool stereoScene = scene_ && leftDraws != 0 && rightDraws != 0;
                const bool verifiedOptic = stereoScene && scopeEvidence_.presentOptic(frameOptical_);
                if (stereoScene && (lastOptical_ != verifiedOptic || (verifiedOptic && frameId_%120==60))) {
                    VrLog("Native scope frame=%llu active=%d guestFov=%.2f gain=%.3f referenceFocal=%.4f",frameId_,verifiedOptic,coverage_.sourceHorizontalDegrees,frameGain_,aimReference_);
                    lastOptical_ = verifiedOptic;
                }
                const float fallbackWidth = (std::tan(eyes_[0].fov.angleRight)-std::tan(eyes_[0].fov.angleLeft))*.5f;
                const float scope = verifiedOptic ? (wideReference_>0 ? 1.f/wideReference_ : fallbackWidth) : 0.f;
                const bool submitted = VrSubmitFrame(desktop_.Get(),rightOutput_.Get(),finalState_,stereoScene,frameId_,scope);
                if (traceStalls_ && stereoScene) {
                    const double leftMs = ms(beforeSubmit,betweenSubmits);
                    const double rightMs = ms(betweenSubmits,afterSubmit);
                    const double xrMs = ms(afterSubmit,Clock::now());
                    outputMs_[0] += releaseLeftMs_;
                    outputMs_[1] += releaseRightMs_;
                    outputMs_[2] += leftMs;
                    outputMs_[3] += rightMs;
                    if (++outputSamples_ == 240) {
                        VrLog("Stereo 240 scene mean ms releaseLeft=%.3f releaseRight=%.3f submitLeft=%.3f submitRight=%.3f",
                              outputMs_[0]/240.,outputMs_[1]/240.,outputMs_[2]/240.,outputMs_[3]/240.);
                        outputMs_ = {};
                        outputSamples_ = 0;
                    }
                    if (releaseLeftMs_+releaseRightMs_+leftMs+rightMs+xrMs >= 50.)
                        VrLog("Stereo slow output frame=%llu releaseLeft=%.2f releaseRight=%.2f submitLeft=%.2f submitRight=%.2f xr=%.2f ms",
                              frameId_,releaseLeftMs_,releaseRightMs_,leftMs,rightMs,xrMs);
                }
                if (submitted && stereoScene && (++pairedScenes_ == 1 || pairedScenes_ % 240 == 0)) {
                    VrLog("Stereo guestFrame=%llu geometry=%u leftDraws=%llu rightDraws=%llu fences=(%llu,%llu) guestFov=(%.1f,%.1f) requiredFov=(%.1f,%.1f)",
                          frameId_,geometryDraws_,leftDraws,rightDraws,a,b,coverage_.sourceHorizontalDegrees,
                          coverage_.sourceVerticalDegrees,coverage_.requiredHorizontalDegrees,coverage_.requiredVerticalDegrees);
                    VrLog("Stereo dynamic vertex uploads: direct=%llu mirror=%llu alignmentBytes=%llu",
                          directHits_,directFallbacks_,directPadBytes_);
                }
            } else if (activeFrame_) {
                if (!notedCancelled_) {
                    notedCancelled_=true;
                    VrLog("0.6.9 presenter frame cancelled: wrote=%d fresh=%d fences=%llu,%llu",
                          int(wroteOutput_),int(fresh),a,b);
                }
                VrCancelFrame();
            }
            activeFrame_ = false;
            outputReleased_ = false;
            wroteOutput_ = false;
            desktop_.Reset();
        }
        CompletedFence();
        return id;
    }
public:
    StereoBackend(std::unique_ptr<Backend> left, std::unique_ptr<Backend> right,bool gears3)
        : l_(std::move(left)), r_(std::move(right)), gears3_(gears3) {}
    ~StereoBackend() override { VrShutdown(); }
    bool Init(const BackendOptions& opt, std::string& why) override {
        if (!opt.external_device || !opt.external_queue || opt.vulkan_external) {
            why = "Native stereo requires the presenter's D3D12 device and direct queue"; return false;
        }
        queue_ = static_cast<ID3D12CommandQueue*>(opt.external_queue);
        device_ = static_cast<ID3D12Device*>(opt.external_device);
        BackendOptions a = opt;
        hudScale_ = float(cogboxvr::ReadProfileNumber(cogboxvr::VrProfilePath(),cogboxvr::hudScale));
        traceHud_ = GetEnvironmentVariableW(L"COGBOX_VR_TRACE_HUD", nullptr, 0) != 0;
        VrLog("OpenXR gameplay Canvas HUDScale=%.3f aim=game-camera direction",hudScale_);
        // Each native list proxy owns its recorder. Submit() drains both
        // recorders onto the same direct queue before we submit to OpenXR.
        // A value of "0" selects synchronous recording for troubleshooting.
        wchar_t threaded[2]{};
        const DWORD length = GetEnvironmentVariableW(L"COGBOX_VR_THREADED_RECORDING",threaded,2);
        a.threaded_recording = !(length == 1 && threaded[0] == L'0');
        wchar_t direct[2]{};
        const auto directLength = GetEnvironmentVariableW(L"COGBOX_VR_DIRECT_VERTICES",direct,2);
        directVertices_ = !(directLength == 1 && direct[0] == L'0');
        wchar_t value[8]{};
        if (GetEnvironmentVariableW(L"COGBOX_VR_INDEX_REUSE",value,8)==1 && value[0]==L'1') {
            indexRing_.reset(new(std::nothrow) IndexRingPair);
            if (indexRing_) VrLog("Stereo paired index ring enabled");
        }
        traceStalls_ = GetEnvironmentVariableW(L"COGBOX_VR_TRACE_STALLS",value,8)==1 && value[0]==L'1';
        fastBindings_ = GetEnvironmentVariableW(L"COGBOX_VR_FAST_BINDINGS",value,8)==1 && value[0]==L'1';
        if (fastBindings_) VrLog("Stereo fast texture bindings and list-generation queries enabled");
        BackendOptions b = a;
        if (!b.pipeline_library_path.empty()) b.pipeline_library_path += ".right";
        if (!l_->Init(a,why) || !r_->Init(b,why)) return false;
        configureNativeResolution(queue_.Get());
        VrLog("Native stereo backend active: one guest draw stream, two D3D12 renderers, threaded recording=%d.",
              int(a.threaded_recording));
        return true;
    }
    std::string Describe() const override { return l_->Describe() + " (stereo)"; }
    ShaderIL GetShaderIL() const override { return l_->GetShaderIL(); }
    bool SupportsStencilRefExport() const override {
        return l_->SupportsStencilRefExport() && r_->SupportsStencilRefExport();
    }
    bool SupportsMixedAttachmentSizes() const override {
        return l_->SupportsMixedAttachmentSizes() && r_->SupportsMixedAttachmentSizes();
    }
    bool SupportsStorage(Format f) const override { return l_->SupportsStorage(f) && r_->SupportsStorage(f); }
    bool IsLost(std::string* reason) override { return l_->IsLost(reason) || r_->IsLost(reason); }

    TextureHandle CreateTexture(const TextureDesc& d) override {
        auto a = l_->CreateTexture(d);
        if (!a) return 0;
        auto b = r_->CreateTexture(d);
        if (!b) { l_->DestroyTexture(a); return 0; }
        if (finalColor_.size() <= a) finalColor_.resize(size_t(a)+1);
        if (hudTextures_.size() <= a) hudTextures_.resize(size_t(a)+1);
        hudTextures_[a] = cogboxvr::HudTexture(d);
        if (dotTextures_.size()<=a) dotTextures_.resize(size_t(a)+1);
        dotTextures_[a]=hudTextures_[a]==cogboxvr::CanvasInput::SquareBC3 && d.width==256
            ? DotTexture::Candidate256 : DotTexture::Other;
        finalColor_[a] = d.debug_name && d.format == Format::kR8G8B8A8Unorm &&
                         std::string_view(d.debug_name).ends_with(" base 720 pitch 1280");
        return textures_.associate(a,b);
    }
    void DestroyTexture(TextureHandle t) override {
        l_->DestroyTexture(t); r_->DestroyTexture(textures_.lookup(t)); textures_.erase(t);
        if (t<dotTextures_.size()) dotTextures_[t]=DotTexture::Other;
        if (precedingReticle_.texture==t) precedingReticle_={};
    }
    TextureHandle ImportTexture(void* raw, Format f, uint32_t state) override {
        if (!raw || f != Format::kR10G10B10A2Unorm || import_ || outputReleased_) return 0;
        auto src = static_cast<ID3D12Resource*>(raw);
        auto desc = src->GetDesc();
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            desc.SampleDesc.Count != 1 || !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)) return 0;
        beginFrame();
        bool rebuild = !rightOutput_;
        if (!rebuild) {
            auto prev = rightOutput_->GetDesc();
            rebuild = prev.Width != desc.Width || prev.Height != desc.Height || prev.Format != desc.Format ||
                      prev.Flags != desc.Flags || prev.MipLevels != desc.MipLevels || prev.DepthOrArraySize != desc.DepthOrArraySize;
        }
        if (rebuild) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            ComPtr<ID3D12Resource> fresh;
            if (FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    D3D12_RESOURCE_STATES(state),nullptr,IID_PPV_ARGS(&fresh)))) return 0;
            rightOutput_ = std::move(fresh);
            rightState_ = D3D12_RESOURCE_STATES(state);
        }
        auto a = l_->ImportTexture(raw,f,state);
        if (!a) return 0;
        auto b = r_->ImportTexture(rightOutput_.Get(),f,rightState_);
        if (!b) { l_->ReleaseImport(a,state); return 0; }
        desktop_ = src;
        wroteOutput_ = false;
        import_ = textures_.associate(a,b);
        return import_;
    }
    void ReleaseImport(TextureHandle t, uint32_t state) override {
        if (!t || t != import_) return;
        const auto before = traceStalls_ ? Clock::now() : Clock::time_point{};
        l_->ReleaseImport(t,state);
        const auto between = traceStalls_ ? Clock::now() : Clock::time_point{};
        r_->ReleaseImport(textures_.lookup(t),state);
        if (traceStalls_) {
            releaseLeftMs_ = ms(before,between);
            releaseRightMs_ = ms(between,Clock::now());
        }
        textures_.erase(t);
        rightState_ = finalState_ = D3D12_RESOURCE_STATES(state);
        outputReleased_ = true;
        import_ = 0;
    }
    ShaderHandle CreateShader(ShaderStage s, const void* code, size_t n) override {
        auto a = l_->CreateShader(s,code,n);
        if (a && (s == ShaderStage::kVertex || s == ShaderStage::kPixel)) {
            if (shaderIds_.size() <= a) shaderIds_.resize(size_t(a)+1);
            shaderIds_[a] = cogboxvr::HudShaderId(code,n);
            if (gears3_ && s==ShaderStage::kPixel) {
                if (materialShaderRows_.size()<=a) materialShaderRows_.resize(size_t(a)+1);
                materialShaderRows_[a]=cogboxvr::MaterialProjectionRow(code,n);
            }
        }
        return a ? shaders_.associate(a,r_->CreateShader(s,code,n)) : 0;
    }
    PipelineHandle CreateComputePipeline(ShaderHandle s) override {
        auto a = l_->CreateComputePipeline(s);
        return a ? pipelines_.associate(a,r_->CreateComputePipeline(shaders_.lookup(s))) : 0;
    }
    PipelineHandle CreateComputePipelineMips(ShaderHandle shader) override {
        const auto left=l_->CreateComputePipelineMips(shader);
        if (!left) return 0;
        return pipelines_.associate(left,r_->CreateComputePipelineMips(shaders_.lookup(shader)));
    }
    PipelineHandle GetGraphicsPipeline(const GraphicsPipelineDesc& d, bool async, bool* pending) override {
        bool p0{},p1{};
        auto l = l_->GetGraphicsPipeline(d,async,&p0);
        // A ready pipeline is immutable and its native handle never recycled.
        // The right lookup, shader remapping and descriptor comparison are only
        // needed until this exact left pipeline first becomes ready in both eyes.
        if (l && pipelines_.lookup(l)) {
            if (pending) *pending = false;
            return l;
        }
        auto r = r_->GetGraphicsPipeline(rightDesc(d),async,&p1);
        if (pending) *pending = p0 || p1;
        auto h = pipelines_.associate(l,r);
        if (h) {
            if (depthWrite_.size() <= h) depthWrite_.resize(size_t(h)+1);
            depthWrite_[h] = d.depth_enable && d.depth_write;
            if (hudPipeline_.size() <= h) hudPipeline_.resize(size_t(h)+1);
            const uint64_t vs = d.vs < shaderIds_.size() ? shaderIds_[d.vs] : 0;
            const uint64_t ps = d.ps < shaderIds_.size() ? shaderIds_[d.ps] : 0;
            if (gears3_ && d.color_count==1 && d.color_formats[0]==Format::kR16G16Float &&
                d.color_write_masks[0] && !d.color_blend[0].enable) {
                const auto pass=cogboxvr::IsAoHistoryShader(vs,ps) ? AoPass::History :
                    cogboxvr::IsAoSpatialShader(vs,ps) ? AoPass::Spatial : AoPass::None;
                if (pass!=AoPass::None) {
                    if (aoPipelines_.size()<=h) aoPipelines_.resize(size_t(h)+1);
                    aoPipelines_[h]=pass;
                }
            }
            if (gears3_ && d.color_count==1 && d.color_write_masks[0]) {
                const auto pass=cogboxvr::DirectionalLightShaft(vs,ps);
                if (pass!=cogboxvr::LightShaftPass::None) {
                    if (shaftPipelines_.size()<=h) shaftPipelines_.resize(size_t(h)+1);
                    shaftPipelines_[h]=pass;
                }
            }
            if (gears3_ && d.color_count && d.color_write_masks[0] && d.ps<materialShaderRows_.size() &&
                materialShaderRows_[d.ps]) {
                if (materialPipelineRows_.size()<=h) materialPipelineRows_.resize(size_t(h)+1);
                materialPipelineRows_[h]=materialShaderRows_[d.ps];
                if (traceHud_ && materialLogged_.size()<=h) materialLogged_.resize(size_t(h)+1);
            }
            if (gears3_ && cogboxvr::IsLightVolumeVertexShader(vs) && d.color_count && d.color_write_masks[0]) {
                if (shadowLayouts_.size()<=h) shadowLayouts_.resize(size_t(h)+1);
                shadowLayouts_[h]=cogboxvr::ShadowReceiverLayout(ps);
            }
            hudPipeline_[h] = cogboxvr::HudPipelineInput(d,vs,ps,gears3_);
            if (canvasPrograms_.size()<=h) canvasPrograms_.resize(size_t(h)+1);
            canvasPrograms_[h]={cogboxvr::CanvasPositionRegister(vs),
                hudPipeline_[h]==cogboxvr::CanvasInput::Gears2Canvas ||
                (vs==0x2353936a9bc318b7 && hudPipeline_[h]==cogboxvr::CanvasInput::Unrestricted),
                gears3_ && vs==0x2353936a9bc318b7 && hudPipeline_[h]==cogboxvr::CanvasInput::GlyphPage};
            if (scopeOverlayPipelines_.size()<=h) scopeOverlayPipelines_.resize(size_t(h)+1);
            const auto& blend=d.color_blend[0];
            const bool additive=d.color_count==1 && blend.enable && blend.op==BlendOp::kAdd &&
                                blend.src==BlendFactor::kOne && blend.dst==BlendFactor::kOne;
            scopeOverlayPipelines_[h]=ScopeOverlayProgram(vs,ps,additive,d.depth_enable || d.stencil_enable);
            if (traceHud_) {
                if (drawMaterials_.size() <= h) drawMaterials_.resize(size_t(h)+1);
                const auto& b = d.color_blend[0];
                drawMaterials_[h]={vs,ps,unsigned(d.depth_enable)|(unsigned(d.stencil_enable)<<1)|(unsigned(b.enable)<<2)|
                    (unsigned(b.src)<<4)|(unsigned(b.dst)<<8)|(unsigned(b.op)<<12)|(unsigned(d.stencil_front.func)<<16)};
            }
            if (traceHud_ && hudPipeline_[h] != cogboxvr::CanvasInput::None)
                VrLog("Gameplay Canvas pipeline=%u inputClass=%u VS=%016llX PS=%016llX depth=%d stencil=%d blend=%u,%u",
                      h,unsigned(hudPipeline_[h]),vs,ps,d.depth_enable,d.stencil_enable,
                      unsigned(d.color_blend[0].src),unsigned(d.color_blend[0].dst));
        }
        return h;
    }
    bool WaitGraphicsPipeline(const GraphicsPipelineDesc& d, double ms) override {
        const auto start=Clock::now();
        const bool readyLeft=l_->WaitGraphicsPipeline(d,ms);
        const double remaining=ms-std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        const bool readyRight=r_->WaitGraphicsPipeline(rightDesc(d),std::max(0.,remaining));
        return readyLeft && readyRight;
    }
    bool PipelineWaitSupported() const override { return l_->PipelineWaitSupported() && r_->PipelineWaitSupported(); }
    void NotePlayFrame() override { l_->NotePlayFrame(); r_->NotePlayFrame(); }
    uint64_t LiveJobsLeft() override { return l_->LiveJobsLeft()+r_->LiveJobsLeft(); }
    uint64_t PipelineFillsLeft() override { return l_->PipelineFillsLeft()+r_->PipelineFillsLeft(); }
    std::string PipelineLibraryReport() override {
        const auto a=l_->PipelineLibraryReport(), b=r_->PipelineLibraryReport();
        if (a.empty() && b.empty()) return {};
        return "left "+a+" | right "+b;
    }
    bool PipelinePending(const GraphicsPipelineDesc& d) override {
        return l_->PipelinePending(d) || r_->PipelinePending(rightDesc(d));
    }
    void SetPipelineBacklog(bool b) override { l_->SetPipelineBacklog(b); r_->SetPipelineBacklog(b); }
    uint64_t PipelineJobsLeft() override { return l_->PipelineJobsLeft() + r_->PipelineJobsLeft(); }
    uint64_t PipelineMisses() const override { return l_->PipelineMisses() + r_->PipelineMisses(); }
    bool SetWarmTemplate(const GraphicsPipelineDesc& d) override {
        const bool a = l_->SetWarmTemplate(d), b = r_->SetWarmTemplate(rightDesc(d)); return a && b;
    }
    bool WarmPixelShader(std::vector<uint8_t>&& code) override {
        auto second = code;
        const bool a = l_->WarmPixelShader(std::move(code)), b = r_->WarmPixelShader(std::move(second)); return a && b;
    }
    uint64_t WarmJobsLeft() override { return l_->WarmJobsLeft() + r_->WarmJobsLeft(); }
    void SavePipelinesNow() override { l_->SavePipelinesNow(); r_->SavePipelinesNow(); }
    void UploadGuestMemory(uint32_t addr, const void* src, uint32_t len) override {
        canvasQuads_.upload(false,addr,src,len);
        if (dotGuestAddress_!=UINT32_MAX && uint64_t(addr)<uint64_t(dotGuestAddress_)+65536 &&
            uint64_t(dotGuestAddress_)<uint64_t(addr)+len) dotGuestAddress_=UINT32_MAX;
        if (hammerburstGuestAddress_!=UINT32_MAX && uint64_t(addr)<uint64_t(hammerburstGuestAddress_)+65536 &&
            uint64_t(hammerburstGuestAddress_)<uint64_t(addr)+len) hammerburstGuestAddress_=UINT32_MAX;
        if (len==65536 && cogboxvr::IsLancerDotData(src,len,true)) dotGuestAddress_=addr;
        if (gears3_ && len==65536 && cogboxvr::HammerburstShoulderArt(src,true)) hammerburstGuestAddress_=addr;
        l_->UploadGuestMemory(addr,src,len); r_->UploadGuestMemory(addr,src,len);
    }
    uint32_t UploadTransient(const void* src, uint32_t bytes) override {
        if (!directVertices_ || !bytes) return UINT32_MAX;
        if (directBackoff_) {
            --directBackoff_;
            ++directFallbacks_;
            return UINT32_MAX;
        }
        const auto left = l_->UploadTransient(src,bytes);
        const auto right = r_->UploadTransient(src,bytes);
        if (left == right && left != UINT32_MAX) {
            ++directHits_;
            if (cogboxvr::CanvasQuadCache::smallUpload(bytes)) canvasQuads_.directLists(l_->Stats().submits,r_->Stats().submits);
            canvasQuads_.upload(true,left,src,bytes);
            return left;
        }
        canvasQuads_.forgetDirect();
        // The game places one byte offset in its fetch constants. Return it
        // only when both independent rings contain these bytes at that offset.
        // Small divergences (typically different constant uploads) are cheap
        // to realign for the NEXT allocation. This request uses the safe mirror.
        static constexpr std::array<uint8_t,64*1024> padding{};
        const auto gap = left > right ? left-right : right-left;
        if (left != UINT32_MAX && right != UINT32_MAX && gap <= padding.size()) {
            auto& behind = left < right ? l_ : r_;
            if (behind->UploadTransient(padding.data(),gap) != UINT32_MAX)
                directPadBytes_ += gap;
        } else {
            directBackoff_ = 63;
        }
        ++directFallbacks_;
        return UINT32_MAX;
    }
    void FlushCopies() override { l_->FlushCopies(); r_->FlushCopies(); }
    void SetGuestWritable(bool b) override { l_->SetGuestWritable(b); r_->SetGuestWritable(b); }
    void SetGpuCategory(uint8_t v) override { l_->SetGpuCategory(v); r_->SetGpuCategory(v); }
    void SetGpuTag(uint32_t v) override { l_->SetGpuTag(v); r_->SetGpuTag(v); }
    void SetGpuTagSamples(bool v) override { l_->SetGpuTagSamples(v); }
    void TakeGpuTagTimes(std::vector<GpuTagTime>& out) override { l_->TakeGpuTagTimes(out); }
    std::string DescribeTexture(TextureHandle t) const override { return l_->DescribeTexture(t); }
    bool TextureInfo(TextureHandle t,TextureDesc& out) const override { return l_->TextureInfo(t,out); }
    std::string PipelineStatistics(PipelineHandle p) override { return l_->PipelineStatistics(p); }
    void SetRenderTargets(uint32_t n,const TextureHandle* targets,TextureHandle depth,bool bits) override {
        std::array<TextureHandle,GraphicsPipelineDesc::kMaxColor> mapped{};
        if (n > mapped.size()) return;
        for (uint32_t i=0; i<n; ++i) mapped[i] = targets ? textures_.lookup(targets[i]) : 0;
        depthBound_ = depth != 0;
        finalTarget_ = n == 1 && targets && targets[0] < finalColor_.size() && finalColor_[targets[0]];
        l_->SetRenderTargets(n,targets,depth,bits);
        r_->SetRenderTargets(n,mapped.data(),textures_.lookup(depth),bits);
    }
    void ClearDepthStencil(TextureHandle t,bool zd,float z,bool sd,uint8_t s,const Rect* rect,uint32_t n) override {
        l_->ClearDepthStencil(t,zd,z,sd,s,rect,n);
        r_->ClearDepthStencil(textures_.lookup(t),zd,z,sd,s,rect,n);
    }
    void SetViewport(const Viewport& vp) override { viewport_=vp; l_->SetViewport(vp); r_->SetViewport(vp); }
    void SetScissor(const Rect& rc) override { scissor_=rc; l_->SetScissor(rc); r_->SetScissor(rc); }
    void SetStencilRef(uint8_t v) override { l_->SetStencilRef(v); r_->SetStencilRef(v); }
    void SetSamplePositions(uint32_t n, const int8_t (*p)[2]) override {
        l_->SetSamplePositions(n,p); r_->SetSamplePositions(n,p);
    }
    bool SamplePositionsSupported() const override { return l_->SamplePositionsSupported() && r_->SamplePositionsSupported(); }
    void SetBlendConstant(const float c[4]) override { l_->SetBlendConstant(c); r_->SetBlendConstant(c); }
    void ClearColor(TextureHandle t,const float c[4],const Rect* rect,uint32_t n) override {
        l_->ClearColor(t,c,rect,n); r_->ClearColor(textures_.lookup(t),c,rect,n);
    }
    void SetPipeline(PipelineHandle h) override {
        boundPipeline_ = h;
        l_->SetPipeline(h); r_->SetPipeline(pipelines_.lookup(h));
    }
    void SetConstants(ShaderStage stage,uint32_t slot,const void* data,uint32_t n) override {
        if (gears3_ && stage==ShaderStage::kPixel && slot==kCbFloat) rememberPixelFloats(data,n);
        if (gears3_ && stage==ShaderStage::kPixel && slot==kCbBoolLoop) rememberAttenuationFlag(data,n);
        if (stage==ShaderStage::kVertex) rememberCanvasBank(slot,data,n);
        if (stage==ShaderStage::kPixel && slot==kCbSystem) hudSystemShared_=false;
        if (stage == ShaderStage::kVertex && slot == kCbFloat) {
            vs_.resize(n);
            lowVsBytes_=n;
            if (n) std::memcpy(vs_.data(),data,n);
            hasMatrix_ = n >= 16*sizeof(float);
            bankDirty_ = true; camera_ = false;
            if (n) return;
        }
        l_->SetConstants(stage,slot,data,n); r_->SetConstants(stage,slot,data,n);
    }
    void SetConstantsSplit(ShaderStage stage,uint32_t slot,const void* a,uint32_t an,
                           const void* b,uint32_t bn) override {
        if (gears3_ && stage==ShaderStage::kPixel && slot==kCbFloat) rememberPixelFloats(a,an,b,bn);
        if (gears3_ && stage==ShaderStage::kPixel && slot==kCbBoolLoop) rememberAttenuationFlag(a,an,b,bn);
        if (stage==ShaderStage::kVertex) rememberCanvasBank(slot,a,an,b,bn);
        if (stage==ShaderStage::kPixel && slot==kCbSystem) hudSystemShared_=false;
        if (stage != ShaderStage::kVertex || slot != kCbFloat) {
            l_->SetConstantsSplit(stage,slot,a,an,b,bn); r_->SetConstantsSplit(stage,slot,a,an,b,bn); return;
        }
        vs_.resize(size_t(an)+bn);
        lowVsBytes_=an;
        if (an) std::memcpy(vs_.data(),a,an);
        if (bn) std::memcpy(vs_.data()+an,b,bn);
        hasMatrix_ = an >= 16*sizeof(float);
        bankDirty_ = true; camera_ = false;
    }
    void SetConstantsBoth(uint32_t slot,const void* data,uint32_t n) override {
        if (slot == kCbFloat) { Backend::SetConstantsBoth(slot,data,n); return; }
        if (gears3_ && slot==kCbBoolLoop) rememberAttenuationFlag(data,n);
        rememberCanvasBank(slot,data,n);
        if (slot==kCbSystem) hudSystemShared_=true;
        l_->SetConstantsBoth(slot,data,n); r_->SetConstantsBoth(slot,data,n);
    }
    void SetTextures(const TextureView* views,const SamplerDesc* samplers,uint32_t n,uint32_t ns) override {
        firstTexture_ = n && views ? views[0].texture : 0;
        boundHudTexture_ = firstTexture_ < hudTextures_.size() ? hudTextures_[firstTexture_] : cogboxvr::CanvasInput::None;
        if (boundHudTexture_ == cogboxvr::CanvasInput::GlyphPage && !cogboxvr::IsGlyphView(views[0]))
            boundHudTexture_ = cogboxvr::CanvasInput::None;
        if (fastBindings_ && n && n <= rightViews_.size()) {
            const TextureView* right = views;
            // The caller supplies live frontend handles. As long as every pair
            // has had identical native handles, the same table is valid for
            // both native validators. Each still checks states and pending copies.
            if (views && !textures_.identical()) {
                for (uint32_t i=0; i<n; ++i) {
                    rightViews_[i] = views[i];
                    rightViews_[i].texture = textures_.lookup(views[i].texture);
                }
                right = rightViews_.data();
            }
            l_->SetTextures(views,samplers,n,ns);
            r_->SetTextures(right,samplers,n,ns);
            return;
        }
        std::array<TextureView,96> mapped;
        if (n > mapped.size()) return;
        if (views) for (uint32_t i=0; i<n; ++i) {
            mapped[i] = views[i]; mapped[i].texture = textures_.lookup(mapped[i].texture);
        }
        l_->SetTextures(views,samplers,n,ns);
        r_->SetTextures(views ? mapped.data() : nullptr,samplers,n,ns);
    }
    void UploadTexture(TextureHandle t,uint32_t mip,uint32_t layer,const void* data,uint32_t bytes,
                       uint32_t rows,uint32_t slices) override {
        if (!mip && !layer && t<dotTextures_.size() && dotTextures_[t]!=DotTexture::Other) {
            auto art=DotTexture::Candidate256;
            if (bytes==1024 && rows==64 && slices==1) {
                art=DotTexture::Different;
                if (cogboxvr::IsLancerDotData(data,65536,false)) art=DotTexture::Verified;
                else if (gears3_ && cogboxvr::HammerburstShoulderArt(data,false)) art=DotTexture::Hammerburst;
            }
            dotTextures_[t]=art;
        }
        l_->UploadTexture(t,mip,layer,data,bytes,rows,slices);
        r_->UploadTexture(textures_.lookup(t),mip,layer,data,bytes,rows,slices);
    }
    void Draw(uint32_t n) override { auto raster=prepareDraw(n); l_->Draw(n); r_->Draw(n); }
    void DrawIndexed(const uint32_t* p,uint32_t n) override { auto raster=prepareDraw(n,IdentifySightMesh(p,n,gears3_),p,p!=nullptr); l_->DrawIndexed(p,n); r_->DrawIndexed(p,n); }
    uint64_t DrawIndexedKeep(const uint32_t* p,uint32_t n) override {
        if (!indexRing_) { DrawIndexed(p,n); return UINT64_MAX; }
        auto raster=prepareDraw(n,IdentifySightMesh(p,n,gears3_),p,p!=nullptr);
        const auto left=l_->DrawIndexedKeep(p,n);
        const auto right=r_->DrawIndexedKeep(p,n);
        return indexRing_->remember(p,n,left,right,l_->Stats().submits,r_->Stats().submits);
    }
    bool DrawIndexedAt(uint64_t token,uint32_t n,uint64_t list) override {
        if (!indexRing_) return false;
        const auto& left=l_->Stats();
        const auto right=r_->Stats().submits;
        if (!indexRing_->valid(token,n,left.submits,right) || statsFor(left,right).submits!=list) return false;
        const auto* indices=indexRing_->data(token);
        auto raster=prepareDraw(n,IdentifySightMesh(indices,n,gears3_),indices);
        indexRing_->draw(*l_,*r_,token);
        return true;
    }
    void NextFrame() override {
        if (gears3_) aoHistory_.nextFrame();
        shaftExtracted_=false;
        if (indexRing_ && frameId_%240==0)
            VrLog("Stereo index ring frame=%llu kept=%llu reused=%llu fallbackEyes=%llu copiedKB=%llu full=%llu",
                  frameId_,indexRing_->kept,indexRing_->reused,indexRing_->fallbackEyes,
                  indexRing_->copiedWords/256,indexRing_->full);
        if (activeFrame_) VrCancelFrame();
        triedFrame_ = activeFrame_ = scene_ = camera_ = outputReleased_ = false;
        scopeEvidence_.nextFrame();
        const bool verified=sawHammerburstSight_ || (sawNearHammerburst_ && sawHammerburstArt_);
        hammerburstAim_.next(geometryDraws_!=0,verified,sawOtherReticle_ && !verified,frameFocal_,wideReference_,sawHeldHammerburst_);
        sawHammerburstSight_=sawHeldHammerburst_=sawNearHammerburst_=sawHammerburstArt_=sawOtherReticle_=false;
        frameHammerburstSight_=false;
        canvasQuads_.clear();
        bankDirty_ = true; geometryDraws_ = 0; frameOptical_ = false; ++frameId_;
        tacComDirection_=false;
        desktop_.Reset();
        l_->NextFrame(); r_->NextFrame();
    }
    BufferHandle CreateIndexBuffer(const uint32_t* a,uint32_t n) override {
        auto l = l_->CreateIndexBuffer(a,n);
        if (!l) return 0;
        auto r = r_->CreateIndexBuffer(a,n);
        if (!r) { l_->ReleaseIndexBuffer(l); return 0; }
        const auto mesh=IdentifySightMesh(a,n,gears3_);
        if (mesh!=SightMesh::None) {
            if (scopeIndices_.size()<=l) scopeIndices_.resize(size_t(l)+1);
            scopeIndices_[l]=static_cast<uint8_t>(mesh);
        }
        if (a && n>=3 && n<=96) {
            uint32_t used=0;
            for (uint32_t i=0;i<n && a[i]<32;++i) {
                used|=1u<<a[i];
                if (i+1==n && (used&(used+1))==0) {
                    if (canvasIndexRanges_.size()<=l) canvasIndexRanges_.resize(size_t(l)+1);
                    canvasIndexRanges_[l]={uint8_t(n),uint8_t(std::popcount(used))};
                }
            }
        }
        return indices_.associate(l,r);
    }
    void ReleaseIndexBuffer(BufferHandle h) override {
        l_->ReleaseIndexBuffer(h); r_->ReleaseIndexBuffer(indices_.lookup(h)); indices_.erase(h);
        if (h<scopeIndices_.size()) scopeIndices_[h]=0;
        if (h<canvasIndexRanges_.size()) canvasIndexRanges_[h]={};
    }
    void DrawIndexedBuffer(BufferHandle h,uint32_t n) override {
        const auto range=h<canvasIndexRanges_.size() ? canvasIndexRanges_[h] : CanvasIndexRange{};
        const auto mesh=h<scopeIndices_.size() ? static_cast<SightMesh>(scopeIndices_[h]) : SightMesh::None;
        auto raster=prepareDraw(n,mesh,nullptr,range.count==n,range.vertices);
        l_->DrawIndexedBuffer(h,n); r_->DrawIndexedBuffer(indices_.lookup(h),n);
    }
    // The game sees one set of CPU-visible feedback (queries, memexports and
    // texture readbacks). Every eye's GPU-internal guest mirror remains private.
    OcclusionHandle BeginOcclusionQuery() override { return l_->BeginOcclusionQuery(); }
    void EndOcclusionQuery(OcclusionHandle h) override { l_->EndOcclusionQuery(h); }
    bool GetOcclusionResult(OcclusionHandle h,uint64_t* out) override { return l_->GetOcclusionResult(h,out); }
    void* OcclusionCompletionEvent(OcclusionHandle h) override { return l_->OcclusionCompletionEvent(h); }
    void ReleaseOcclusionQuery(OcclusionHandle h) override { l_->ReleaseOcclusionQuery(h); }
    void Dispatch(PipelineHandle pipeline,const ComputeBindings& in,uint32_t x,uint32_t y,uint32_t z) override {
        if (in.scratch_u0) {
            const auto& k=in.constants;
            scratchArt_=DotTexture::Candidate256;
            if (in.guest_t3 && in.constant_count==12 && x==8 && y==8 && z==1 && k[1]==64 && !k[2] && !k[3] &&
                k[4]==64 && k[5]==64 && k[6]==4 && k[7]==1 && k[8]==1 && k[9]==1024) {
                if (k[0]==dotGuestAddress_ && dotGuestAddress_!=UINT32_MAX) scratchArt_=DotTexture::Verified;
                if (k[0]==hammerburstGuestAddress_ && hammerburstGuestAddress_!=UINT32_MAX) scratchArt_=DotTexture::Hammerburst;
            }
        }
        ComputeBindings b = in;
        for (auto& t : b.srv) t = textures_.lookup(t);
        b.uav_texture = textures_.lookup(b.uav_texture);
        b.uav2_texture = textures_.lookup(b.uav2_texture);
        b.uav_mips_texture = textures_.lookup(b.uav_mips_texture);
        l_->Dispatch(pipeline,in,x,y,z);
        const auto rightPipe=pipelines_.lookup(pipeline);
        r_->Dispatch(rightPipe,b,x,y,z);
        if (import_ && pipeline && rightPipe && x && y && z) {
            const unsigned slot=cogboxvr::presenterUav(in,import_);
            if (slot && slot==cogboxvr::presenterUav(b,textures_.lookup(import_))) {
                wroteOutput_=true;
                if (!notedPresenter_) {
                    notedPresenter_=true;
                    VrLog("0.6.9 presenter image written to both native outputs at compute u%u",slot-1);
                }
            }
        }
    }
    ReadbackHandle ReadbackTexture(TextureHandle t,const Rect& rect) override { return l_->ReadbackTexture(t,rect); }
    ReadbackHandle ReadbackGuest(uint32_t address,uint32_t size) override { return l_->ReadbackGuest(address,size); }
    bool PrepareScratchFor(TextureHandle t,uint32_t mip,uint32_t layer,uint32_t& pitch,uint32_t& rows) override {
        scratchArt_=DotTexture::Candidate256;
        uint32_t rp{},rr{};
        const bool a = l_->PrepareScratchFor(t,mip,layer,pitch,rows);
        const bool b = r_->PrepareScratchFor(textures_.lookup(t),mip,layer,rp,rr);
        return a && b && rp==pitch && rr==rows;
    }
    void CopyScratchToTexture(TextureHandle t,uint32_t mip,uint32_t layer) override {
        if (!mip && !layer && t<dotTextures_.size() && dotTextures_[t]!=DotTexture::Other)
            dotTextures_[t]=scratchArt_;
        scratchArt_=DotTexture::Candidate256;
        l_->CopyScratchToTexture(t,mip,layer); r_->CopyScratchToTexture(textures_.lookup(t),mip,layer);
    }
    uint64_t TextureLoadDrops() const override { return l_->TextureLoadDrops()+r_->TextureLoadDrops(); }
    bool ZeroTexture(TextureHandle texture,bool force) override {
        const bool left=l_->ZeroTexture(texture,force);
        const bool right=r_->ZeroTexture(textures_.lookup(texture),force);
        // The API reports whether a clear was recorded. A committed resource can
        // already be zero while its twin needs an explicit clear on a recycled heap.
        return left || right;
    }
    bool IsReadbackReady(ReadbackHandle h) override { return l_->IsReadbackReady(h); }
    const uint8_t* ReadbackData(ReadbackHandle h,uint32_t& pitch) override { return l_->ReadbackData(h,pitch); }
    void ReleaseReadback(ReadbackHandle h) override { l_->ReleaseReadback(h); }
    uint64_t Submit() override { return submitPair(false); }
    uint64_t SubmitEarly() override { return submitPair(true); }
    uint64_t LastSubmittedFence() override {
        return recordFences(l_->LastSubmittedFence(),r_->LastSubmittedFence());
    }
    bool HasEarlySubmit() const override { return l_->HasEarlySubmit() && r_->HasEarlySubmit(); }
    uint64_t CompletedFence() override {
        LastSubmittedFence();
        auto a = l_->CompletedFence(), b = r_->CompletedFence();
        while (!fences_.empty() && fences_.front().left <= a && fences_.front().right <= b) {
            completed_ = fences_.front().id; fences_.pop_front();
        }
        return completed_;
    }
    void WaitForFence(uint64_t id) override {
        if (id <= completed_ || id > submitted_) return;
        const auto fence = fences_.at(size_t(id-completed_-1));
        l_->WaitForFence(fence.left); r_->WaitForFence(fence.right); CompletedFence();
    }
    void BeginEvent(const char* name) override { l_->BeginEvent(name); r_->BeginEvent(name); }
    void EndEvent() override { l_->EndEvent(); r_->EndEvent(); }
    bool VideoMemory(uint64_t* used,uint64_t* budget) override { return l_->VideoMemory(used,budget); }
    const BackendStats& Stats() const override {
        const auto& left = l_->Stats();
        if (!directVertices_) return left;
        return statsFor(left,r_->Stats().submits);
    }
private:
    const BackendStats& statsFor(const BackendStats& left,uint64_t rightSubmits) const {
        if (!directVertices_) return left;
        if (fastBindings_) {
            // Only the generation must change for an internal submit in either
            // eye. A left-eye advance can also cover the paired right submit.
            if (left.submits != statsLeft_ || rightSubmits != statsRight_) {
                listGeneration_ = (std::max)(listGeneration_ + 1, left.submits);
                statsLeft_ = left.submits;
                statsRight_ = rightSubmits;
            }
            if (listGeneration_ == left.submits) return left;
            stereoStats_ = left;
            stereoStats_.submits = listGeneration_;
            return stereoStats_;
        }
        // A descriptor or upload ring can force a submission inside either
        // native backend. Invalidate the frontend's per-list vertex reuse
        // even if it was only the right eye that opened a new native list.
        stereoStats_ = left;
        stereoStats_.submits += rightSubmits;
        return stereoStats_;
    }
};
}

std::unique_ptr<xenos::renderer::gpu::Backend> MakeStereoBackend(std::unique_ptr<Backend> left,
                                                                 std::unique_ptr<Backend> right,bool gears3) {
    if (!left || !right) return {};
    return WithDualOutputResolve(std::make_unique<StereoBackend>(std::move(left),std::move(right),gears3));
}




