#include "resolve_backend.hpp"
#include "vr.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <span>

namespace {
using namespace xenos::renderer::gpu;
using Bytes = std::span<const uint8_t>;
constexpr unsigned colour = 0, depth = 1, windowCopy = 2, scaledLoad = 3;
const int moduleAnchor = 0;

Bytes resource(HMODULE module, int id) {
    auto info = FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    if (!info) return {};
    return {static_cast<const uint8_t*>(LockResource(LoadResource(module,info))),SizeofResource(module,info)};
}

struct ShaderFiles {
    std::array<Bytes,4> stock, uhd;
    std::array<Bytes,2> dual;
    Bytes tile, guest, centers;
    bool load(bool fuse, bool specialize, bool grouped, bool enableCenters) {
        HMODULE module{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR>(&moduleAnchor),&module)) return false;
        const std::array<int,4> stockIds{101,102,103,106};
        for (unsigned i=0; i<(specialize ? stock.size() : 3); ++i)
            if ((stock[i]=resource(module,stockIds[i])).empty()) return false;
        if (fuse) for (unsigned i=0; i<dual.size(); ++i)
            if ((dual[i]=resource(module,104+i)).empty()) return false;
        if (specialize) for (unsigned i=0; i<uhd.size(); ++i)
            if ((uhd[i]=resource(module,107+i)).empty()) return false;
        if (grouped && (tile=resource(module,111)).empty()) return false;
        if (enableCenters && ((guest=resource(module,112)).empty() || (centers=resource(module,113)).empty())) return false;
        return true;
    }
};

unsigned colourWordCount(uint32_t destInfo) {
    // XeDestBytesPerPixel in CogBox 0.4.4 colour_hlsl.h.
    switch ((destInfo>>7)&63u) {
    case 21: case 26: case 32: case 37: return 2;
    case 6: case 7: case 13: case 14: case 16: case 17: case 25: case 31:
    case 36: case 50: case 54: case 55: case 56: return 1;
    default: return 0;
    }
}
bool ordinary(const ComputeBindings& b) {
    return b.uav_texture && !b.uav_mip && !b.uav2_texture && !b.uav_mips_texture && !b.uav_mip_count && !b.guest_t3 &&
           !b.guest_u0 && !b.scratch_u0 && !b.defer_uav_barrier;
}
struct Pending {
    PipelineHandle pipeline{}, dual{};
    unsigned kind{};
    ComputeBindings b{};
    uint32_t x{},y{};
};

bool matchesUhdConstants(unsigned kind, const ComputeBindings& b) {
    const auto& c=b.constants;
    if (kind==windowCopy)
        return b.constant_count>=12 && c[8]==3 && c[10]==16384 && c[11]==(32u<<20);
    if (kind==scaledLoad)
        return b.constant_count>=14 && c[10]==3 && c[12]==16384 && c[13]==(32u<<20);
    return b.constant_count>=15 && c[12]==3 && c[13]==1 && c[14]==0;
}

class ResolveBackend final : public Backend {
    std::unique_ptr<Backend> native_;
    ShaderFiles files_;
    std::array<ShaderHandle,4> stockShader_{};
    std::array<PipelineHandle,4> stockPipeline_{}, uhdPipeline_{};
    PipelineHandle tilePipeline_{};
    uint64_t tileDispatches_{};
    std::array<uint64_t,4> uhdDispatches_{};
    std::array<PipelineHandle,2> dualPipeline_{};
    mutable std::array<uint64_t,2> folded_{};
    ShaderHandle guestShader_{};
    PipelineHandle guestPipeline_{}, centersPipeline_{};
    std::array<uint64_t,2> centerFolds_{};
    mutable uint64_t missedCenters_{};
    mutable Pending one_{};
    mutable bool heldDual_{};
    std::array<uint32_t,8> mirrorArgs_{};
    mutable uint64_t fallback_{};
    unsigned frames_{};
    mutable Pending pending_{};

    void flushOne() const {
        if (!one_.pipeline) return;
        native_->Dispatch(one_.pipeline,one_.b,one_.x,one_.y,1);
        one_.pipeline=0;
        ++missedCenters_;
    }
    void flush() const {
        flushOne();
        if (!pending_.pipeline) return;
        native_->Dispatch(pending_.pipeline,pending_.b,pending_.x,pending_.y,1);
        if (heldDual_) ++folded_[pending_.kind]; else ++fallback_;
        heldDual_=false;
        pending_.pipeline=0;
    }
    // Used for every other recording call, including externally visible stats
    // and native-list access. Warm-up worker calls cannot enter this function.
    Backend* ordered() const { flush(); return native_.get(); }

