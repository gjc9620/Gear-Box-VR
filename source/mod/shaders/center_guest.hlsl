
Texture2D<uint> xe_full : register(t0);
RWByteAddressBuffer xe_guest : register(u0);
RWTexture2D<uint> xe_linear : register(u1);
cbuffer C : register(b0) { uint4 c0; uint4 c1; };
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= c1.x || id.y >= c1.y) return;
  uint2 p = c0.zw + id.xy;
  uint word = xe_full.Load(int3(p * 3u + 1u, 0));
  xe_linear[p] = word;
  int off = XeChunkTiledOffset2D(int(p.x), int(p.y), c0.y, 2u);
  if (off < 0) return;
  uint address = c0.x + uint(off);
  if (address + 4u <= 0x20000000u) xe_guest.Store(address, XeChunkSwapWord(word, c1.w));
}
