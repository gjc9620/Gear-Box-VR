#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef XR_USE_PLATFORM_WIN32
#define XR_USE_PLATFORM_WIN32
#endif
#ifndef XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_D3D12
#endif
#include "camera.hpp"
#include "recenter_input.hpp"
#include "vr_resolution.hpp"
#include <dxgi1_4.h>
#include <openxr/openxr_platform.h>
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <condition_variable>
#include <thread>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;

void xr(XrResult result, const char* operation) {
    if (XR_FAILED(result) || result == XR_SESSION_LOSS_PENDING)
        throw std::runtime_error(std::string(operation) + " XR=" + std::to_string(result));
}
void dx(HRESULT result, const char* operation) {
    if (FAILED(result))
        throw std::runtime_error(std::string(operation) + " HRESULT=" + std::to_string(result));
}
void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    list->ResourceBarrier(1, &barrier);
}
void copyTexture(ID3D12GraphicsCommandList* list, ID3D12Resource* dst, ID3D12Resource* src) {
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = dst; from.pResource = src;
    to.Type = from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
}
#include "xr_conversion.hpp"
#include "xr_capture.hpp"
#include "xr_timing.hpp"
#include "xr_wait.hpp"
#include "xr_refresh.hpp"
#include "xr_image_lease.hpp"

