#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

// Target NVIDIA Driver Version: 617.00 -> 61700
constexpr unsigned int SPOOF_NV_DRIVER_VER = 61700;
constexpr const char* SPOOF_NV_BRANCH_STR = "r617_00";

// D3D12 & Kernelbase Function Typedefs
typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);

// DXGI & NVAPI Function Typedefs
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_EnumAdapters1)(IDXGIFactory1*, UINT, IDXGIAdapter1**);
typedef HRESULT(WINAPI* PFN_CheckInterfaceSupport)(IDXGIAdapter*, REFGUID, LARGE_INTEGER*);
typedef void* (__cdecl* PFN_nvapi_QueryInterface)(unsigned int);
typedef int(__cdecl* PFN_NvAPI_SYS_GetDriverAndBranchVersion)(unsigned int*, char*);

// Original Function Pointers
PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_LoadLibraryExW orig_LoadLibraryExW = nullptr;
PFN_LoadLibraryW orig_LoadLibraryW = nullptr;

PFN_CreateDXGIFactory1 orig_CreateDXGIFactory1 = nullptr;
PFN_EnumAdapters1 orig_EnumAdapters1 = nullptr;
PFN_CheckInterfaceSupport orig_CheckInterfaceSupport = nullptr;
PFN_nvapi_QueryInterface orig_nvapi_QueryInterface = nullptr;
PFN_NvAPI_SYS_GetDriverAndBranchVersion orig_NvAPI_GetDriverVer = nullptr;

bool g_UseVkd3d = false;
HMODULE g_Vkd3dModule = nullptr;
std::wstring g_SpooferDir;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << "\n";
    }
}

// ============================================================================
// 1. NVAPI Driver Version Spoof (NVIDIA Specific Checks)
// ============================================================================
int __cdecl hooked_NvAPI_SYS_GetDriverAndBranchVersion(unsigned int* pDriverVersion, char* szBuildBranchString) {
    if (orig_NvAPI_GetDriverVer) {
        orig_NvAPI_GetDriverVer(pDriverVersion, szBuildBranchString);
    }
    if (pDriverVersion) {
        *pDriverVersion = SPOOF_NV_DRIVER_VER;
    }
    if (szBuildBranchString) {
        strcpy_s(szBuildBranchString, 64, SPOOF_NV_BRANCH_STR);
    }
    Log("[HOOK] NvAPI_SYS_GetDriverAndBranchVersion: Spoofed Driver -> 617.00 (61700)");
    return 0; // NVAPI_OK
}

void* __cdecl hooked_nvapi_QueryInterface(unsigned int InterfaceId) {
    void* pFunc = orig_nvapi_QueryInterface(InterfaceId);
    // 0x2926AAAD is the NvAPI ID for NvAPI_SYS_GetDriverAndBranchVersion
    if (InterfaceId == 0x2926AAAD && pFunc) {
        orig_NvAPI_GetDriverVer = reinterpret_cast<PFN_NvAPI_SYS_GetDriverAndBranchVersion>(pFunc);
        return reinterpret_cast<void*>(&hooked_NvAPI_SYS_GetDriverAndBranchVersion);
    }
    return pFunc;
}

void HookNvapiIfLoaded(HMODULE hNvapi) {
    if (!hNvapi || orig_nvapi_QueryInterface) return;
    void* pQuery = GetProcAddress(hNvapi, "nvapi_QueryInterface");
    if (pQuery && MH_CreateHook(pQuery, &hooked_nvapi_QueryInterface, reinterpret_cast<void**>(&orig_nvapi_QueryInterface)) == MH_OK) {
        MH_EnableHook(pQuery);
        Log("[HOOK] Installed nvapi_QueryInterface hook for driver version spoofing");
    }
}

// ============================================================================
// 2. DXGI User-Mode Driver (UMD) Version Spoof
// ============================================================================
HRESULT WINAPI hooked_CheckInterfaceSupport(IDXGIAdapter* pThis, REFGUID InterfaceName, LARGE_INTEGER* pUMDVersion) {
    HRESULT hr = orig_CheckInterfaceSupport(pThis, InterfaceName, pUMDVersion);
    if (SUCCEEDED(hr) && pUMDVersion) {
        // Pack Windows WDDM format: 32.0.16.1700 -> Driver 617.00
        pUMDVersion->HighPart = (32 << 16) | 0;
        pUMDVersion->LowPart = (16 << 16) | 1700;
        Log("[HOOK] IDXGIAdapter::CheckInterfaceSupport: Spoofed UMD Version -> 32.0.16.1700 (617.00)");
    }
    return hr;
}