    bool centerInput(unsigned kind,const ComputeBindings& b,uint32_t x,uint32_t y,uint32_t z) const {
        const auto* c=b.constants;
        return centersPipeline_ && guestPipeline_ && dualPipeline_[kind] && ordinary(b) && z==1 &&
               b.constant_count==16 && c[2] && c[3] && x==(uint64_t(c[2])+7)/8 && y==(uint64_t(c[3])+7)/8 &&
               c[6]==0 && c[12]==3 && !c[13] && !c[14] && !c[15] && b.srv[0] && !b.srv[2] && !b.srv[3] &&
               b.srv[0]!=b.uav_texture && !b.srv_plane[0] && !b.srv_plane[2] && !b.srv_plane[3] &&
               (kind==depth ? (b.srv[1]==b.srv[0] && b.srv_plane[1]==1 && !c[7] && !c[8] && !c[9] && !c[10] && !c[11])
                            : (!b.srv[1] && !b.srv_plane[1] && ((c[7]>>7)&63u)==6 && c[8]==1 && c[10]==1 && !c[11]));
    }
    bool nextScale(PipelineHandle pipe,const ComputeBindings& b,uint32_t x,uint32_t y,uint32_t z) const {
        const auto& a=one_.b;
        return pipe==one_.pipeline && ordinary(b) && b.constant_count==16 && z==1 && b.constants[13]==1 &&
               !b.constants[14] && !b.constants[15] && b.uav_texture!=a.uav_texture &&
               std::equal(a.constants,a.constants+13,b.constants) &&
               std::equal(std::begin(a.srv),std::end(a.srv),b.srv) &&
               std::equal(std::begin(a.srv_plane),std::end(a.srv_plane),b.srv_plane) &&
               x==(uint64_t(b.constants[2])*3+7)/8 && y==(uint64_t(b.constants[3])*3+7)/8;
    }
    bool completeCenters(PipelineHandle pipe,const ComputeBindings& b,uint32_t x,uint32_t y,uint32_t z) {
        if (pipe!=guestPipeline_ || b.constant_count!=8 || !b.guest_u0 || b.guest_t3 || b.scratch_u0 ||
            b.uav_texture || b.uav2_texture || b.uav_mip || b.uav_mips_texture || b.uav_mip_count || b.defer_uav_barrier || b.srv[0]!=one_.b.uav_texture ||
            b.srv[1] || b.srv[2] || b.srv[3] || b.srv_plane[0] || b.srv_plane[1] || b.srv_plane[2] || b.srv_plane[3] ||
            x!=one_.x || y!=one_.y || z!=1 || !std::equal(mirrorArgs_.begin(),mirrorArgs_.end(),b.constants)) return false;
        auto centers=b;
        centers.srv[0]=pending_.b.uav_texture;
        centers.uav2_texture=one_.b.uav_texture;
        native_->Dispatch(pending_.pipeline,pending_.b,pending_.x,pending_.y,1);
        native_->Dispatch(centersPipeline_,centers,x,y,1);
        ++folded_[one_.kind];
        ++centerFolds_[one_.kind];
        heldDual_=false;
        pending_.pipeline=one_.pipeline=0;
        return true;
    }
    bool fold(const ComputeBindings& copy,uint32_t x,uint32_t y,uint32_t z) {
        const auto& p=pending_;
        const auto& b=p.b;
        const auto* c=copy.constants;
        const unsigned words=p.kind==depth ? 1u : colourWordCount(b.constants[7]);
        const auto scale=b.constants[12];
        constexpr uint32_t chunkBytes=32u<<20, chunkWidth=16384;
        if (z!=1 || x!=p.x || y!=p.y || !words || copy.constant_count!=12 || !ordinary(copy) ||
            copy.srv[0]!=b.uav_texture || copy.srv[1] || copy.srv[2] || copy.srv[3] ||
            copy.srv_plane[0] || b.uav_texture==copy.uav_texture ||
            c[2]!=b.constants[4] || c[3]!=b.constants[5] || c[4]!=b.constants[2] || c[5]!=b.constants[3] ||
            c[6]!=(words==2 ? 3u : 2u) || c[7]>3 || c[8]!=scale || c[10]!=chunkWidth || c[11]!=chunkBytes)
            return false;
        for (auto source:b.srv)
            if (source==b.uav_texture || source==copy.uav_texture) return false;

        TextureDesc linear{},window{},source{};
        if (!native_->TextureInfo(b.uav_texture,linear) || !native_->TextureInfo(copy.uav_texture,window) ||
            !native_->TextureInfo(b.srv[0],source)) return false;
        const auto plainWords=[](const TextureDesc& d) {
            return d.dimension==TextureDimension::k2D && d.samples==1 && d.mips==1 && d.depth_or_layers==1 &&
                   d.format==Format::kR32Uint && (d.usage & kUsageStorage) && (d.usage & kUsageSampled);
        };
        if (!plainWords(linear) || !plainWords(window) || source.samples!=1 || source.dimension!=TextureDimension::k2D ||
            (p.kind==depth)!=IsDepthFormat(source.format) || !c[1] || c[1]%32 ||
            uint64_t(c[1])*scale*words!=linear.width ||
            (uint64_t(c[2])+c[4])*scale*words>linear.width || (uint64_t(c[3])+c[5])*scale>linear.height ||
            window.width!=chunkWidth || window.height!=uint64_t(chunkBytes)*scale*scale/(chunkWidth*4) ||
            !c[4] || !c[5] || x!=(uint64_t(c[4])*scale+7)/8 || y!=(uint64_t(c[5])*scale+7)/8 ||
            c[0]%(4*words) || c[0]>=(512u<<20) || c[9]%(1u<<20) || c[9]>(512u<<20)-chunkBytes)
            return false;

        ComputeBindings dual=b;
        dual.constants[10]=c[0];
        dual.constants[11]=c[9];
        dual.constants[14]=c[1];
        dual.constants[15]=(c[6]<<4)|c[7];
        dual.uav2_texture=copy.uav_texture;
        if (one_.pipeline) {
            TextureDesc oneTarget{};
            const auto& old=one_.b;
            if (old.uav_texture!=copy.uav_texture && native_->TextureInfo(old.uav_texture,oneTarget) &&
                plainWords(oneTarget) && uint64_t(oneTarget.width)*3==linear.width && uint64_t(oneTarget.height)*3==linear.height &&
                source.format==(p.kind==depth ? Format::kD24UnormS8 : Format::kR8G8B8A8Unorm) &&
                (uint64_t(b.constants[0])+c[4])*3<=source.width && (uint64_t(b.constants[1])+c[5])*3<=source.height) {
                // Keep the original 1x write first on every fallback. Do not let a GPU
                // dispatch escape until the immediate guest consumer has been checked.
                std::copy_n(c,mirrorArgs_.size(),mirrorArgs_.begin());
                pending_={p.dual,0,p.kind,dual,x,y};
                heldDual_=true;
                return true;
            }
            flushOne();
        }
        native_->Dispatch(p.dual,dual,x,y,1);
        ++folded_[p.kind];
        pending_.pipeline=0;
        return true;
    }
public:
    ResolveBackend(std::unique_ptr<Backend> base,ShaderFiles files) : native_(std::move(base)),files_(files) {}
    ~ResolveBackend() override { flush(); }
    ShaderHandle CreateShader(ShaderStage stage,const void* code,size_t size) override {
        auto h=ordered()->CreateShader(stage,code,size);
        if (stage!=ShaderStage::kCompute || !h || !code) return h;
        if (!files_.guest.empty() && size==files_.guest.size() && !std::memcmp(code,files_.guest.data(),size)) guestShader_=h;
        for (unsigned i=0;i<files_.stock.size();++i) {
            const auto expected=files_.stock[i];
            if (!expected.empty() && size==expected.size() && !std::memcmp(code,expected.data(),size)) stockShader_[i]=h;
        }
        return h;
    }
    PipelineHandle CreateComputePipeline(ShaderHandle shader) override {
        auto h=ordered()->CreateComputePipeline(shader);
        if (!h || !shader) return h;
        if (guestShader_==shader) {
            guestPipeline_=h;
            if (!centersPipeline_) {
                const auto s=native_->CreateShader(ShaderStage::kCompute,files_.centers.data(),files_.centers.size());
                if (s) centersPipeline_=native_->CreateComputePipeline(s);
            }
        }
        for (unsigned i=0;i<stockShader_.size();++i) {
            if (stockShader_[i]!=shader) continue;
            stockPipeline_[i]=h;
            if (i==windowCopy && !files_.tile.empty() && !tilePipeline_) {
                const auto s=native_->CreateShader(ShaderStage::kCompute,files_.tile.data(),files_.tile.size());
                if (s) tilePipeline_=native_->CreateComputePipeline(s);
            }
            if (!files_.uhd[i].empty() && !uhdPipeline_[i]) {
                const auto code=files_.uhd[i];
                const auto s=native_->CreateShader(ShaderStage::kCompute,code.data(),code.size());
                if (s) uhdPipeline_[i]=native_->CreateComputePipeline(s);
            }
            if (i<dualPipeline_.size() && !files_.dual[i].empty() && !dualPipeline_[i]) {
                const auto code=files_.dual[i];
                const auto s=native_->CreateShader(ShaderStage::kCompute,code.data(),code.size());
                if (s) dualPipeline_[i]=native_->CreateComputePipeline(s);
            }
        }
        return h;
    }
    void Dispatch(PipelineHandle pipeline,const ComputeBindings& b,uint32_t x,uint32_t y,uint32_t z) override {
        if (heldDual_) {
            if (completeCenters(pipeline,b,x,y,z)) return;
            flush();
        }
        if (pending_.pipeline) {
            if (pipeline && pipeline==stockPipeline_[windowCopy] && fold(b,x,y,z)) return;
            flush();
        } else if (one_.pipeline && !nextScale(pipeline,b,x,y,z)) flushOne();
        if (tilePipeline_ && pipeline==stockPipeline_[windowCopy] && matchesUhdConstants(windowCopy,b)) {
            const auto& c=b.constants;
            // Only replace a complete native rectangle. A custom partial
            // dispatch must retain its original host-thread coverage.
            if (z==1 && (c[6]==2 || c[6]==3) && (uint64_t(c[4])*3+7)/8==x && (uint64_t(c[5])*3+7)/8==y) {
                native_->Dispatch(tilePipeline_,b,(c[4]+7)/8,(c[5]+7)/8,1);
                ++tileDispatches_;
                return;
            }
        }
        auto selected=pipeline;
        if (!files_.uhd[0].empty() && pipeline) for (unsigned i=0;i<stockPipeline_.size();++i) {
            if (stockPipeline_[i]==pipeline && uhdPipeline_[i] && matchesUhdConstants(i,b)) {
                selected=uhdPipeline_[i];
                ++uhdDispatches_[i];
                break;
            }
        }
        const unsigned kind=pipeline && pipeline==stockPipeline_[depth] ? depth : colour;
        if (pipeline && pipeline==stockPipeline_[kind] && centerInput(kind,b,x,y,z)) {
            one_={pipeline,0,kind,b,x,y};
            return;
        }
        if (pipeline && pipeline==stockPipeline_[kind] && dualPipeline_[kind] && ordinary(b) &&
            b.constant_count==16 && b.constants[12]>=2 && b.constants[12]<=4 && b.constants[13]==1 &&
            !b.constants[14] && !b.constants[15] && b.srv[0] && !b.srv_plane[0] && !b.srv[2] && !b.srv[3] &&
            (kind==depth ? b.srv[0]==b.srv[1] && b.srv_plane[1]==1 : !b.srv[1]) && x && y && z==1) {
            pending_={selected,dualPipeline_[kind],kind,b,x,y};
            return;
        }
        native_->Dispatch(selected,b,x,y,z);
    }
    void NextFrame() override {
        ordered()->NextFrame();
        if (++frames_%240==0 && !files_.dual[0].empty())
            VrLog("Dual-output resolve: guest frame %u, folded colour=%llu depth=%llu, other successors=%llu, matched pipelines=%d/%d/%d",
                  frames_,folded_[colour],folded_[depth],fallback_,int(bool(stockPipeline_[colour])),
                  int(bool(stockPipeline_[depth])),int(bool(stockPipeline_[windowCopy])));
        if (frames_%240==0 && !files_.uhd[0].empty())
            VrLog("UHD kernel matches: frame=%u colour=%llu depth=%llu tiledWrite=%llu tiledRead=%llu",frames_,
                  uhdDispatches_[colour],uhdDispatches_[depth],uhdDispatches_[windowCopy],uhdDispatches_[scaledLoad]);
        if (frames_%240==0 && tilePipeline_)
            VrLog("UHD grouped writes: frame=%u dispatched=%llu",frames_,tileDispatches_);
        if (frames_%240==0 && !files_.centers.empty())
            VrLog("Stock centers: frame=%u colour=%llu depth=%llu rejected=%llu guest=%d",
                  frames_,centerFolds_[colour],centerFolds_[depth],missedCenters_,int(bool(centersPipeline_)));
    }
    bool Init(const BackendOptions& options, std::string& error) override {
        return ordered()->Init(options, error);
    }
    std::string Describe() const override {
        return native_->Describe();
    }
    ShaderIL GetShaderIL() const override {
        return native_->GetShaderIL();
    }
    bool SupportsStencilRefExport() const override {
        return native_->SupportsStencilRefExport();
    }
    bool SupportsMixedAttachmentSizes() const override { return native_->SupportsMixedAttachmentSizes(); }
    bool SupportsStorage(Format format) const override { return native_->SupportsStorage(format); }
    bool PipelineWaitSupported() const override { return native_->PipelineWaitSupported(); }
    void NotePlayFrame() override { ordered()->NotePlayFrame(); }
    std::string PipelineLibraryReport() override { return native_->PipelineLibraryReport(); }
    uint64_t LiveJobsLeft() override { return native_->LiveJobsLeft(); }
    uint64_t PipelineFillsLeft() override { return native_->PipelineFillsLeft(); }
    PipelineHandle CreateComputePipelineMips(ShaderHandle shader) override { return native_->CreateComputePipelineMips(shader); }
    uint64_t TextureLoadDrops() const override { return ordered()->TextureLoadDrops(); }
    bool ZeroTexture(TextureHandle texture,bool force) override { return ordered()->ZeroTexture(texture,force); }
    uint64_t LastSubmittedFence() override { return ordered()->LastSubmittedFence(); }
    bool HasEarlySubmit() const override { return native_->HasEarlySubmit(); }
    bool IsLost(std::string* reason) override {
        return ordered()->IsLost(reason);
    }
    TextureHandle CreateTexture(const TextureDesc& desc) override {
        return ordered()->CreateTexture(desc);
    }
    void DestroyTexture(TextureHandle texture) override {
        ordered()->DestroyTexture(texture);
    }
    TextureHandle ImportTexture(void* native_resource, Format format, uint32_t state_now) override {
        return ordered()->ImportTexture(native_resource, format, state_now);
    }
    void ReleaseImport(TextureHandle texture, uint32_t final_state) override {
        ordered()->ReleaseImport(texture, final_state);
    }
    bool PresentPacked(TextureHandle src, uint32_t width, uint32_t height, const void* target) override {
        return ordered()->PresentPacked(src, width, height, target);
    }
    PipelineHandle GetGraphicsPipeline(const GraphicsPipelineDesc& desc, bool async, bool* pending) override {
        return ordered()->GetGraphicsPipeline(desc, async, pending);
    }
    uint64_t PipelineMisses() const override {
        return native_->PipelineMisses();
    }
    bool WaitGraphicsPipeline(const GraphicsPipelineDesc& desc, double max_ms) override {
        return ordered()->WaitGraphicsPipeline(desc, max_ms);
    }
    void SetPipelineBacklog(bool on) override {
        ordered()->SetPipelineBacklog(on);
    }
    uint64_t PipelineJobsLeft() override {
        return native_->PipelineJobsLeft();
    }
    bool PipelinePending(const GraphicsPipelineDesc& d) override {
        return ordered()->PipelinePending(d);
    }
    bool SetWarmTemplate(const GraphicsPipelineDesc& d) override {
        return ordered()->SetWarmTemplate(d);
    }
    bool WarmPixelShader(std::vector<uint8_t>&& ps_bytecode) override {
        return native_->WarmPixelShader(std::move(ps_bytecode));
    }
    uint64_t WarmJobsLeft() override {
        return native_->WarmJobsLeft();
    }
    void SavePipelinesNow() override {
        ordered()->SavePipelinesNow();
    }
    void UploadGuestMemory(uint32_t guest_physical, const void* data, uint32_t size) override {
        ordered()->UploadGuestMemory(guest_physical, data, size);
    }
    uint32_t UploadTransient(const void* data, uint32_t size) override {
        return ordered()->UploadTransient(data, size);
    }
    void FlushCopies() override {
        ordered()->FlushCopies();
    }
    void SetConstantsBoth(uint32_t slot, const void* data, uint32_t size) override {
        ordered()->SetConstantsBoth(slot, data, size);
    }
    void SetGpuCategory(uint8_t category) override {
        ordered()->SetGpuCategory(category);
    }
    void SetGpuTag(uint32_t tag) override {
        ordered()->SetGpuTag(tag);
    }
    void TakeGpuTagTimes(std::vector<GpuTagTime>& out) override {
        ordered()->TakeGpuTagTimes(out);
    }
    void SetGpuTagSamples(bool on) override {
        ordered()->SetGpuTagSamples(on);
    }
    std::string DescribeTexture(TextureHandle texture) const override {
        return ordered()->DescribeTexture(texture);
    }
    bool TextureInfo(TextureHandle texture, TextureDesc& out) const override {
        return ordered()->TextureInfo(texture, out);
    }
    std::string PipelineStatistics(PipelineHandle pipeline) override {
        return ordered()->PipelineStatistics(pipeline);
    }
    void SetRenderTargets(uint32_t color_count, const TextureHandle* colors, TextureHandle depth, bool bits_view) override {
        ordered()->SetRenderTargets(color_count, colors, depth, bits_view);
    }
    void ClearDepthStencil(TextureHandle depth, bool clear_depth, float depth_value, bool clear_stencil, uint8_t stencil_value, const Rect* rects, uint32_t rect_count) override {
        ordered()->ClearDepthStencil(depth, clear_depth, depth_value, clear_stencil, stencil_value, rects, rect_count);
    }
    void SetViewport(const Viewport& viewport) override {
        ordered()->SetViewport(viewport);
    }
    void SetScissor(const Rect& scissor) override {
        ordered()->SetScissor(scissor);
    }
    void SetStencilRef(uint8_t ref) override {
        ordered()->SetStencilRef(ref);
    }
    void SetSamplePositions(uint32_t count, const int8_t (*positions)[2]) override {
        ordered()->SetSamplePositions(count, positions);
    }
    bool SamplePositionsSupported() const override {
        return native_->SamplePositionsSupported();
    }
    void SetGuestWritable(bool writable) override {
        ordered()->SetGuestWritable(writable);
    }
    void SetBlendConstant(const float rgba[4]) override {
        ordered()->SetBlendConstant(rgba);
    }
    void ClearColor(TextureHandle texture, const float rgba[4], const Rect* rects, uint32_t rect_count) override {
        ordered()->ClearColor(texture, rgba, rects, rect_count);
    }
    void SetPipeline(PipelineHandle pipeline) override {
        ordered()->SetPipeline(pipeline);
    }
    void SetConstants(ShaderStage stage, uint32_t slot, const void* data, uint32_t size) override {
        ordered()->SetConstants(stage, slot, data, size);
    }
    void SetConstantsSplit(ShaderStage stage, uint32_t slot, const void* a, uint32_t a_size, const void* b, uint32_t b_size) override {
        ordered()->SetConstantsSplit(stage, slot, a, a_size, b, b_size);
    }
    void SetTextures(const TextureView* views96, const SamplerDesc* samplers32, uint32_t view_count, uint32_t sampler_count) override {
        ordered()->SetTextures(views96, samplers32, view_count, sampler_count);
    }
    void UploadTexture(TextureHandle texture, uint32_t mip, uint32_t layer, const void* data, uint32_t row_bytes, uint32_t rows, uint32_t slices) override {
        ordered()->UploadTexture(texture, mip, layer, data, row_bytes, rows, slices);
    }
    void Draw(uint32_t vertex_count) override {
        ordered()->Draw(vertex_count);
    }
    void DrawIndexed(const uint32_t* indices, uint32_t index_count) override {
        ordered()->DrawIndexed(indices, index_count);
    }
    uint64_t DrawIndexedKeep(const uint32_t* indices, uint32_t index_count) override {
        return ordered()->DrawIndexedKeep(indices, index_count);
    }
    bool DrawIndexedAt(uint64_t offset, uint32_t index_count, uint64_t list) override {
        return ordered()->DrawIndexedAt(offset, index_count, list);
    }
    BufferHandle CreateIndexBuffer(const uint32_t* indices, uint32_t index_count) override {
        return ordered()->CreateIndexBuffer(indices, index_count);
    }
    void ReleaseIndexBuffer(BufferHandle buffer) override {
        ordered()->ReleaseIndexBuffer(buffer);
    }
    void DrawIndexedBuffer(BufferHandle buffer, uint32_t index_count) override {
        ordered()->DrawIndexedBuffer(buffer, index_count);
    }
    OcclusionHandle BeginOcclusionQuery() override {
        return ordered()->BeginOcclusionQuery();
    }
    void EndOcclusionQuery(OcclusionHandle query) override {
        ordered()->EndOcclusionQuery(query);
    }
    bool GetOcclusionResult(OcclusionHandle query, uint64_t* samples) override {
        return ordered()->GetOcclusionResult(query, samples);
    }
    void* OcclusionCompletionEvent(OcclusionHandle query) override {
        return ordered()->OcclusionCompletionEvent(query);
    }
    void ReleaseOcclusionQuery(OcclusionHandle query) override {
        ordered()->ReleaseOcclusionQuery(query);
    }
    ReadbackHandle ReadbackTexture(TextureHandle texture, const Rect& region) override {
        return ordered()->ReadbackTexture(texture, region);
    }
    ReadbackHandle ReadbackGuest(uint32_t address, uint32_t size) override {
        return ordered()->ReadbackGuest(address, size);
    }
    bool PrepareScratchFor(TextureHandle texture, uint32_t mip, uint32_t layer, uint32_t& row_pitch, uint32_t& rows) override {
        return ordered()->PrepareScratchFor(texture, mip, layer, row_pitch, rows);
    }
    void CopyScratchToTexture(TextureHandle texture, uint32_t mip, uint32_t layer) override {
        ordered()->CopyScratchToTexture(texture, mip, layer);
    }
    bool IsReadbackReady(ReadbackHandle readback) override {
        return ordered()->IsReadbackReady(readback);
    }
    const uint8_t* ReadbackData(ReadbackHandle readback, uint32_t& row_pitch_bytes) override {
        return ordered()->ReadbackData(readback, row_pitch_bytes);
    }
    void ReleaseReadback(ReadbackHandle readback) override {
        ordered()->ReleaseReadback(readback);
    }
    uint64_t Submit() override {
        return ordered()->Submit();
    }
    uint64_t SubmitEarly() override {
        return ordered()->SubmitEarly();
    }
    uint64_t CompletedFence() override {
        return ordered()->CompletedFence();
    }
    void WaitForFence(uint64_t fence) override {
        ordered()->WaitForFence(fence);
    }
    void BeginEvent(const char* name) override {
        ordered()->BeginEvent(name);
    }
    void EndEvent() override {
        ordered()->EndEvent();
    }
    bool BeginNative(void** device, void** command_list) override {
        return ordered()->BeginNative(device, command_list);
    }
    void* NativeTexture(TextureHandle texture, uint32_t state) override {
        return ordered()->NativeTexture(texture, state);
    }
    void EndNative() override {
        ordered()->EndNative();
    }
    bool VideoMemory(uint64_t* used, uint64_t* budget) override {
        return ordered()->VideoMemory(used, budget);
    }
    const BackendStats& Stats() const override {
        return ordered()->Stats();
    }
};
}