DXGI_FORMAT sampleView(DXGI_FORMAT source) {
    switch (source) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

struct EyeChain {
    XrSwapchain handle{};
    XrImageLease lease{};
    UINT width{}, height{};
    std::vector<XrSwapchainImageD3D12KHR> images;
};
struct CopySlot {
    ComPtr<ID3D12CommandAllocator> allocator;
    std::array<ComPtr<ID3D12Resource>,2> sources;
    ComPtr<ID3D12CommandAllocator> gameAllocator;
    std::array<ComPtr<ID3D12Resource>,2> snapshots;
    UINT64 fenceValue{};
};
constexpr XrPosef identity{{0,0,0,1}, {0,0,0}};
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;

class Presenter {
    XrInstance instance_{};
    XrSystemId system_{};
    XrSession session_{};
    XrSpace local_{}, head_{};
    XrEnvironmentBlendMode blend_ = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    XrTime predicted_{};
    bool running_{}, frameOpen_{}, originValid_{}, xrFocused_{};
    bool traceStalls_{};
    bool recenterPending_{true};
    cogboxvr::RecenterInput recenterInput_;
    XrTime referenceChange_{};
    XrVector3f origin_{};
    float yaw_{};
    float panelDistanceMeters_{};
    float gameCameraForwardMeters_{};
    unsigned long long pairs_{}, panels_{};
    uint64_t lastSceneFrame_{};
    std::chrono::steady_clock::time_point cadenceStart_{};
    uint64_t cadenceFirstPair_{};
    std::array<XrView,2> views_{{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}}};
    std::array<XrFovf,2> locatedFov_{};
    bool mutableFov_{}, sharedFov_{};
    int lastProjectionMode_{-1};
    std::array<EyeChain,2> chains_;
    std::vector<int64_t> formats_;
    UINT sourceWidth_{}, sourceHeight_{};
    DXGI_FORMAT source_{}, format_{};
    std::unique_ptr<EyeConversion> conversion_;
    bool needsConversion_{};
    EyeCapture capture_;
    EyeCapture panelCapture_{true};
    bool traceLayers_ = GetEnvironmentVariableW(L"COGBOX_VR_TRACE_LAYERS", nullptr, 0) != 0;
    int lastLayer_ = -1;
    bool rejectedSource_{};
    TimingSample times_{};
    FrameTiming timing_;
    CopyTiming gpuTiming_;
    FrameWaitWorker frameWait_;
    DisplayRefresh refresh_;
    Wall::time_point previousBegin_{}, previousEnd_{}, handedOff_{};
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> gameQueue_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12GraphicsCommandList> gameCopies_;
    ComPtr<ID3D12Fence> gameReady_;
    UINT64 gameReadyValue_{};
    std::array<CopySlot,3> slots_;
    ComPtr<ID3D12GraphicsCommandList> commands_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_{};
    UINT64 serial_{};

    void endFrame(bool submit, int panelEye = -1) {
        if (!frameOpen_) return;
        std::array<XrCompositionLayerProjectionView,2> images{};
        for (int i=0; i<2; ++i) {
            images[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            images[i].pose = views_[i].pose;
            images[i].fov = views_[i].fov;
            const auto& eye = chains_[i];
            images[i].subImage = {eye.handle, {{0,0}, {int32_t(eye.width),int32_t(eye.height)}}, 0};
            if (submit && panelEye < 0 && sharedFov_ && !mutableFov_) {
                images[i].fov = locatedFov_[i];
                images[i].subImage.imageRect = EyeFovRect(views_[i].fov,locatedFov_[i],eye.width,eye.height);
            }
        }
        XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        projection.space = local_;
        projection.views = images.data();
        projection.viewCount = 2;
        auto layer = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
        XrCompositionLayerQuad panel{XR_TYPE_COMPOSITION_LAYER_QUAD};
        if (panelEye >= 0) {
            panel.space = local_;
            panel.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            panel.subImage = images[panelEye].subImage;
            panel.pose = PanelPose(origin_, yaw_, panelDistanceMeters_);
            panel.size = {2.4f, 2.4f*float(sourceHeight_)/float(sourceWidth_)};
            layer = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&panel);
        }
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = predicted_;
        end.environmentBlendMode = blend_;
        end.layerCount = submit ? 1 : 0;
        end.layers = submit ? &layer : nullptr;
        frameOpen_ = false;
        const auto ending = Wall::now();
        xr(xrEndFrame(session_, &end), "end frame");
        previousEnd_ = Wall::now();
        times_.endFrame = elapsedMs(ending,previousEnd_);
        if (traceStalls_ && submit && panelEye < 0) {
            const double current = elapsedMs(previousBegin_,previousEnd_);
            if (current>=50. || times_.outside>=50.)
                VrLog("XR slow scene frame=%llu beginToEnd=%.2f outside=%.2f waitFrame=%.2f begin=%.2f locate=%.2f guest=%.2f allocator=%.2f acquire=%.2f waitImage=%.2f record=%.2f queue=%.2f release=%.2f endFrame=%.2f ms",
                      lastSceneFrame_,current,times_.outside,times_.waitFrame,times_.beginFrame,times_.locate,
                      times_.game,times_.allocator,times_.acquire,times_.waitImage,times_.commands,
                      times_.queueSubmit,times_.release,times_.endFrame);
        }
        timing_.collect(times_, submit && panelEye < 0, submit && panelEye >= 0);
        if (!submit || panelEye >= 0) cadenceFirstPair_ = 0;
        if (submit && panelEye >= 0) {
            if (++panels_ == 1 || panels_ % 600 == 0)
                VrLog("OpenXR submitted menu/presentation quad frames=%llu", panels_);
        } else if (submit) {
            ++pairs_;
            if (pairs_ == 1 || pairs_ % 300 == 0)
                VrLog("OpenXR submitted same-frame stereo pairs=%llu guest frame=%llu size=%ux%u right=%ux%u eye dx=%.4fm",
                      pairs_, lastSceneFrame_, chains_[0].width, chains_[0].height, chains_[1].width, chains_[1].height,
                      views_[1].pose.position.x - views_[0].pose.position.x);
            const auto now = std::chrono::steady_clock::now();
            const double seconds = std::chrono::duration<double>(now-cadenceStart_).count();
            if (cadenceFirstPair_ && seconds >= 5.0) {
                const auto intervals = pairs_ - cadenceFirstPair_;
                VrLog("OpenXR complete stereo pair cadence: %.2f pairs/s (%llu intervals in %.3f wall seconds)",
                      intervals/seconds, intervals, seconds);
                cadenceFirstPair_ = 0;
            }
            if (!cadenceFirstPair_) { cadenceStart_ = now; cadenceFirstPair_ = pairs_; }
        }
    }
    void poll() {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        for (;;) {
            auto result = xrPollEvent(instance_, &event);
            if (result == XR_EVENT_UNAVAILABLE) break;
            xr(result, "poll events");
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                throw std::runtime_error("OpenXR instance loss");
            if (event.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
                const auto& change = reinterpret_cast<const XrEventDataDisplayRefreshRateChangedFB&>(event);
                VrLog("OpenXR display refresh changed %.2f -> %.2f Hz",change.fromDisplayRefreshRate,
                      change.toDisplayRefreshRate);
            }
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                auto& change = reinterpret_cast<const XrEventDataReferenceSpaceChangePending&>(event);
                if (change.session == session_ && change.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                    referenceChange_ = change.changeTime;
            }
            if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                const auto state = reinterpret_cast<const XrEventDataSessionStateChanged&>(event).state;
                VrLog("OpenXR session state %d", int(state));
                xrFocused_ = state == XR_SESSION_STATE_FOCUSED;
                if (state == XR_SESSION_STATE_READY && !running_) {
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType = stereo;
                    xr(xrBeginSession(session_, &begin), "begin session");
                    running_ = true;
                    refresh_.begin(session_);
                    recenterPending_ = true;
                    char sync[8]{};
                    const auto count = GetEnvironmentVariableA("COGBOX_VR_SYNC_WAIT",sync,sizeof(sync));
                    if (count != 1 || sync[0] != '1') {
                        frameWait_.start(session_);
                        VrLog("OpenXR pipelined frame waiting enabled");
                    } else VrLog("OpenXR synchronous frame waiting enabled");
                } else if (state == XR_SESSION_STATE_STOPPING && running_) {
                    endFrame(false);
                    frameWait_.stop();
                    xr(xrEndSession(session_), "end session");
                    running_ = false;
                } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                    throw std::runtime_error("OpenXR session exited");
                }
            }
            event = {XR_TYPE_EVENT_DATA_BUFFER};
        }
    }
    void waitForCopies(UINT64 value,ID3D12Fence* target=nullptr) {
        if (!target) target=fence_.Get();
        if (!value || target->GetCompletedValue() >= value) return;
        dx(target->SetEventOnCompletion(value, fenceEvent_), "arm frame copy fence");
        for (;;) {
            auto result = WaitForSingleObject(fenceEvent_, 1000);
            if (result == WAIT_OBJECT_0) break;
            if (result != WAIT_TIMEOUT) throw std::runtime_error("D3D12 fence wait failed");
            dx(device_->GetDeviceRemovedReason(), "frame copy device lost");
        }
    }
    void dropChains() noexcept {
        conversion_.reset();
        for (auto& eye : chains_) {
            eye.images.clear();
            if (eye.handle) xrDestroySwapchain(eye.handle);
            eye.handle = XR_NULL_HANDLE;
            eye.lease = {};
        }
    }
    void ensureChains(const D3D12_RESOURCE_DESC& color) {
        if (sourceWidth_ == color.Width && sourceHeight_ == color.Height && source_ == color.Format) return;
        waitForCopies(serial_);
        dropChains();
        sourceWidth_ = UINT(color.Width); sourceHeight_ = color.Height; source_ = color.Format;
        const auto sampleFormat = sampleView(source_);
        const auto preferred = sampleFormat == DXGI_FORMAT_R10G10B10A2_UNORM ?
                               DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : sampleFormat;
        format_ = DXGI_FORMAT_UNKNOWN;
        for (auto candidate : {preferred, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
                               DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT}) {
            if (std::find(formats_.begin(), formats_.end(), int64_t(candidate)) != formats_.end()) {
                format_ = candidate; break;
            }
        }
        if (!format_) throw std::runtime_error("OpenXR has no compatible color swapchain formats");
        const bool resize = std::any_of(chains_.begin(), chains_.end(), [&](const EyeChain& eye) {
            return eye.width != sourceWidth_ || eye.height != sourceHeight_;
        });
        needsConversion_ = format_ != sampleFormat || resize;
        if (needsConversion_) {
            conversion_ = std::make_unique<EyeConversion>();
            conversion_->init(device_.Get(), sourceWidth_, sourceHeight_, sampleFormat, format_, UINT(slots_.size()));
        }
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        if (!conversion_) info.usageFlags |= XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        if (capture_.active() || panelCapture_.active()) info.usageFlags |= XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
        info.format = format_;
        info.sampleCount = info.faceCount = info.arraySize = info.mipCount = 1;
        for (auto& eye : chains_) {
            info.width = eye.width; info.height = eye.height;
            xr(xrCreateSwapchain(session_, &info, &eye.handle), "create eye swapchain");
            uint32_t count{};
            xr(xrEnumerateSwapchainImages(eye.handle, 0, &count, nullptr), "count eye images");
            eye.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
            xr(xrEnumerateSwapchainImages(eye.handle, count, &count,
                reinterpret_cast<XrSwapchainImageBaseHeader*>(eye.images.data())), "enumerate eye images");
        }
        VrLog("OpenXR eye swapchains %ux%u right=%ux%u game source=%ux%u sourceFormat=%d output=%d conversion=%d",
              chains_[0].width, chains_[0].height, chains_[1].width, chains_[1].height,
              sourceWidth_, sourceHeight_, int(source_), int(format_), conversion_ != nullptr);
    }
    ID3D12Resource* acquireEye(unsigned eyeIndex) {
        auto& eye = chains_[eyeIndex];
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = 100000000LL;
        const auto result = eye.lease.prepare([&](uint32_t* index) {
            const auto start = Wall::now();
            auto status = xrAcquireSwapchainImage(eye.handle, &acquire, index);
            times_.acquire += elapsedMs(start);
            return status;
        }, [&] {
            const auto start = Wall::now();
            auto status = xrWaitSwapchainImage(eye.handle, &wait);
            times_.waitImage += elapsedMs(start);
            return status;
        });
        if (result == XR_TIMEOUT_EXPIRED) return nullptr;
        xr(result, "acquire/wait eye");
        return eye.images.at(eye.lease.index).texture;
    }
    void writeEye(ID3D12Resource* color, ID3D12Resource* target, D3D12_RESOURCE_STATES sourceState,UINT eyeSlot, const OpticalMapping* optical) {
        if (!conversion_ && optical) {
            conversion_ = std::make_unique<EyeConversion>();
            conversion_->init(device_.Get(),sourceWidth_,sourceHeight_,sampleView(source_),format_,UINT(slots_.size()));
        }
        if (needsConversion_ || optical) {
            const auto size = target->GetDesc();
            conversion_->write(device_.Get(),commands_.Get(),color,target,format_,UINT(size.Width),size.Height,sourceState,eyeSlot,optical);
            return;
        }
        if (!(sourceState & D3D12_RESOURCE_STATE_COPY_SOURCE))
            transition(commands_.Get(), color, sourceState, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(commands_.Get(), target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
        copyTexture(commands_.Get(), target, color);
        transition(commands_.Get(), target, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (!(sourceState & D3D12_RESOURCE_STATE_COPY_SOURCE))
            transition(commands_.Get(), color, D3D12_RESOURCE_STATE_COPY_SOURCE, sourceState);
    }
    void recordSnapshots(CopySlot& slot,unsigned count,D3D12_RESOURCE_STATES sourceState) {
        dx(slot.gameAllocator->Reset(),"reset snapshot allocator");
        dx(gameCopies_->Reset(slot.gameAllocator.Get(),nullptr),"reset snapshot list");
        for (unsigned i=0; i<count; ++i) {
            auto* source=slot.sources[i].Get();
            auto desc=source->GetDesc();
            auto& snapshot=slot.snapshots[i];
            if (snapshot) {
                const auto old=snapshot->GetDesc();
                if (old.Width!=desc.Width || old.Height!=desc.Height || old.Format!=desc.Format)
                    snapshot.Reset();
            }
            if (!snapshot) {
                desc.MipLevels=1; desc.Flags=D3D12_RESOURCE_FLAG_NONE;
                desc.Alignment=0; desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type=D3D12_HEAP_TYPE_DEFAULT;
                heap.CreationNodeMask=heap.VisibleNodeMask=gameQueue_->GetDesc().NodeMask;
                if (!heap.CreationNodeMask) heap.CreationNodeMask=heap.VisibleNodeMask=1;
                dx(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&snapshot)),"allocate private guest eye snapshot");
            }
            if (!(sourceState & D3D12_RESOURCE_STATE_COPY_SOURCE))
                transition(gameCopies_.Get(),source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(gameCopies_.Get(),snapshot.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
            copyTexture(gameCopies_.Get(),snapshot.Get(),source);
            transition(gameCopies_.Get(),snapshot.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
            if (!(sourceState & D3D12_RESOURCE_STATE_COPY_SOURCE))
                transition(gameCopies_.Get(),source,D3D12_RESOURCE_STATE_COPY_SOURCE,sourceState);
        }
        dx(gameCopies_->Close(),"close snapshot list");
    }
    bool copyFrame(ID3D12Resource* left, ID3D12Resource* right,
                   D3D12_RESOURCE_STATES sourceState, bool scene, ID3D12Resource* const targets[2],
                   EyeCapture& audit, uint64_t gameFrame, float scopeHorizontalTangent) {
        const auto slotIndex = UINT(serial_ % slots_.size());
        auto& slot = slots_[slotIndex];
        const auto starting = Wall::now();
        waitForCopies(slot.fenceValue);
        times_.allocator = elapsedMs(starting);
        gpuTiming_.collect(slotIndex,timing_);
        dx(slot.allocator->Reset(), "reset frame copy allocator");
        dx(commands_->Reset(slot.allocator.Get(), nullptr), "reset frame copy list");
        const unsigned count = scene ? 2u : 1u;
        ID3D12Resource* sources[]{left, right};
        const auto recording = Wall::now();
        const bool capture = audit.selected(scene ? pairs_+1 : panels_+1, gameFrame) &&
                             audit.prepare(device_.Get(), targets, count, format_);
        gpuTiming_.mark(commands_.Get(),slotIndex,false);
        for (unsigned i=0; i<count; ++i) slot.sources[i]=sources[i];
        if (gameReady_) recordSnapshots(slot,count,sourceState);
        for (unsigned i=0; i<count; ++i) {
            auto* source=gameReady_ ? slot.snapshots[i].Get() : sources[i];
            OpticalMapping optic;
            if (scopeHorizontalTangent>0) optic=ScopeMapping(cameraEye(i),scopeHorizontalTangent,scopeHorizontalTangent*sourceHeight_/sourceWidth_);
            writeEye(source,targets[i],gameReady_ ? D3D12_RESOURCE_STATE_COMMON : sourceState,slotIndex*2+i,
                     scopeHorizontalTangent>0 ? &optic : nullptr);
            if (capture) audit.record(commands_.Get(), targets[i], i);
        }
        if (!scene) slot.sources[1].Reset();
        gpuTiming_.mark(commands_.Get(),slotIndex,true);
        dx(commands_->Close(), "close frame copy list");
        ID3D12CommandList* lists[]{commands_.Get()};
        const auto executing = Wall::now();
        times_.commands = elapsedMs(recording,executing);
        const UINT64 submitted = serial_+1;
        gpuTiming_.submitted(slotIndex,scene);
        if (gameReady_) {
            // Submit after both original eyes, on the game/presenter queue.
            // All transitions of the shared desktop texture occur here, so a
            // concurrently queued desktop present always observes a restored source.
            ID3D12CommandList* snapshotList[]{gameCopies_.Get()};
            gameQueue_->ExecuteCommandLists(1,snapshotList);
            dx(gameQueue_->Signal(gameReady_.Get(),submitted),"signal guest snapshots ready");
            gameReadyValue_=submitted;
            dx(queue_->Wait(gameReady_.Get(),submitted),"XR queue wait for guest snapshots");
        }
        queue_->ExecuteCommandLists(1, lists);
        dx(queue_->Signal(fence_.Get(), submitted), "signal frame copy fence");
        serial_ = slot.fenceValue = submitted;
        if (gameReady_)
            dx(gameQueue_->Wait(fence_.Get(),submitted),"game queue wait for XR sample completion");
        const auto releasing = Wall::now();
        times_.queueSubmit = elapsedMs(executing,releasing);
        // Both final XR image transitions are enqueued on the session's bound queue.
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        for (unsigned i=0; i<count; ++i) {
            xr(xrReleaseSwapchainImage(chains_[i].handle, &release), "release eye");
            chains_[i].lease = {};
        }
        times_.release = elapsedMs(releasing);
        return capture;
    }
    bool beginPair() {
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState state{XR_TYPE_FRAME_STATE};
        const auto waiting = Wall::now();
        if (frameWait_.enabled())
            xr(frameWait_.take(state,times_.waitCall),"wait for predicted frame");
        else
            xr(xrWaitFrame(session_, &wait, &state), "wait frame");
        const auto beginning = Wall::now();
        times_.waitFrame = elapsedMs(waiting,beginning);
        if (!frameWait_.enabled()) times_.waitCall = times_.waitFrame;
        times_.predictedPeriod = double(state.predictedDisplayPeriod)/1e6;
        refresh_.reportPeriod(state.predictedDisplayPeriod);
        if (predicted_) times_.predictedStep = double(state.predictedDisplayTime-predicted_)/1e6;
        predicted_ = state.predictedDisplayTime;
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        xr(xrBeginFrame(session_, &begin), "begin frame");
        const auto locating = Wall::now();
        times_.beginFrame = elapsedMs(beginning,locating);
        frameOpen_ = true;
        if (frameWait_.enabled()) frameWait_.request();
        if (!state.shouldRender) { endFrame(false); return false; }
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType = stereo;
        locate.space = local_;
        locate.displayTime = predicted_;
        XrViewState viewState{XR_TYPE_VIEW_STATE};
        uint32_t count{};
        xr(xrLocateViews(session_, &locate, &viewState, 2, &count, views_.data()), "locate views");
        constexpr auto valid = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if (count != 2 || (viewState.viewStateFlags & valid) != valid) { endFrame(false); return false; }
        locatedFov_ = {views_[0].fov,views_[1].fov};
        XrFovf common{};
        sharedFov_ = SharedHudFov(views_[0],views_[1],common);
        if (sharedFov_) views_[0].fov = views_[1].fov = common;
        const int mode = sharedFov_ ? (mutableFov_ ? 1 : 2) : 0;
        if (mode != lastProjectionMode_) {
            VrLog("Stereo projection: %s", !sharedFov_ ? "per-eye native" :
                  (mutableFov_ ? "shared render and layer FOV" : "shared render FOV with native-FOV crops"));
            lastProjectionMode_ = mode;
        }
        if (referenceChange_ && predicted_ >= referenceChange_) {
            recenterPending_ = true;
            referenceChange_ = 0;
        }
        if (!originValid_ || recenterPending_) {
            XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
            xr(xrLocateSpace(head_, local_, predicted_, &head), "locate recenter pose");
            constexpr auto flags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT;
            if ((head.locationFlags & flags) != flags) { endFrame(false); return false; }
            origin_ = head.pose.position;
            const auto& q = head.pose.orientation;
            yaw_ = std::atan2(2.f*(q.x*q.z + q.w*q.y), 1.f-2.f*(q.x*q.x + q.y*q.y));
            originValid_ = true;
            recenterPending_ = false;
            VrLog("OpenXR seated origin captured");
        }
        times_.locate = elapsedMs(locating);
        return true;
    }
    VrEye cameraEye(int eye) const {
        return GameCameraEye(views_[eye], origin_, yaw_, gameCameraForwardMeters_);
    }
public:
    void initialize(ID3D12CommandQueue* queue) {
        gameQueue_ = queue;
        char trace[8]{};
        traceStalls_ = GetEnvironmentVariableA("COGBOX_VR_TRACE_STALLS",trace,sizeof(trace))==1 && trace[0]=='1';
        if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT)
            throw std::runtime_error("OpenXR requires a direct graphics queue");
        dx(queue->GetDevice(IID_PPV_ARGS(&device_)), "get game graphics device");
        char dedicated[8]{};
        const auto length=GetEnvironmentVariableA("COGBOX_VR_DEDICATED_QUEUE",dedicated,sizeof(dedicated));
        if (length==1 && dedicated[0]=='1') {
            D3D12_COMMAND_QUEUE_DESC desc{};
            desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
            desc.NodeMask=queue->GetDesc().NodeMask;
            dx(device_->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue_)),"create dedicated XR direct queue");
            dx(device_->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gameReady_)),"create snapshot fence");
            for (auto& slot : slots_)
                dx(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&slot.gameAllocator)),
                   "create snapshot allocator");
            dx(device_->CreateCommandList(desc.NodeMask,desc.Type,slots_[0].gameAllocator.Get(),nullptr,
                                          IID_PPV_ARGS(&gameCopies_)),"create snapshot list");
            dx(gameCopies_->Close(),"initialize snapshot list");
            VrLog("OpenXR dedicated direct queue test enabled; guest snapshots synchronized in both directions");
        } else queue_=gameQueue_;
        const char* extensions[]{XR_KHR_D3D12_ENABLE_EXTENSION_NAME,XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME};
        bool refreshSupported = hasRefreshExtension();
        XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
        strcpy_s(create.applicationInfo.applicationName, "CogBox VR");
        create.applicationInfo.apiVersion = XR_MAKE_VERSION(1,0,0);
        create.enabledExtensionCount = refreshSupported ? 2 : 1;
        create.enabledExtensionNames = extensions;
        auto result = xrCreateInstance(&create,&instance_);
        if (refreshSupported && result == XR_ERROR_EXTENSION_NOT_PRESENT) {
            refreshSupported = false;
            create.enabledExtensionCount = 1;
            result = xrCreateInstance(&create,&instance_);
        }
        xr(result,"create instance");
        if (refreshSupported) refresh_.bind(instance_);
        else VrLog("OpenXR display refresh extension unavailable; using runtime period");
        XrSystemGetInfo get{XR_TYPE_SYSTEM_GET_INFO};
        get.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        xr(xrGetSystem(instance_, &get, &system_), "get HMD");
        XrViewConfigurationProperties props{XR_TYPE_VIEW_CONFIGURATION_PROPERTIES};
        xr(xrGetViewConfigurationProperties(instance_,system_,stereo,&props),"get stereo FOV capabilities");
        mutableFov_ = props.fovMutable == XR_TRUE;
        XrInstanceProperties instanceInfo{XR_TYPE_INSTANCE_PROPERTIES};
        XrSystemProperties headsetInfo{XR_TYPE_SYSTEM_PROPERTIES};
        xr(xrGetSystemProperties(instance_, system_, &headsetInfo), "get headset graphics limits");
        if (XR_SUCCEEDED(xrGetInstanceProperties(instance_, &instanceInfo)))
            VrLog("OpenXR runtime=%s headset=%s", instanceInfo.runtimeName, headsetInfo.systemName);
        std::array<XrViewConfigurationView,2> sizes{{{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}}};
        uint32_t viewCount{};
        xr(xrEnumerateViewConfigurationViews(instance_, system_, stereo, UINT(sizes.size()), &viewCount,
                                             sizes.data()), "get recommended stereo view sizes");
        if (viewCount != sizes.size()) throw std::runtime_error("OpenXR requires exactly two primary stereo views");
        const auto ini = cogboxvr::VrProfilePath();
        const double scale = cogboxvr::ReadProfileNumber(ini, cogboxvr::renderScale);
        panelDistanceMeters_ = float(cogboxvr::ReadProfileNumber(ini, cogboxvr::panelDistance));
        gameCameraForwardMeters_ = float(cogboxvr::ReadProfileNumber(ini, cogboxvr::gameCameraForward));
        VrLog("OpenXR view settings: PanelDistanceMeters=%.3f GameCameraForwardMeters=%.3f panelWidth=2.400m",
              panelDistanceMeters_, gameCameraForwardMeters_);
        const auto& limits = headsetInfo.graphicsProperties;
        for (size_t i = 0; i < sizes.size(); ++i) {
            const auto& view = sizes[i];
            const auto maxWidth = std::min({view.maxImageRectWidth, limits.maxSwapchainImageWidth,
                                            UINT(D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)});
            const auto maxHeight = std::min({view.maxImageRectHeight, limits.maxSwapchainImageHeight,
                                             UINT(D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)});
            if (!view.recommendedImageRectWidth || !view.recommendedImageRectHeight || !maxWidth || !maxHeight)
                throw std::runtime_error("OpenXR runtime returned invalid eye dimensions");
            auto extent = cogboxvr::ScaleEye(view.recommendedImageRectWidth, view.recommendedImageRectHeight,
                                             scale, maxWidth, maxHeight);
            chains_[i].width = extent.width;
            chains_[i].height = extent.height;
            VrLog("OpenXR %s eye recommended=%ux%u scale=%.4f target=%ux%u max=%ux%u",
                  i ? "right" : "left", view.recommendedImageRectWidth, view.recommendedImageRectHeight,
                  scale, extent.width, extent.height, maxWidth, maxHeight);
        }
        PFN_xrGetD3D12GraphicsRequirementsKHR requirements{};
        xr(xrGetInstanceProcAddr(instance_, "xrGetD3D12GraphicsRequirementsKHR",
               reinterpret_cast<PFN_xrVoidFunction*>(&requirements)), "get D3D12 requirements function");
        XrGraphicsRequirementsD3D12KHR required{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
        xr(requirements(instance_, system_, &required), "get D3D12 requirements");
        const auto luid = device_->GetAdapterLuid();
        if (luid.HighPart != required.adapterLuid.HighPart || luid.LowPart != required.adapterLuid.LowPart)
            throw std::runtime_error("The game and OpenXR runtime selected different GPU adapters");
        D3D12_FEATURE_DATA_FEATURE_LEVELS levels{1, &required.minFeatureLevel, D3D_FEATURE_LEVEL_1_0_CORE};
        dx(device_->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels)),
           "check runtime feature level");
        if (levels.MaxSupportedFeatureLevel < required.minFeatureLevel)
            throw std::runtime_error("The game GPU lacks the OpenXR runtime's minimum feature level");
        uint32_t count{};
        xr(xrEnumerateEnvironmentBlendModes(instance_,system_,stereo,0,&count,nullptr), "count blend modes");
        std::vector<XrEnvironmentBlendMode> modes(count);
        xr(xrEnumerateEnvironmentBlendModes(instance_,system_,stereo,count,&count,modes.data()), "list blend modes");
        if (modes.empty()) throw std::runtime_error("No OpenXR stereo environment blend modes");
        if (std::find(modes.begin(),modes.end(),blend_)==modes.end()) blend_=modes.front();
        XrGraphicsBindingD3D12KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};
        binding.device = device_.Get(); binding.queue = queue_.Get();
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
        sessionInfo.next = &binding;
        sessionInfo.systemId = system_;
        xr(xrCreateSession(instance_, &sessionInfo, &session_), "create D3D12 session");
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace = identity;
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        xr(xrCreateReferenceSpace(session_, &space, &local_), "create local space");
        space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        xr(xrCreateReferenceSpace(session_, &space, &head_), "create view space");
        xr(xrEnumerateSwapchainFormats(session_,0,&count,nullptr), "count eye formats");
        formats_.resize(count);
        xr(xrEnumerateSwapchainFormats(session_,count,&count,formats_.data()), "list eye formats");
        for (auto& slot : slots_)
            dx(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator)),
               "create frame copy allocator");
        dx(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slots_[0].allocator.Get(),
                                      nullptr, IID_PPV_ARGS(&commands_)), "create eye list");
        dx(commands_->Close(), "initialize eye list");
        dx(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "create eye fence");
        fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!fenceEvent_) throw std::runtime_error("CreateEvent for eye fence failed");
        gpuTiming_.init(device_.Get(),queue_.Get());
        VrLog("OpenXR D3D12 session created");
    }
    ~Presenter() {
        try { endFrame(false); } catch (...) {}
        if (running_ && frameWait_.enabled()) xrRequestExitSession(session_);
        frameWait_.stop();
        try { waitForCopies(serial_); } catch (...) {}
        try { waitForCopies(gameReadyValue_,gameReady_.Get()); } catch (...) {}
        dropChains();
        if (head_) xrDestroySpace(head_);
        if (local_) xrDestroySpace(local_);
        if (session_) xrDestroySession(session_);
        if (instance_) xrDestroyInstance(instance_);
        if (fenceEvent_) CloseHandle(fenceEvent_);
    }
    bool sameQueue(ID3D12CommandQueue* queue) const { return gameQueue_.Get() == queue; }
    void gameRenderSize(uint32_t& width, uint32_t& height) const {
        width = std::max(chains_[0].width, chains_[1].width);
        height = std::max(chains_[0].height, chains_[1].height);
    }
    void cancel() { endFrame(false); }
    bool begin(VrEye (&eyes)[2]) {
        cancel();
        const auto now=Wall::now();
        times_ = {};
        if (previousEnd_ != Wall::time_point{}) times_.outside = elapsedMs(previousEnd_,now);
        if (previousBegin_ != Wall::time_point{}) times_.interval = elapsedMs(previousBegin_,now);
        previousBegin_=now;
        poll();
        if (!running_) return false;
        if (recenterInput_.Poll(xrFocused_)) {
            recenterPending_ = true;
            VrLog("OpenXR manual recenter requested");
        }
        if (!beginPair()) return false;
        eyes[0] = cameraEye(0);
        eyes[1] = cameraEye(1);
        handedOff_ = Wall::now();
        return true;
    }
    bool submit(ID3D12Resource* left, ID3D12Resource* right,
                D3D12_RESOURCE_STATES state, bool scene, uint64_t gameFrame, float scopeHorizontalTangent) {
        if (!frameOpen_) return false;
        times_.game = elapsedMs(handedOff_);
        if (!left || (scene && (!right || left == right || (pairs_ && gameFrame <= lastSceneFrame_)))) {
            cancel();
            return false;
        }
        auto desc = left->GetDesc();
        // During a transition, a temporary render target must not tear down a
        // healthy session or reuse a swapchain merely because its size matches.
        if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1 ||
            desc.DepthOrArraySize != 1 || !desc.Width || !desc.Height ||
            desc.Width > INT_MAX || desc.Height > INT_MAX || sampleView(desc.Format) == DXGI_FORMAT_UNKNOWN) {
            if (!rejectedSource_) VrLog("Skipping unsupported presentation target %llux%u format=%d samples=%u layers=%u",
                desc.Width, desc.Height, int(desc.Format), desc.SampleDesc.Count, unsigned(desc.DepthOrArraySize));
            rejectedSource_ = true;
            cancel();
            return false;
        }
        rejectedSource_ = false;
        if (scene) {
            auto other = right->GetDesc();
            if (desc.Format != other.Format || desc.Width != other.Width || desc.Height != other.Height ||
                desc.SampleDesc.Count != other.SampleDesc.Count || desc.DepthOrArraySize != other.DepthOrArraySize ||
                desc.Dimension != other.Dimension) {
                cancel();
                return false;
            }
        }
        ensureChains(desc);
        ID3D12Resource* targets[]{acquireEye(0), nullptr};
        if (scene && targets[0]) targets[1] = acquireEye(1);
        if (!targets[0] || (scene && !targets[1])) {
            cancel();
            return false;
        }
        auto& audit = (scene || capture_.scheduled()) ? capture_ : panelCapture_;
        const bool captured = copyFrame(left, right, state, scene, targets, audit, gameFrame, scopeHorizontalTangent);
        if (scene) lastSceneFrame_ = gameFrame;
        endFrame(true, scene ? -1 : 0);
        if (traceLayers_ && lastLayer_ != int(scene)) {
            VrLog("XR layer changed: %s, guest frame=%llu, complete pairs=%llu, quads=%llu",
                  scene ? "projection" : "quad", gameFrame, pairs_, panels_);
            lastLayer_ = int(scene);
        }
        if (captured) {
            waitForCopies(serial_);
            audit.receive(0);
            if (audit.active()) {
                if (scene) {
                    audit.receive(1);
                    if (audit.active()) audit.finish(pairs_, gameFrame, predicted_, views_, {cameraEye(0), cameraEye(1)},scopeHorizontalTangent);
                } else {
                    audit.finishPanel(panels_, gameFrame);
                }
            }
        }
        return true;
    }
};

