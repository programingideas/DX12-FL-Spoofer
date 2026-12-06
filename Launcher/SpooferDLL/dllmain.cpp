#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")

#ifndef D3D_FEATURE_LEVEL_12_2
#define D3D_FEATURE_LEVEL_12_2 ((D3D_FEATURE_LEVEL)0xc200)
#endif

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_LoadLibraryExW orig_LoadLibraryExW = nullptr;
PFN_LoadLibraryW orig_LoadLibraryW = nullptr;

bool g_UseVkd3d = false;
bool g_Vkd3dLoaded = false;
HMODULE g_Vkd3dModule = nullptr;
HMODULE g_Vkd3dCoreModule = nullptr;
std::wstring g_SpooferDir;
bool g_LoggedFeature[64] = { false };

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << "\n";
    }
}

void EnsureVkd3dLoaded() {
    if (g_Vkd3dLoaded || !g_UseVkd3d) return;
    g_Vkd3dLoaded = true;

    SetEnvironmentVariableW(L"VKD3D_FEATURE_LEVEL", L"12_1");
    SetEnvironmentVariableW(L"VKD3D_CONFIG", L"no_dxr,no_upload_hvv");
    std::wstring vkd3dDir = g_SpooferDir + L"\\vkd3d";

    g_Vkd3dCoreModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12core.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    g_Vkd3dModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    if (g_Vkd3dModule && g_Vkd3dCoreModule) {
        Log("[HOOK] Loaded vkd3d-proton (no_dxr / Vulkan 1.3 Raster)!");
    } else {
        Log("[ERROR] Failed to load vkd3d\\d3d12.dll or d3d12core.dll!");
    }
}

D3D_FEATURE_LEVEL DetectNativeMaxFeatureLevel(IUnknown* pAdapter) {
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr))) {
        return D3D_FEATURE_LEVEL_12_1;
    }
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr))) {
        return D3D_FEATURE_LEVEL_12_0;
    }
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_1, __uuidof(ID3D12Device), nullptr))) {
        return D3D_FEATURE_LEVEL_11_1;
    }
    return D3D_FEATURE_LEVEL_11_0;
}

HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pFeatureSupportData, FeatureSupportDataSize);
    if (!pFeatureSupportData) return hr;

    int fid = static_cast<int>(Feature);
    if (fid >= 0 && fid < 64 && !*(g_LoggedFeature + fid)) {
        *(g_LoggedFeature + fid) = true;
        Log("[CHECK] Feature ID: " + std::to_string(fid) + " | Size: " + std::to_string(FeatureSupportDataSize) + " | orig_hr: " + std::to_string(hr));
    }

    // ID 0: D3D12_FEATURE_D3D12_OPTIONS
    if (Feature == D3D12_FEATURE_D3D12_OPTIONS && SUCCEEDED(hr)) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
        if (pOpts->ResourceHeapTier < D3D12_RESOURCE_HEAP_TIER_2) pOpts->ResourceHeapTier = D3D12_RESOURCE_HEAP_TIER_2;
        pOpts->ConservativeRasterizationTier = D3D12_CONSERVATIVE_RASTERIZATION_TIER_3;
        pOpts->ROVsSupported = TRUE;
        pOpts->TypedUAVLoadAdditionalFormats = TRUE;
    }
    // ID 2: D3D12_FEATURE_FEATURE_LEVELS
    else if (Feature == D3D12_FEATURE_FEATURE_LEVELS && SUCCEEDED(hr)) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pFeatureSupportData);
        if (pLevels->MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_1) {
            pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_1;
        }
    }
    // ID 7: D3D12_FEATURE_SHADER_MODEL
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pFeatureSupportData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
        }
    }
    // ID 8: D3D12_FEATURE_D3D12_OPTIONS1 (WaveOps)
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1 && SUCCEEDED(hr)) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pFeatureSupportData);
        pOpts1->WaveOps = TRUE;
        if (pOpts1->WaveLaneCountMin < 32) pOpts1->WaveLaneCountMin = 32;
        if (pOpts1->WaveLaneCountMax < 32) pOpts1->WaveLaneCountMax = 32;
    }
    // ID 10: D3D12_FEATURE_D3D12_OPTIONS3
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS3 && SUCCEEDED(hr)) {
        auto* pOpts3 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS3*>(pFeatureSupportData);
        pOpts3->CastingFullyTypedFormatSupported = TRUE;
        pOpts3->BarycentricsSupported = TRUE;
    }
    // ID 11: D3D12_FEATURE_D3D12_OPTIONS4
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS4 && SUCCEEDED(hr)) {
        auto* pOpts4 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS4*>(pFeatureSupportData);
        pOpts4->MSAA64KBAlignedTextureSupported = TRUE;
        pOpts4->Native16BitShaderOpsSupported = TRUE;
        if (pOpts4->SharedResourceCompatibilityTier < D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1) {
            pOpts4->SharedResourceCompatibilityTier = D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1;
        }
    }
    // ID 15: D3D12_FEATURE_D3D12_OPTIONS6 (Variable Rate Shading - RE Engine uses VRS!)
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS6) {
        auto* pOpts6 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS6*>(pFeatureSupportData);
        if (FAILED(hr) || pOpts6->VariableShadingRateTier < D3D12_VARIABLE_SHADING_RATE_TIER_2) {
            pOpts6->VariableShadingRateTier = D3D12_VARIABLE_SHADING_RATE_TIER_2;
            pOpts6->PerPrimitiveShadingRateSupportedWithViewportIndexing = TRUE;
            hr = S_OK;
        }
    }
    // ID 18: D3D12_FEATURE_D3D12_OPTIONS9 (AtomicInt64 - RE Engine uses 64-bit shader atomics!)
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS9) {
        auto* pOpts9 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS9*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts9->AtomicInt64OnTypedResourceSupported) {
            pOpts9->AtomicInt64OnTypedResourceSupported = TRUE;
            pOpts9->AtomicInt64OnGroupSharedSupported = TRUE;
            hr = S_OK;
        }
    }
    // ID 21: D3D12_FEATURE_D3D12_OPTIONS12 (Enhanced Barriers)
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        auto* pOpts12 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS12*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts12->EnhancedBarriersSupported) {
            pOpts12->EnhancedBarriersSupported = TRUE;
            hr = S_OK;
        }
    }
    return hr;
}
HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;

    if (g_UseVkd3d) {
        EnsureVkd3dLoaded();
        if (g_Vkd3dModule) {
            auto vkd3dCreate = (PFN_D3D12CreateDevice)GetProcAddress(g_Vkd3dModule, "D3D12CreateDevice");
            if (vkd3dCreate) {
                HRESULT hrVk = vkd3dCreate(nullptr, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
                if (SUCCEEDED(hrVk)) {
                    Log("[HOOK] D3D12CreateDevice -> vkd3d-proton (Vulkan 1.3 no_dxr) SUCCEEDED!");
                    if (ppDevice && *ppDevice && !orig_CheckFeatureSupport) {
                        void** vtable = *reinterpret_cast<void***>(*ppDevice);
                        void* pCheckFeature = *(vtable + 13);
                        if (MH_CreateHook(pCheckFeature, &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport)) == MH_OK) {
                            MH_EnableHook(pCheckFeature);
                            Log("[HOOK] Installed ID3D12Device::CheckFeatureSupport VTable hook");
                        }
                    }
                    return hrVk;
                }
                Log("[WARN] vkd3d-proton returned error, falling back to Native DX12...");
            }
        }
    }

    D3D_FEATURE_LEVEL nativeMax = DetectNativeMaxFeatureLevel(pAdapter);
    if (MinimumFeatureLevel > nativeMax) {
        actualLevel = nativeMax;
        Log("[HOOK] D3D12CreateDevice: Downgraded request to native GPU max FL");
    }

    HRESULT hr = orig_D3D12CreateDevice(pAdapter, actualLevel, riid, ppDevice);

    if (SUCCEEDED(hr) && ppDevice && *ppDevice && !orig_CheckFeatureSupport) {
        void** vtable = *reinterpret_cast<void***>(*ppDevice);
        void* pCheckFeature = *(vtable + 13);
        if (MH_CreateHook(pCheckFeature, &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport)) == MH_OK) {
            MH_EnableHook(pCheckFeature);
            Log("[HOOK] Installed ID3D12Device::CheckFeatureSupport VTable hook");
        }
    }
    return hr;
}

