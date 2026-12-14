#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

static const GUID kIID_ID3D12Device1  = { 0x77acce80, 0x638e, 0x4e65, { 0x88, 0x95, 0xc1, 0xf2, 0x33, 0x86, 0x86, 0x3e } };
static const GUID kIID_ID3D12Device2  = { 0x30baa41e, 0xb15b, 0x475c, { 0xa0, 0xbb, 0x1a, 0xf5, 0xc5, 0xb6, 0x43, 0x28 } };
static const GUID kIID_ID3D12Device3  = { 0x81dadc15, 0x2bad, 0x4392, { 0x93, 0xc5, 0x10, 0x13, 0x45, 0xc4, 0xaa, 0x98 } };
static const GUID kIID_ID3D12Device4  = { 0xe865df17, 0xa9ee, 0x46f9, { 0xa4, 0x63, 0x30, 0x98, 0x31, 0x5a, 0xa2, 0xe5 } };
static const GUID kIID_ID3D12Device5  = { 0x0742a90b, 0xc387, 0x483f, { 0xb9, 0x46, 0x30, 0xa7, 0xe4, 0xe6, 0x14, 0x58 } };
static const GUID kIID_ID3D12Device6  = { 0xc70b221b, 0x40e4, 0x4a17, { 0x89, 0xaf, 0x02, 0x5a, 0x07, 0x27, 0xa6, 0xdc } };
static const GUID kIID_ID3D12Device7  = { 0x5c014b53, 0x68a1, 0x4b9b, { 0x8b, 0xd1, 0xdd, 0x60, 0x46, 0xb9, 0x35, 0x8b } };
static const GUID kIID_ID3D12Device8  = { 0x9218e6bb, 0xf944, 0x4f7e, { 0xa7, 0x5c, 0xb1, 0xb2, 0xc7, 0xb7, 0x01, 0xf3 } };
static const GUID kIID_ID3D12Device9  = { 0x4c80e962, 0xf032, 0x4f60, { 0xbc, 0x9e, 0xeb, 0xc2, 0xcf, 0xa1, 0xd8, 0x3c } };
static const GUID kIID_ID3D12Device10 = { 0x517f8718, 0xaa66, 0x49f9, { 0xb0, 0x2b, 0xa7, 0xab, 0x89, 0xc0, 0x60, 0x31 } };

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
PFN_CreateSwapChainForHwnd orig_CreateSwapChainForHwnd = nullptr;

bool g_DeviceVTableHooked = false;
bool g_SlDeviceHooked = false;
bool g_DxgiHooked = false;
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

