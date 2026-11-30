#pragma once
#include "xenos/renderer/gpu.h"

std::unique_ptr<xenos::renderer::gpu::Backend> WithDualOutputResolve(
    std::unique_ptr<xenos::renderer::gpu::Backend> underlying);
