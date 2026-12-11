#pragma once
#include "shadow_receiver.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace cogboxvr {
// Gears 3 mesh materials project interpolated positions a second time in the
// pixel shader. The native SM5.1 translator emits a scalar-position multiply
// for each row, then maps clip XY/W to the attenuation texture in slot zero.
namespace material_projection {
inline uint32_t word(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v,p,sizeof(v));
    return v;
}
inline unsigned lanes(uint32_t operand,unsigned destMask) {
    const unsigned mode=(operand>>2)&3;
    if (mode==2) return 1u<<((operand>>4)&3);
    if (mode!=1) return 0;
    unsigned result=0;
    for (unsigned i=0;i<4;++i)
        if (destMask&(1u<<i)) result|=1u<<((operand>>(4+2*i))&3);
    return result;
}
inline constexpr uint32_t maxRow=31;
// Stock and no-alpha translations of 19 TU6 material programs. Their guest
// programs project via c7..10 and take t0 at the resulting XY/W. Native DXBC
// splits a row across scalar MULs, folds a position lane through a temporary,
// retains a fourth channel, or schedules the UV multiplications separately.
// Their individual native checksums keep those layouts out of generic matching.
inline bool scheduledMaterial(uint64_t checksum) {
    switch (checksum) {
    case 0xEA06DFE6356FD740ull: case 0xAE946A4D689F1083ull: // 38FD4DC6AD709471
    case 0x87F04E974A0175C8ull: case 0xFEBC1A067DFB9B66ull: // 4098747DB6C858A0
    case 0x4F593F49A5037434ull: case 0x48F1373600C3B8AEull: // 41CA0544267C95BA
    case 0xCE728673A7CA5CA1ull: case 0x42B42D5376DD9EFFull: // 4C8DB2AE8B49DA67
    case 0x4837ABD96E06BC97ull: case 0x0F80D50D9A44D485ull: // 6F273777BE84914B
    case 0x944405AC5DA2FDCDull: case 0xAC97DF2E6A84FF6Cull: // 73B50EAFE2842FAF
    case 0x1EE4694A625E7DC4ull: case 0x27ADC78ACDA5FC31ull: // 7E0BDD474A52F7BA
    case 0x41FC1187C60DCCF6ull: case 0xF79D056F0BCF4CB1ull: // 8705B102FA790321
    case 0xB3EFA95358847595ull: case 0x2E9C5CCBBD6BC5B3ull: // A796F27B18541D60
    case 0xB859D72C1773DF65ull: case 0x45B36302A84DDE09ull: // A821EC9404DAD6A3
    case 0x8F89C1B64CB44531ull: case 0x049C3007680A47ABull: // ADD42B1D47E50F34
    case 0xDBF19383863D2214ull: case 0x978AA4318290359Aull: // BEDDB664D489B6AA
    case 0x98A82677B9F47EFCull: case 0xC1AC75873D67FB75ull: // D5580912D1B1D3E9
    case 0xF80E60062A46BEDCull: case 0xE59AA8EEE6EBE92Full: // D718468AE6D61854
    case 0x64B534AED0E9688Eull: case 0x162048BE4605B5EBull: // E302238D12B65F5F
    case 0xBF935DC6DD3DBDC9ull: case 0xD38143358294A67Full: // EE91CDEB5D9142BE
    case 0x4BF8870363AC75FEull: case 0xC9B545D5B926F2B4ull: // F1FACDD3D171C487
    case 0x194FD2169E6BCCB9ull: case 0x7B0886A4896961FAull: // F9AA748CA8C21047
    case 0xD7744CF57010C9DEull: case 0x0FBDF664B7A6CAFBull: // FDA8EE439DD34C5C
        return true;
    default: return false;
    }
}
inline uint8_t classify(const uint8_t* code,size_t size,uint64_t checksum) {
    if (size<8 || (size&3) || (word(code)>>16)!=0 || word(code+4)!=size/4) return 0;
    const size_t words=size/4;
    const auto at=[&](size_t i) { return word(code+4*i); };
    std::array<uint8_t,maxRow+1> rows{};
    bool scale=false,sampled=false,conditional=false,hasSceneSample=false;
    size_t bias=0;
    for (size_t pos=2;pos<words;) {
        const uint32_t token=at(pos), op=token&0x7ff, length=(token>>24)&0x7f;
        if (!length || length>words-pos) return 0;
        const size_t end=pos+length;
        // Guest bool 128 enables projected attenuation for this material.
        if (op==1 && length==9 && at(pos+3)==0x30800a && at(pos+4)==2 && at(pos+5)==2 &&
            at(pos+6)==1 && at(pos+7)==0x4001 && at(pos+8)==1) conditional=true;
        // MUL/ADD from the game's direct-operands DXBC backend. The two
        // possible orders preserve commutative MUL for compiler variants.
        if ((op==56 || op==0) && length==9) {
            const unsigned mask=(at(pos+1)>>4)&15;
            const bool cbFirst=(at(pos+3)&0xfffff000)==0x308000;
            const size_t c=pos+(cbFirst?3:5), r=pos+(cbFirst?7:3);
            if ((at(c)&0xfffff000)==0x308000 && at(c+1)==1 && at(c+2)==1 &&
                (at(r)&0xfffff000)==0x100000) {
                const uint32_t row=at(c+3),read=lanes(at(c),mask);
                if (op==56 && row==1 && read==3) scale=true;
                if (op==0 && row==1 && read==12 && scale) bias=pos;
                if (op==56 && row<=maxRow && read==11) {
                    const unsigned positionLane=lanes(at(r),mask);
                    if (positionLane && (positionLane&(positionLane-1))==0) rows[row]|=uint8_t(positionLane);
                }
            }
        }
        if (op==69) {
            // SM5.1 texture/sampler operands contain range ID followed by
            // the actual register. Range ID varies with material texture order.
            bool t0=false,s0=false;
            for (size_t j=pos+1;j+2<end;++j) {
                if (at(j+2)!=0) continue;
                const uint32_t kind=at(j)&0xfffff000;
                t0|=kind==0x207000;
                s0|=kind==0x206000;
            }
            hasSceneSample|=t0&&s0;
            sampled|=t0&&s0&&bias&&pos-bias<=256;
        }
        pos=end;
    }
    if (!conditional) return 0;
    if (hasSceneSample && scheduledMaterial(checksum)) return 7;
    if (!sampled) return 0;
    for (uint8_t i=2;i+3<=maxRow;++i)
        if ((rows[i]&1) && (rows[i+1]&2) && (rows[i+2]&4) && (rows[i+3]&8)) return i;
    return 0;
}
} // namespace material_projection

