#pragma once
#include "xenos/renderer/gpu.h"

std::unique_ptr<xenos::renderer::gpu::Backend> MakeStereoBackend(
    std::unique_ptr<xenos::renderer::gpu::Backend> left,
    std::unique_ptr<xenos::renderer::gpu::Backend> right, bool gears3=false);
