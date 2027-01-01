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
typedef HRESULT(WINAPI* PFN_CreateCommandQueue)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandAllocator)(ID3D12Device*, D3D12_COMMAND_LIST_TYPE, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandList)(ID3D12Device*, UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateGraphicsPipelineState)(ID3D12Device*, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateComputePipelineState)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDescriptorHeap)(ID3D12Device*, const D3D12_DESCRIPTOR_HEAP_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateRootSignature)(ID3D12Device*, UINT, const void*, SIZE_T, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommittedResource)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateHeap)(ID3D12Device*, const D3D12_HEAP_DESC*, REFIID, void**);

typedef void(WINAPI* PFN_SetPipelineState)(ID3D12GraphicsCommandList*, ID3D12PipelineState*);
typedef void(WINAPI* PFN_DrawInstanced)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, UINT);
typedef void(WINAPI* PFN_DrawIndexedInstanced)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, INT, UINT);
typedef void(WINAPI* PFN_Dispatch)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_D3D12CreateDevice orig_SlD3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_QueryInterface orig_DeviceQueryInterface = nullptr;
PFN_QueryInterface orig_SlDeviceQueryInterface = nullptr;
PFN_CreateSwapChainForHwnd orig_CreateSwapChainForHwnd = nullptr;
PFN_CreateCommandQueue orig_CreateCommandQueue = nullptr;
PFN_CreateCommandAllocator orig_CreateCommandAllocator = nullptr;
PFN_CreateCommandList orig_CreateCommandList = nullptr;
PFN_CreateGraphicsPipelineState orig_CreateGraphicsPipelineState = nullptr;
PFN_CreateComputePipelineState orig_CreateComputePipelineState = nullptr;
PFN_CreateDescriptorHeap orig_CreateDescriptorHeap = nullptr;
PFN_CreateRootSignature orig_CreateRootSignature = nullptr;
PFN_CreateCommittedResource orig_CreateCommittedResource = nullptr;
PFN_CreateHeap orig_CreateHeap = nullptr;

PFN_SetPipelineState orig_SetPipelineState = nullptr;
PFN_DrawInstanced orig_DrawInstanced = nullptr;
PFN_DrawIndexedInstanced orig_DrawIndexedInstanced = nullptr;
PFN_Dispatch orig_Dispatch = nullptr;

bool g_DeviceVTableHooked = false;
bool g_SlDeviceHooked = false;
bool g_DxgiHooked = false;
bool g_CommandListHooked = false;
std::wstring g_SpooferDir;

std::mutex g_StateMutex;
std::unordered_map<ID3D12GraphicsCommandList*, bool> g_CmdListHasNullPSO;
uint64_t g_NullPsoSkips = 0;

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
    if (MH_CreateHook(vtable[25], &hooked_SetPipelineState, reinterpret_cast<void**>(&orig_SetPipelineState)) == MH_OK) MH_EnableHook(vtable[25]);
    if (MH_CreateHook(vtable[12], &hooked_DrawInstanced, reinterpret_cast<void**>(&orig_DrawInstanced)) == MH_OK) MH_EnableHook(vtable[12]);
    if (MH_CreateHook(vtable[13], &hooked_DrawIndexedInstanced, reinterpret_cast<void**>(&orig_DrawIndexedInstanced)) == MH_OK) MH_EnableHook(vtable[13]);
    if (MH_CreateHook(vtable[14], &hooked_Dispatch, reinterpret_cast<void**>(&orig_Dispatch)) == MH_OK) MH_EnableHook(vtable[14]);
    g_CommandListHooked = true;
    Log("[HOOK] Installed ID3D12GraphicsCommandList VTable guards");
}

