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
HMODULE g_Vkd3dModule = nullptr;
HMODULE g_Vkd3dCoreModule = nullptr;
std::wstring g_SpooferDir;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << "\n";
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

    Log("[HOOK] CheckFeatureSupport ID: " + std::to_string((int)Feature));

    if (SUCCEEDED(hr) && Feature == D3D12_FEATURE_FEATURE_LEVELS) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pFeatureSupportData);
        if (pLevels->MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_2) {
            pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_2;
            Log("[HOOK] -> Spoofed MaxSupportedFeatureLevel -> 12_2");
        }
    }
    else if (SUCCEEDED(hr) && Feature == D3D12_FEATURE_D3D12_OPTIONS) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
            pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
            Log("[HOOK] -> Spoofed ResourceBindingTier -> Tier 3");
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pFeatureSupportData);
        if (SUCCEEDED(hr) && !pOpts1->WaveOps) {
            pOpts1->WaveOps = TRUE;
            Log("[HOOK] -> Spoofed WaveOps -> TRUE (RE Engine)");
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS5) {
        auto* pOpts5 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS5*>(pFeatureSupportData);
        if (FAILED(hr) || pOpts5->RaytracingTier < D3D12_RAYTRACING_TIER_1_1) {
            pOpts5->RaytracingTier = D3D12_RAYTRACING_TIER_1_1;
            hr = S_OK;
            Log("[HOOK] -> Spoofed RaytracingTier -> Tier 1.1");
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS7) {
        auto* pOpts7 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS7*>(pFeatureSupportData);
        if (FAILED(hr) || pOpts7->MeshShaderTier < D3D12_MESH_SHADER_TIER_1) {
            pOpts7->MeshShaderTier = D3D12_MESH_SHADER_TIER_1;
            hr = S_OK;
            Log("[HOOK] -> Spoofed MeshShaderTier -> Tier 1");
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        auto* pOpts12 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS12*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts12->EnhancedBarriersSupported) {
            pOpts12->EnhancedBarriersSupported = TRUE;
            hr = S_OK;
            Log("[HOOK] -> Spoofed EnhancedBarriersSupported -> TRUE (RE Engine)");
        }
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pFeatureSupportData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
            Log("[HOOK] -> Spoofed HighestShaderModel -> SM 6.6");
        }
    }
    return hr;
}
HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;

    if (g_UseVkd3d && g_Vkd3dModule) {
        auto vkd3dCreate = (PFN_D3D12CreateDevice)GetProcAddress(g_Vkd3dModule, "D3D12CreateDevice");
        if (vkd3dCreate) {
            HRESULT hrVk = vkd3dCreate(nullptr, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
            if (SUCCEEDED(hrVk)) {
                Log("[HOOK] D3D12CreateDevice -> vkd3d-proton (Vulkan 1.3) SUCCEEDED!");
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
        if (g_Vkd3dCoreModule && ContainsIgnoreCase(lpLibFileName, L"d3d12core.dll", L"D3D12Core.dll")) {
            Log("[HOOK] Blocked game D3D12Core.dll -> Returning vkd3d d3d12core.dll");
            return g_Vkd3dCoreModule;
        }
        if (g_Vkd3dModule && ContainsIgnoreCase(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
            return g_Vkd3dModule;
        }
    }
    return orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    if (g_UseVkd3d) {
        if (g_Vkd3dCoreModule && ContainsIgnoreCase(lpLibFileName, L"d3d12core.dll", L"D3D12Core.dll")) {
            Log("[HOOK] Blocked game D3D12Core.dll -> Returning vkd3d d3d12core.dll");
            return g_Vkd3dCoreModule;
        }
        if (g_Vkd3dModule && ContainsIgnoreCase(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
            return g_Vkd3dModule;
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
                SetEnvironmentVariableW(L"VKD3D_FEATURE_LEVEL", L"12_2");
                SetEnvironmentVariableW(L"VKD3D_CONFIG", L"no_upload_hvv");
                std::wstring vkd3dDir = g_SpooferDir + L"\\vkd3d";
                g_Vkd3dCoreModule = LoadLibraryExW((vkd3dDir + L"\\d3d12core.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
                g_Vkd3dModule = LoadLibraryExW((vkd3dDir + L"\\d3d12.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
                if (!g_Vkd3dModule || !g_Vkd3dCoreModule) Log("[ERROR] Missing vkd3d\\d3d12.dll or d3d12core.dll!");
            }
        }

        Log("=== SpooferDLL v0.4 (RE9 Enhanced Barriers + Agility SDK Bypass) Attached ===");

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
