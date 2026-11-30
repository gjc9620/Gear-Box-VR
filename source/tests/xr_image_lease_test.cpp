#include "xr_image_lease.hpp"
#include <cstdio>

int main() {
    XrImageLease left, right;
    unsigned acquisitions = 0, waits = 0;
    auto acquire = [&](uint32_t* index) { *index = ++acquisitions; return XR_SUCCESS; };
    auto ready = [&] { ++waits; return XR_SUCCESS; };
    auto timedOut = [&] { ++waits; return XR_TIMEOUT_EXPIRED; };
    if (left.prepare(acquire, ready) != XR_SUCCESS ||
        right.prepare(acquire, timedOut) != XR_TIMEOUT_EXPIRED || right.writable) return 1;
    if (left.prepare(acquire, ready) != XR_SUCCESS ||
        right.prepare(acquire, timedOut) != XR_TIMEOUT_EXPIRED ||
        right.prepare(acquire, ready) != XR_SUCCESS) return 2;
    if (left.index != 1 || right.index != 2 || acquisitions != 2 || waits != 4) return 3;
    right = {};  // Corresponds to a successful release or a newly created chain.
    if (right.prepare(acquire, ready) != XR_SUCCESS || right.index != 3) return 4;
    left = {};
    auto lost = [](uint32_t*) { return XR_ERROR_SESSION_LOST; };
    if (left.prepare(lost, ready) != XR_ERROR_SESSION_LOST || left.acquired) return 5;
    std::puts("two waits timed out on the right; both eyes then ready with original indices");
}