// Explicit lifetime: OpenXR/D3D must not be torn down under the DLL loader lock.
Presenter* presenter{};
std::mutex presenterMutex;
ULONGLONG retryAt{};
// Read this opt-in test once per process. The remaining count is independent of
// individual XR sessions, so a session recreated here cannot restart itself again.
uint64_t testRestartCount() {
    char value[32]{};
    DWORD count=GetEnvironmentVariableA("COGBOX_VR_RESTART_AFTER_PAIRS",value,sizeof(value));
    if (!count) return 0;
    uint64_t parsed{};
    if (count < sizeof(value)) {
        const auto result=std::from_chars(value,value+count,parsed);
        if (result.ec==std::errc{} && result.ptr==value+count && parsed) {
            VrLog("XR test: one session restart after %llu complete scene pairs",parsed);
            return parsed;
        }
    }
    VrLog("Invalid COGBOX_VR_RESTART_AFTER_PAIRS; test restart disabled");
    return 0;
}
void resetAfterError(const std::exception& error) {
    VrLog("OpenXR: %s; retry in 5s", error.what());
    delete presenter;
    presenter = nullptr;
    retryAt = GetTickCount64() + 5000;
}
Presenter* presenterFor(ID3D12CommandQueue* queue) {
    if (!queue || GetTickCount64() < retryAt) return nullptr;
    if (presenter && !presenter->sameQueue(queue)) {
        delete presenter;
        presenter = nullptr;
    }
    if (!presenter) {
        auto fresh = std::make_unique<Presenter>();
        fresh->initialize(queue);
        presenter = fresh.release();
    }
    return presenter;
}
}

