#include "stereo_backend.hpp"
#include "vr.hpp"
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <share.h>

namespace {
using Backend = xenos::renderer::gpu::Backend;
using NativeFactory = std::unique_ptr<Backend> (*)();
}

// The profile's import thunk supplies its own unmodified COGBox factory.
// One simulation uses the frontend once, while both graphics contexts receive
// its commands before the next guest frame starts.
extern "C" __declspec(dllexport) void* CogBoxVR_CreateBackend(void* result, NativeFactory create) {
    VrLog("Creating same-frame D3D12 backend");
    auto left = create();
    auto right = create();
    using Ownership = std::unique_ptr<Backend>;
    static_assert(sizeof(Ownership) == sizeof(void*));
    const bool gears3=GetModuleHandleW(L"gow3.exe")==GetModuleHandleW(nullptr);
    return new (result) Ownership(MakeStereoBackend(std::move(left), std::move(right), gears3));
}

void VrLog(const char* format, ...) {
    static std::mutex lock;
    std::lock_guard guard(lock);
    static FILE* log = [] {
        wchar_t exe[32768]{};
        if (!GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe))) return static_cast<FILE*>(nullptr);
        auto path = std::filesystem::path(exe).parent_path() / L"CogBoxVR.log";
        return _wfsopen(path.c_str(), L"wb", _SH_DENYNO);
    }();
    if (!log) return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    fprintf(log, "%02d:%02d:%02d.%03d ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    va_list args;
    va_start(args, format);
    vfprintf(log, format, args);
    va_end(args);
    fputc('\n', log);
    fflush(log);
}