HRESULT WINAPI hooked_CreateDescriptorHeap(ID3D12Device* pThis, const D3D12_DESCRIPTOR_HEAP_DESC* pDesc, REFIID riid, void** ppvHeap) {
    HRESULT hr = orig_CreateDescriptorHeap(pThis, pDesc, riid, ppvHeap);
    if (FAILED(hr) && pDesc) {
        Log("[ERR] CreateDescriptorHeap failed! Type=" + std::to_string(pDesc->Type) +
            " Num=" + std::to_string(pDesc->NumDescriptors) + " Flags=" + std::to_string(pDesc->Flags) +
            " hr=" + HexHr(hr));
        D3D12_DESCRIPTOR_HEAP_DESC safeDesc = *pDesc;
        if (safeDesc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER && safeDesc.NumDescriptors > 2048) safeDesc.NumDescriptors = 2048;
        else if (safeDesc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && safeDesc.NumDescriptors > 65536) safeDesc.NumDescriptors = 65536;
        hr = orig_CreateDescriptorHeap(pThis, &safeDesc, riid, ppvHeap);
        Log("[RETRY] CreateDescriptorHeap clamped Num=" + std::to_string(safeDesc.NumDescriptors) + " -> " + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateRootSignature(ID3D12Device* pThis, UINT nodeMask, const void* pBlob, SIZE_T blobLen, REFIID riid, void** ppRootSig) {
    HRESULT hr = orig_CreateRootSignature(pThis, nodeMask, pBlob, blobLen, riid, ppRootSig);
    if (FAILED(hr)) {
        Log("[ERR] CreateRootSignature failed! blobLen=" + std::to_string(blobLen) + " hr=" + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommittedResource(ID3D12Device* pThis, const D3D12_HEAP_PROPERTIES* pHeapProps, D3D12_HEAP_FLAGS HeapFlags,
    const D3D12_RESOURCE_DESC* pDesc, D3D12_RESOURCE_STATES InitialState, const D3D12_CLEAR_VALUE* pClear, REFIID riid, void** ppRes) {
    HRESULT hr = orig_CreateCommittedResource(pThis, pHeapProps, HeapFlags, pDesc, InitialState, pClear, riid, ppRes);
    if (FAILED(hr) && pDesc) {
        Log("[ERR] CreateCommittedResource failed! Dim=" + std::to_string(pDesc->Dimension) +
            " Fmt=" + std::to_string(pDesc->Format) + " Flags=" + HexHr(pDesc->Flags) +
            " HeapType=" + std::to_string(pHeapProps ? pHeapProps->Type : -1) + " hr=" + HexHr(hr));
    }
    return hr;
}

HRESULT WINAPI hooked_CreateHeap(ID3D12Device* pThis, const D3D12_HEAP_DESC* pDesc, REFIID riid, void** ppHeap) {
    HRESULT hr = orig_CreateHeap(pThis, pDesc, riid, ppHeap);
    if (FAILED(hr) && pDesc) {
        Log("[ERR] CreateHeap failed! Size=" + std::to_string(pDesc->SizeInBytes) + " Flags=" + HexHr(pDesc->Flags) + " hr=" + HexHr(hr));
    }
    return hr;
}
HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pData, UINT DataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pData, DataSize);
    if (!pData) return hr;

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pData);
        pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_2;
        hr = S_OK;
    }
    else if (Feature == D3D12_FEATURE_FEATURE_LEVELS) {
        auto* pLevels = static_cast<D3D12_FEATURE_DATA_FEATURE_LEVELS*>(pData);
        pLevels->MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_12_0;
        hr = S_OK;
    }
    else if (Feature == D3D12_FEATURE_SHADER_MODEL) {
        auto* pSM = static_cast<D3D12_FEATURE_DATA_SHADER_MODEL*>(pData);
        D3D_SHADER_MODEL targetSM = static_cast<D3D_SHADER_MODEL>(0x66);
        if (FAILED(hr) || pSM->HighestShaderModel < targetSM) {
            pSM->HighestShaderModel = targetSM;
            hr = S_OK;
        }
    }
    else if (Feature == D3D12_FEATURE_D3D12_OPTIONS1) {
        auto* pOpts1 = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS1*>(pData);
        pOpts1->WaveOps = TRUE;
        if (pOpts1->WaveLaneCountMin < 32) pOpts1->WaveLaneCountMin = 32;
        if (pOpts1->WaveLaneCountMax < 32) pOpts1->WaveLaneCountMax = 32;
        hr = S_OK;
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
    if (type == D3D12_COMMAND_LIST_TYPE_COMPUTE) type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    return orig_CreateCommandAllocator(pThis, type, riid, ppAllocator);
}

HRESULT WINAPI hooked_CreateCommandList(ID3D12Device* pThis, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pInitState, REFIID riid, void** ppList) {
    if (type == D3D12_COMMAND_LIST_TYPE_COMPUTE) type = D3D12_COMMAND_LIST_TYPE_DIRECT;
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
        if (FAILED(hr)) Log("[ERR] Graphics PSO failed (" + HexHr(hr) + ")");
    }
    return hr;
}

HRESULT WINAPI hooked_CreateComputePipelineState(ID3D12Device* pThis, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateComputePipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr) && pDesc) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC fallbackDesc = *pDesc;
        fallbackDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        hr = orig_CreateComputePipelineState(pThis, &fallbackDesc, riid, ppPSO);
        if (FAILED(hr)) Log("[ERR] Compute PSO failed (" + HexHr(hr) + ")");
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
        MH_CreateHook(*(vt + 0),  &hooked_DeviceQueryInterface, reinterpret_cast<void**>(&orig_DeviceQueryInterface));
        MH_CreateHook(*(vt + 8),  &hooked_CreateCommandQueue, reinterpret_cast<void**>(&orig_CreateCommandQueue));
        MH_CreateHook(*(vt + 9),  &hooked_CreateCommandAllocator, reinterpret_cast<void**>(&orig_CreateCommandAllocator));
        MH_CreateHook(*(vt + 10), &hooked_CreateGraphicsPipelineState, reinterpret_cast<void**>(&orig_CreateGraphicsPipelineState));
        MH_CreateHook(*(vt + 11), &hooked_CreateComputePipelineState, reinterpret_cast<void**>(&orig_CreateComputePipelineState));
        MH_CreateHook(*(vt + 12), &hooked_CreateCommandList, reinterpret_cast<void**>(&orig_CreateCommandList));
        MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
        MH_CreateHook(*(vt + 14), &hooked_CreateDescriptorHeap, reinterpret_cast<void**>(&orig_CreateDescriptorHeap));
        MH_CreateHook(*(vt + 16), &hooked_CreateRootSignature, reinterpret_cast<void**>(&orig_CreateRootSignature));
        MH_CreateHook(*(vt + 27), &hooked_CreateCommittedResource, reinterpret_cast<void**>(&orig_CreateCommittedResource));
        MH_CreateHook(*(vt + 28), &hooked_CreateHeap, reinterpret_cast<void**>(&orig_CreateHeap));
        MH_EnableHook(MH_ALL_HOOKS);
        Log("[HOOK] Installed v0.7 0x887A0001 Invalid-Call Tracer & Clamper");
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
        DWORD len = GetModuleFileNameW(hModule, &dllPath[0], MAX_PATH);
        dllPath.resize(len);
        g_SpooferDir = dllPath.substr(0, dllPath.find_last_of(L"\\/"));

        AddVectoredExceptionHandler(1, CrashTracerHandler);
        Log("=== SpooferDLL v0.7 (0x887A0001 Invalid-Call Tracer) Attached ===");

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
