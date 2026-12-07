#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

#ifndef D3D_FEATURE_LEVEL_12_2
#define D3D_FEATURE_LEVEL_12_2 ((D3D_FEATURE_LEVEL)0xc200)
#endif

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_D3D12GetInterface)(REFCLSID, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateSwapChainForHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);
typedef HMODULE(WINAPI* PFN_GetModuleHandleW)(LPCWSTR);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_D3D12GetInterface orig_D3D12GetInterface = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreateDXGIFactory orig_CreateDXGIFactory = nullptr;
PFN_CreateDXGIFactory1 orig_CreateDXGIFactory1 = nullptr;
PFN_CreateDXGIFactory2 orig_CreateDXGIFactory2 = nullptr;
PFN_CreateSwapChainForHwnd orig_CreateSwapChainForHwnd = nullptr;
PFN_LoadLibraryExW orig_LoadLibraryExW = nullptr;
PFN_LoadLibraryW orig_LoadLibraryW = nullptr;
PFN_GetModuleHandleW orig_GetModuleHandleW = nullptr;

bool g_UseVkd3d = false;
bool g_Vkd3dLoaded = false;
bool g_LoadingVkd3dNow = false;
HMODULE g_Vkd3dModule = nullptr;
HMODULE g_Vkd3dCoreModule = nullptr;
HMODULE g_Vkd3dDxgiModule = nullptr;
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

void EnsureVkd3dLoaded() {
    if (g_Vkd3dLoaded || g_LoadingVkd3dNow || !g_UseVkd3d) return;
    g_LoadingVkd3dNow = true;

    std::wstring vkd3dDir = g_SpooferDir + L"\\vkd3d";
    std::wstring cacheDir = vkd3dDir + L"\\cache";
    CreateDirectoryW(cacheDir.c_str(), NULL);

    SetEnvironmentVariableW(L"VKD3D_FEATURE_LEVEL", L"12_1");
    SetEnvironmentVariableW(L"VKD3D_CONFIG", L"no_dxr,no_upload_hvv,force_static_cbv,pipeline_library_app_cache");
    SetEnvironmentVariableW(L"VKD3D_DISABLE_EXTENSIONS", L"VK_EXT_descriptor_buffer,VK_EXT_extended_dynamic_state3,VK_KHR_push_descriptor");
    SetEnvironmentVariableW(L"VKD3D_SHADER_CACHE_PATH", cacheDir.c_str());

    g_Vkd3dDxgiModule = orig_LoadLibraryExW((vkd3dDir + L"\\dxgi.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    g_Vkd3dCoreModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12core.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    g_Vkd3dModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    g_LoadingVkd3dNow = false;
    g_Vkd3dLoaded = true;

    if (g_Vkd3dModule && g_Vkd3dCoreModule) {
        Log("[HOOK] Proton-Mode Ready: Loaded vkd3d (Maxwell Safe Ext) + SwapChain Bridge!");
    } else {
        Log("[ERROR] Failed to load vkd3d\\d3d12.dll or d3d12core.dll!");
    }
}

HRESULT WINAPI hooked_D3D12GetInterface(REFCLSID rclsid, REFIID riid, void** ppvDebug) {
    if (g_UseVkd3d) {
        Log("[HOOK] D3D12GetInterface -> E_NOINTERFACE");
        return E_NOINTERFACE;
    }
    return orig_D3D12GetInterface ? orig_D3D12GetInterface(rclsid, riid, ppvDebug) : E_NOINTERFACE;
}

D3D_FEATURE_LEVEL DetectNativeMaxFeatureLevel(IUnknown* pAdapter) {
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_1;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_0;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_11_1;
    return D3D_FEATURE_LEVEL_11_0;
}
HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pFeatureSupportData, FeatureSupportDataSize);
    if (!pFeatureSupportData) return hr;

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS && SUCCEEDED(hr)) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
        if (pOpts->TiledResourcesTier < D3D12_TILED_RESOURCES_TIER_1) pOpts->TiledResourcesTier = D3D12_TILED_RESOURCES_TIER_1;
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
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS3 && SUCCEEDED(hr)) {
        auto* pOpts3 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS3*>(pFeatureSupportData);
        pOpts3->CastingFullyTypedFormatSupported = TRUE;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS4 && SUCCEEDED(hr)) {
        auto* pOpts4 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS4*>(pFeatureSupportData);
        pOpts4->MSAA64KBAlignedTextureSupported = TRUE;
        if (pOpts4->SharedResourceCompatibilityTier < D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1) pOpts4->SharedResourceCompatibilityTier = D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1;
    }
    else if (Feature == D3D12_FEATURE_ROOT_SIGNATURE && SUCCEEDED(hr)) {
        auto* pRS = static_cast<D3D12_FEATURE_DATA_ROOT_SIGNATURE*>(pFeatureSupportData);
        if (pRS->HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1) pRS->HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        auto* pOpts12 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS12*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts12->EnhancedBarriersSupported) { pOpts12->EnhancedBarriersSupported = TRUE; hr = S_OK; }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateSwapChainForHwnd(IDXGIFactory2* pThis, IUnknown* pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc, IDXGIOutput* pRestrictToOutput, IDXGISwapChain1** ppSwapChain) {
    Log("[CALL] CreateSwapChainForHwnd entered");
    if (g_UseVkd3d && g_Vkd3dDxgiModule) {
        auto fnCreateFac2 = (PFN_CreateDXGIFactory2)GetProcAddress(g_Vkd3dDxgiModule, "CreateDXGIFactory2");
        if (fnCreateFac2) {
            IDXGIFactory2* pVkFac = nullptr;
            if (SUCCEEDED(fnCreateFac2(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&pVkFac))) && pVkFac) {
                HRESULT hr = pVkFac->CreateSwapChainForHwnd(pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
                pVkFac->Release();
                Log("[STEP] NativeVkSwapChain CreateSwapChainForHwnd HRESULT: " + std::to_string(hr));
                return hr;
            }
        }
    }
    return orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
}

