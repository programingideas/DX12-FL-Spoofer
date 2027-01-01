#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>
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
typedef HRESULT(WINAPI* PFN_ResizeBuffers)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
typedef HRESULT(WINAPI* PFN_CreateCommandQueue)(ID3D12Device*, const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandAllocator)(ID3D12Device*, D3D12_COMMAND_LIST_TYPE, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommandList)(ID3D12Device*, UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateGraphicsPipelineState)(ID3D12Device*, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateComputePipelineState)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateCommittedResource)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**);
typedef void(WINAPI* PFN_ExecuteCommandLists)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
typedef void(WINAPI* PFN_Re9ReportD3DError)(HRESULT, void*, int, const char*);

typedef HRESULT(WINAPI* PFN_CmdListClose)(ID3D12GraphicsCommandList*);
typedef HRESULT(WINAPI* PFN_CmdListReset)(ID3D12GraphicsCommandList*, ID3D12CommandAllocator*, ID3D12PipelineState*);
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
PFN_ResizeBuffers orig_ResizeBuffers = nullptr;
PFN_CreateCommandQueue orig_CreateCommandQueue = nullptr;
PFN_CreateCommandAllocator orig_CreateCommandAllocator = nullptr;
PFN_CreateCommandList orig_CreateCommandList = nullptr;
PFN_CreateGraphicsPipelineState orig_CreateGraphicsPipelineState = nullptr;
PFN_CreateComputePipelineState orig_CreateComputePipelineState = nullptr;
PFN_CreateCommittedResource orig_CreateCommittedResource = nullptr;
PFN_ExecuteCommandLists orig_ExecuteCommandLists = nullptr;
PFN_Re9ReportD3DError orig_Re9ReportD3DError = nullptr;

PFN_CmdListClose orig_CmdListClose = nullptr;
PFN_CmdListReset orig_CmdListReset = nullptr;
PFN_SetPipelineState orig_SetPipelineState = nullptr;
PFN_DrawInstanced orig_DrawInstanced = nullptr;
PFN_DrawIndexedInstanced orig_DrawIndexedInstanced = nullptr;
PFN_Dispatch orig_Dispatch = nullptr;

ID3D12Device* g_MainDevice = nullptr;
ID3D12Resource* g_FallbackGpuBuffer = nullptr;
ID3D12Resource* g_FallbackRenderTarget = nullptr;
D3D12_GPU_VIRTUAL_ADDRESS g_FallbackGpuVA = 0;

bool g_DeviceVTableHooked = false;
bool g_SlDeviceHooked = false;
bool g_DxgiHooked = false;
bool g_CommandListHooked = false;
bool g_Re9ErrorHooked = false;
bool g_ReportedRemoval = false;
uint64_t g_DroppedCount = 0;
uint64_t g_NullGpuVaFixes = 0;
uint64_t g_HashBypassCount = 0;
uint64_t g_SwapChainNullFixes = 0;
uint64_t g_SuppressedD3DErrors = 0;
std::wstring g_SpooferDir;

std::mutex g_StateMutex;
std::unordered_map<ID3D12GraphicsCommandList*, bool> g_CmdListHasNullPSO;
std::unordered_set<ID3D12CommandList*> g_BrokenCmdLists;
std::unordered_set<void*> g_HookedQueues;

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