HRESULT WINAPI hooked_EnumAdapters1(IDXGIFactory1* pThis, UINT Adapter, IDXGIAdapter1** ppAdapter) {
    HRESULT hr = orig_EnumAdapters1(pThis, Adapter, ppAdapter);
    if (SUCCEEDED(hr) && ppAdapter && *ppAdapter && !orig_CheckInterfaceSupport) {
        void** vtable = *reinterpret_cast<void***>(*ppAdapter);
        void* pCheckSupport = vtable[9];
        if (MH_CreateHook(pCheckSupport, &hooked_CheckInterfaceSupport, reinterpret_cast<void**>(&orig_CheckInterfaceSupport)) == MH_OK) {
            MH_EnableHook(pCheckSupport);
            Log("[HOOK] Installed IDXGIAdapter::CheckInterfaceSupport VTable hook");
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    HRESULT hr = orig_CreateDXGIFactory1(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory && !orig_EnumAdapters1) {
        void** vtable = *reinterpret_cast<void***>(*ppFactory);
        void* pEnumAdapters1 = vtable[12];
        if (MH_CreateHook(pEnumAdapters1, &hooked_EnumAdapters1, reinterpret_cast<void**>(&orig_EnumAdapters1)) == MH_OK) {
            MH_EnableHook(pEnumAdapters1);
            Log("[HOOK] Installed IDXGIFactory1::EnumAdapters1 VTable hook");
        }
    }
    return hr;
}
// ============================================================================
// 3. D3D12 Feature Level & Shader Model Spoof
// ============================================================================
HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pFeatureSupportData, FeatureSupportDataSize);
    if (!pFeatureSupportData) return hr;

    if (SUCCEEDED(hr) && Feature == D3D12_FEATURE_FEATURE_LEVELS) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pFeatureSupportData);
        if (pLevels->MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_0) {
            pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_0;
            Log("[HOOK] CheckFeatureSupport: Spoofed MaxSupportedFeatureLevel -> 12_0");
        }
    }
    else if (SUCCEEDED(hr) && Feature == D3D12_FEATURE_D3D12_OPTIONS) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
            pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
            Log("[HOOK] CheckFeatureSupport: Spoofed ResourceBindingTier -> Tier 3");
        }
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pFeatureSupportData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
            Log("[HOOK] CheckFeatureSupport: Spoofed HighestShaderModel -> SM 6.6");
        }
    }
    return hr;
}

HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;
    if (MinimumFeatureLevel > D3D_FEATURE_LEVEL_11_0) {
        actualLevel = D3D_FEATURE_LEVEL_11_0;
        Log("[HOOK] D3D12CreateDevice: Intercepted FL >= 12_0 request -> Spoofing FL 11_0");
    }

    PFN_D3D12CreateDevice targetCreateDevice = orig_D3D12CreateDevice;

    if (g_UseVkd3d && g_Vkd3dModule) {
        auto vkd3dCreate = (PFN_D3D12CreateDevice)GetProcAddress(g_Vkd3dModule, "D3D12CreateDevice");
        if (vkd3dCreate) {
            targetCreateDevice = vkd3dCreate;
            actualLevel = MinimumFeatureLevel;
            Log("[HOOK] Routing D3D12CreateDevice -> vkd3d-proton (Vulkan 1.3)");
        }
    }

    HRESULT hr = targetCreateDevice(pAdapter, actualLevel, riid, ppDevice);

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

// ============================================================================
// 4. Library Load Interception (D3D12 & NVAPI)
// ============================================================================
bool IsTargetDll(LPCWSTR lpLibFileName, const wchar_t* targetLower, const wchar_t* targetUpper) {
    if (!lpLibFileName) return false;
    std::wstring lib(lpLibFileName);
    return (lib.find(targetLower) != std::wstring::npos || lib.find(targetUpper) != std::wstring::npos);
}

HMODULE WINAPI hooked_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    if (g_UseVkd3d && g_Vkd3dModule && IsTargetDll(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
        Log("[HOOK] LoadLibraryExW: Intercepted d3d12.dll -> Returning vkd3d-proton handle");
        return g_Vkd3dModule;
    }
    HMODULE hMod = orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
    if (hMod && IsTargetDll(lpLibFileName, L"nvapi64.dll", L"NVAPI64.DLL")) {
        HookNvapiIfLoaded(hMod);
    }
    return hMod;
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    if (g_UseVkd3d && g_Vkd3dModule && IsTargetDll(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) {
        Log("[HOOK] LoadLibraryW: Intercepted d3d12.dll -> Returning vkd3d-proton handle");
        return g_Vkd3dModule;
    }
    HMODULE hMod = orig_LoadLibraryW(lpLibFileName);
    if (hMod && IsTargetDll(lpLibFileName, L"nvapi64.dll", L"NVAPI64.DLL")) {
        HookNvapiIfLoaded(hMod);
    }
    return hMod;
}

// ============================================================================
// 5. Entry Point
// ============================================================================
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
                std::wstring vkd3dPath = g_SpooferDir + L"\\vkd3d\\d3d12.dll";
                g_Vkd3dModule = LoadLibraryW(vkd3dPath.c_str());
            }
        }

        Log("=== SpooferDLL v0.3 Attached (with Driver 617.00 Spoof) ===");

        if (MH_Initialize() == MH_OK) {
            // Hook D3D12
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                void* pCreateDevice = GetProcAddress(hD3D12, "D3D12CreateDevice");
                MH_CreateHook(pCreateDevice, &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }

            // Hook DXGI for UMD Driver Version
            HMODULE hDXGI = LoadLibraryW(L"dxgi.dll");
            if (hDXGI) {
                void* pCreateFactory1 = GetProcAddress(hDXGI, "CreateDXGIFactory1");
                MH_CreateHook(pCreateFactory1, &hooked_CreateDXGIFactory1, reinterpret_cast<void**>(&orig_CreateDXGIFactory1));
            }

            // Hook NVAPI if already loaded
            HMODULE hNvapi = GetModuleHandleW(L"nvapi64.dll");
            if (hNvapi) {
                HookNvapiIfLoaded(hNvapi);
            }

            // Hook LoadLibrary to catch late-loaded nvapi64.dll and d3d12.dll
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryExW", &hooked_LoadLibraryExW, reinterpret_cast<void**>(&orig_LoadLibraryExW));
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryW", &hooked_LoadLibraryW, reinterpret_cast<void**>(&orig_LoadLibraryW));

            MH_EnableHook(MH_ALL_HOOKS);
        }
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
