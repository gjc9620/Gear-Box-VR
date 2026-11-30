#include "vr.hpp"
#include <wrl/client.h>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <stdexcept>

using Microsoft::WRL::ComPtr;

void VrLog(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::puts("");
    std::fflush(stdout);
}

static void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw std::runtime_error(operation);
}

class TestFrame {
    ComPtr<ID3D12Resource> image_[2];
    ComPtr<ID3D12DescriptorHeap> views_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    ComPtr<ID3D12GraphicsCommandList> list_;
public:
    TestFrame(ID3D12Device* device, ID3D12CommandQueue* queue, UINT width, UINT height,
              DXGI_FORMAT format = DXGI_FORMAT_R10G10B10A2_UNORM) {
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};
        descriptors.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        descriptors.NumDescriptors = 2;
        check(device->CreateDescriptorHeap(&descriptors, IID_PPV_ARGS(&views_)), "create RTV heap");
        auto rtv = views_->GetCPUDescriptorHandleForHeapStart();
        check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator_)), "allocator");
        check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.Get(), nullptr,
                                        IID_PPV_ARGS(&list_)), "command list");
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Format = format;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        desc.Width = width;
        desc.Height = height;
        desc.SampleDesc.Count = desc.DepthOrArraySize = desc.MipLevels = 1;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        for (unsigned i=0; i<2; ++i) {
            check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                  D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&image_[i])), "create test image");
            device->CreateRenderTargetView(image_[i].Get(), nullptr, rtv);
            float color[4] = {i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, .1f, 1.f};
            list_->ClearRenderTargetView(rtv, color, 0, nullptr);
            // Edges reveal cropping or incorrect texel coordinates when the
            // recommended eye aspect ratio differs from the guest image.
            const LONG w = LONG(width), h = LONG(height), dx = w/6, dy = h/6;
            const D3D12_RECT corners[] = {{0,0,dx,dy},{w-dx,0,w,dy},
                                          {0,h-dy,dx,h},{w-dx,h-dy,w,h}};
            const float labels[4][4] = {{0,0,1,1},{1,1,0,1},{1,0,1,1},{0,1,1,1}};
            for (int corner=0; corner<4; ++corner)
                list_->ClearRenderTargetView(rtv, labels[corner], 1, &corners[corner]);
            rtv.ptr += device->GetDescriptorHandleIncrementSize(descriptors.Type);
        }
        check(list_->Close(), "close");
        ID3D12CommandList* lists[] = {list_.Get()};
        queue->ExecuteCommandLists(1, lists);
        // The fixture can release its RTV heap and commands after the clear finishes.
        ComPtr<ID3D12Fence> fence;
        check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fixture fence");
        check(queue->Signal(fence.Get(), 1), "signal fixture fence");
        check(fence->SetEventOnCompletion(1, nullptr), "complete fixture clear");
    }
    ID3D12Resource* eye(unsigned i) const { return image_[i].Get(); }
};

int main() {
    try {
        ComPtr<ID3D12Device> device;
        check(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "create device");
        ComPtr<ID3D12CommandQueue> queue;
        D3D12_COMMAND_QUEUE_DESC desc{};
        check(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "create queue");
        uint64_t frame = 0;
        auto begin = [&] {
            VrEye eyes[2]{};
            auto deadline = GetTickCount64() + 15000;
            while (!VrBeginFrame(queue.Get(), eyes)) {
                if (GetTickCount64() >= deadline) throw std::runtime_error("waiting for active XR session");
                Sleep(5);
            }
            ++frame;
        };
        for (unsigned stage = 0; stage < 5; ++stage) {
            const bool scene = stage % 2 == 0;
            const auto width = scene ? 3840u : (stage == 1 ? 1280u : 640u);
            const auto height = scene ? 2160u : (stage == 1 ? 720u : 360u);
            TestFrame source(device.Get(), queue.Get(), width, height);
            for (unsigned i=0; i<3; ++i) {
                begin();
                if (!VrSubmitFrame(source.eye(0), scene ? source.eye(1) : nullptr,
                                   D3D12_RESOURCE_STATE_RENDER_TARGET, scene, frame))
                    throw std::runtime_error("expected frame submission failed");
            }
            begin();
            if (VrSubmitFrame(source.eye(0), nullptr, D3D12_RESOURCE_STATE_RENDER_TARGET, true, frame))
                throw std::runtime_error("missing right eye accepted as scene");
            begin();
            VrCancelFrame();
            if (stage == 1) {
                TestFrame temporary(device.Get(), queue.Get(), width, height, DXGI_FORMAT_R8_UNORM);
                begin();
                if (VrSubmitFrame(temporary.eye(0), nullptr, D3D12_RESOURCE_STATE_RENDER_TARGET, false, frame))
                    throw std::runtime_error("unsupported temporary surface accepted");
            }
            VrLog("stage %u passed, %ux%u, last guest frame %llu", stage, width, height, frame);
        }
        VrShutdown();
        return 0;
    } catch (const std::exception& e) {
        VrLog("probe failed: %s", e.what());
        VrShutdown();
        return 1;
    }
}
