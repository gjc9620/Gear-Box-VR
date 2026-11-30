#pragma once
#include <openxr/openxr.h>

// An image wait may time out across display frames. OpenXR's next wait
// targets the same outstanding acquisition until it succeeds.
struct XrImageLease {
    uint32_t index{};
    bool acquired{}, writable{};
    template<class Acquire, class Wait>
    XrResult prepare(Acquire acquire, Wait wait) {
        if (!acquired) {
            const auto result = acquire(&index);
            if (result != XR_SUCCESS) return result;
            acquired = true;
        }
        if (writable) return XR_SUCCESS;
        const auto result = wait();
        writable = result == XR_SUCCESS;
        return result;
    }
};