std::string FeatureToString(D3D12_FEATURE f) {
    switch (f) {
        case D3D12_FEATURE_D3D12_OPTIONS:              return "D3D12_OPTIONS (0)";
        case D3D12_FEATURE_ARCHITECTURE:               return "ARCHITECTURE (1)";
        case D3D12_FEATURE_FEATURE_LEVELS:             return "FEATURE_LEVELS (2)";
        case D3D12_FEATURE_FORMAT_SUPPORT:             return "FORMAT_SUPPORT (3)";
        case D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS: return "MULTISAMPLE_QUALITY_LEVELS (4)";
        case D3D12_FEATURE_FORMAT_INFO:                return "FORMAT_INFO (5)";
        case D3D12_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT:return "GPU_VA_SUPPORT (6)";
        case D3D12_FEATURE_SHADER_MODEL:               return "SHADER_MODEL (7)";
        case D3D12_FEATURE_D3D12_OPTIONS1:             return "D3D12_OPTIONS1 (8)";
        case D3D12_FEATURE_D3D12_OPTIONS2:             return "D3D12_OPTIONS2 (10)";
        case D3D12_FEATURE_SHADER_CACHE:               return "SHADER_CACHE (11)";
        case D3D12_FEATURE_D3D12_OPTIONS3:             return "D3D12_OPTIONS3 (13)";
        case D3D12_FEATURE_D3D12_OPTIONS4:             return "D3D12_OPTIONS4 (15)";
        case D3D12_FEATURE_SERIALIZATION:              return "SERIALIZATION (16)";
        case D3D12_FEATURE_CROSS_NODE:                 return "CROSS_NODE (17)";
        case D3D12_FEATURE_D3D12_OPTIONS5:             return "D3D12_OPTIONS5 (18)";
        case D3D12_FEATURE_D3D12_OPTIONS6:             return "D3D12_OPTIONS6 (20)";
        case D3D12_FEATURE_D3D12_OPTIONS7:             return "D3D12_OPTIONS7 (22)";
        case D3D12_FEATURE_D3D12_OPTIONS8:             return "D3D12_OPTIONS8 (24)";
        case D3D12_FEATURE_D3D12_OPTIONS9:             return "D3D12_OPTIONS9 (25)";
        case D3D12_FEATURE_D3D12_OPTIONS10:            return "D3D12_OPTIONS10 (26)";
        case D3D12_FEATURE_D3D12_OPTIONS11:            return "D3D12_OPTIONS11 (27)";
        case D3D12_FEATURE_D3D12_OPTIONS12:            return "D3D12_OPTIONS12 (28)";
        default: {
            std::ostringstream oss;
            oss << "FEATURE_ID_" << static_cast<int>(f);
            return oss.str();
        }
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
    std::string modStr(modName);
    if (modStr == "UNKNOWN") return EXCEPTION_CONTINUE_SEARCH;

    PCONTEXT ctx = pEx->ContextRecord;
    if (code == 0xC0000005 && ctx->Rcx == 0 && offset == 0x16792b02) {
        ctx->Rax = 0;
        ctx->Rip += 29;
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    ULONG_PTR faultAddr = (pEx->ExceptionRecord->NumberParameters >= 2) ? pEx->ExceptionRecord->ExceptionInformation[1] : 0;
    std::ostringstream oss;
    oss << "[EXCEPTION] Code=0x" << std::hex << code << " at " << modStr << " + 0x" << offset
        << " | FaultAddr=0x" << faultAddr << " | RCX=0x" << ctx->Rcx;
    Log(oss.str());
    return EXCEPTION_CONTINUE_SEARCH;
}

bool SameGuid(const GUID& a, const GUID& b) {
    return a.Data1 == b.Data1 && a.Data2 == b.Data2 && a.Data3 == b.Data3 &&
           a.Data4[0] == b.Data4[0] && a.Data4[1] == b.Data4[1] &&
           a.Data4[2] == b.Data4[2] && a.Data4[3] == b.Data4[3] &&
           a.Data4[4] == b.Data4[4] && a.Data4[5] == b.Data4[5] &&
           a.Data4[6] == b.Data4[6] && a.Data4[7] == b.Data4[7];
}

bool IsTargetDeviceGuid(const GUID& riid) {
    return (SameGuid(riid, kIID_ID3D12Device1) || SameGuid(riid, kIID_ID3D12Device2) ||
            SameGuid(riid, kIID_ID3D12Device3) || SameGuid(riid, kIID_ID3D12Device4) ||
            SameGuid(riid, kIID_ID3D12Device5) || SameGuid(riid, kIID_ID3D12Device6) ||
            SameGuid(riid, kIID_ID3D12Device7) || SameGuid(riid, kIID_ID3D12Device8) ||
            SameGuid(riid, kIID_ID3D12Device9) || SameGuid(riid, kIID_ID3D12Device10));
}

HRESULT WINAPI hooked_DeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_DeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv && IsTargetDeviceGuid(riid)) {
        pThis->AddRef();
        *ppv = pThis;
        return S_OK;
    }
    return hr;
}

HRESULT WINAPI hooked_SlDeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_SlDeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv && IsTargetDeviceGuid(riid)) {
        pThis->AddRef();
        *ppv = pThis;
        return S_OK;
    }
    return hr;
}

