#pragma once
#include "shadow_receiver.hpp"
#include <array>

namespace cogboxvr {
using AoMatrix = std::array<float,16>;

// Gears 3's half-resolution UE3 AO history pass. The raw AO pass uses the
// same VS but reconstructs positions in view space and has a different PS.
inline bool IsAoHistoryShader(uint64_t vs,uint64_t ps) {
    return vs==0x4C415E911BB8A65Cull &&
           (ps==0x48F48375542A55A9ull || ps==0xE0142EFEA8B134C0ull);
}

struct AoFrame {
    AoMatrix guest{};
    std::array<AoMatrix,2> eyes{};
    int width{},height{};
};

struct AoHistory {
    AoFrame current{},previous{};
    void nextFrame() { previous=current; current={}; }
    bool continuous(int width,int height,const float* nativePrevious) const {
        if (width<=0 || height<=0 || previous.width!=width || previous.height!=height) return false;
        // The game rebases world coordinates each frame. Only the linear X/Y/W
        // columns identify its previous view; the translation row belongs to
        // the game's history and is carried through below.
        for (int row=0;row<3;++row) for (int col : {0,1,3}) {
            const int i=row*4+col;
            const float v=nativePrevious[i], expected=previous.guest[i];
            if (!std::isfinite(v) || std::abs(v-expected)>.005f*(1.f+std::abs(expected))) return false;
        }
        return true;
    }
};

inline bool AoInvert(DirectX::FXMMATRIX m,DirectX::XMMATRIX& inverse) {
    DirectX::XMVECTOR determinant;
    inverse=DirectX::XMMatrixInverse(&determinant,m);
    return std::abs(DirectX::XMVectorGetX(determinant))>1.e-8f &&
           !DirectX::XMMatrixIsNaN(inverse) && !DirectX::XMMatrixIsInfinite(inverse);
}

// The AO VS exports r1=(clipX*c6 + clipY*c7 + c8). The PS multiplies
// this ray by the current eye's scene depth W and projects the resulting
// position with c8..c11 to sample the previous frame's (AO,confidence).
// Convert that exact reconstruction at BOTH ends of the native projection.
inline bool AoHistoryProjection(const float* rays,const float* nativePrevious,
                                const AoMatrix& guest,const AoMatrix& eye,
                                const AoMatrix& previousGuest,const AoMatrix& previousEye,
                                float* result) {
    using namespace DirectX;
    const auto ray=XMMatrixSet(rays[0],rays[1],rays[2],0, rays[4],rays[5],rays[6],0,
                               rays[8],rays[9],rays[10],0, 0,0,0,1);
    XMMATRIX inverseRay,inverseEye,inversePrevGuest;
    if (!AoInvert(ray,inverseRay) || !AoInvert(ReceiverCoordinates(eye.data()),inverseEye) ||
        !AoInvert(ReceiverCoordinates(previousGuest.data()),inversePrevGuest)) return false;
    const auto fromEye=inverseEye*ReceiverCoordinates(guest.data());
    const auto toPreviousEye=inversePrevGuest*ReceiverCoordinates(previousEye.data());
    const auto projected=inverseRay*fromEye*ray*ReceiverCoordinates(nativePrevious)*toPreviousEye;
    if (XMMatrixIsNaN(projected) || XMMatrixIsInfinite(projected)) return false;
    XMFLOAT4X4 rows;
    XMStoreFloat4x4(&rows,projected);
    for (int i=0;i<4;++i) {
        result[4*i]=rows.m[i][0];
        result[4*i+1]=rows.m[i][1];
        result[4*i+3]=rows.m[i][2];
    }
    return true;
}
}
