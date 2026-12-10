#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include <iomanip>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(WINAPI* PFN_QueryInterface)(IUnknown*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateSwapChainForHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_D3D12CreateDevice orig_SlD3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_QueryInterface orig_DeviceQueryInterface = nullptr;
PFN_QueryInterface orig_SlDeviceQueryInterface = nullptr;
PFN_QueryInterface orig_SwapChainQueryInterface = nullptr;
PFN_CreateSwapChainForHwnd orig_CreateSwapChainForHwnd = nullptr;

bool g_DeviceVTableHooked = false;
bool g_SlDeviceHooked = false;
bool g_DxgiHooked = false;
bool g_SwapChainQIHooked = false;
std::wstring g_SpooferDir;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

std::string HexHr(HRESULT hr) {
    std::ostringstream oss;
    oss << "0x" << std::hex << static_cast<unsigned int>(hr);
    return oss.str();
}

std::string GuidToStr(REFIID riid) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0')
        << "{" << std::setw(8) << riid.Data1 << "-"
        << std::setw(4) << riid.Data2 << "-"
        << std::setw(4) << riid.Data3 << "-"
        << std::setw(2) << (int)riid.Data4[0] << std::setw(2) << (int)riid.Data4[1] << "-"
        << std::setw(2) << (int)riid.Data4[2] << std::setw(2) << (int)riid.Data4[3]
        << std::setw(2) << (int)riid.Data4[4] << std::setw(2) << (int)riid.Data4[5]
        << std::setw(2) << (int)riid.Data4[6] << std::setw(2) << (int)riid.Data4[7] << "}";
    return oss.str();
}

LONG CALLBACK CrashTracerHandler(PEXCEPTION_POINTERS pEx) {
    DWORD code = pEx->ExceptionRecord->ExceptionCode;
    if (code == 0x406D1388 || code == DBG_PRINTEXCEPTION_C || code == STATUS_BREAKPOINT) {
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
    std::string modStr(modName);
    if (modStr == "UNKNOWN") return EXCEPTION_CONTINUE_SEARCH;

    ULONG_PTR faultAddr = (pEx->ExceptionRecord->NumberParameters >= 2) ? pEx->ExceptionRecord->ExceptionInformation[1] : 0;
    PCONTEXT ctx = pEx->ContextRecord;
    std::ostringstream oss;
    oss << "[EXCEPTION] Code=0x" << std::hex << code << " at " << modStr << " + 0x" << offset
        << " | FaultAddr=0x" << faultAddr << " | RCX=0x" << ctx->Rcx;
    Log(oss.str());
    return EXCEPTION_CONTINUE_SEARCH;
}

bool IsDeviceOrSwapChainGuid(REFIID riid) {
    return (riid == __uuidof(ID3D12Device1) || riid == __uuidof(ID3D12Device2) || riid == __uuidof(ID3D12Device3) ||
            riid == __uuidof(ID3D12Device4) || riid == __uuidof(ID3D12Device5) || riid == __uuidof(ID3D12Device6) ||
            riid == __uuidof(ID3D12Device7) || riid == __uuidof(ID3D12Device8) || riid == __uuidof(ID3D12Device9) ||
            riid == __uuidof(ID3D12Device10) || riid == __uuidof(IDXGISwapChain1) || riid == __uuidof(IDXGISwapChain2) ||
            riid == __uuidof(IDXGISwapChain3) || riid == __uuidof(IDXGISwapChain4));
}

HRESULT WINAPI hooked_DeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_DeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv) {
        if (IsDeviceOrSwapChainGuid(riid)) {
            pThis->AddRef();
            *ppv = pThis;
            Log("[HOOK] Spoofed Core Device QI -> " + GuidToStr(riid));
            return S_OK;
        }
        Log("[QI-FAIL] Core Device QI -> " + GuidToStr(riid));
    }
    return hr;
}

HRESULT WINAPI hooked_SlDeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_SlDeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv) {
        if (IsDeviceOrSwapChainGuid(riid)) {
            pThis->AddRef();
            *ppv = pThis;
            Log("[HOOK] Spoofed Streamline Device QI -> " + GuidToStr(riid));
            return S_OK;
        }
        Log("[QI-FAIL] Streamline Device QI -> " + GuidToStr(riid));
    }
    return hr;
}

HRESULT WINAPI hooked_SwapChainQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_SwapChainQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv) {
        if (IsDeviceOrSwapChainGuid(riid)) {
            pThis->AddRef();
            *ppv = pThis;
            Log("[HOOK] Spoofed SwapChain QI -> " + GuidToStr(riid));
            return S_OK;
        }
        Log("[QI-FAIL] SwapChain QI -> " + GuidToStr(riid));
    }
    return hr;
}