std::unique_ptr<xenos::renderer::gpu::Backend> WithDualOutputResolve(std::unique_ptr<Backend> base) {
    wchar_t value[2]{};
    const bool fuse=GetEnvironmentVariableW(L"COGBOX_VR_DUAL_RESOLVE",value,2)==1 && value[0]==L'1';
    const bool specialize=GetEnvironmentVariableW(L"COGBOX_VR_UHD_KERNELS",value,2)==1 && value[0]==L'1';
    const bool grouped=GetEnvironmentVariableW(L"COGBOX_VR_GROUP_TILE",value,2)==1 && value[0]==L'1';
    const bool centers=fuse && GetEnvironmentVariableW(L"COGBOX_VR_CENTER_RESOLVE",value,2)==1 && value[0]==L'1';
    if (!fuse && !specialize && !grouped) return base;
    ShaderFiles files{};
    if (!files.load(fuse,specialize,grouped,centers)) {
        VrLog("Resolve shader resources unavailable");
        return base;
    }
    if (fuse) VrLog("Dual-output resolve enabled for matching native compute shaders");
    if (centers) VrLog("Stock 3x center resolve enabled for four consecutive matching dispatches");
    if (specialize) VrLog("UHD compute shaders enabled for matching native scale and tile constants");
    return std::make_unique<ResolveBackend>(std::move(base),files);
}