void CheckDeviceAlive(const std::string& stage) {
    if (!g_MainDevice || g_ReportedRemoval) return;
    HRESULT reason = g_MainDevice->GetDeviceRemovedReason();
    if (FAILED(reason)) {
        g_ReportedRemoval = true;
        Log("[BINGO] Device removed right after " + stage + " -> Reason=" + HexHr(reason));
    }
}
void EnsureFallbackResources() {
    if (!g_MainDevice || !orig_CreateCommittedResource) return;

    if (g_FallbackGpuVA == 0) {
        D3D12_HEAP_PROPERTIES heapProps = {};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC resDesc = {};
        resDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        resDesc.Width = 16ULL * 1024ULL * 1024ULL;
        resDesc.Height = 1;
        resDesc.DepthOrArraySize = 1;
        resDesc.MipLevels = 1;
        resDesc.Format = DXGI_FORMAT_UNKNOWN;
        resDesc.SampleDesc.Count = 1;
        resDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        resDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        HRESULT hr = orig_CreateCommittedResource(g_MainDevice, &heapProps, D3D12_HEAP_FLAG_NONE, &resDesc,
            D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&g_FallbackGpuBuffer));
        if (SUCCEEDED(hr) && g_FallbackGpuBuffer) {
            g_FallbackGpuVA = g_FallbackGpuBuffer->GetGPUVirtualAddress();
            Log("[INIT] Allocated 16MB Fallback GPU Buffer at VA=" + HexHr(static_cast<HRESULT>(g_FallbackGpuVA)));
        }
    }

    if (!g_FallbackRenderTarget) {
        D3D12_HEAP_PROPERTIES heapProps = {};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC rtDesc = {};
        rtDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rtDesc.Width = 1920;
        rtDesc.Height = 1080;
        rtDesc.DepthOrArraySize = 1;
        rtDesc.MipLevels = 1;
        rtDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        rtDesc.SampleDesc.Count = 1;
        rtDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        rtDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        orig_CreateCommittedResource(g_MainDevice, &heapProps, D3D12_HEAP_FLAG_NONE, &rtDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&g_FallbackRenderTarget));
    }
}

void WINAPI hooked_Re9ReportD3DError(HRESULT hr, void* pObj, int category, const char* msg) {
    g_SuppressedD3DErrors++;
    if (g_SuppressedD3DErrors <= 10) {
        std::string safeMsg = "unknown";
        if (msg && !IsBadStringPtrW(reinterpret_cast<LPCWSTR>(msg), 128)) {
            const wchar_t* wmsg = reinterpret_cast<const wchar_t*>(msg);
            safeMsg.clear();
            for (int i = 0; i < 128 && wmsg[i] != L'\0'; ++i) {
                safeMsg.push_back(static_cast<char>(wmsg[i] & 0x7F));
            }
        }
        Log("[RE9_D3D_ERR] Suppressed Fatal D3D Error #" + std::to_string(g_SuppressedD3DErrors) +
            " hr=" + HexHr(hr) + " cat=" + std::to_string(category) + " msg=\"" + safeMsg + "\"");
    }
}

