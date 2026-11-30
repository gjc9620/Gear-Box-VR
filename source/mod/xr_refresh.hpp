// Included in the XR presenter's private namespace.
bool hasRefreshExtension() {
    uint32_t count{};
    if (xrEnumerateInstanceExtensionProperties(nullptr,0,&count,nullptr) != XR_SUCCESS || !count)
        return false;
    std::vector<XrExtensionProperties> properties(count,{XR_TYPE_EXTENSION_PROPERTIES});
    if (xrEnumerateInstanceExtensionProperties(nullptr,count,&count,properties.data()) != XR_SUCCESS)
        return false;
    return std::any_of(properties.begin(),properties.end(),[](const XrExtensionProperties& property) {
        return std::strcmp(property.extensionName,XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME) == 0;
    });
}

class DisplayRefresh {
    PFN_xrEnumerateDisplayRefreshRatesFB enumerate_{};
    PFN_xrGetDisplayRefreshRateFB get_{};
    PFN_xrRequestDisplayRefreshRateFB request_{};
    bool checked_{};
    bool periodReported_{};

public:
    void bind(XrInstance instance) {
        xrGetInstanceProcAddr(instance,"xrEnumerateDisplayRefreshRatesFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&enumerate_));
        xrGetInstanceProcAddr(instance,"xrGetDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&get_));
        xrGetInstanceProcAddr(instance,"xrRequestDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&request_));
        if (!enumerate_ || !get_ || !request_)
            VrLog("OpenXR optional display refresh functions unavailable");
    }
    void begin(XrSession session) {
        if (checked_ || !enumerate_ || !get_ || !request_) return;
        checked_ = true;
        float current{};
        const auto query = get_(session,&current);
        if (query != XR_SUCCESS || !std::isfinite(current) || current <= 0.f) {
            VrLog("OpenXR current display refresh unavailable (XR=%d)",int(query));
            return;
        }
        VrLog("OpenXR current display refresh %.2f Hz",current);
        char option[8]{};
        if (GetEnvironmentVariableA("COGBOX_VR_REQUEST_120HZ",option,sizeof(option)) == 1 && option[0] == '0') {
            VrLog("OpenXR keeping headset preference (COGBOX_VR_REQUEST_120HZ=0)");
            return;
        }
        constexpr float target = 120.f;
        constexpr float tolerance = 0.1f;
        if (current >= target - tolerance) return;
        uint32_t count{};
        auto result = enumerate_(session,0,&count,nullptr);
        if (result != XR_SUCCESS || !count) {
            VrLog("OpenXR session has no enumerated refresh rates (XR=%d)",int(result));
            return;
        }
        std::vector<float> rates(count);
        result = enumerate_(session,count,&count,rates.data());
        if (result != XR_SUCCESS) {
            VrLog("OpenXR refresh enumeration failed (XR=%d)",int(result));
            return;
        }
        for (float rate : rates) {
            if (std::abs(rate-target) <= tolerance) {
                result = request_(session,rate);
                VrLog("OpenXR session display refresh requested %.2f Hz (XR=%d)",rate,int(result));
                return;
            }
        }
        VrLog("OpenXR 120 Hz unavailable on this session (maximum %.2f Hz)",rates.back());
    }
    void reportPeriod(XrDuration period) {
        if (periodReported_ || period <= 0) return;
        periodReported_ = true;
        VrLog("OpenXR initial predicted display period %.3f ms (%.2f Hz)",
              double(period)/1e6,1e9/double(period));
    }
};