inline uint8_t MaterialProjectionRow(const void* data,size_t size) {
    using material_projection::word;
    const auto* p=static_cast<const uint8_t*>(data);
    if (!p || size<32 || std::memcmp(p,"DXBC",4)!=0 || word(p+24)!=size) return 0;
    const uint32_t chunks=word(p+28);
    if (chunks>(size-32)/4) return 0;
    for (uint32_t i=0;i<chunks;++i) {
        const uint32_t off=word(p+32+4*size_t(i));
        if (off>size-8) return 0;
        if (std::memcmp(p+off,"SHEX",4) && std::memcmp(p+off,"SHDR",4)) continue;
        const auto length=word(p+off+4);
        if (length>size-off-8) return 0;
        uint64_t checksum=0;
        for (unsigned k=4;k<12;++k) checksum=(checksum<<8)|p[k];
        return material_projection::classify(p+off+8,length,checksum);
    }
    return 0;
}

// Confirm the live material has the game's camera in its X/Y/W columns.
// The final row may include an object/world origin shift. Compose that shift
// through the eye's projection instead of dropping it. Clip Z is untouched.
inline bool MaterialScreenProjection(float* rows,const float* guest,const float* eye) {
    if (!rows || !guest || !eye) return false;
    constexpr unsigned clip[]={0,1,3};
    bool same=true;
    for (unsigned i=0;i<3;++i) for (unsigned c:clip) {
        const unsigned k=4*i+c;
        same &= rows[k]==guest[k];
        if (!std::isfinite(rows[k]) || !(std::abs(rows[k]-guest[k])<1e-4f*(1.f+std::abs(guest[k])))) return false;
    }
    for (unsigned c:clip) if (!std::isfinite(rows[12+c])) return false;
    if (same && rows[12]==guest[12] && rows[13]==guest[13] && rows[15]==guest[15]) {
        for (unsigned i=0;i<4;++i) for (unsigned c:clip) rows[i*4+c]=eye[i*4+c];
    } else {
        using namespace DirectX;
        XMVECTOR det;
        const auto inv=XMMatrixInverse(&det,ReceiverCoordinates(guest));
        if (!(std::abs(XMVectorGetX(det))>1e-8f)) return false;
        const auto transformed=ReceiverCoordinates(rows)*inv*ReceiverCoordinates(eye);
        if (XMMatrixIsNaN(transformed) || XMMatrixIsInfinite(transformed)) return false;
        XMFLOAT4X4 m;
        XMStoreFloat4x4(&m,transformed);
        for (unsigned i=0;i<4;++i) { rows[4*i]=m.m[i][0]; rows[4*i+1]=m.m[i][1]; rows[4*i+3]=m.m[i][2]; }
    }
    return true;
}
}