void InstallRe9ErrorSuppressor() {
    if (g_Re9ErrorHooked) return;
    HMODULE hRe9 = GetModuleHandleW(L"re9.exe");
    if (!hRe9) hRe9 = GetModuleHandleW(nullptr);
    if (!hRe9) return;

    uint8_t* pReportFn = reinterpret_cast<uint8_t*>(hRe9) + 0x05a46aa0;
    if (pReportFn[0] == 0x41 && pReportFn[1] == 0x57 && pReportFn[2] == 0x41 && pReportFn[3] == 0x56) {
        if (MH_CreateHook(pReportFn, &hooked_Re9ReportD3DError, reinterpret_cast<void**>(&orig_Re9ReportD3DError)) == MH_OK) {
            MH_EnableHook(pReportFn);
            g_Re9ErrorHooked = true;
            Log("[HOOK] Hooked re9.exe + 0x05a46aa0 (Fatal D3D Error Suppressor)!");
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
    // Fix 1: RE9 uninitialized shader HashMap lookup #1 -> return NULL safely
    if (code == 0xC0000005 && ctx->Rcx == 0 && offset == 0x16792b02) {
        ctx->Rax = 0;
        ctx->Rip += 29;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 2: RE9 null ID3D12Resource* GetGPUVirtualAddress() -> return valid 16MB scratch GPU VA
    if (code == 0xC0000005 && ctx->Rbx == 0 && offset == 0x0a4e0025) {
        ctx->Rax = g_FallbackGpuVA;
        ctx->Rip += 9;
        g_NullGpuVaFixes++;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 3: RE9 inlined uninitialized shader HashMap lookup #2 -> jump to [r15] null check (+0x5B)
    if (code == 0xC0000005 && ctx->Rax == 0 && offset == 0x056deb3d) {
        if (ctx->R15) *reinterpret_cast<uint64_t*>(ctx->R15) = 0;
        ctx->Rip += 0x5B;
        if (++g_HashBypassCount <= 8) Log("[GUARD] Bypassed null HashMap #2 (0x056deb3d)");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 4: RE9 inlined uninitialized shader HashMap lookup #3 -> set R11=0 and continue at +0x0561b165
    if (code == 0xC0000005 && ctx->Rcx == 0 && offset == 0x0561b267) {
        ctx->R11 = 0;
        ctx->Rip = reinterpret_cast<uintptr_t>(hFaultMod) + 0x0561b165;
        if (++g_HashBypassCount <= 8) Log("[GUARD] Bypassed null HashMap #3 (0x0561b267)");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 5: RE9 inlined uninitialized shader HashMap lookup #4 -> set R10=0 and continue at +0x056ca38c
    if (code == 0xC0000005 && ctx->Rdx == 0 && offset == 0x056ca5d8) {
        ctx->R10 = 0;
        ctx->Rip = reinterpret_cast<uintptr_t>(hFaultMod) + 0x056ca38c;
        if (++g_HashBypassCount <= 8) Log("[GUARD] Bypassed null HashMap #4 (0x056ca5d8)");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 6: RE9 inlined uninitialized shader HashMap lookup #5 -> jump to [r15] null check (+0x0a4c7522)
    if (code == 0xC0000005 && ctx->Rax == 0 && offset == 0x0a4c7416) {
        ctx->R15 = ctx->Rsp + 0x20;
        *reinterpret_cast<uint64_t*>(ctx->R15) = 0;
        ctx->Rip = reinterpret_cast<uintptr_t>(hFaultMod) + 0x0a4c7522;
        if (++g_HashBypassCount <= 8) Log("[GUARD] Bypassed null HashMap #5 (0x0a4c7416)");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 7: RE9 null R10->AddRef() when SwapChain backbuffer is null (+0x053c8e73 -> +0x053c8e81)
    if (code == 0xC0000005 && ctx->R10 == 0 && offset == 0x053c8e73) {
        *reinterpret_cast<uint64_t*>(ctx->Rsp + 0x58) = 0;
        ctx->Rip = reinterpret_cast<uintptr_t>(hFaultMod) + 0x053c8e81;
        if (++g_SwapChainNullFixes <= 4) Log("[GUARD] Bypassed null backbuffer AddRef at 0x053c8e73");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 8: RE9 null RCX->Release() when SwapChain backbuffer entry is null (+0x05315448 -> +0x0531544e)
    if (code == 0xC0000005 && ctx->Rcx == 0 && offset == 0x05315448) {
        ctx->Rip += 6;
        if (++g_SwapChainNullFixes <= 4) Log("[GUARD] Bypassed null backbuffer Release at 0x05315448");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 9: RE9 null R12->GetResource() (+0x000661d9 -> +0x000661e3)
    if (code == 0xC0000005 && ctx->R12 == 0 && offset == 0x000661d9) {
        ctx->Rax = 0;
        ctx->Rip += 10;
        if (++g_SwapChainNullFixes <= 6) Log("[GUARD] Bypassed null GetResource at 0x000661d9");
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    // Fix 10: RE9 inlined uninitialized HashMap lookup #6 -> jump to cache-miss path (+0x05521e84)
    if (code == 0xC0000005 && ctx->Rcx == 0 && offset == 0x05521e67) {
        ctx->Rip = reinterpret_cast<uintptr_t>(hFaultMod) + 0x05521e84;
        if (++g_HashBypassCount <= 10) Log("[GUARD] Bypassed null HashMap #6 (0x05521e67)");
        return EXCEPTION_CONTINUE_EXECUTION;
    }

    if (code == 0xC0000005) {
        std::ostringstream oss;
        oss << "[UNHANDLED_AV] " << modStr << " + 0x" << std::hex << offset
            << " | RAX=0x" << ctx->Rax << " RBX=0x" << ctx->Rbx << " RCX=0x" << ctx->Rcx << " RDX=0x" << ctx->Rdx;
        Log(oss.str());
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool SameGuid(const GUID& a, const GUID& b) {
    return a.Data1 == b.Data1 && a.Data2 == b.Data2 && a.Data3 == b.Data3 &&
           a.Data4[0] == b.Data4[0] && a.Data4[1] == b.Data4[1] &&
           a.Data4[2] == b.Data4[2] && a.Data4[3] == b.Data4[3] &&
           a.Data4[4] == b.Data4[4] && a.Data4[5] == b.Data4[5] &&
           a.Data4[6] == b.Data4[6] && a.Data4[7] == b.Data4[7];
}

int GetDeviceInterfaceIndex(const GUID& riid) {
    if (SameGuid(riid, kIID_ID3D12Device1)) return 1;
    if (SameGuid(riid, kIID_ID3D12Device2)) return 2;
    if (SameGuid(riid, kIID_ID3D12Device3)) return 3;
    if (SameGuid(riid, kIID_ID3D12Device4)) return 4;
    if (SameGuid(riid, kIID_ID3D12Device5)) return 5;
    if (SameGuid(riid, kIID_ID3D12Device6)) return 6;
    if (SameGuid(riid, kIID_ID3D12Device7)) return 7;
    if (SameGuid(riid, kIID_ID3D12Device8)) return 8;
    if (SameGuid(riid, kIID_ID3D12Device9)) return 9;
    if (SameGuid(riid, kIID_ID3D12Device10)) return 10;
    return 0;
}

HRESULT WINAPI hooked_DeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_DeviceQueryInterface(pThis, riid, ppv);
    int idx = GetDeviceInterfaceIndex(riid);
    if (FAILED(hr) && ppv && idx > 0 && idx <= 4) {
        pThis->AddRef();
        *ppv = pThis;
        return S_OK;
    }
    return hr;
}

HRESULT WINAPI hooked_SlDeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_SlDeviceQueryInterface(pThis, riid, ppv);
    int idx = GetDeviceInterfaceIndex(riid);
    if (FAILED(hr) && ppv && idx > 0 && idx <= 4) {
        pThis->AddRef();
        *ppv = pThis;
        return S_OK;
    }
    return hr;
}
HRESULT WINAPI hooked_ResizeBuffers(IDXGISwapChain* pSwap, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags) {
    UINT safeFlags = SwapChainFlags & ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    HRESULT hr = orig_ResizeBuffers(pSwap, BufferCount, Width, Height, NewFormat, safeFlags);
    Log("[DXGI] ResizeBuffers(Count=" + std::to_string(BufferCount) + ", Fmt=" + std::to_string(NewFormat) + ") -> " + HexHr(hr));
    return hr;
}

HRESULT WINAPI hooked_CreateSwapChainForHwnd(IDXGIFactory2* pThis, IUnknown* pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc, IDXGIOutput* pRestrictToOutput, IDXGISwapChain1** ppSwapChain) {
    EnsureFallbackResources();
    InstallRe9ErrorSuppressor();
    HRESULT hr = E_FAIL;
    if (pDesc) {
        DXGI_SWAP_CHAIN_DESC1 safeDesc = *pDesc;
        safeDesc.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        hr = orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, &safeDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
        Log("[DXGI] CreateSwapChainForHwnd(Count=" + std::to_string(safeDesc.BufferCount) + ", Fmt=" + std::to_string(safeDesc.Format) + ") -> " + HexHr(hr));
    } else {
        hr = orig_CreateSwapChainForHwnd(pThis, pDevice, hWnd, pDesc, pFullscreenDesc, pRestrictToOutput, ppSwapChain);
    }

    if (SUCCEEDED(hr) && ppSwapChain && *ppSwapChain && !orig_ResizeBuffers) {
        void** scVt = *reinterpret_cast<void***>(*ppSwapChain);
        MH_CreateHook(scVt[13], &hooked_ResizeBuffers, reinterpret_cast<void**>(&orig_ResizeBuffers));
        MH_EnableHook(scVt[13]);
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

HRESULT WINAPI hooked_CmdListClose(ID3D12GraphicsCommandList* pCmdList) {
    HRESULT hr = orig_CmdListClose(pCmdList);
    if (FAILED(hr)) {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_BrokenCmdLists.insert(pCmdList);
        g_DroppedCount++;
        if (g_DroppedCount <= 10 || (g_DroppedCount % 500 == 0)) {
            Log("[GUARD] Masked CommandList::Close() failure (" + HexHr(hr) + ") -> Returning S_OK (#" + std::to_string(g_DroppedCount) + ")");
        }
        return S_OK;
    }
    return hr;
}

HRESULT WINAPI hooked_CmdListReset(ID3D12GraphicsCommandList* pCmdList, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pPSO) {
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_BrokenCmdLists.erase(pCmdList);
        g_CmdListHasNullPSO[pCmdList] = false;
    }
    return orig_CmdListReset(pCmdList, pAlloc, pPSO);
}

void WINAPI hooked_ExecuteCommandLists(ID3D12CommandQueue* pQueue, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists) {
    if (!ppCommandLists || NumCommandLists == 0) return;

    std::vector<ID3D12CommandList*> validLists;
    validLists.reserve(NumCommandLists);
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        for (UINT i = 0; i < NumCommandLists; ++i) {
            if (ppCommandLists[i] && g_BrokenCmdLists.find(ppCommandLists[i]) == g_BrokenCmdLists.end()) {
                validLists.push_back(ppCommandLists[i]);
            }
        }
    }

    if (validLists.empty()) return;
    orig_ExecuteCommandLists(pQueue, static_cast<UINT>(validLists.size()), validLists.data());
    CheckDeviceAlive("ExecuteCommandLists");
}

void WINAPI hooked_SetPipelineState(ID3D12GraphicsCommandList* pCmdList, ID3D12PipelineState* pPSO) {
    if (!pPSO) {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        g_CmdListHasNullPSO[pCmdList] = true;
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
    if (MH_CreateHook(vtable[9],  &hooked_CmdListClose, reinterpret_cast<void**>(&orig_CmdListClose)) == MH_OK) MH_EnableHook(vtable[9]);
    if (MH_CreateHook(vtable[10], &hooked_CmdListReset, reinterpret_cast<void**>(&orig_CmdListReset)) == MH_OK) MH_EnableHook(vtable[10]);
    if (MH_CreateHook(vtable[25], &hooked_SetPipelineState, reinterpret_cast<void**>(&orig_SetPipelineState)) == MH_OK) MH_EnableHook(vtable[25]);
    if (MH_CreateHook(vtable[12], &hooked_DrawInstanced, reinterpret_cast<void**>(&orig_DrawInstanced)) == MH_OK) MH_EnableHook(vtable[12]);
    if (MH_CreateHook(vtable[13], &hooked_DrawIndexedInstanced, reinterpret_cast<void**>(&orig_DrawIndexedInstanced)) == MH_OK) MH_EnableHook(vtable[13]);
    if (MH_CreateHook(vtable[14], &hooked_Dispatch, reinterpret_cast<void**>(&orig_Dispatch)) == MH_OK) MH_EnableHook(vtable[14]);
    g_CommandListHooked = true;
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
    else if (Feature == D3D12_FEATURE_ROOT_SIGNATURE && SUCCEEDED(hr)) {
        auto* pRS = static_cast<D3D12_FEATURE_DATA_ROOT_SIGNATURE*>(pData);
        if (pRS->HighestVersion < D3D_ROOT_SIGNATURE_VERSION_1_1) {
            pRS->HighestVersion = D3D_ROOT_SIGNATURE_VERSION_1_1;
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommandQueue(ID3D12Device* pThis, const D3D12_COMMAND_QUEUE_DESC* pDesc, REFIID riid, void** ppQueue) {
    HRESULT hr = orig_CreateCommandQueue(pThis, pDesc, riid, ppQueue);
    if (SUCCEEDED(hr) && ppQueue && *ppQueue) {
        void** qVt = *reinterpret_cast<void***>(*ppQueue);
        void* pExec = qVt[10];
        if (g_HookedQueues.insert(pExec).second) {
            MH_CreateHook(pExec, &hooked_ExecuteCommandLists, reinterpret_cast<void**>(&orig_ExecuteCommandLists));
            MH_EnableHook(pExec);
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommandAllocator(ID3D12Device* pThis, D3D12_COMMAND_LIST_TYPE type, REFIID riid, void** ppAllocator) {
    return orig_CreateCommandAllocator(pThis, type, riid, ppAllocator);
}

HRESULT WINAPI hooked_CreateCommandList(ID3D12Device* pThis, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, ID3D12CommandAllocator* pAlloc, ID3D12PipelineState* pInitState, REFIID riid, void** ppList) {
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
    }
    return hr;
}

HRESULT WINAPI hooked_CreateComputePipelineState(ID3D12Device* pThis, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc, REFIID riid, void** ppPSO) {
    HRESULT hr = orig_CreateComputePipelineState(pThis, pDesc, riid, ppPSO);
    if (FAILED(hr) && pDesc) {
        D3D12_COMPUTE_PIPELINE_STATE_DESC fallbackDesc = *pDesc;
        fallbackDesc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
        hr = orig_CreateComputePipelineState(pThis, &fallbackDesc, riid, ppPSO);
    }
    return hr;
}

HRESULT WINAPI hooked_CreateCommittedResource(ID3D12Device* pThis, const D3D12_HEAP_PROPERTIES* pHeapProps, D3D12_HEAP_FLAGS HeapFlags,
    const D3D12_RESOURCE_DESC* pDesc, D3D12_RESOURCE_STATES InitialState, const D3D12_CLEAR_VALUE* pClear, REFIID riid, void** ppRes) {
    return orig_CreateCommittedResource(pThis, pHeapProps, HeapFlags, pDesc, InitialState, pClear, riid, ppRes);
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
        g_MainDevice = static_cast<ID3D12Device*>(*ppDevice);
        void** vt = *reinterpret_cast<void***>(*ppDevice);
        MH_CreateHook(*(vt + 0),  &hooked_DeviceQueryInterface, reinterpret_cast<void**>(&orig_DeviceQueryInterface));
        MH_CreateHook(*(vt + 8),  &hooked_CreateCommandQueue, reinterpret_cast<void**>(&orig_CreateCommandQueue));
        MH_CreateHook(*(vt + 9),  &hooked_CreateCommandAllocator, reinterpret_cast<void**>(&orig_CreateCommandAllocator));
        MH_CreateHook(*(vt + 10), &hooked_CreateGraphicsPipelineState, reinterpret_cast<void**>(&orig_CreateGraphicsPipelineState));
        MH_CreateHook(*(vt + 11), &hooked_CreateComputePipelineState, reinterpret_cast<void**>(&orig_CreateComputePipelineState));
        MH_CreateHook(*(vt + 12), &hooked_CreateCommandList, reinterpret_cast<void**>(&orig_CreateCommandList));
        MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
        MH_CreateHook(*(vt + 27), &hooked_CreateCommittedResource, reinterpret_cast<void**>(&orig_CreateCommittedResource));
        MH_EnableHook(MH_ALL_HOOKS);
        Log("[HOOK] Installed v3.1 10-Fix RE9 Engine Bypass + Jedi Suite");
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
        Log("=== SpooferDLL v3.1 (10-Fix RE9 Engine Bypass + Jedi Suite) Attached ===");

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