DXGI_FORMAT ClampSwapChainFormat(DXGI_FORMAT fmt) {
    if (fmt == DXGI_FORMAT_R10G10B10A2_UNORM || fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    return fmt;
}

HRESULT WINAPI hooked_CreateSwapChainForHwnd(IDXGIFactory2* pThis, IUnknown* pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc, IDXGIOutput* pRestrictToOutput, IDXGISwapChain1** ppSwapChain) {
    if (pDesc) {
        DXGI_SWAP_CHAIN_DESC1 safeDesc = *pDesc;
        safeDesc.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        safeDesc.Format = ClampSwapChainFormat(safeDesc.Format);
        HRESULT hr = orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, &safeDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
        Log("[DXGI] CreateSwapChainForHwnd -> " + HexHr(hr));
        if (SUCCEEDED(hr) && ppSwapChain && *ppSwapChain && !g_SwapChainQIHooked) {
            g_SwapChainQIHooked = true;
            void** scVt = *reinterpret_cast<void***>(*ppSwapChain);
            if (MH_CreateHook(*(scVt + 0), &hooked_SwapChainQueryInterface, reinterpret_cast<void**>(&orig_SwapChainQueryInterface)) == MH_OK) {
                MH_EnableHook(*(scVt + 0));
            }
        }
        return hr;
    }
    return orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
}

void InstallRealSystemDxgiHooks() {
    if (g_DxgiHooked) return;
    g_DxgiHooked = true;
    wchar_t sysDir[MAX_PATH];
    GetSystemDirectoryW(sysDir, MAX_PATH);
    HMODULE hSysDxgi = LoadLibraryW((std::wstring(sysDir) + L"\\dxgi.dll").c_str());
    if (!hSysDxgi) return;
    auto fnCreateFac2 = reinterpret_cast<PFN_CreateDXGIFactory2>(GetProcAddress(hSysDxgi, "CreateDXGIFactory2"));
    if (!fnCreateFac2) return;
    IDXGIFactory2* pFac2 = nullptr;
    if (SUCCEEDED(fnCreateFac2(0, __uuidof(IDXGIFactory2), reinterpret_cast<void**>(&pFac2))) && pFac2) {
        void** facVt = *reinterpret_cast<void***>(pFac2);
        MH_CreateHook(*(facVt + 15), &hooked_CreateSwapChainForHwnd, reinterpret_cast<void**>(&orig_CreateSwapChainForHwnd));
        MH_EnableHook(*(facVt + 15));
        pFac2->Release();
    }
}

HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pFeatureSupportData, UINT FeatureSupportDataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pFeatureSupportData, FeatureSupportDataSize);
    if (!pFeatureSupportData) return hr;

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS && SUCCEEDED(hr)) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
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
        if (FAILED(hr) || !pOpts12->RelaxedFormatCastingSupported) {
            pOpts12->RelaxedFormatCastingSupported = TRUE;
            hr = S_OK;
        }
    }
    return hr;
}

D3D_FEATURE_LEVEL DetectNativeMaxFeatureLevel(IUnknown* pAdapter) {
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_1;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_12_0;
    if (SUCCEEDED(orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_1, __uuidof(ID3D12Device), nullptr))) return D3D_FEATURE_LEVEL_11_1;
    return D3D_FEATURE_LEVEL_11_0;
}

HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    InstallRealSystemDxgiHooks();

    D3D_FEATURE_LEVEL actualLevel = MinimumFeatureLevel;
    D3D_FEATURE_LEVEL nativeMax = DetectNativeMaxFeatureLevel(pAdapter);
    if (MinimumFeatureLevel > nativeMax) actualLevel = nativeMax;

    HRESULT hr = orig_D3D12CreateDevice(pAdapter, actualLevel, riid, ppDevice);
    if (FAILED(hr) && actualLevel != D3D_FEATURE_LEVEL_11_0) {
        hr = orig_D3D12CreateDevice(pAdapter, D3D_FEATURE_LEVEL_11_0, riid, ppDevice);
    }

    if (SUCCEEDED(hr) && ppDevice && *ppDevice && !g_DeviceVTableHooked) {
        g_DeviceVTableHooked = true;
        void** vt = *reinterpret_cast<void***>(*ppDevice);
        MH_CreateHook(*(vt + 0), &hooked_DeviceQueryInterface, reinterpret_cast<void**>(&orig_DeviceQueryInterface));
        MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
        MH_EnableHook(MH_ALL_HOOKS);
        Log("[HOOK] Installed Core Device QI + CheckFeatureSupport Shield");
    }
    return hr;
}

HRESULT WINAPI hooked_SlD3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice) {
    HRESULT hr = orig_SlD3D12CreateDevice(pAdapter, MinimumFeatureLevel, riid, ppDevice);
    if (SUCCEEDED(hr) && ppDevice && *ppDevice && !g_SlDeviceHooked) {
        g_SlDeviceHooked = true;
        void** slVt = *reinterpret_cast<void***>(*ppDevice);
        if (MH_CreateHook(*(slVt + 0), &hooked_SlDeviceQueryInterface, reinterpret_cast<void**>(&orig_SlDeviceQueryInterface)) == MH_OK) {
            MH_EnableHook(*(slVt + 0));
            Log("[HOOK] Installed Streamline Proxy Device QI Shield!");
        }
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

        Log("=== SpooferDLL v2.8 (Streamline + Core Device & SwapChain QI Shield) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_CreateHookApi(L"sl.interposer.dll", "D3D12CreateDevice", &hooked_SlD3D12CreateDevice, reinterpret_cast<void**>(&orig_SlD3D12CreateDevice));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
