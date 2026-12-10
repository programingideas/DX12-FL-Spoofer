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
typedef HRESULT(WINAPI* PFN_DeviceQueryInterface)(IUnknown*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CmdListQueryInterface)(IUnknown*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandList)(ID3D12Device*, UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**);
typedef VOID(WINAPI* PFN_RaiseFailFastException)(PEXCEPTION_RECORD, PCONTEXT, DWORD);
typedef BOOL(WINAPI* PFN_TerminateProcess)(HANDLE, UINT);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_DeviceQueryInterface orig_DeviceQueryInterface = nullptr;
PFN_CmdListQueryInterface orig_CmdListQueryInterface = nullptr;
PFN_CreateCommandList orig_CreateCommandList = nullptr;
PFN_RaiseFailFastException orig_RaiseFailFastException = nullptr;
PFN_TerminateProcess orig_TerminateProcess = nullptr;

bool g_DeviceVTableHooked = false;
bool g_CmdListVTableHooked = false;
std::wstring g_SpooferDir;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

std::string GuidToString(REFIID riid) {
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

VOID WINAPI hooked_RaiseFailFastException(PEXCEPTION_RECORD pExRec, PCONTEXT pCtx, DWORD dwFlags) {
    Log("[ABORT] Game called RaiseFailFastException!");
    orig_RaiseFailFastException(pExRec, pCtx, dwFlags);
}

BOOL WINAPI hooked_TerminateProcess(HANDLE hProcess, UINT uExitCode) {
    if (hProcess == GetCurrentProcess()) {
        Log("[ABORT] Game called TerminateProcess with exit code: " + std::to_string(uExitCode));
    }
    return orig_TerminateProcess(hProcess, uExitCode);
}

HRESULT WINAPI hooked_DeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_DeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr)) {
        Log("[QI-FAIL] ID3D12Device::QueryInterface FAILED for GUID: " + GuidToString(riid));
    }
    return hr;
}

HRESULT WINAPI hooked_CmdListQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_CmdListQueryInterface(pThis, riid, ppv);
    if (FAILED(hr)) {
        Log("[QI-FAIL] ID3D12CommandList::QueryInterface FAILED for GUID: " + GuidToString(riid));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommandList(ID3D12Device* pThis, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pPSO, REFIID riid, void** ppList) {
    HRESULT hr = orig_CreateCommandList(pThis, nodeMask, type, pAlloc, pPSO, riid, ppList);
    if (FAILED(hr)) {
        Log("[FAIL] CreateCommandList FAILED for GUID: " + GuidToString(riid));
    } else if (ppList && *ppList && !g_CmdListVTableHooked) {
        g_CmdListVTableHooked = true;
        void** vt = *reinterpret_cast<void***>(*ppList);
        if (MH_CreateHook(*(vt + 0), &hooked_CmdListQueryInterface, reinterpret_cast<void**>(&orig_CmdListQueryInterface)) == MH_OK) {
            MH_EnableHook(*(vt + 0));
        }
    }
    return hr;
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
    // Leave EnhancedBarriersSupported as native FALSE on Maxwell 1.0 so RE9 uses standard ResourceBarrier!
    return hr;
}

void InstallDeviceVTableHooks(void* pDev) {
    if (!pDev || g_DeviceVTableHooked) return;
    g_DeviceVTableHooked = true;
    void** vt = *reinterpret_cast<void***>(pDev);

    MH_CreateHook(*(vt + 0), &hooked_DeviceQueryInterface, reinterpret_cast<void**>(&orig_DeviceQueryInterface));
    MH_CreateHook(*(vt + 12), &hooked_CreateCommandList, reinterpret_cast<void**>(&orig_CreateCommandList));
    MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
    MH_EnableHook(MH_ALL_HOOKS);
    Log("[HOOK] Installed Device + CmdList QueryInterface & Safe-Barriers Hook");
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

        Log("=== SpooferDLL v1.4 (Safe Barriers + QueryInterface GUID Tracer) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_CreateHookApi(L"kernelbase.dll", "RaiseFailFastException", &hooked_RaiseFailFastException, reinterpret_cast<void**>(&orig_RaiseFailFastException));
            MH_CreateHookApi(L"kernelbase.dll", "TerminateProcess", &hooked_TerminateProcess, reinterpret_cast<void**>(&orig_TerminateProcess));
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}

