#pragma once
#include "vr.hpp"
#include <xenos/renderer/gpu.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace cogboxvr {
namespace gpu = xenos::renderer::gpu;

// First eight bytes of the DXBC container checksum, in their on-disk order.
// These shaders are the stock 0.6.9 D3D12 translations. The two PS variants
// differ only in whether the guest alpha test runs. Other materials, including
// both titles' damage effects and Gears 3 scope post-processing, stay native.
inline uint64_t HudShaderId(const void* code, size_t bytes) {
    if (bytes < 32 || !code || std::memcmp(code, "DXBC", 4)) return 0;
    const auto* data = static_cast<const uint8_t*>(code);
    uint64_t id{};
    for (size_t i = 4; i < 12; ++i) id = (id << 8) | data[i];
    return id;
}

enum class CanvasInput : uint8_t { None, Unrestricted, Gears2Canvas, Gears3MenuColor, Letterbox, GlyphPage, SquareBC1, HighlightBC3, SquareBC3, SmallSquareBC3, Gears3TacCom, ActiveRounds };

inline CanvasInput HudPipelineInput(const gpu::GraphicsPipelineDesc& desc, uint64_t vs, uint64_t ps,bool gears3=false) {
    const auto& blend = desc.color_blend[0];
    if (desc.color_count != 1 || desc.samples != 1 || !desc.color_write_masks[0] ||
        desc.color_formats[0] != gpu::Format::kR8G8B8A8Unorm || desc.depth_enable || desc.stencil_enable ||
        !blend.enable || blend.op != gpu::BlendOp::kAdd) return CanvasInput::None;
    // Destination-color modulation includes the full-screen G3 pause dimmer.
    if (blend.src != gpu::BlendFactor::kSrcAlpha || blend.dst != gpu::BlendFactor::kInvSrcAlpha)
        return CanvasInput::None;
    // G3 and Judgment use 2E88B37100D9D0CE / 3A795B52038F5F99 for the active rounds.
    if (vs==0x3a48a5d20ac178a6 && (ps==0x7b021a55472f3d73 || ps==0xc1a36c6705deebed))
        return CanvasInput::ActiveRounds;
    if (vs==0x64e91a614738df85 && (ps==0x111039410cf5fc83 || ps==0xd37190861555230e))
        return CanvasInput::ActiveRounds;
    // Hanover Tac-Com draws use 2E88B37100D9D0CE / FAD505D53CAE6488.
    if (gears3 && vs==0x3a48a5d20ac178a6 && (ps==0xc5a3deaf40ef1164 || ps==0x3860f89a593862f1))
        return CanvasInput::Gears3TacCom;
    if (vs == 0xf64e37ff1ec8b042 && (ps == 0xdddf68198aef82e2 || ps == 0x258c2eb0ed4dd7c9))
        return CanvasInput::Gears2Canvas; // G2 basic Canvas A9AC71DCCCEAEBE4
    if (vs == 0x64e91a614738df85) {
        // TU6 pause: E775468CA654846D + 3F3410143BA49FE9 / 32480BA12768C543.
        if (ps == 0x83dbb2d2a0ee4661 || ps == 0x0caa2f86668e1c7b) return CanvasInput::SquareBC1;
        if (ps == 0xb0c7efd62560e850 || ps == 0x94ee1e63286362b6) return CanvasInput::HighlightBC3;
    }
    if (vs == 0x2353936a9bc318b7) {
        if (ps == 0x79773b85ec76cd26 || ps == 0xb1d2ef7d90f96787)
            return CanvasInput::Unrestricted; // G3 basic Canvas 56B153DABC9D68B3
        // Weapon names and damage share 7FA8DF4F5A89A67E; only a single-channel
        // font page with the captured glyph swizzle is transformed.
        if (ps == 0x090f8c2133c2977d || ps == 0x892285862096dae1) return CanvasInput::GlyphPage;
    }
    // G3 menu color, atlas, text and button draws seen over gameplay.
    if (vs == 0xe94ca7def9e09503 && (ps == 0xd3b25799c9992534 || ps == 0xb58c28c842bb1f39))
        return CanvasInput::Gears3MenuColor;
    if (vs == 0x51b0fc3cb4c455a2 && (ps == 0xb9e687e9c5617e63 || ps == 0x4040ed9e474e453e))
        return CanvasInput::Unrestricted;
    if (vs == 0xf6950281b2176c2e) {
        if (ps == 0x3db1831950b23e45 || ps == 0x56a0df91e2c55250) return CanvasInput::GlyphPage;
        if (ps == 0xb08e36616b4fc9ce) return CanvasInput::SquareBC3;
    }
    return CanvasInput::None;
}