bool ContainsIgnoreCase(LPCWSTR lpStr, const wchar_t* subLower, const wchar_t* subUpper) {
    if (!lpStr) return false;
    std::wstring s(lpStr);
    return (s.find(subLower) != std::wstring::npos || s.find(subUpper) != std::wstring::npos);
}

HMODULE WINAPI hooked_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    if (g_UseVkd3d) {
        if (ContainsIgnoreCase(lpLibFileName, L"d3d12core.dll", L"D3D12Core.dll")) {
            EnsureVkd3dLoaded();
            if (g_Vkd3dCoreModule) return g_Vkd3dCoreModule;
        }
        if (ContainsIgnoreCase(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
            EnsureVkd3dLoaded();
            if (g_Vkd3dModule) return g_Vkd3dModule;
        }
    }
    return orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    if (g_UseVkd3d) {
        if (ContainsIgnoreCase(lpLibFileName, L"d3d12core.dll", L"D3D12Core.dll")) {
            EnsureVkd3dLoaded();
            if (g_Vkd3dCoreModule) return g_Vkd3dCoreModule;
        }
        if (ContainsIgnoreCase(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
            EnsureVkd3dLoaded();
            if (g_Vkd3dModule) return g_Vkd3dModule;
        }
    }
    return orig_LoadLibraryW(lpLibFileName);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        std::wstring dllPath(MAX_PATH, L'\0');
        DWORD len = GetModuleFileNameW(hModule, dllPath.data(), MAX_PATH);
        dllPath.resize(len);
        g_SpooferDir = dllPath.substr(0, dllPath.find_last_of(L"\\/"));

        std::wstring envBuf(16, L'\0');
        DWORD envLen = GetEnvironmentVariableW(L"SPOOFER_USE_VKD3D", envBuf.data(), 16);
        if (envLen > 0) {
            envBuf.resize(envLen);
            if (envBuf == L"1") {
                g_UseVkd3d = true;
            }
        }

        Log("=== SpooferDLL v0.4.4 (RE9 Full Options + Unique ID Logger) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryExW", &hooked_LoadLibraryExW, reinterpret_cast<void**>(&orig_LoadLibraryExW));
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryW", &hooked_LoadLibraryW, reinterpret_cast<void**>(&orig_LoadLibraryW));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
