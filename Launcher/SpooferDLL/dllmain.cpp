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
typedef HRESULT(WINAPI* PFN_CreateCommandQueue)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateGraphicsPipelineState)(ID3D12Device*, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateComputePipelineState)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandList)(ID3D12Device*, UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateRootSignature)(ID3D12Device*, UINT, const void*, SIZE_T, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommittedResource)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateReservedResource)(ID3D12Device*, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
typedef VOID(WINAPI* PFN_RaiseFailFastException)(PEXCEPTION_RECORD, PCONTEXT, DWORD);
typedef BOOL(WINAPI* PFN_TerminateProcess)(HANDLE, UINT);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_D3D12GetInterface orig_D3D12GetInterface = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreateCommandQueue orig_CreateCommandQueue = nullptr;
PFN_CreateGraphicsPipelineState orig_CreateGraphicsPipelineState = nullptr;
PFN_CreateComputePipelineState orig_CreateComputePipelineState = nullptr;
PFN_CreateCommandList orig_CreateCommandList = nullptr;
PFN_CreateRootSignature orig_CreateRootSignature = nullptr;
PFN_CreateCommittedResource orig_CreateCommittedResource = nullptr;
PFN_CreateReservedResource orig_CreateReservedResource = nullptr;
PFN_RaiseFailFastException orig_RaiseFailFastException = nullptr;
PFN_TerminateProcess orig_TerminateProcess = nullptr;

bool g_UseVkd3d = false;
bool g_DeviceVTableHooked = false;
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

HRESULT WINAPI hooked_CreateCommandQueue(ID3D12Device* pThis, const D3D12_COMMAND_QUEUE_DESC* pDesc, REFIID riid, void** ppQueue) {
    HRESULT hr = orig_CreateCommandQueue(pThis, pDesc, riid, ppQueue);
    Log("[D3D12] CreateCommandQueue(Type=" + std::to_string(pDesc ? pDesc->Type : -1) + ") -> " + HexHr(hr));
    return hr;
}

HRESULT WINAPI hooked_CreateRootSignature(ID3D12Device* pThis, UINT nodeMask, const void* pBlob, SIZE_T blobLen, REFIID riid, void** ppRootSig) {
    HRESULT hr = orig_CreateRootSignature(pThis, nodeMask, pBlob, blobLen, riid, ppRootSig);
    if (FAILED(hr)) {
        Log("[FAIL] CreateRootSignature(Len=" + std::to_string(blobLen) + ") FAILED -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateGraphicsPipelineState(ID3D12Device* pThis, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateGraphicsPipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr)) {
        Log("[FAIL] CreateGraphicsPipelineState FAILED -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateComputePipelineState(ID3D12Device* pThis, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateComputePipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr)) {
        Log("[FAIL] CreateComputePipelineState FAILED -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommandList(ID3D12Device* pThis, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pPSO, REFIID riid, void** ppList) {
    HRESULT hr = orig_CreateCommandList(pThis, nodeMask, type, pAlloc, pPSO, riid, ppList);
    if (FAILED(hr)) {
        Log("[FAIL] CreateCommandList(Type=" + std::to_string(type) + ") FAILED -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommittedResource(ID3D12Device* pThis, const D3D12_HEAP_PROPERTIES* pHeap, D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* pDesc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* pClear, REFIID riid, void** ppRes) {
    HRESULT hr = orig_CreateCommittedResource(pThis, pHeap, flags, pDesc, state, pClear, riid, ppRes);
    if (FAILED(hr)) {
        Log("[FAIL] CreateCommittedResource(Dim=" + std::to_string(pDesc ? pDesc->Dimension : -1) + ", Fmt=" + std::to_string(pDesc ? pDesc->Format : -1) + ") FAILED -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateReservedResource(ID3D12Device* pThis, const D3D12_RESOURCE_DESC* pDesc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* pClear, REFIID riid, void** ppRes) {
    HRESULT hr = orig_CreateReservedResource(pThis, pDesc, state, pClear, riid, ppRes);
    Log("[D3D12] CreateReservedResource -> " + HexHr(hr));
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
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS12) {
        auto* pOpts12 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS12*>(pFeatureSupportData);
        if (FAILED(hr) || !pOpts12->EnhancedBarriersSupported) { pOpts12->EnhancedBarriersSupported = TRUE; hr = S_OK; }
    }
    return hr;
}

void InstallDeviceVTableHooks(void* pDev) {
    if (!pDev || g_DeviceVTableHooked) return;
    g_DeviceVTableHooked = true;
    void** vt = *reinterpret_cast<void***>(pDev);

    MH_CreateHook(*(vt + 8), &hooked_CreateCommandQueue, reinterpret_cast<void**>(&orig_CreateCommandQueue));
    MH_CreateHook(*(vt + 10), &hooked_CreateGraphicsPipelineState, reinterpret_cast<void**>(&orig_CreateGraphicsPipelineState));
    MH_CreateHook(*(vt + 11), &hooked_CreateComputePipelineState, reinterpret_cast<void**>(&orig_CreateComputePipelineState));
    MH_CreateHook(*(vt + 12), &hooked_CreateCommandList, reinterpret_cast<void**>(&orig_CreateCommandList));
    MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
    MH_CreateHook(*(vt + 16), &hooked_CreateRootSignature, reinterpret_cast<void**>(&orig_CreateRootSignature));
    MH_CreateHook(*(vt + 27), &hooked_CreateCommittedResource, reinterpret_cast<void**>(&orig_CreateCommittedResource));
    MH_CreateHook(*(vt + 30), &hooked_CreateReservedResource, reinterpret_cast<void**>(&orig_CreateReservedResource));
    MH_EnableHook(MH_ALL_HOOKS);
    Log("[HOOK] Installed Full ID3D12Device Call Tracer (Queue, RootSig, PSO, List, Resource, FeatureSupport)");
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
    Log("[CALL] D3D12CreateDevice -> " + HexHr(hr));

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

        Log("=== SpooferDLL v1.3 (Mode 1 Native DX12 Deep Call Tracer) Attached ===");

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

