#include "ao_history.hpp"
#include <array>
#include <cstdio>
#include <limits>
using namespace DirectX;
using namespace cogboxvr;

namespace {
AoMatrix matrix(FXMMATRIX value) {
    XMFLOAT4X4 stored;
    XMStoreFloat4x4(&stored,value);
    AoMatrix result;
    std::memcpy(result.data(),&stored,sizeof(stored));
    return result;
}
XMMATRIX projection(float angle,float asymmetry) {
    const float extent=std::tan(XMConvertToRadians(angle*.5f));
    return XMMatrixPerspectiveOffCenterLH(-extent+asymmetry,extent+asymmetry,-.7f,.8f,1,1000);
}
bool samePoint(FXMVECTOR a,FXMVECTOR b) {
    const auto diff=XMVectorAbs(a/XMVectorSplatW(a)-b/XMVectorSplatW(b));
    return XMVectorGetX(diff)<1.e-4f && XMVectorGetY(diff)<1.e-4f;
}
bool checkMovingCameras() {
    // Guest positions are camera-relative; its previous projection contains
    // the new origin minus the old origin. The two eyes have different
    // asymmetric frusta and the headset both turns and leans between frames.
    const auto guest=matrix(XMMatrixRotationY(.31f)*projection(80,0));
    const auto prevG=XMMatrixRotationY(.18f)*projection(96,.03f);
    const auto previousGuest=matrix(prevG);
    const auto rebase=XMMatrixTranslation(1.7f,-.5f,2.1f);
    const auto nativePrev=matrix(rebase*prevG);
    const auto inverseRay=XMMatrixInverse(nullptr,ReceiverCoordinates(guest.data()));
    auto rays=matrix(inverseRay);
    // The shader's ray uses only the three linear rows.
    for (float side : {-1.f,1.f}) {
        const auto currE=XMMatrixTranslation(.24f+side*.032f,-.06f,-.12f)*
                         XMMatrixRotationY(.53f)*projection(108,side*.12f);
        const auto prevE=XMMatrixTranslation(-.08f+side*.032f,0,-.16f)*
                         XMMatrixRotationY(-.07f)*projection(110,side*.08f);
        auto fixed=nativePrev;
        if (!AoHistoryProjection(rays.data(),nativePrev.data(),guest,matrix(currE),previousGuest,matrix(prevE),fixed.data()))
            return false;
        XMFLOAT4X4 f; std::memcpy(&f,fixed.data(),sizeof(f));
        for (float z : {3.f,15.f,180.f}) for (float x : {-.8f,.2f,.9f}) {
            const auto w=XMVectorSet(z*x,.2f*z,z,1);
            const auto clip=XMVector4Transform(w,currE);
            const auto ndcw=XMVectorSet(XMVectorGetX(clip),XMVectorGetY(clip),XMVectorGetW(clip),1.f);
            const auto reconstructed=XMVector4Transform(ndcw,inverseRay);
            const auto actual=XMVector4Transform(reconstructed,XMLoadFloat4x4(&f));
            if (!samePoint(actual,XMVector4Transform(w,rebase*prevE))) return false;
        }
        for (int i=2;i<16;i+=4) if (fixed[i]!=nativePrev[i]) return false;
    }
    AoHistory state;
    if (state.continuous(640,360,nativePrev.data())) return false;
    state.current={previousGuest,{previousGuest,previousGuest},640,360};
    state.nextFrame();
    if (!state.continuous(640,360,nativePrev.data()) || state.continuous(512,360,nativePrev.data())) return false;
    // A hard cut: UE3 reset its own previous-view matrix.
    if (state.continuous(640,360,guest.data())) return false;
    state.nextFrame(); // No confirmed AO draw on the intervening frame.
    if (state.continuous(640,360,nativePrev.data())) return false;
    auto output=nativePrev;
    rays={};
    if (AoHistoryProjection(rays.data(),nativePrev.data(),guest,guest,previousGuest,previousGuest,output.data()))
        return false;
    return output==nativePrev;
}
}

int main() {
    if (!checkMovingCameras() ||
        !IsAoHistoryShader(0x4C415E911BB8A65Cull,0xE0142EFEA8B134C0ull) ||
        !IsAoHistoryShader(0x4C415E911BB8A65Cull,0x48F48375542A55A9ull) ||
        IsAoHistoryShader(0x4C415E911BB8A65Cull,0xC387502BA72722AEull)) return 1;
    std::puts("Gears 3 native AO history projection passed");
}
