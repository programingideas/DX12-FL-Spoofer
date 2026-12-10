#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;

bool g_DeviceVTableHooked = false;
std::wstring g_SpooferDir;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

LONG CALLBACK CrashTracerHandler(PEXCEPTION_POINTERS pEx) {
    DWORD code = pEx->ExceptionRecord->ExceptionCode;
    if (code == 0x406D1388 || code == 0xE06D7363 || code == DBG_PRINTEXCEPTION_C || code == STATUS_BREAKPOINT) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    PVOID addr = pEx->ExceptionRecord->ExceptionAddress;
    HMODULE hFaultMod = nullptr;
    char modName[MAX_PATH] = "UNKNOWN";
    uintptr_t offset = reinterpret_cast<uintptr_t>(addr);
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCSTR>(addr), &hFaultMod) && hFaultMod) {
        GetModuleFileNameA(hFaultMod, modName, MAX_PATH);
        offset = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(hFaultMod);
    }
    if (std::string(modName) == "UNKNOWN") return EXCEPTION_CONTINUE_SEARCH;
    std::ostringstream oss;
    oss << "[CRASH] Exception 0x" << std::hex << code << " at " << modName << " + 0x" << offset;
    Log(oss.str());
    return EXCEPTION_CONTINUE_SEARCH;
}


HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pFeatureSupportData, FeatureSupportDataSize);
    Log("[CFS] Feature=" + std::to_string(static_cast<int>(Feature)) + " Size=" + std::to_string(FeatureSupportDataSize) + " origHR=" + std::to_string(hr));
    if (!pFeatureSupportData) return hr;

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS && SUCCEEDED(hr)) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
        if (pOpts->TiledResourcesTier < D3D12_TILED_RESOURCES_TIER_2) pOpts->TiledResourcesTier = D3D12_TILED_RESOURCES_TIER_2;
        if (pOpts->ConservativeRasterizationTier < D3D12_CONSERVATIVE_RASTERIZATION_TIER_1) pOpts->ConservativeRasterizationTier = D3D12_CONSERVATIVE_RASTERIZATION_TIER_1;
        if (pOpts->ResourceHeapTier < D3D12_RESOURCE_HEAP_TIER_2) pOpts->ResourceHeapTier = D3D12_RESOURCE_HEAP_TIER_2;
    }
    else if (Feature == D3D12_FEATURE_FEATURE_LEVELS && SUCCEEDED(hr)) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pFeatureSupportData);
        if (pLevels->MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_1) pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_1;
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pFeatureSupportData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) { pSM->HighestShaderModel = targetSM; hr = S_OK; }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1 && SUCCEEDED(hr)) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pFeatureSupportData);
        pOpts1->WaveOps = TRUE;
        if (pOpts1->WaveLaneCountMin < 32) pOpts1->WaveLaneCountMin = 32;
        if (pOpts1->WaveLaneCountMax < 32) pOpts1->WaveLaneCountMax = 32;
        pOpts1->Int64ShaderOps = TRUE;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS3 && SUCCEEDED(hr)) {
        auto* pOpts3 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS3*>(pFeatureSupportData);
        pOpts3->CastingFullyTypedFormatSupported = TRUE;
        pOpts3->BarycentricsSupported = TRUE;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS4 && SUCCEEDED(hr)) {
        auto* pOpts4 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS4*>(pFeatureSupportData);
        pOpts4->MSAA64KBAlignedTextureSupported = TRUE;
        if (pOpts4->SharedResourceCompatibilityTier < D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1) pOpts4->SharedResourceCompatibilityTier = D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1;
        pOpts4->Native16BitShaderOpsSupported = TRUE;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS5 && SUCCEEDED(hr)) {
        auto* pOpts5 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS5*>(pFeatureSupportData);
        if (pOpts5->RenderPassesTier < D3D12_RENDER_PASS_TIER_2) pOpts5->RenderPassesTier = D3D12_RENDER_PASS_TIER_2;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS6 && SUCCEEDED(hr)) {
        auto* pOpts6 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS6*>(pFeatureSupportData);
        if (pOpts6->VariableShadingRateTier < D3D12_VARIABLE_SHADING_RATE_TIER_1) pOpts6->VariableShadingRateTier = D3D12_VARIABLE_SHADING_RATE_TIER_1;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS7 && SUCCEEDED(hr)) {
        auto* pOpts7 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS7*>(pFeatureSupportData);
        if (pOpts7->SamplerFeedbackTier < D3D12_SAMPLER_FEEDBACK_TIER_0_9) pOpts7->SamplerFeedbackTier = D3D12_SAMPLER_FEEDBACK_TIER_0_9;
    }
    else if (Feature == D3D12_FEATURE_ROOT_SIGNATURE && SUCCEEDED(hr)) {
        auto* pRS = static_cast<D3D12_FEATURE_DATA_ROOT_SIGNATURE*>(pFeatureSupportData);
        if (pRS->HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1) pRS->HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        auto* pOpts12 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS12*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts12->RelaxedFormatCastingSupported) {
            pOpts12->RelaxedFormatCastingSupported = TRUE;
            hr = S_OK;
        }
    }
    return hr;
}


void InstallDeviceVTableHooks(void* pDev) {
    if (!pDev || g_DeviceVTableHooked) return;
    g_DeviceVTableHooked = true;
    void** vt = *reinterpret_cast<void***>(pDev);

    if (MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport)) == MH_OK) {
        MH_EnableHook(*(vt + 13));
        Log("[HOOK] Installed Full CheckFeatureSupport (Options 0..12) Spoofer");
    }
}

D3D_FEATURE_LEVEL DetectNativeMaxFeatureLevel(IUnknown* pAdapter) {
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_1;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_0;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_11_1;
    return D3D_FEATURE_LEVEL_11_0;
}

HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;
    D3D_FEATURE_LEVEL nativeMax = DetectNativeMaxFeatureLevel(pAdapter);
    if (MinimumFeatureLevel > nativeMax) actualLevel = nativeMax;

    HRESULT hr = orig_D3D12CreateDevice(pAdapter, actualLevel, riid, ppDevice);
    if (FAILED(hr) && actualLevel != D3D_FEATURE_LEVEL_11_0) {
        hr = orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
    }

    if (SUCCEEDED(hr) && ppDevice && *ppDevice) {
        InstallDeviceVTableHooks(*ppDevice);
    }
    return hr;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        std::wstring dllPath(MAX_PATH, L'\0');
        DWORD len = GetModuleFileNameW(hModule, dllPath.data(), MAX_PATH);
        dllPath.resize(len);
        g_SpooferDir = dllPath.substr(0, dllPath.find_last_of(L"\\/"));

        AddVectoredExceptionHandler(1, CrashTracerHandler);

        Log("=== SpooferDLL v1.7 (Full Options 0..12 Spoofer + CFS Trace) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}


