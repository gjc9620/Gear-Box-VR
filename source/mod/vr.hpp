#pragma once
#include <windows.h>
#include <d3d12.h>
#include <openxr/openxr.h>
#include <cstdint>

// Eye transform in the seated player's recentered OpenXR coordinate system (metres).
struct VrEye {
    XrPosef pose;
    XrFovf fov;
    float forwardMeters{};
};

// Initialize or reuse the presenter's session without opening a display frame.
// Returns the maximum scaled width and height across the recommended eye views.
bool VrGetEyeRenderSize(ID3D12CommandQueue* queue, uint32_t& width, uint32_t& height);

// Call before recording a single guest frame on queue. Both eye transforms
// come from the same predicted display time. Beginning again cancels a skipped frame.
bool VrBeginFrame(ID3D12CommandQueue* queue, VrEye (&eyes)[2]);
// Both resolved and queue-ordered eye textures must belong to gameFrameId.
// A menu uses left as a quad. Null left cancels the open frame.
bool VrSubmitFrame(ID3D12Resource* left, ID3D12Resource* right,
                   D3D12_RESOURCE_STATES sourceState, bool scene, uint64_t gameFrameId, float scopeHorizontalTangent = 0.f);
void VrCancelFrame();
void VrShutdown();
void VrLog(const char* format, ...);