inline CanvasInput HudTexture(const gpu::TextureDesc& d) {
    if (d.dimension==gpu::TextureDimension::k2D && d.depth_or_layers==1 &&
        d.format==gpu::Format::kBC1 && d.width==128 && d.height==128) return CanvasInput::Gears3TacCom;
    if (d.dimension != gpu::TextureDimension::k2D || d.mips != 1 || d.depth_or_layers != 1) return CanvasInput::None;
    if (d.format == gpu::Format::kR8Unorm && d.width == d.height && d.width >= 128)
        return CanvasInput::GlyphPage;
    if (d.format == gpu::Format::kBC1 && d.width == 512 && d.height == 512) return CanvasInput::SquareBC1;
    if (d.format == gpu::Format::kBC3) {
        if (d.width == 2048 && d.height == 256) return CanvasInput::Letterbox;
        if (d.width == 512 && d.height == 32) return CanvasInput::HighlightBC3;
        if (d.width == 128 && d.height == 128) return CanvasInput::SmallSquareBC3;
        if (d.width == d.height && (d.width == 256 || d.width == 512)) return CanvasInput::SquareBC3;
    }
    return CanvasInput::None;
}

inline bool HudDraw(CanvasInput material, CanvasInput texture, uint32_t elements, bool firstMenuColor = false) {
    if (material==CanvasInput::Gears3TacCom) return material==texture && (elements==4 || elements==6);
    if (material == CanvasInput::Gears2Canvas) {
        // Frame 1150: the full-width top and bottom bands are submitted together
        // as two quads, with a single-mip 2048x256 BC3 strip.
        return !(texture == CanvasInput::Letterbox && elements == 12);
    }
    if (material == CanvasInput::Gears3MenuColor) {
        // TU6 pause frame 1300 draw 913: the first batch is the untextured
        // full-screen dimmer. The rest of the menu uses the same color shader.
        return !(firstMenuColor && elements == 30);
    }
    return material != CanvasInput::None && (material == CanvasInput::Unrestricted || material == texture);
}

// Perfect reload emits a separate quad over the newly loaded rounds. Its
// material animates the atlas in the pixel shader. Only reproject the quad.
inline bool ActiveRoundsDraw(const gpu::TextureDesc& texture,uint32_t elements) {
    return (elements==4 || elements==6) && texture.dimension==gpu::TextureDimension::k2D &&
           texture.depth_or_layers==1 && texture.format==gpu::Format::kBC3 &&
           texture.width==512 && texture.height==512;
}

// The game emits each Tac-Com beacon, then the Canvas glyphs for its name.
// The separate objective banner starts with regular textured Canvas art,
// which ends the preceding beacon's name.
inline bool TacComDirectionDraw(bool preceding,CanvasInput material,CanvasInput texture,uint32_t elements,bool nameProgram) {
    if (material==CanvasInput::Gears3TacCom) return HudDraw(material,texture,elements);
    return preceding && nameProgram && material==CanvasInput::GlyphPage && texture==CanvasInput::GlyphPage;
}

inline bool IsGlyphView(const gpu::TextureView& view) {
    return view.dimension == gpu::ViewDimension::k2D && view.components[0]==0 && view.components[1]==0 &&
           view.components[2]==0 && view.components[3]==5;
}

struct HudRaster {
    gpu::Viewport viewport;
    gpu::Rect scissor;
};

// The game draws its native weapon reticle on the game-camera forward ray.
// Project that direction into this predicted eye without assuming a hit depth.
// The compositor will apply the normal eye crop when using a fixed FOV.
inline HudRaster AimHudRaster(const VrEye& eye, const gpu::Viewport& original, const gpu::Rect& clip, float scale) {
    const auto& q = eye.pose.orientation;
    const float forward = 1.f-2.f*(q.x*q.x+q.y*q.y);
    const float right = 2.f*(q.w*q.y-q.x*q.z);
    const float up = -2.f*(q.y*q.z+q.w*q.x);
    const auto& f = eye.fov;
    const float l = std::tan(f.angleLeft), r = std::tan(f.angleRight);
    const float t = std::tan(f.angleUp), b = std::tan(f.angleDown);
    if (!(forward > 0.f && r > l && t > b)) return {original,{}};
    const float u = (right/forward-l)/(r-l);
    const float v = (t-up/forward)/(t-b);
    // At large head turns the plane can leave one or both eyes completely.
    if (!(u+scale*.5f > 0 && u-scale*.5f < 1 && v+scale*.5f > 0 && v-scale*.5f < 1)) return {original,{}};
    auto vp = original;
    vp.width *= scale;
    vp.height *= scale;
    vp.x += (u-scale*.5f)*original.width;
    vp.y += (v-scale*.5f)*original.height;
    // Transform clipping with the HUD, then intersect with the native view.
    const auto xc = [&](float x) { return std::clamp(vp.x+(x-original.x)*scale,original.x,original.x+original.width); };
    const auto yc = [&](float y) { return std::clamp(vp.y+(y-original.y)*scale,original.y,original.y+original.height); };
    return {vp,{int(std::floor(xc(float(clip.x0)))),int(std::floor(yc(float(clip.y0)))),
                int(std::ceil(xc(float(clip.x1)))),int(std::ceil(yc(float(clip.y1))))}};
}
}
