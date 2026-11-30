#pragma once

// Optional audit of the actual two XR swapchain images. The caller arranges
// the readback after the final eye write and maps it after the normal GPU fence.
class EyeCapture {
    std::filesystem::path folder_;
    struct Readback {
        ComPtr<ID3D12Resource> buffer;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT64 bytes{};
    };
    std::array<Readback,2> eyes_{};
    std::array<std::vector<uint8_t>,2> pixels_;
    DXGI_FORMAT format_{};
    uint64_t requested_ = 1;
    std::filesystem::path seriesRoot_;
    std::vector<uint64_t> gameFrames_;
    size_t nextGameFrame_{};
    void advance() {
        folder_ = nextGameFrame_ < gameFrames_.size() ? seriesRoot_ : std::filesystem::path{};
    }
public:
    explicit EyeCapture(bool panel = false) {
        char value[32]{};
        DWORD count = GetEnvironmentVariableA(panel ? "COGBOX_VR_CAPTURE_AFTER_PANELS" :
                                               "COGBOX_VR_CAPTURE_AFTER_PAIRS", value, sizeof(value));
        if (panel && !count) return;
        const DWORD size = GetEnvironmentVariableW(L"COGBOX_VR_CAPTURE_DIR", nullptr, 0);
        if (!size) return;
        std::wstring path(size, L'\0');
        const DWORD used = GetEnvironmentVariableW(L"COGBOX_VR_CAPTURE_DIR", path.data(), size);
        if (!used || used >= size) return;
        path.resize(used);
        folder_ = std::filesystem::path(path) /
            (L"xr-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        if (!panel) {
            char list[2048]{};
            const auto length = GetEnvironmentVariableA("COGBOX_VR_CAPTURE_GAME_FRAMES",list,sizeof(list));
            if (length) {
                if (length < sizeof(list)) {
                    const char* cursor = list;
                    const char* end = list + length;
                    while (cursor < end) {
                        uint64_t frame{};
                        const auto [stop, error] = std::from_chars(cursor,end,frame);
                        if (error != std::errc{} || !frame || (stop != end && (*stop != ',' || stop+1 == end))) {
                            gameFrames_.clear();
                            break;
                        }
                        gameFrames_.push_back(frame);
                        cursor = stop == end ? end : stop+1;
                    }
                }
                if (gameFrames_.empty()) {
                    VrLog("Invalid COGBOX_VR_CAPTURE_GAME_FRAMES list; frame capture disabled");
                    folder_.clear();
                    return;
                }
                std::sort(gameFrames_.begin(),gameFrames_.end());
                gameFrames_.erase(std::unique(gameFrames_.begin(),gameFrames_.end()),gameFrames_.end());
                seriesRoot_ = folder_;
                VrLog("Capture requested at %zu guest frames",gameFrames_.size());
                return;
            }
        }
        if (panel) folder_ /= L"panel";
        if (count) {
            uint64_t parsed{};
            if (count < sizeof(value)) {
                const auto result = std::from_chars(value, value+count, parsed);
                if (result.ec != std::errc{} || result.ptr != value+count) parsed = 0;
            }
            if (parsed) requested_ = parsed;
            else VrLog("Invalid capture index; using frame 1");
        }
        VrLog("Capture requested for %s %llu", panel ? "presentation quad" : "complete scene pair", requested_);
    }
    bool active() const { return !folder_.empty(); }
    bool scheduled() const { return !seriesRoot_.empty(); }
    bool selected(uint64_t ordinal, uint64_t gameFrame) {
        if (!active()) return false;
        if (!scheduled()) return ordinal == requested_;
        if (nextGameFrame_ == gameFrames_.size() || gameFrames_[nextGameFrame_] > gameFrame) return false;
        while (nextGameFrame_ < gameFrames_.size() && gameFrames_[nextGameFrame_] <= gameFrame) ++nextGameFrame_;
        folder_ = seriesRoot_ / (L"frame-" + std::to_wstring(gameFrame));
        return true;
    }
    bool prepare(ID3D12Device* device, ID3D12Resource* const images[2], unsigned count, DXGI_FORMAT format) {
        std::error_code ec;
        std::filesystem::create_directories(folder_, ec);
        if (ec) { VrLog("Cannot create stereo capture directory: %d", ec.value()); folder_.clear(); return false; }
        format_ = format;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Height = 1;
        buffer.DepthOrArraySize = buffer.MipLevels = 1; buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        for (unsigned i = 0; i < count; ++i) {
            const auto desc = images[i]->GetDesc();
            auto& eye = eyes_[i];
            device->GetCopyableFootprints(&desc, 0, 1, 0, &eye.layout, nullptr, nullptr, &eye.bytes);
            buffer.Width = eye.bytes;
            HRESULT result = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(eye.buffer.ReleaseAndGetAddressOf()));
            if (FAILED(result)) { VrLog("Stereo capture buffer unavailable: %ld", result); folder_.clear(); return false; }
        }
        return true;
    }
    void record(ID3D12GraphicsCommandList* list, ID3D12Resource* image, unsigned eye) {
        transition(list, image, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION dest{},src{};
        dest.pResource = eyes_[eye].buffer.Get(); dest.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dest.PlacedFootprint = eyes_[eye].layout;
        src.pResource = image; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&dest, 0, 0, 0, &src, nullptr);
        transition(list, image, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    void receive(int eye) {
        auto& pixels = pixels_[eye];
        const auto& readback = eyes_[eye];
        const auto& footprint = readback.layout.Footprint;
        pixels.resize(size_t(footprint.Width) * footprint.Height * 3);
        const uint8_t* mapped{};
        D3D12_RANGE range{0, SIZE_T(readback.bytes)};
        void* pointer{};
        const auto result = readback.buffer->Map(0, &range, &pointer);
        if (FAILED(result)) { VrLog("Stereo capture mapping failed: %ld", result); folder_.clear(); return; }
        mapped = static_cast<const uint8_t*>(pointer) + readback.layout.Offset;
        const bool wide = format_ == DXGI_FORMAT_R16G16B16A16_FLOAT;
        const bool bgra = format_ == DXGI_FORMAT_B8G8R8A8_UNORM || format_ == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        const bool srgb = format_ == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format_ == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        auto encode = [](float linear) {
            linear = std::clamp(linear, 0.f, 1.f);
            return uint8_t(std::lround(255.f * (linear <= .0031308f ? 12.92f*linear :
                                                 1.055f*std::pow(linear,1.f/2.4f)-.055f)));
        };
        for (UINT y=0; y<footprint.Height; ++y) {
            const auto* row = mapped + size_t(y)*footprint.RowPitch;
            for (UINT x=0; x<footprint.Width; ++x) {
                const auto* src = row + x*(wide?8u:4u);
                for (UINT c=0; c<3; ++c) {
                    auto index = bgra ? 2-c : c;
                    float value = wide ? DirectX::PackedVector::XMConvertHalfToFloat(
                                                reinterpret_cast<const uint16_t*>(src)[index]) : src[index]/255.f;
                    pixels[(size_t(y)*footprint.Width+x)*3+c] = srgb ? src[index] : encode(value);
                }
            }
        }
        D3D12_RANGE written{0,0};
        readback.buffer->Unmap(0, &written);
    }
    void finishPanel(uint64_t panel, uint64_t gameFrame) {
        std::ofstream ppm(folder_ / "panel.ppm", std::ios::binary);
        const auto& size = eyes_[0].layout.Footprint;
        ppm << "P6\n" << size.Width << " " << size.Height << "\n255\n";
        ppm.write(reinterpret_cast<const char*>(pixels_[0].data()), pixels_[0].size());
        ppm.close();
        std::ofstream meta(folder_ / "panel.json");
        meta << "{\"presentation_quad\":" << panel << ",\"game_frame_id\":" << gameFrame
             << ",\"width\":" << size.Width << ",\"height\":" << size.Height << "}\n";
        meta.close();
        VrLog("Presentation quad capture %s for guest frame %llu", ppm && meta ? "saved" : "failed", gameFrame);
        advance();
        eyes_[0].buffer.Reset();
        std::vector<uint8_t>().swap(pixels_[0]);
    }
    void finish(uint64_t pair, uint64_t gameFrame, XrTime predicted, const std::array<XrView,2>& raw,
                const std::array<VrEye,2>& camera, float scopeHorizontalTangent = 0.f) {
        for (int i=0; i<2; ++i) {
            std::ofstream ppm(folder_ / (i ? "right.ppm" : "left.ppm"), std::ios::binary);
            const auto& size = eyes_[i].layout.Footprint;
            ppm << "P6\n" << size.Width << " " << size.Height << "\n255\n";
            ppm.write(reinterpret_cast<const char*>(pixels_[i].data()), pixels_[i].size());
            ppm.close();
            if (!ppm) { VrLog("Stereo capture write failed"); folder_.clear(); return; }
        }
        std::ofstream meta(folder_ / "pair.json");
        meta.imbue(std::locale::classic());
        meta << std::setprecision(9) << "{\n  \"scene_pair\": " << pair
             << ",\n  \"game_frame_id\": " << gameFrame
             << ",\n  \"predicted_display_time_ns\": " << predicted
             << ",\n  \"width\": " << eyes_[0].layout.Footprint.Width << ", \"height\": " << eyes_[0].layout.Footprint.Height
             << ", \"dxgi_format\": " << int(format_) << ",\n  \"eyes\": [\n";
        auto writePose = [&](const XrPosef& p) {
            const auto& t = p.position;
            const auto& q = p.orientation;
            meta << "{\"position_m_xyz\":[" << t.x << ',' << t.y << ',' << t.z
                 << "],\"orientation_xyzw\":[" << q.x << ',' << q.y << ',' << q.z << ',' << q.w << "]}";
        };
        for (unsigned i=0; i<2; ++i) {
            const auto& f = raw[i].fov;
            meta << "    {\"eye\":\"" << (i ? "right" : "left") << "\",\"game_frame_id\":" << gameFrame
                 << ",\"width\":" << eyes_[i].layout.Footprint.Width << ",\"height\":" << eyes_[i].layout.Footprint.Height
                 << ",\"openxr_local_pose\":";
            writePose(raw[i].pose);
            meta << ",\"recentered_camera_pose\":";
            writePose(camera[i].pose);
            if (scopeHorizontalTangent>0) {
                XrPosef source{{0,0,0,1},camera[i].pose.position};
                source.position.z+=camera[i].forwardMeters;
                meta << ",\"native_optic_source_pose\":";
                writePose(source);
                meta << ",\"native_optic_display_half_tangent_x\":" << scopeHorizontalTangent;
            }
            meta << ",\"fov_radians\":{\"left\":" << f.angleLeft << ",\"right\":" << f.angleRight
                 << ",\"up\":" << f.angleUp << ",\"down\":" << f.angleDown << "}}" << (i ? "\n" : ",\n");
        }
        meta << "  ]\n}\n";
        meta.close();
        if (!meta) VrLog("Stereo capture metadata write failed");
        VrLog("Captured complete scene pair %llu to %ls", pair, folder_.c_str());
        advance();
        for (auto& eye : eyes_) eye.buffer.Reset();
        for (auto& pixels : pixels_) std::vector<uint8_t>().swap(pixels);
    }
};
