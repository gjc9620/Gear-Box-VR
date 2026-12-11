#pragma once
#include <DirectXMath.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace cogboxvr {
// Layout of the guest's screen-to-light matrix. Modulated shadow maps also
// reconstruct a separate position for attenuation in the XYZ lanes of c8..11.
struct ReceiverLayout {
    uint8_t first{};
    bool attenuation{};
};

// Guest VS B5A1208D037C2F4F emits clip XYZW as TEXCOORD0. TU6 sends
// different translated variants for the stock and Ultra render pipelines.
inline constexpr bool IsLightVolumeVertexShader(uint64_t vs) {
    return vs==0x08C2D8CCE43A9410ull || vs==0x86C7F9391BCAF77Aull;
}

inline ReceiverLayout ShadowReceiverLayout(uint64_t ps) {
    switch (ps) {
    case 0x25A70E84F0C582A7: case 0x451729C63B228C6A:
    case 0x0AC35A010A585C77: case 0x19154EABBCE24617: return {8};        // 3C5E875D17B49A36
    case 0x1D78E5DCBDF45C55: case 0xD440AE0327076CD2:
    case 0xDAB46455FB5DE9A7: case 0x7D05364B407BD361: return {13,true};  // CA3F4A808B09D6F4
    case 0xE605C456726F627E: case 0xCB0C3E6B6D474909:
    case 0x86AECFFE1FF53923: case 0xDC7523D01D0D208C: return {15,true};  // 857CECDEB64A657F
    // Other projected lights share the depth input, but store their transform
    // after a variable number of material constants. Leave those constants intact.
    case 0xCEAED1DF54EEA69B: case 0x396AA0C993757DDF: return {8};         // 19CFB40461940587
    case 0xB4C160B2335A8D29: case 0x8A22B28BB4F1AEBA: return {8};         // 47156496310ECF5E
    case 0x2DFE551A94B0CCF7: case 0xE5F4621479A77DAB: return {8};         // 4C65707E1E9A3ECD
    case 0x85C3CC6ADE6418D7: case 0x343D0B7DDA16ED8D: return {8};         // 7E4D5C16BFD4550D
    case 0xD2A9527E04B48323: case 0x709003738321E209: return {8};         // DBE3B629BBE756FF
    case 0x5B0BE6E86E665760: case 0xBE74438B1F4C66D8: return {8};         // EBD3C50B0DD4FF50
    case 0xF356927021591A05: case 0x6972F4C8183C90F7: return {8};         // FE7BAA6C8F8E61B5
    case 0xA491D664004C874F: case 0xBD8BD9A0267BFF26: return {8};         // FE8DA34E262F8226
    case 0x978693CE1EE9783C: case 0x198843F9E6C2326C: return {9};         // 33EFCBE6B02263BC
    case 0xBF1DA224ACBDC790: case 0xBBE89714F02E9EBD: return {10};        // 29A1807B6F2F6A99
    case 0xD7CC4C08077D5823: case 0x2F9366A93424B9CA: return {10};        // 2FB94F28D7BE6CAE
    case 0xC43F563386A908D8: case 0xC9F3BE99C926540E: return {11};        // FC367470036D7CFE
    case 0xD07D623EFA792E32: case 0x8CB60926B7C193DE: return {12};        // EA1920C7DC644090
    case 0x0F169455357AF1B8: case 0x8E9267C8248020DF: return {14,true};   // 3332D09F701D444C
    default: return {};
    }
}

// The receiver linearizes the sampled scene depth to clip W (for example,
// 1 / (reversedDepth * .1001001 - .0001001) with a 9.99-unit near plane).
// Its actual input is (NDC.x * W, NDC.y * W, W, 1). Keeping the fourth
// component affine also avoids inverting the nearly equal clip Z/W columns.
inline DirectX::XMMATRIX ReceiverCoordinates(const float vp[16]) {
    return DirectX::XMMatrixSet(vp[0], vp[1], vp[3], 0,
                                vp[4], vp[5], vp[7], 0,
                                vp[8], vp[9], vp[11], 0,
                                vp[12],vp[13],vp[15],1);
}

inline bool CorrectShadowReceiver(float* ps, size_t lowBytes, ReceiverLayout layout,
                                  const float guest[16], const float eye[16]) {
    using namespace DirectX;
    const uint32_t first=layout.first;
    if (!ps || !guest || !eye || first<8 || first>15 || lowBytes<(first+4)*16 ||
        (layout.attenuation && first<12)) return false;
    XMVECTOR det;
    const auto inverseEye=XMMatrixInverse(&det,ReceiverCoordinates(eye));
    if (!(std::abs(XMVectorGetX(det))>1.e-8f)) return false;
    const auto toGuest=inverseEye*ReceiverCoordinates(guest);
    if (XMMatrixIsNaN(toGuest) || XMMatrixIsInfinite(toGuest)) return false;
    // The original waterfall of mul-adds multiplies row vectors. Compose on
    // the left so that a point on the same surface still hits its light texel.
    const auto project=[&](uint32_t reg) {
        XMFLOAT4X4 original, corrected;
        std::memcpy(&original,ps+reg*4,sizeof(original));
        XMStoreFloat4x4(&corrected,toGuest*XMLoadFloat4x4(&original));
        return corrected;
    };
    const auto projected=project(first);
    std::memcpy(ps+first*4,&projected,sizeof(projected));
    if (layout.attenuation) {
        // Modulated lights reconstruct the position used for attenuation
        // independently from the same input, using only XYZ of c8 through c11.
        const auto position=project(8);
        for (size_t row=0;row<4;++row)
            std::memcpy(ps+(8+row)*4,position.m[row],3*sizeof(float));
    }
    return true;
}
}