void HookFactoryVTable(void* pFactory) {
    if (!pFactory || orig_CreateSwapChainForHwnd) return;
    IDXGIFactory2* pFac2 = nullptr;
    if (SUCCEEDED(static_cast<IUnknown*>(pFactory)->QueryInterface(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&pFac2))) && pFac2) {
        void** vtable = *reinterpret_cast<void***>(pFac2);
        void* pCreateSC = *(vtable + 15);
        if (MH_CreateHook(pCreateSC, &hooked_CreateSwapChainForHwnd, reinterpret_cast<void**>(&orig_CreateSwapChainForHwnd)) == MH_OK) {
            MH_EnableHook(pCreateSC);
            Log("[HOOK] Installed IDXGIFactory2::CreateSwapChainForHwnd VTable hook");
        }
        pFac2->Release();
    }
}

HRESULT WINAPI hooked_CreateDXGIFactory(REFIID riid, void** ppFactory) {
    HRESULT hr = orig_CreateDXGIFactory(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) HookFactoryVTable(*ppFactory);
    return hr;
}

HRESULT WINAPI hooked_CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    HRESULT hr = orig_CreateDXGIFactory1(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) HookFactoryVTable(*ppFactory);
    return hr;
}

HRESULT WINAPI hooked_CreateDXGIFactory2(UINT Flags, REFIID riid, void** ppFactory) {
    HRESULT hr = orig_CreateDXGIFactory2(Flags, riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory) HookFactoryVTable(*ppFactory);
    return hr;
}
HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    Log("[CALL] D3D12CreateDevice entered");
    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;

    if (g_UseVkd3d) {
        EnsureVkd3dLoaded();
        if (g_Vkd3dModule) {
            auto vkd3dCreate = (PFN_D3D12CreateDevice)GetProcAddress(g_Vkd3dModule, "D3D12CreateDevice");
            if (vkd3dCreate) {
                HRESULT hrVk = vkd3dCreate(nullptr, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
                Log("[STEP] vkd3dCreate returned HRESULT: " + std::to_string(hrVk));
                if (SUCCEEDED(hrVk)) {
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
            }
        }
    }

    D3D_FEATURE_LEVEL nativeMax = DetectNativeMaxFeatureLevel(pAdapter);
    if (MinimumFeatureLevel > nativeMax) actualLevel = nativeMax;
    HRESULT hr = orig_D3D12CreateDevice(pAdapter, actualLevel, riid, ppDevice);
    if (FAILED(hr) && actualLevel != D3D_FEATURE_LEVEL_11_0) {
        hr = orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
    }
    Log("[STEP] orig_D3D12CreateDevice returned HRESULT: " + std::to_string(hr));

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

HMODULE ResolveVkd3dRedirect(LPCWSTR lpLibFileName) {
    if (!g_UseVkd3d || g_LoadingVkd3dNow || !lpLibFileName) return nullptr;
    if (ContainsIgnoreCase(lpLibFileName, L"d3d12core.dll", L"D3D12Core.dll")) { EnsureVkd3dLoaded(); return g_Vkd3dCoreModule; }
    if (ContainsIgnoreCase(lpLibFileName, L"d3d12.dll", L"D3D12.dll")) { EnsureVkd3dLoaded(); return g_Vkd3dModule; }
    return nullptr;
}

HMODULE WINAPI hooked_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    HMODULE redir = ResolveVkd3dRedirect(lpLibFileName);
    if (redir) return redir;
    return orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    HMODULE redir = ResolveVkd3dRedirect(lpLibFileName);
    if (redir) return redir;
    return orig_LoadLibraryW(lpLibFileName);
}

HMODULE WINAPI hooked_GetModuleHandleW(LPCWSTR lpModuleName) {
    HMODULE redir = ResolveVkd3dRedirect(lpModuleName);
    if (redir) return redir;
    return orig_GetModuleHandleW(lpModuleName);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        std::wstring dllPath(MAX_PATH, L'\0');
        DWORD len = GetModuleFileNameW(hModule, dllPath.data(), MAX_PATH);
        dllPath.resize(len);
        g_SpooferDir = dllPath.substr(0, dllPath.find_last_of(L"\\/"));

        AddVectoredExceptionHandler(1, CrashTracerHandler);

        std::wstring envBuf(16, L'\0');
        DWORD envLen = GetEnvironmentVariableW(L"SPOOFER_USE_VKD3D", envBuf.data(), 16);
        if (envLen > 0) {
            envBuf.resize(envLen);
            if (envBuf == L"1") g_UseVkd3d = true;
        }

        Log("=== SpooferDLL v0.9.4 (Clean Full Build + TiledTier1) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
                void* pGetInterface = GetProcAddress(hD3D12, "D3D12GetInterface");
                if (pGetInterface) MH_CreateHook(pGetInterface, &hooked_D3D12GetInterface, reinterpret_cast<void**>(&orig_D3D12GetInterface));
            }
            HMODULE hDxgi = LoadLibraryW(L"dxgi.dll");
            if (hDxgi) {
                MH_CreateHook(GetProcAddress(hDxgi, "CreateDXGIFactory"), &hooked_CreateDXGIFactory, reinterpret_cast<void**>(&orig_CreateDXGIFactory));
                MH_CreateHook(GetProcAddress(hDxgi, "CreateDXGIFactory1"), &hooked_CreateDXGIFactory1, reinterpret_cast<void**>(&orig_CreateDXGIFactory1));
                MH_CreateHook(GetProcAddress(hDxgi, "CreateDXGIFactory2"), &hooked_CreateDXGIFactory2, reinterpret_cast<void**>(&orig_CreateDXGIFactory2));
            }
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryExW", &hooked_LoadLibraryExW, reinterpret_cast<void**>(&orig_LoadLibraryExW));
            MH_CreateHookApi(L"kernelbase.dll", "LoadLibraryW", &hooked_LoadLibraryW, reinterpret_cast<void**>(&orig_LoadLibraryW));
            MH_CreateHookApi(L"kernelbase.dll", "GetModuleHandleW", &hooked_GetModuleHandleW, reinterpret_cast<void**>(&orig_GetModuleHandleW));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
