#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <fstream>
#include <string>
#include "MinHook.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "advapi32.lib")

typedef HRESULT(WINAPI* PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckFeatureSupport)(ID3D12Device*, D3D12_FEATURE, void*, UINT);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CheckInterfaceSupport)(IDXGIAdapter*, REFGUID, LARGE_INTEGER*);
typedef LSTATUS(WINAPI* PFN_RegQueryValueExW)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_CreateDXGIFactory1 orig_CreateDXGIFactory1 = nullptr;
PFN_CheckInterfaceSupport orig_CheckInterfaceSupport = nullptr;
PFN_RegQueryValueExW orig_RegQueryValueExW = nullptr;

bool g_DeviceHooked = false;
bool g_AdapterHooked = false;
std::wstring g_SpooferDir;

// Encodes Windows driver version 32.0.16.1700 -> NVIDIA 617.00
static LARGE_INTEGER MakeDriverVersion617() {
    LARGE_INTEGER li;
    li.QuadPart = (32LL << 48) | (0LL << 32) | (16LL << 16) | 1700LL;
    return li;
}

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

HRESULT WINAPI hooked_CheckInterfaceSupport(IDXGIAdapter* pThis, REFGUID InterfaceName, LARGE_INTEGER* pUMDVersion) {
    HRESULT hr = orig_CheckInterfaceSupport(pThis, InterfaceName, pUMDVersion);
    if (SUCCEEDED(hr) && pUMDVersion) {
        *pUMDVersion = MakeDriverVersion617();
    }
    return hr;
}

LSTATUS WINAPI hooked_RegQueryValueExW(HKEY hKey, LPCWSTR lpValueName, LPDWORD lpReserved, LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    LSTATUS st = orig_RegQueryValueExW(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
    if (st == ERROR_SUCCESS && lpValueName && _wcsicmp(lpValueName, L"DriverVersion") == 0) {
        static const wchar_t kFakeVer[] = L"32.0.16.1700";
        DWORD needed = static_cast<DWORD>(sizeof(kFakeVer));
        if (lpType) *lpType = REG_SZ;
        if (lpcbData) {
            if (lpData && *lpcbData >= needed) {
                memcpy(lpData, kFakeVer, needed);
            }
            *lpcbData = needed;
        }
    }
    return st;
}
HRESULT WINAPI hooked_CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    HRESULT hr = orig_CreateDXGIFactory1(riid, ppFactory);
    if (SUCCEEDED(hr) && ppFactory && *ppFactory && !g_AdapterHooked) {
        auto* pFac = static_cast<IDXGIFactory1*>(*ppFactory);
        IDXGIAdapter1* pAdapter = nullptr;
        if (SUCCEEDED(pFac->EnumAdapters1(0, &pAdapter)) && pAdapter) {
            g_AdapterHooked = true;
            void** aVt = *reinterpret_cast<void***>(pAdapter);
            // IDXGIAdapter::CheckInterfaceSupport is VTable slot 7
            if (MH_CreateHook(*(aVt + 7), &hooked_CheckInterfaceSupport, reinterpret_cast<void**>(&orig_CheckInterfaceSupport)) == MH_OK) {
                MH_EnableHook(*(aVt + 7));
                Log("[HOOK] Driver version spoofed -> 617.00 (32.0.16.1700)");
            }
            pAdapter->Release();
        }
    }
    return hr;
}

HRESULT WINAPI hooked_CheckFeatureSupport(ID3D12Device* pThis, D3D12_FEATURE Feature, void* pData, UINT DataSize) {
    HRESULT hr = orig_CheckFeatureSupport(pThis, Feature, pData, DataSize);
    if (!pData) return hr;

    if (Feature == D3D12_FEATURE_D3D12_OPTIONS && SUCCEEDED(hr)) {
        auto* pOpts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(pData);
        if (pOpts->ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
            pOpts->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER
