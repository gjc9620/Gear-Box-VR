#pragma once

using Wall = std::chrono::steady_clock;
inline double elapsedMs(Wall::time_point start, Wall::time_point end = Wall::now()) {
    return std::chrono::duration<double, std::milli>(end-start).count();
}
struct TimingSample {
    double interval{}, outside{}, waitFrame{}, waitCall{}, beginFrame{}, locate{}, game{}, allocator{}, acquire{}, waitImage{};
    double commands{}, queueSubmit{}, release{}, endFrame{}, predictedStep{}, predictedPeriod{};
};
class FrameTiming {
    std::vector<TimingSample> samples_;
    std::vector<double> gpuCopies_, gpuBacklogs_;
    Wall::time_point window_ = Wall::now();
    unsigned empty_{}, panels_{};
    static std::pair<double,double> percentiles(std::vector<double>& v) {
        if (v.empty()) return {-1,-1};
        std::sort(v.begin(),v.end());
        return {v[(v.size()-1)/2],v[(95*v.size()+99)/100-1]};
    }
public:
    void gpu(double copy, double backlog) {
        gpuCopies_.push_back(copy);
        if (backlog >= 0) gpuBacklogs_.push_back(backlog);
    }
    void collect(const TimingSample& sample, bool scene, bool panel) {
        if (scene) samples_.push_back(sample);
        else if (panel) ++panels_;
        else ++empty_;
        const auto now = Wall::now();
        if (elapsedMs(window_,now) < 5000) return;
        if (!samples_.empty()) {
            struct Field { const char* name; double TimingSample::*value; };
            constexpr Field fields[]{
                {"interval",&TimingSample::interval},{"outside",&TimingSample::outside},
                {"waitFrame",&TimingSample::waitFrame},{"waitCall",&TimingSample::waitCall},{"beginFrame",&TimingSample::beginFrame},
                {"locate",&TimingSample::locate},{"guest",&TimingSample::game},
                {"allocator",&TimingSample::allocator},{"acquire",&TimingSample::acquire},{"waitImage",&TimingSample::waitImage},
                {"record",&TimingSample::commands},{"queueSubmit",&TimingSample::queueSubmit},{"release",&TimingSample::release},
                {"endFrame",&TimingSample::endFrame},{"predictedStep",&TimingSample::predictedStep},
                {"predictedPeriod",&TimingSample::predictedPeriod}
            };
            std::vector<double> values;
            values.reserve(samples_.size());
            std::string line;
            for (const auto& field : fields) {
                values.clear();
                for (auto& row : samples_) values.push_back(row.*field.value);
                const auto [median,p95] = percentiles(values);
                char text[80]{};
                snprintf(text,sizeof(text)," %s=%.2f/%.2f",field.name,median,p95);
                line += text;
            }
            const auto [copy50,copy95] = percentiles(gpuCopies_);
            const auto [backlog50,backlog95] = percentiles(gpuBacklogs_);
            VrLog("XR ms p50/p95 scene=%zu quad=%u empty=%u%s gpuCopy=%.2f/%.2f queueBacklog=%.2f/%.2f",
                  samples_.size(),panels_,empty_,line.c_str(),copy50,copy95,backlog50,backlog95);
        }
        samples_.clear(); gpuCopies_.clear(); gpuBacklogs_.clear();
        empty_=panels_=0; window_=now;
    }
};

// GPU results are read only when an existing slot fence has already completed.
// Clock calibration maps the first GPU timestamp to the CPU's submit timestamp.
class CopyTiming {
    ComPtr<ID3D12QueryHeap> queries_;
    ComPtr<ID3D12Resource> results_;
    UINT64 gpuHz_{}, gpuOrigin_{}, qpcOrigin_{}, cpuHz_{};
    std::array<UINT64,3> submitted_{};
    std::array<bool,3> scene_{};
public:
    void init(ID3D12Device* d,ID3D12CommandQueue* q) {
        D3D12_QUERY_HEAP_DESC heap{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,6,0};
        LARGE_INTEGER hz{};
        QueryPerformanceFrequency(&hz); cpuHz_=hz.QuadPart;
        if (FAILED(q->GetTimestampFrequency(&gpuHz_)) || !gpuHz_ ||
            FAILED(d->CreateQueryHeap(&heap,IID_PPV_ARGS(&queries_)))) return;
        if (FAILED(q->GetClockCalibration(&gpuOrigin_,&qpcOrigin_))) qpcOrigin_=0;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=6*sizeof(UINT64); buffer.Height=1;
        buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES props{};
        props.Type=D3D12_HEAP_TYPE_READBACK; props.CreationNodeMask=props.VisibleNodeMask=1;
        if (FAILED(d->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr,IID_PPV_ARGS(&results_)))) queries_.Reset();
    }
    void mark(ID3D12GraphicsCommandList* list, UINT slot, bool end) {
        if (!queries_) return;
        list->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,slot*2+unsigned(end));
        if (end) list->ResolveQueryData(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,slot*2,2,results_.Get(),slot*16);
    }
    void submitted(UINT slot,bool scene) {
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        submitted_[slot]=qpc.QuadPart; scene_[slot]=scene;
    }
    void collect(UINT slot, FrameTiming& timing) {
        if (!queries_ || !scene_[slot]) return;
        D3D12_RANGE range{slot*16u,slot*16u+16u};
        void* base{};
        if (FAILED(results_->Map(0,&range,&base))) return;
        auto time=static_cast<const UINT64*>(base)+slot*2;
        const double copy=1000.0*(double(time[1])-double(time[0]))/double(gpuHz_);
        const double backlog=qpcOrigin_ ?
            1000.0*((double(time[0])-double(gpuOrigin_))/double(gpuHz_) -
                    (double(submitted_[slot])-double(qpcOrigin_))/double(cpuHz_)) : -1;
        D3D12_RANGE none{0,0}; results_->Unmap(0,&none);
        if (copy>=0) timing.gpu(copy,backlog);
        scene_[slot]=false;
    }
};
