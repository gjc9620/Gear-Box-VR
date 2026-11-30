// Applied after the upstream tiled-address and endian helpers. One invocation
// owns the nine host samples resolved for one Xbox texel at scale 3.
[numthreads(8, 8, 1)]
void main(uint3 guest : SV_DispatchThreadID) {
    if (guest.x >= c1.x || guest.y >= c1.y) return;
    uint2 origin = c0.zw + guest.xy;
    int offset = XeTiledOffset2D(int(origin.x), int(origin.y), c0.y, c1.z);
    if (offset < 0) return;
    uint address = c0.x + uint(offset);
    if (address < c2.y || address - c2.y >= 0x2000000u) return;
    uint words = c1.z == 3u ? 2u : 1u;
    uint first = ((address - c2.y) * 9u) >> 2u;
    [unroll] for (uint y = 0; y < 3u; ++y) {
        [unroll] for (uint x = 0; x < 3u; ++x) {
            uint2 pixel = origin * 3u + uint2(x, y);
            uint i = first + (3u*y + x)*words;
            uint v = xe_words.Load(int3(pixel.x*words, pixel.y, 0));
            xe_chunk[uint2(i % 16384u, i / 16384u)] = XeSwapWord(v, c1.w);
            if (words == 2u) {
                ++i;
                v = xe_words.Load(int3(pixel.x*words + 1u, pixel.y, 0));
                xe_chunk[uint2(i % 16384u, i / 16384u)] = XeSwapWord(v, c1.w);
            }
        }
    }
}
