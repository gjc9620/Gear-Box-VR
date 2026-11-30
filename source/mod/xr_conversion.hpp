// An SDR desktop backbuffer already contains transfer-encoded display values.
// Direct copy to an sRGB XR image preserves them. For another channel layout
// or a linear XR image, sample an sRGB view and render linear shader output.
#pragma once
#include <d3dcompiler.h>

class EyeConversion {
    ComPtr<ID3D12Resource> sampled_;
    ComPtr<ID3D12DescriptorHeap> srv_, rtv_;
    ComPtr<ID3D12RootSignature> root_;
    ComPtr<ID3D12PipelineState> pipeline_, opticalPipeline_;
    D3D12_SHADER_RESOURCE_VIEW_DESC view_{};
    UINT stride_{};
public:
    void init(ID3D12Device* device, uint32_t width, uint32_t height,
              DXGI_FORMAT sampleFormat, DXGI_FORMAT output, UINT frameSlots) {
        const char program[] = R"(
            struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; };
            Vertex vs(uint id : SV_VertexID) {
                Vertex v;
                v.position = float4(id == 2 ? 3 : -1, id == 1 ? -3 : 1, 0, 1);
                v.uv = float2(id == 2 ? 2 : 0, id == 1 ? 2 : 0);
                return v;
            }
            Texture2D<float4> source : register(t0);
            SamplerState linearClamp : register(s0);
            cbuffer Optical : register(b0) { float4 rowU, rowV, rowW; };
            float4 color(float2 uv) {
                float3 rgb = source.SampleLevel(linearClamp, uv, 0).rgb;
                #ifdef MANUAL_SDR_DECODE
                rgb = lerp(rgb / 12.92, pow((rgb + .055) / 1.055, 2.4), step(.04045, rgb));
                #endif
                return float4(rgb, 1);
            }
            float4 ps(Vertex v) : SV_Target { return color(v.uv); }
            float4 scope(Vertex v) : SV_Target {
                float3 uv1 = float3(v.uv,1);
                float w = dot(rowW.xyz,uv1);
                if (w <= 0) return float4(0,0,0,1);
                float2 uv = float2(dot(rowU.xyz,uv1),dot(rowV.xyz,uv1))/w;
                if (any(uv < 0) || any(uv > 1)) return float4(0,0,0,1);
                return color(uv);
            }
        )";
        auto compile = [&](const char* entry, const char* target) {
            ComPtr<ID3DBlob> bytecode, errors;
            const D3D_SHADER_MACRO decode[]{{"MANUAL_SDR_DECODE", "1"}, {nullptr,nullptr}};
            auto result = D3DCompile(program, sizeof(program)-1, nullptr,
                                     sampleFormat == DXGI_FORMAT_R10G10B10A2_UNORM && output != sampleFormat ? decode : nullptr, nullptr,
                                     entry, target, 0, 0, &bytecode, &errors);
            if (FAILED(result) && errors) VrLog("XR color shader: %s", (char*)errors->GetBufferPointer());
            dx(result, "compile XR color shader");
            return bytecode;
        };
        auto vs = compile("vs", "vs_5_0"), ps = compile("ps", "ps_5_0");
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER parameters[2]{};
        auto& parameter=parameters[0];
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable = {1, &range};
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].Constants = {0,0,12};
        D3D12_ROOT_SIGNATURE_DESC signature{2, parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> serialized;
        dx(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, nullptr),
           "serialize XR color signature");
        dx(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
                                       IID_PPV_ARGS(&root_)), "create XR color signature");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root_.Get();
        desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.SampleMask = UINT_MAX;
        desc.SampleDesc.Count = 1;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = output;
        dx(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline_)), "create XR color pipeline");

        auto optical = compile("scope", "ps_5_0");
        desc.PS = {optical->GetBufferPointer(), optical->GetBufferSize()};
        dx(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&opticalPipeline_)), "create XR optics pipeline");

        D3D12_RESOURCE_DESC texture{};
        texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width = width; texture.Height = height;
        texture.DepthOrArraySize = texture.MipLevels = 1; texture.SampleDesc.Count = 1;
        texture.Format = sampleFormat;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        dx(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &texture,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&sampled_)), "create XR color source");
        D3D12_DESCRIPTOR_HEAP_DESC descriptor{};
        descriptor.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.NumDescriptors = 1 + frameSlots*2;
        descriptor.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        dx(device->CreateDescriptorHeap(&descriptor, IID_PPV_ARGS(&srv_)), "create XR source descriptor");
        view_.Format = sampleFormat;
        view_.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view_.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view_.Texture2D.MipLevels = 1;
        stride_ = device->GetDescriptorHandleIncrementSize(descriptor.Type);
        device->CreateShaderResourceView(sampled_.Get(), &view_, srv_->GetCPUDescriptorHandleForHeapStart());
        descriptor.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        descriptor.NumDescriptors = 1;
        descriptor.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        dx(device->CreateDescriptorHeap(&descriptor, IID_PPV_ARGS(&rtv_)), "create XR eye descriptor");
    }
    void write(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* source,
               ID3D12Resource* dest, DXGI_FORMAT format, uint32_t width, uint32_t height,
               D3D12_RESOURCE_STATES sourceState, UINT eyeSlot, const OpticalMapping* optical) {
        // The guest unpacker's shader-readable R10 output can be sampled
        // directly; reserve a descriptor per eye and in-flight allocator.
        const auto desc = source->GetDesc();
        const bool direct = !(desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) &&
                            (desc.Format == view_.Format || desc.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS ||
                             desc.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS || desc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS);
        const auto readState = direct ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE;
        if (!(sourceState & readState)) transition(list,source,sourceState,readState);
        auto address = srv_->GetGPUDescriptorHandleForHeapStart();
        if (direct) {
            const UINT offset = (1+eyeSlot)*stride_;
            auto descriptor = srv_->GetCPUDescriptorHandleForHeapStart();
            descriptor.ptr += offset;
            address.ptr += offset;
            device->CreateShaderResourceView(source,&view_,descriptor);
        } else {
            copyTexture(list, sampled_.Get(), source);
            transition(list,sampled_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format = format;
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        auto target = rtv_->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(dest, &view, target);
        list->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list->SetPipelineState(optical ? opticalPipeline_.Get() : pipeline_.Get());
        list->SetGraphicsRootSignature(root_.Get());
        if (optical) list->SetGraphicsRoot32BitConstants(1,12,optical->row,0);
        ID3D12DescriptorHeap* heaps[]{srv_.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootDescriptorTable(0, address);
        D3D12_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        D3D12_RECT rectangle{0, 0, LONG(width), LONG(height)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &rectangle);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);
        if (!direct)
            transition(list,sampled_.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        if (!(sourceState & readState)) transition(list,source,readState,sourceState);
    }
};
