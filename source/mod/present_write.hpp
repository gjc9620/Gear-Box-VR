#pragma once
#include "xenos/renderer/gpu.h"

namespace cogboxvr {
// COGBox 0.6.9 RequestDisplay writes the presenter's texture at u0 for the
// standalone unpack pass and at u1 for its folded final postprocess.
inline unsigned presenterUav(const xenos::renderer::gpu::ComputeBindings& b,
                             xenos::renderer::gpu::TextureHandle imported) {
    if (!imported || b.uav_mips_texture || b.uav_mip_count) return 0;
    if (b.uav_texture==imported && b.uav_mip==0 && !b.guest_u0 && !b.scratch_u0) return 1;
    return b.uav2_texture==imported ? 2u : 0u;
}
}
