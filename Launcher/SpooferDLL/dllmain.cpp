#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include <unordered_map>
#include <mutex>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(WINAPI* PFN_CreateCommandQueue)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandAllocator)(ID3D12Device*, D3D12_COMMAND_LIST_TYPE, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandList)(ID3D12Device*, UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateGraphicsPipelineState)(ID3D12Device*, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateComputePipelineState)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**);

typedef void(WINAPI* PFN_SetPipelineState)(ID3D12GraphicsCommandList*, ID3D12PipelineState*);
typedef void(WINAPI* PFN_DrawInstanced)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, UINT);
typedef void(WINAPI* PFN_DrawIndexedInstanced)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, INT, UINT);
typedef void(WINAPI* PFN_Dispatch)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);

typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreateCommandQueue orig_CreateCommandQueue = nullptr;
PFN_CreateCommandAllocator orig_CreateCommandAllocator = nullptr;
PFN_CreateCommandList orig_CreateCommandList = nullptr;
PFN_CreateGraphicsPipelineState orig_CreateGraphicsPipelineState = nullptr;
PFN_CreateComputePipelineState orig_CreateComputePipelineState = nullptr;

PFN_SetPipelineState orig_SetPipelineState = nullptr;
PFN_DrawInstanced orig_DrawInstanced = nullptr;
PFN_DrawIndexedInstanced orig_DrawIndexedInstanced = nullptr;
PFN_Dispatch orig_Dispatch = nullptr;

PFN_LoadLibraryExW orig_LoadLibraryExW = nullptr;
PFN_LoadLibraryW orig_LoadLibraryW = nullptr;

bool g_UseVkd3d = false;
bool g_CommandListHooked = false;
HMODULE g_Vkd3dModule = nullptr;
std::wstring g_SpooferDir;

std::mutex g_StateMutex;
std::unordered_map<ID3D12GraphicsCommandList*, bool> g_CmdListHasNullPSO;
uint64_t g_NullPsoSkips = 0;

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << "\n";
    }
}

std::string HexHr(HRESULT hr) {
    std::ostringstream oss;
    oss << "0x" << std::hex << static_cast<unsigned int>(hr);
    return oss.str();
}
void WINAPI hooked_SetPipelineState(ID3D12GraphicsCommandList* pCmdList, ID3D12PipelineState* pPSO) {
    if (!pPSO) {
        {
            std::lock_guard<std::mutex> lock(g_StateMutex);
            g_CmdListHasNullPSO[pCmdList] = true;
            g_NullPsoSkips++;
            if (g_NullPsoSkips <= 25 || (g_NullPsoSkips % 500 == 0)) {
                Log("[GUARD] Blocked SetPipelineState(nullptr)! Skips: " + std::to_string(g_NullPsoSkips));
            }
        }
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_CmdListHasNullPSO[pCmdList] = false;
    }
    orig_SetPipelineState(pCmdList, pPSO);
}

bool IsCmdListPSOInvalid(ID3D12GraphicsCommandList* pCmdList) {
    std::lock_guard<std::mutex> lock(g_StateMutex);
    auto it = g_CmdListHasNullPSO.find(pCmdList);
    return (it != g_CmdListHasNullPSO.end() && it->second);
}

void WINAPI hooked_DrawInstanced(ID3D12GraphicsCommandList* pCmdList, UINT vCount, UINT iCount, UINT sVert, UINT sInst) {
    if (IsCmdListPSOInvalid(pCmdList)) return;
    orig_DrawInstanced(pCmdList, vCount, iCount, sVert, sInst);
}

void WINAPI hooked_DrawIndexedInstanced(ID3D12GraphicsCommandList* pCmdList, UINT idxCount, UINT iCount, UINT sIdx, INT bVert, UINT sInst) {
    if (IsCmdListPSOInvalid(pCmdList)) return;
    orig_DrawIndexedInstanced(pCmdList, idxCount, iCount, sIdx, bVert, sInst);
}

void WINAPI hooked_Dispatch(ID3D12GraphicsCommandList* pCmdList, UINT x, UINT y, UINT z) {
    if (IsCmdListPSOInvalid(pCmdList)) return;
    orig_Dispatch(pCmdList, x, y, z);
}