HRESULT WINAPI hooked_CreateSwapChainForHwnd(IDXGIFactory2* pThis, IUnknown* pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc, IDXGIOutput* pRestrictToOutput, IDXGISwapChain1** ppSwapChain) {
    if (pDesc) {
        DXGI_SWAP_CHAIN_DESC1 safeDesc = *pDesc;
        safeDesc.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        HRESULT hr = orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, &safeDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
        Log("[DXGI] CreateSwapChainForHwnd(Fmt=" + std::to_string(safeDesc.Format) + ") -> " + HexHr(hr));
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
    if (!pFeatureSupportData) {
        Log("[CAP] " + FeatureToString(Feature) + " (null data) -> " + HexHr(hr));
        return hr;
    }

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pFeatureSupportData);
        pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_2;
        hr = S_OK;
        Log("[CAP] D3D12_OPTIONS -> ResourceBindingTier=TIER_2, hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_FEATURE_LEVELS) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pFeatureSupportData);
        pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_0;
        hr = S_OK;
        Log("[CAP] FEATURE_LEVELS -> MaxSupportedFeatureLevel=12_0, hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pFeatureSupportData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
        }
        Log("[CAP] SHADER_MODEL -> SM_6_6 (0x66), hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pFeatureSupportData);
        pOpts1->WaveOps = TRUE;
        if (pOpts1->WaveLaneCountMin < 32) pOpts1->WaveLaneCountMin = 32;
        if (pOpts1->WaveLaneCountMax < 32) pOpts1->WaveLaneCountMax = 32;
        hr = S_OK;
        Log("[CAP] D3D12_OPTIONS1 -> WaveOps=TRUE, Lanes=" + std::to_string(pOpts1->WaveLaneCountMin) + "-" + std::to_string(pOpts1->WaveLaneCountMax) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS3 && SUCCEEDED(hr)) {
        auto* pOpts3 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS3*>(pFeatureSupportData);
        pOpts3->CastingFullyTypedFormatSupported = TRUE;
        Log("[CAP] D3D12_OPTIONS3 -> CastingFullyTypedFormatSupported=TRUE, hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS4 && SUCCEEDED(hr)) {
        auto* pOpts4 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS4*>(pFeatureSupportData);
        pOpts4->MSAA64KBAlignedTextureSupported = TRUE;
        if (pOpts4->SharedResourceCompatibilityTier < D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1) {
            pOpts4->SharedResourceCompatibilityTier = D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1;
        }
        Log("[CAP] D3D12_OPTIONS4 -> SharedTier=" + std::to_string(pOpts4->SharedResourceCompatibilityTier) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS5 && SUCCEEDED(hr)) {
        auto* pOpts5 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS5*>(pFeatureSupportData);
        Log("[CAP] D3D12_OPTIONS5 -> RaytracingTier=" + std::to_string(pOpts5->RaytracingTier) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS7 && SUCCEEDED(hr)) {
        auto* pOpts7 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS7*>(pFeatureSupportData);
        Log("[CAP] D3D12_OPTIONS7 -> MeshShaderTier=" + std::to_string(pOpts7->MeshShaderTier) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS9 && SUCCEEDED(hr)) {
        auto* pOpts9 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS9*>(pFeatureSupportData);
        Log("[CAP] D3D12_OPTIONS9 -> AtomicInt64OnDescriptorHeap=" + std::to_string(pOpts9->AtomicInt64OnDescriptorHeapSupported) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS11 && SUCCEEDED(hr)) {
        auto* pOpts11 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS11*>(pFeatureSupportData);
        Log("[CAP] D3D12_OPTIONS11 -> AtomicInt64OnTypedResource=" + std::to_string(pOpts11->AtomicInt64OnTypedResourceSupported) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_ROOT_SIGNATURE && SUCCEEDED(hr)) {
        auto* pRS = static_cast<D3D12_FEATURE_DATA_ROOT_SIGNATURE*>(pFeatureSupportData);
        if (pRS->HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1) {
            pRS->HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
        }
        Log("[CAP] ROOT_SIGNATURE -> Version=" + std::to_string(pRS->HighestVersion) + ", hr=" + HexHr(hr));
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        Log("[CAP] D3D12_OPTIONS12 (unforced) -> hr=" + HexHr(hr));
    }
    else {
        Log("[CAP] " + FeatureToString(Feature) + " -> hr=" + HexHr(hr));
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
        Log("[HOOK] Installed v4.1 (12_0 / SM6.6 / BindingTier2 / WaveOps) + Detailed Cap Logger");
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

        Log("=== SpooferDLL v4.1 (12_0 / SM6.6 / BindingTier2) Attached ===");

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
