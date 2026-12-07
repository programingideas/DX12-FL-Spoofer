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

#ifndef D3D_FEATURE_LEVEL_12_2
#define D3D_FEATURE_LEVEL_12_2 ((D3D_FEATURE_LEVEL)0xc200)
#endif

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_D3D12GetInterface)(REFCLSID, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HMODULE(WINAPI* PFN_LoadLibraryExW)(LPCWSTR, HANDLE, DWORD);
typedef HMODULE(WINAPI* PFN_LoadLibraryW)(LPCWSTR);
typedef HMODULE(WINAPI* PFN_GetModuleHandleW)(LPCWSTR);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_D3D12GetInterface orig_D3D12GetInterface = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreateDXGIFactory orig_CreateDXGIFactory = nullptr;
PFN_CreateDXGIFactory1 orig_CreateDXGIFactory1 = nullptr;
PFN_CreateDXGIFactory2 orig_CreateDXGIFactory2 = nullptr;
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

// Instant-flush logger so nothing is ever lost when a crash occurs
void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

// Vectored Exception Handler: Catches exact crashing DLL, offset, and exception code before process dies
LONG CALLBACK CrashTracerHandler(PEXCEPTION_POINTERS pEx) {
    DWORD code = pEx->ExceptionRecord->ExceptionCode;
    // Ignore normal C++ / Win32 thread naming & debugger exceptions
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
    SetEnvironmentVariableW(L"VKD3D_CONFIG", L"no_dxr,no_upload_hvv,pipeline_library_app_cache");
    SetEnvironmentVariableW(L"VKD3D_SHADER_CACHE_PATH", cacheDir.c_str());

    Log("[STEP] Loading vkd3d\\dxgi.dll...");
    g_Vkd3dDxgiModule = orig_LoadLibraryExW((vkd3dDir + L"\\dxgi.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    Log("[STEP] Loading vkd3d\\d3d12core.dll...");
    g_Vkd3dCoreModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12core.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    Log("[STEP] Loading vkd3d\\d3d12.dll...");
    g_Vkd3dModule = orig_LoadLibraryExW((vkd3dDir + L"\\d3d12.dll").c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    g_LoadingVkd3dNow = false;
    g_Vkd3dLoaded = true;

    if (g_Vkd3dModule && g_Vkd3dCoreModule) {
        Log(g_Vkd3dDxgiModule ? "[HOOK] Proton-Mode Ready: Loaded vkd3d + Native VkDxgi!" : "[HOOK] Loaded vkd3d-proton (d3d12 + d3d12core)!");
    } else {
        Log("[ERROR] Failed to load vkd3d\\d3d12.dll or d3d12core.dll!");
    }
}

HRESULT WINAPI hooked_D3D12GetInterface(REFCLSID rclsid, REFIID riid, void** ppvDebug) {
    Log("[CALL] D3D12GetInterface called");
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