void InstallCommandListHooks(ID3D12GraphicsCommandList* pCmdList) {
    if (!pCmdList || g_CommandListHooked) return;
    void** vtable = *reinterpret_cast<void***>(pCmdList);

    if (MH_CreateHook(vtable[25], &hooked_SetPipelineState, reinterpret_cast<void**>(&orig_SetPipelineState)) == MH_OK) {
        MH_EnableHook(vtable[25]);
    }
    if (MH_CreateHook(vtable[12], &hooked_DrawInstanced, reinterpret_cast<void**>(&orig_DrawInstanced)) == MH_OK) {
        MH_EnableHook(vtable[12]);
    }
    if (MH_CreateHook(vtable[13], &hooked_DrawIndexedInstanced, reinterpret_cast<void**>(&orig_DrawIndexedInstanced)) == MH_OK) {
        MH_EnableHook(vtable[13]);
    }
    if (MH_CreateHook(vtable[14], &hooked_Dispatch, reinterpret_cast<void**>(&orig_Dispatch)) == MH_OK) {
        MH_EnableHook(vtable[14]);
    }

    g_CommandListHooked = true;
    Log("[HOOK] Installed ID3D12GraphicsCommandList VTable guards");
}
HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pData, UINT DataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pData, DataSize);
    if (!pData) return hr;

    if (Feature == D3D12_FEATURE_FEATURE_LEVELS) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pData);
        if (FAILED(hr) || pLevels->MaxSupportedFeatureLevel < D3D_FEATURE_LEVEL_12_0) {
            pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_0;
            hr = S_OK;
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pData);
        if (FAILED(hr) || pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_2) {
            pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_2;
            hr = S_OK;
        }
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1 && SUCCEEDED(hr)) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pData);
        pOpts1->WaveOps = TRUE;
        if (pOpts1->WaveLaneCountMin < 32) pOpts1->WaveLaneCountMin = 32;
        if (pOpts1->WaveLaneCountMax < 32) pOpts1->WaveLaneCountMax = 32;
        Log("[CAP] D3D12_OPTIONS1 -> WaveOps=TRUE (32 lanes)");
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS3 && SUCCEEDED(hr)) {
        auto* pOpts3 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS3*>(pData);
        pOpts3->CastingFullyTypedFormatSupported = TRUE;
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS4 && SUCCEEDED(hr)) {
        auto* pOpts4 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS4*>(pData);
        pOpts4->MSAA64KBAlignedTextureSupported = TRUE;
        if (pOpts4->SharedResourceCompatibilityTier < D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1) {
            pOpts4->SharedResourceCompatibilityTier = D3D12_SHARED_RESOURCE_COMPATIBILITY_TIER_1;
        }
    }
    else if (Feature == D3D12_FEATURE_ROOT_SIGNATURE && SUCCEEDED(hr)) {
        auto* pRS = static_cast<D3D12_FEATURE_DATA_ROOT_SIGNATURE*>(pData);
        if (pRS->HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1) {
            pRS->HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommandQueue(ID3D12Device* pThis, const D3D12_COMMAND_QUEUE_DESC* pDesc, REFIID riid, void** ppQueue) {
    if (pDesc && pDesc->Type == D3D12_COMMAND_LIST_TYPE_COMPUTE) {
        D3D12_COMMAND_QUEUE_DESC patchedDesc = *pDesc;
        patchedDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        Log("[TRANSLATE] Redirected ASYNC COMPUTE queue -> DIRECT queue");
        return orig_CreateCommandQueue(pThis, &patchedDesc, riid, ppQueue);
    }
    return orig_CreateCommandQueue(pThis, pDesc, riid, ppQueue);
}

HRESULT WINAPI hooked_CreateCommandAllocator(ID3D12Device* pThis, D3D12_COMMAND_LIST_TYPE type, REFIID riid, void** ppAllocator) {
    if (type == D3D12_COMMAND_LIST_TYPE_COMPUTE) {
        type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    }
    return orig_CreateCommandAllocator(pThis, type, riid, ppAllocator);
}

HRESULT WINAPI hooked_CreateCommandList(ID3D12Device* pThis, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pInitState, REFIID riid, void** ppList) {
    if (type == D3D12_COMMAND_LIST_TYPE_COMPUTE) {
        type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    }
    HRESULT hr = orig_CreateCommandList(pThis, nodeMask, type, pAlloc, pInitState, riid, ppList);
    if (SUCCEEDED(hr) && ppList && *ppList && !g_CommandListHooked) {
        InstallCommandListHooks(static_cast<ID3D12GraphicsCommandList*>(*ppList));
    }
    return hr;
}
HRESULT WINAPI hooked_CreateGraphicsPipelineState(ID3D12Device* pThis, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateGraphicsPipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr) && pDesc) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC fallbackDesc = *pDesc;
        fallbackDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        hr = orig_CreateGraphicsPipelineState(pThis, &fallbackDesc, riid, ppPSO);
        if (FAILED(hr)) {
            Log("[WARN] Graphics PSO failed on FL 11_0 (" + HexHr(hr) + ")");
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateComputePipelineState(ID3D12Device* pThis, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateComputePipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr) && pDesc) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC fallbackDesc = *pDesc;
        fallbackDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        hr = orig_CreateComputePipelineState(pThis, &fallbackDesc, riid, ppPSO);
        if (FAILED(hr)) {
            Log("[WARN] Compute PSO failed on FL 11_0 (" + HexHr(hr) + ")");
        }
    }
    return hr;
}

