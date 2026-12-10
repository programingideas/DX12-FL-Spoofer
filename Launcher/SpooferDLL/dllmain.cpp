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
typedef HRESULT(WINAPI* PFN_CreatePipelineState)(ID3D12Device2*, const D3D12_PIPELINE_STATE_STREAM_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandQueue)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
typedef void(WINAPI* PFN_ExecuteCommandLists)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateSwapChainForHwnd)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
typedef BOOL(WINAPI* PFN_TerminateProcess)(HANDLE, UINT);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreatePipelineState orig_CreatePipelineState = nullptr;
PFN_CreateCommandQueue orig_CreateCommandQueue = nullptr;
PFN_ExecuteCommandLists orig_ExecuteCommandLists = nullptr;
PFN_CreateSwapChainForHwnd orig_CreateSwapChainForHwnd = nullptr;
PFN_TerminateProcess orig_TerminateProcess = nullptr;

bool g_DeviceVTableHooked = false;
bool g_DxgiHooked = false;
bool g_QueueHooked = false;
volatile LONG g_PsoCounter = 0;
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
    oss << "[CRASH] Code=0x" << std::hex << code << " at " << modName << " + 0x" << offset;
    Log(oss.str());
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI hooked_TerminateProcess(HANDLE hProcess, UINT uExitCode) {
    if (hProcess == GetCurrentProcess()) {
        Log("[TERMINATE] Game called TerminateProcess(" + std::to_string(uExitCode) + ") after PSO #" + std::to_string(g_PsoCounter));
    }
    return orig_TerminateProcess(hProcess, uExitCode);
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
        return hr;
    }
    return orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
}

void WINAPI hooked_ExecuteCommandLists(ID3D12CommandQueue* pThis, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists) {
    static bool s_firstExec = false;
    if (!s_firstExec) {
        s_firstExec = true;
        Log("[GPU] First ExecuteCommandLists submitted (Num=" + std::to_string(NumCommandLists) + ")!");
    }
    orig_ExecuteCommandLists(pThis, NumCommandLists, ppCommandLists);
}

HRESULT WINAPI hooked_CreateCommandQueue(ID3D12Device* pThis, const D3D12_COMMAND_QUEUE_DESC* pDesc, REFIID riid, void** ppQueue) {
    HRESULT hr = orig_CreateCommandQueue(pThis, pDesc, riid, ppQueue);
    if (SUCCEEDED(hr) && ppQueue && *ppQueue && !g_QueueHooked) {
        g_QueueHooked = true;
        void** qVt = *reinterpret_cast<void***>(*ppQueue);
        if (MH_CreateHook(*(qVt + 10), &hooked_ExecuteCommandLists, reinterpret_cast<void**>(&orig_ExecuteCommandLists)) == MH_OK) {
            MH_EnableHook(*(qVt + 10));
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreatePipelineState(ID3D12Device2* pThis, const D3D12_PIPELINE_STATE_STREAM_DESC* pDesc, REFIID riid, void** ppPSO) {
    LONG idx = InterlockedIncrement(&g_PsoCounter);
    HRESULT hr = orig_CreatePipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr)) {
        Log("[FAIL] PSO #" + std::to_string(idx) + " failed -> " + HexHr(hr));
    }
    return hr;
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

void InstallDeviceVTableHooks(void* pDev) {
    if (!pDev || g_DeviceVTableHooked) return;
    g_DeviceVTableHooked = true;
    void** vt = *reinterpret_cast<void***>(pDev);

    MH_CreateHook(*(vt + 8), &hooked_CreateCommandQueue, reinterpret_cast<void**>(&orig_CreateCommandQueue));
    MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
    ID3D12Device2* pDev2 = nullptr;
    if (SUCCEEDED(static_cast<IUnknown*>(pDev)->QueryInterface(__uuidof(ID3D12Device2), reinterpret_cast<void**>(&pDev2))) && pDev2) {
        void** vt2 = *reinterpret_cast<void***>(pDev2);
        MH_CreateHook(*(vt2 + 47), &hooked_CreatePipelineState, reinterpret_cast<void**>(&orig_CreatePipelineState));
        pDev2->Release();
    }
    MH_EnableHook(MH_ALL_HOOKS);
    Log("[HOOK] Installed PSO + ExecuteCommandLists + VEH Driver Crash Catcher");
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

        Log("=== SpooferDLL v2.3 (PSO Counter + ExecuteCommandLists + VEH Driver Tracer) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_CreateHookApi(L"kernelbase.dll", "TerminateProcess", &hooked_TerminateProcess, reinterpret_cast<void**>(&orig_TerminateProcess));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}