bool VrGetEyeRenderSize(ID3D12CommandQueue* queue, uint32_t& width, uint32_t& height) {
    std::lock_guard lock(presenterMutex);
    try {
        if (auto* current = presenterFor(queue)) {
            current->gameRenderSize(width,height);
            return true;
        }
        return false;
    } catch (const std::exception& error) {
        resetAfterError(error);
        return false;
    }
}
bool VrBeginFrame(ID3D12CommandQueue* queue, VrEye (&eyes)[2]) {
    std::lock_guard lock(presenterMutex);
    try {
        auto* current = presenterFor(queue);
        return current && current->begin(eyes);
    } catch (const std::exception& error) {
        resetAfterError(error);
        return false;
    }
}

bool VrSubmitFrame(ID3D12Resource* left, ID3D12Resource* right,
                   D3D12_RESOURCE_STATES sourceState, bool scene, uint64_t gameFrameId, float scopeHorizontalTangent) {
    std::lock_guard lock(presenterMutex);
    try {
        if (!presenter || !presenter->submit(left,right,sourceState,scene,gameFrameId,scopeHorizontalTangent)) return false;
        static uint64_t untilTestRestart = testRestartCount();
        if (scene && untilTestRestart && --untilTestRestart == 0) {
            VrLog("XR test: ending session after submitted guest frame %llu; next frame starts a fresh session",
                  gameFrameId);
            delete presenter;
            presenter = nullptr;
        }
        return true;
    }
    catch (const std::exception& error) { resetAfterError(error); return false; }
}

void VrCancelFrame() {
    std::lock_guard lock(presenterMutex);
    try { if (presenter) presenter->cancel(); }
    catch (const std::exception& error) { resetAfterError(error); }
}
void VrShutdown() {
    std::lock_guard lock(presenterMutex);
    delete presenter;
    presenter = nullptr;
    retryAt = 0;
}