HRESULT WINAPI hooked_D3D12CreateDevice(IUnknown* pAdapter, D3D_FEATURE_LEVEL MinFL, REFIID riid, void** ppDevice) {
    D3D_FEATURE_LEVEL actualLevel = MinFL;
    if (MinFL > D3D_FEATURE_LEVEL_11_0) {
        actualLevel = D3D_FEATURE_LEVEL_11_0;
        Log("[HOOK] D3D12CreateDevice: Clamped FL >= 12_0 -> FL 11_0");
    }

    PFN_D3D12CreateDevice targetCreateDevice = orig_D3D12CreateDevice;
    if (g_UseVkd3d && g_Vkd3dModule) {
        auto vkd3dCreate = (PFN_D3D12CreateDevice)GetProcAddress(g_Vkd3dModule, "D3D12CreateDevice");
        if (vkd3dCreate) {
            targetCreateDevice = vkd3dCreate;
            actualLevel = MinFL;
        }
    }

    HRESULT hr = targetCreateDevice(pAdapter, actualLevel, riid, ppDevice);
    if (SUCCEEDED(hr) && ppDevice && *ppDevice && !orig_CheckFeatureSupport) {
        void** vtable = *reinterpret_cast<void***>(*ppDevice);
        MH_CreateHook(vtable[8], &hooked_CreateCommandQueue, reinterpret_cast<void**>(&orig_CreateCommandQueue));
        MH_CreateHook(vtable[9], &hooked_CreateCommandAllocator, reinterpret_cast<void**>(&orig_CreateCommandAllocator));
        MH_CreateHook(vtable[10], &hooked_CreateGraphicsPipelineState, reinterpret_cast<void**>(&orig_CreateGraphicsPipelineState));
        MH_CreateHook(vtable[11], &hooked_CreateComputePipelineState, reinterpret_cast<void**>(&orig_CreateComputePipelineState));
        MH_CreateHook(vtable[12], &hooked_CreateCommandList, reinterpret_cast<void**>(&orig_CreateCommandList));
        MH_CreateHook(vtable[13], &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
        MH_EnableHook(MH_ALL_HOOKS);
        Log("[HOOK] Installed v0.5 RE9 + Jedi FL 11_0 Translation & WaveOps=TRUE Hooks");
    }
    return hr;
}

bool IsD3D12Dll(LPCWSTR lpLibFileName) {
    if (!lpLibFileName) return false;
    std::wstring lib(lpLibFileName);
    return (lib.find(L"d3d12.dll") != std::wstring::npos || lib.find(L"D3D12.dll") != std::wstring::npos);
}

HMODULE WINAPI hooked_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    if (g_UseVkd3d && g_Vkd3dModule && IsD3D12Dll(lpLibFileName)) return g_Vkd3dModule;
    return orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    if (g_UseVkd3d && g_Vkd3dModule && IsD3D12Dll(lpLibFileName)) return g_Vkd3dModule;
    return orig_LoadLibraryW(lpLibFileName);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        std::wstring dllPath(MAX_PATH, L'\0');
        DWORD len = GetModuleFileNameW(hModule, &dllPath[0], MAX_PATH);
        dllPath.resize(len);
        g_SpooferDir = dllPath.substr(0, dllPath.find_last_of(L"\\/"));

        std::wstring envBuf(16, L'\0');
        DWORD envLen = GetEnvironmentVariableW(L"SPOOFER_USE_VKD3D", &envBuf[0], 16);
        if (envLen > 0) {
            envBuf.resize(envLen);
            if (envBuf == L"1") {
                g_UseVkd3d = true;
                std::wstring vkd3dPath = g_SpooferDir + L"\\vkd3d\\d3d12.dll";
                g_Vkd3dModule = LoadLibraryW(vkd3dPath.c_str());
            }
        }

        Log("=== SpooferDLL v0.5 (RE9 + Jedi FL 11_0 Translation + WaveOps=TRUE) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                void* pCreateDevice = GetProcAddress(hD3D12, "D3D12CreateDevice");
                MH_CreateHook(pCreateDevice, &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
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
