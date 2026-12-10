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
typedef HRESULT(WINAPI* PFN_DeviceQueryInterface)(IUnknown*, REFIID, void**);

PFN_D3D12CreateDevice orig_D3D12CreateDevice = nullptr;
PFN_CheckFeatureSupport orig_CheckFeatureSupport = nullptr;
PFN_DeviceQueryInterface orig_DeviceQueryInterface = nullptr;

bool g_DeviceVTableHooked = false;
std::wstring g_SpooferDir;
void* g_ExtendedVTable[80] = {};

struct ExtendedDeviceWrapper {
    void** vtable;
    ID3D12Device* realDev;
    ULONG refCount;
};

void Log(const std::string& msg) {
    std::ofstream logFile(g_SpooferDir + L"\\spoofer.log", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

// Safe fallback implementations for ID3D12Device1..ID3D12Device10 slots (44..79)
HRESULT STDMETHODCALLTYPE Stub_ReturnSOK(ExtendedDeviceWrapper*) { return S_OK; }
HRESULT STDMETHODCALLTYPE Stub_ReturnNotImpl(ExtendedDeviceWrapper*) { return E_NOTIMPL; }
void STDMETHODCALLTYPE Stub_ReturnVoid(ExtendedDeviceWrapper*) {}

HRESULT STDMETHODCALLTYPE Ext_CreateCommandList1(ExtendedDeviceWrapper* pWrap, UINT nodeMask, D3D12_COMMAND_LIST_TYPE type, D3D12_COMMAND_LIST_FLAGS, REFIID riid, void** ppList) {
    ID3D12CommandAllocator* pTmpAlloc = nullptr;
    if (SUCCEEDED(pWrap->realDev->CreateCommandAllocator(type, __uuidof(ID3D12CommandAllocator), reinterpret_cast<void**>(&pTmpAlloc)))) {
        HRESULT hr = pWrap->realDev->CreateCommandList(nodeMask, type, pTmpAlloc, nullptr, riid, ppList);
        if (SUCCEEDED(hr) && ppList && *ppList) static_cast<ID3D12GraphicsCommandList*>(*ppList)->Close();
        pTmpAlloc->Release();
        return hr;
    }
    return E_FAIL;
}

HRESULT STDMETHODCALLTYPE Ext_CreateCommittedResource1(ExtendedDeviceWrapper* pWrap, const D3D12_HEAP_PROPERTIES* h, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC* d, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* c, ID3D12ProtectedResourceSession*, REFIID r, void** p) {
    return pWrap->realDev->CreateCommittedResource(h, f, d, s, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreateCommittedResource2(ExtendedDeviceWrapper* pWrap, const D3D12_HEAP_PROPERTIES* h, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC1* d1, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* c, ID3D12ProtectedResourceSession*, REFIID r, void** p) {
    D3D12_RESOURCE_DESC d = {};
    if (d1) memcpy(&d, d1, sizeof(D3D12_RESOURCE_DESC));
    return pWrap->realDev->CreateCommittedResource(h, f, &d, s, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreateCommittedResource3(ExtendedDeviceWrapper* pWrap, const D3D12_HEAP_PROPERTIES* h, D3D12_HEAP_FLAGS f, const D3D12_RESOURCE_DESC1* d1, D3D12_BARRIER_LAYOUT, const D3D12_CLEAR_VALUE* c, ID3D12ProtectedResourceSession*, UINT32, DXGI_FORMAT*, REFIID r, void** p) {
    D3D12_RESOURCE_DESC d = {};
    if (d1) memcpy(&d, d1, sizeof(D3D12_RESOURCE_DESC));
    return pWrap->realDev->CreateCommittedResource(h, f, &d, D3D12_RESOURCE_STATE_COMMON, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreatePlacedResource1(ExtendedDeviceWrapper* pWrap, ID3D12Heap* h, UINT64 o, const D3D12_RESOURCE_DESC1* d1, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* c, REFIID r, void** p) {
    D3D12_RESOURCE_DESC d = {};
    if (d1) memcpy(&d, d1, sizeof(D3D12_RESOURCE_DESC));
    return pWrap->realDev->CreatePlacedResource(h, o, &d, s, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreatePlacedResource2(ExtendedDeviceWrapper* pWrap, ID3D12Heap* h, UINT64 o, const D3D12_RESOURCE_DESC1* d1, D3D12_BARRIER_LAYOUT, const D3D12_CLEAR_VALUE* c, UINT32, DXGI_FORMAT*, REFIID r, void** p) {
    D3D12_RESOURCE_DESC d = {};
    if (d1) memcpy(&d, d1, sizeof(D3D12_RESOURCE_DESC));
    return pWrap->realDev->CreatePlacedResource(h, o, &d, D3D12_RESOURCE_STATE_COMMON, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreateReservedResource1(ExtendedDeviceWrapper* pWrap, const D3D12_RESOURCE_DESC* d, D3D12_RESOURCE_STATES s, const D3D12_CLEAR_VALUE* c, ID3D12ProtectedResourceSession*, REFIID r, void** p) {
    return pWrap->realDev->CreateReservedResource(d, s, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreateReservedResource2(ExtendedDeviceWrapper* pWrap, const D3D12_RESOURCE_DESC* d, D3D12_BARRIER_LAYOUT, const D3D12_CLEAR_VALUE* c, ID3D12ProtectedResourceSession*, UINT32, DXGI_FORMAT*, REFIID r, void** p) {
    return pWrap->realDev->CreateReservedResource(d, D3D12_RESOURCE_STATE_COMMON, c, r, p);
}

HRESULT STDMETHODCALLTYPE Ext_CreateCommandQueue1(ExtendedDeviceWrapper* pWrap, const D3D12_COMMAND_QUEUE_DESC* d, REFIID, REFIID r, void** p) {
    return pWrap->realDev->CreateCommandQueue(d, r, p);
}

// Forwarders for slots 0..43 (QueryInterface, AddRef, Release + ID3D12Device methods)
HRESULT STDMETHODCALLTYPE Ext_QueryInterface(ExtendedDeviceWrapper* pWrap, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(ID3D12Object) || riid == __uuidof(ID3D12Device) ||
        riid == __uuidof(ID3D12Device1) || riid == __uuidof(ID3D12Device2) || riid == __uuidof(ID3D12Device3) ||
        riid == __uuidof(ID3D12Device4) || riid == __uuidof(ID3D12Device5) || riid == __uuidof(ID3D12Device6) ||
        riid == __uuidof(ID3D12Device7) || riid == __uuidof(ID3D12Device8) || riid == __uuidof(ID3D12Device9) ||
        riid == __uuidof(ID3D12Device10)) {
        InterlockedIncrement(&pWrap->refCount);
        *ppv = pWrap;
        return S_OK;
    }
    return pWrap->realDev->QueryInterface(riid, ppv);
}

ULONG STDMETHODCALLTYPE Ext_AddRef(ExtendedDeviceWrapper* pWrap) {
    return InterlockedIncrement(&pWrap->refCount);
}

ULONG STDMETHODCALLTYPE Ext_Release(ExtendedDeviceWrapper* pWrap) {
    ULONG r = InterlockedDecrement(&pWrap->refCount);
    if (r == 0) {
        pWrap->realDev->Release();
        delete pWrap;
    }
    return r;
}

HRESULT WINAPI hooked_DeviceQueryInterface(IUnknown* pThis, REFIID riid, void** ppv) {
    HRESULT hr = orig_DeviceQueryInterface(pThis, riid, ppv);
    if (FAILED(hr) && ppv) {
        if (riid == __uuidof(ID3D12Device1) || riid == __uuidof(ID3D12Device2) || riid == __uuidof(ID3D12Device3) ||
            riid == __uuidof(ID3D12Device4) || riid == __uuidof(ID3D12Device5) || riid == __uuidof(ID3D12Device6) ||
            riid == __uuidof(ID3D12Device7) || riid == __uuidof(ID3D12Device8) || riid == __uuidof(ID3D12Device9) ||
            riid == __uuidof(ID3D12Device10)) {
            auto* pWrap = new ExtendedDeviceWrapper{ g_ExtendedVTable, static_cast<ID3D12Device*>(pThis), 1 };
            pThis->AddRef();
            *ppv = pWrap;
            Log("[HOOK] Returned 80-slot ID3D12Device10 VTable Wrapper!");
            return S_OK;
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
    return hr;
}

void BuildExtendedVTable(void* pRealDev) {
    void** realVt = *reinterpret_cast<void***>(pRealDev);
    g_ExtendedVTable[0] = reinterpret_cast<void*>(&Ext_QueryInterface);
    g_ExtendedVTable[1] = reinterpret_cast<void*>(&Ext_AddRef);
    g_ExtendedVTable[2] = reinterpret_cast<void*>(&Ext_Release);
    // Note: slots 3..43 in realVt take ID3D12Device* as 'this'; fill 44..79 with safe Device1..Device10 handlers
    for (int i = 44; i < 80; ++i) g_ExtendedVTable[i] = reinterpret_cast<void*>(&Stub_ReturnNotImpl);
    g_ExtendedVTable[46] = reinterpret_cast<void*>(&Stub_ReturnSOK); // SetResidencyPriority
    g_ExtendedVTable[50] = reinterpret_cast<void*>(&Ext_CreateCommandList1);
    g_ExtendedVTable[52] = reinterpret_cast<void*>(&Ext_CreateCommittedResource1);
    g_ExtendedVTable[54] = reinterpret_cast<void*>(&Ext_CreateReservedResource1);
    g_ExtendedVTable[57] = reinterpret_cast<void*>(&Stub_ReturnVoid); // RemoveDevice
    g_ExtendedVTable[58] = reinterpret_cast<void*>(&Stub_ReturnSOK);  // EnumerateMetaCommands
    g_ExtendedVTable[59] = reinterpret_cast<void*>(&Stub_ReturnSOK);  // EnumerateMetaCommandParameters
    g_ExtendedVTable[64] = reinterpret_cast<void*>(&Stub_ReturnSOK);  // SetBackgroundProcessingMode
    g_ExtendedVTable[68] = reinterpret_cast<void*>(&Ext_CreateCommittedResource2);
    g_ExtendedVTable[69] = reinterpret_cast<void*>(&Ext_CreatePlacedResource1);
    g_ExtendedVTable[73] = reinterpret_cast<void*>(&Stub_ReturnSOK);  // ShaderCacheControl
    g_ExtendedVTable[74] = reinterpret_cast<void*>(&Ext_CreateCommandQueue1);
    g_ExtendedVTable[75] = reinterpret_cast<void*>(&Ext_CreateCommittedResource3);
    g_ExtendedVTable[76] = reinterpret_cast<void*>(&Ext_CreatePlacedResource2);
    g_ExtendedVTable[77] = reinterpret_cast<void*>(&Ext_CreateReservedResource2);
}

void InstallDeviceVTableHooks(void* pDev) {
    if (!pDev || g_DeviceVTableHooked) return;
    g_DeviceVTableHooked = true;
    BuildExtendedVTable(pDev);
    void** vt = *reinterpret_cast<void***>(pDev);

    MH_CreateHook(*(vt + 0), &hooked_DeviceQueryInterface, reinterpret_cast<void**>(&orig_DeviceQueryInterface));
    MH_CreateHook(*(vt + 13), &hooked_CheckFeatureSupport, reinterpret_cast<void**>(&orig_CheckFeatureSupport));
    MH_EnableHook(MH_ALL_HOOKS);
    Log("[HOOK] Installed 80-Slot ID3D12Device10 VTable Extender + Feature Spoofer");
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

        Log("=== SpooferDLL v1.6 (80-Slot ID3D12Device10 VTable Extender) Attached ===");

        if (MH_Initialize() == MH_OK) {
            HMODULE hD3D12 = LoadLibraryW(L"d3d12.dll");
            if (hD3D12) {
                MH_CreateHook(GetProcAddress(hD3D12, "D3D12CreateDevice"), &hooked_D3D12CreateDevice, reinterpret_cast<void**>(&orig_D3D12CreateDevice));
            }
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        MH_Uninitialize();
    }
    return TRUE;
}

