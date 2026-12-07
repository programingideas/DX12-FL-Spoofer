#include <windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <string>
#include <vector>

typedef HRESULT(WINAPI* PFN_CreateDXGIFactory)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT(WINAPI* PFN_DXGIGetDebugInterface1)(UINT, REFIID, void**);

static HMODULE g_RealDxgi = nullptr;

HMODULE GetRealDxgi() {
    if (!g_RealDxgi) {
        wchar_t sysDir[MAX_PATH];
        GetSystemDirectoryW(sysDir, MAX_PATH);
        std::wstring path = std::wstring(sysDir) + L"\\dxgi.dll";
        g_RealDxgi = LoadLibraryW(path.c_str());
    }
    return g_RealDxgi;
}

class NativeVkSwapChain : public IDXGISwapChain4 {
    ULONG m_refCount = 1;
    HWND m_hwnd = nullptr;
    DXGI_SWAP_CHAIN_DESC1 m_desc = {};
    ID3D12Device* m_device = nullptr;
    ID3D12CommandQueue* m_queue = nullptr;
    std::vector<ID3D12Resource*> m_buffers;
    UINT m_currentBuffer = 0;

public:
    NativeVkSwapChain(ID3D12CommandQueue* pQueue, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc)
        : m_hwnd(hWnd), m_desc(*pDesc), m_queue(pQueue) {
        if (m_queue) {
            m_queue->AddRef();
            m_queue->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&m_device));
        }
        if (m_desc.Width == 0 || m_desc.Height == 0) {
            RECT rc = {};
            GetClientRect(m_hwnd, &rc);
            if (m_desc.Width == 0) m_desc.Width = (rc.right - rc.left) > 0 ? (rc.right - rc.left) : 1280;
            if (m_desc.Height == 0) m_desc.Height = (rc.bottom - rc.top) > 0 ? (rc.bottom - rc.top) : 720;
        }
        if (m_desc.BufferCount == 0) m_desc.BufferCount = 2;

        if (m_device) {
            D3D12_HEAP_PROPERTIES heapProps = {};
            heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC resDesc = {};
            resDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            resDesc.Width = m_desc.Width;
            resDesc.Height = m_desc.Height;
            resDesc.DepthOrArraySize = 1;
            resDesc.MipLevels = 1;
            resDesc.Format = m_desc.Format != DXGI_FORMAT_UNKNOWN ? m_desc.Format : DXGI_FORMAT_R8G8B8A8_UNORM;
            resDesc.SampleDesc.Count = 1;
            resDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            resDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            for (UINT i = 0; i < m_desc.BufferCount; ++i) {
                ID3D12Resource* pRes = nullptr;
                if (SUCCEEDED(m_device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resDesc,
                    D3D12_RESOURCE_STATE_PRESENT, nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&pRes)))) {
                    m_buffers.push_back(pRes);
                }
            }
        }
    }
    ~NativeVkSwapChain() {
        for (auto* buf : m_buffers) if (buf) buf->Release();
        if (m_device) m_device->Release();
        if (m_queue) m_queue->Release();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDXGIObject) || riid == __uuidof(IDXGIDeviceSubObject) ||
            riid == __uuidof(IDXGISwapChain) || riid == __uuidof(IDXGISwapChain1) || riid == __uuidof(IDXGISwapChain2) ||
            riid == __uuidof(IDXGISwapChain3) || riid == __uuidof(IDXGISwapChain4)) {
            *ppv = static_cast<IDXGISwapChain4*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_refCount); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = InterlockedDecrement(&m_refCount);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void**) override { return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** ppDevice) override {
        return m_device ? m_device->QueryInterface(riid, ppDevice) : E_FAIL;
    }

    HRESULT STDMETHODCALLTYPE Present(UINT SyncInterval, UINT Flags) override {
        if (!m_buffers.empty()) {
            m_currentBuffer = (m_currentBuffer + 1) % static_cast<UINT>(m_buffers.size());
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetBuffer(UINT Buffer, REFIID riid, void** ppSurface) override {
        if (Buffer >= m_buffers.size() || !m_buffers.at(Buffer)) return E_INVALIDARG;
        return m_buffers.at(Buffer)->QueryInterface(riid, ppSurface);
    }

    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL, IDXGIOutput*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL* pFullscreen, IDXGIOutput** ppTarget) override {
        if (pFullscreen) *pFullscreen = FALSE;
        if (ppTarget) *ppTarget = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* pDesc) override {
        if (!pDesc) return E_INVALIDARG;
        ZeroMemory(pDesc, sizeof(*pDesc));
        pDesc->BufferDesc.Width = m_desc.Width;
        pDesc->BufferDesc.Height = m_desc.Height;
        pDesc->BufferDesc.Format = m_desc.Format;
        pDesc->SampleDesc = m_desc.SampleDesc;
        pDesc->BufferUsage = m_desc.BufferUsage;
        pDesc->BufferCount = m_desc.BufferCount;
        pDesc->OutputWindow = m_hwnd;
        pDesc->Windowed = TRUE;
        pDesc->SwapEffect = m_desc.SwapEffect;
        pDesc->Flags = m_desc.Flags;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT, UINT Width, UINT Height, DXGI_FORMAT, UINT) override {
        if (Width > 0) m_desc.Width = Width;
        if (Height > 0) m_desc.Height = Height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput**) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT* pLastPresentCount) override {
        if (pLastPresentCount) *pLastPresentCount = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_SWAP_CHAIN_DESC1* pDesc) override {
        if (!pDesc) return E_INVALIDARG;
        *pDesc = m_desc;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pDesc) override {
        if (!pDesc) return E_INVALIDARG;
        ZeroMemory(pDesc, sizeof(*pDesc));
        pDesc->Windowed = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetHwnd(HWND* pHwnd) override {
        if (pHwnd) *pHwnd = m_hwnd;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCoreWindow(REFIID, void**) override { return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE Present1(UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS*) override {
        return Present(SyncInterval, PresentFlags);
    }
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return FALSE; }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput**) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA*) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION* pRotation) override {
        if (pRotation) *pRotation = DXGI_MODE_ROTATION_IDENTITY;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSourceSize(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetSourceSize(UINT* pWidth, UINT* pHeight) override {
        if (pWidth) *pWidth = m_desc.Width;
        if (pHeight) *pHeight = m_desc.Height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT* pMaxLatency) override {
        if (pMaxLatency) *pMaxLatency = 3;
        return S_OK;
    }
    HANDLE STDMETHODCALLTYPE GetFrameLatencyWaitableObject() override { return CreateEventW(NULL, FALSE, TRUE, NULL); }
    HRESULT STDMETHODCALLTYPE SetMatrixTransform(const DXGI_MATRIX_3X2_F*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetMatrixTransform(DXGI_MATRIX_3X2_F*) override { return E_FAIL; }
    UINT STDMETHODCALLTYPE GetCurrentBackBufferIndex() override { return m_currentBuffer; }
    HRESULT STDMETHODCALLTYPE CheckColorSpaceSupport(DXGI_COLOR_SPACE_TYPE, UINT* pColorSpaceSupport) override {
        if (pColorSpaceSupport) *pColorSpaceSupport = DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorSpace1(DXGI_COLOR_SPACE_TYPE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResizeBuffers1(UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT Format, UINT SwapChainFlags, const UINT*, IUnknown* const*) override {
        return ResizeBuffers(BufferCount, Width, Height, Format, SwapChainFlags);
    }
    HRESULT STDMETHODCALLTYPE SetHDRMetaData(DXGI_HDR_METADATA_TYPE, UINT, void*) override { return S_OK; }
};
class NativeVkFactory : public IDXGIFactory7 {
    ULONG m_refCount = 1;
    IDXGIFactory7* m_realFactory = nullptr;

public:
    NativeVkFactory(IDXGIFactory7* pReal) : m_realFactory(pReal) {}
    ~NativeVkFactory() { if (m_realFactory) m_realFactory->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDXGIObject) || riid == __uuidof(IDXGIFactory) ||
            riid == __uuidof(IDXGIFactory1) || riid == __uuidof(IDXGIFactory2) || riid == __uuidof(IDXGIFactory3) ||
            riid == __uuidof(IDXGIFactory4) || riid == __uuidof(IDXGIFactory5) || riid == __uuidof(IDXGIFactory6) ||
            riid == __uuidof(IDXGIFactory7)) {
            *ppv = static_cast<IDXGIFactory7*>(this);
            AddRef();
            return S_OK;
        }
        return m_realFactory->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_refCount); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = InterlockedDecrement(&m_refCount);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID g, UINT s, const void* d) override { return m_realFactory->SetPrivateData(g, s, d); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID g, const IUnknown* u) override { return m_realFactory->SetPrivateDataInterface(g, u); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID g, UINT* s, void* d) override { return m_realFactory->GetPrivateData(g, s, d); }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID r, void** p) override { return m_realFactory->GetParent(r, p); }
    HRESULT STDMETHODCALLTYPE EnumAdapters(UINT i, IDXGIAdapter** p) override { return m_realFactory->EnumAdapters(i, p); }
    HRESULT STDMETHODCALLTYPE MakeWindowAssociation(HWND h, UINT f) override { return m_realFactory->MakeWindowAssociation(h, f); }
    HRESULT STDMETHODCALLTYPE GetWindowAssociation(HWND* h) override { return m_realFactory->GetWindowAssociation(h); }
    HRESULT STDMETHODCALLTYPE CreateSwapChain(IUnknown* pDevice, DXGI_SWAP_CHAIN_DESC* pDesc, IDXGISwapChain** ppSwapChain) override {
        ID3D12CommandQueue* pQueue = nullptr;
        if (pDevice && SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&pQueue)))) {
            DXGI_SWAP_CHAIN_DESC1 d1 = {};
            d1.Width = pDesc->BufferDesc.Width;
            d1.Height = pDesc->BufferDesc.Height;
            d1.Format = pDesc->BufferDesc.Format;
            d1.SampleDesc = pDesc->SampleDesc;
            d1.BufferUsage = pDesc->BufferUsage;
            d1.BufferCount = pDesc->BufferCount;
            d1.SwapEffect = pDesc->SwapEffect;
            d1.Flags = pDesc->Flags;
            *ppSwapChain = new NativeVkSwapChain(pQueue, pDesc->OutputWindow, &d1);
            pQueue->Release();
            return S_OK;
        }
        return m_realFactory->CreateSwapChain(pDevice, pDesc, ppSwapChain);
    }
    HRESULT STDMETHODCALLTYPE CreateSoftwareAdapter(HMODULE m, IDXGIAdapter** p) override { return m_realFactory->CreateSoftwareAdapter(m, p); }
    HRESULT STDMETHODCALLTYPE EnumAdapters1(UINT i, IDXGIAdapter1** p) override { return m_realFactory->EnumAdapters1(i, p); }
    BOOL STDMETHODCALLTYPE IsCurrent() override { return m_realFactory->IsCurrent(); }
    BOOL STDMETHODCALLTYPE IsWindowedStereoEnabled() override { return m_realFactory->IsWindowedStereoEnabled(); }
    HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IUnknown* pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1** ppSwapChain) override {
        ID3D12CommandQueue* pQueue = nullptr;
        if (pDevice && SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&pQueue)))) {
            *ppSwapChain = new NativeVkSwapChain(pQueue, hWnd, pDesc);
            pQueue->Release();
            return S_OK;
        }
        return E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE CreateSwapChainForCoreWindow(IUnknown*, IUnknown*, const DXGI_SWAP_CHAIN_DESC1*, IDXGIOutput*, IDXGISwapChain1**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSharedResourceAdapterLuid(HANDLE h, LUID* l) override { return m_realFactory->GetSharedResourceAdapterLuid(h, l); }
    HRESULT STDMETHODCALLTYPE RegisterStereoStatusWindow(HWND h, UINT m, DWORD* c) override { return m_realFactory->RegisterStereoStatusWindow(h, m, c); }
    HRESULT STDMETHODCALLTYPE RegisterStereoStatusEvent(HANDLE e, DWORD* c) override { return m_realFactory->RegisterStereoStatusEvent(e, c); }
    void STDMETHODCALLTYPE UnregisterStereoStatus(DWORD c) override { m_realFactory->UnregisterStereoStatus(c); }
    HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusWindow(HWND h, UINT m, DWORD* c) override { return m_realFactory->RegisterOcclusionStatusWindow(h, m, c); }
    HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusEvent(HANDLE e, DWORD* c) override { return m_realFactory->RegisterOcclusionStatusEvent(e, c); }
    void STDMETHODCALLTYPE UnregisterOcclusionStatus(DWORD c) override { m_realFactory->UnregisterOcclusionStatus(c); }
    HRESULT STDMETHODCALLTYPE CreateSwapChainForComposition(IUnknown*, const DXGI_SWAP_CHAIN_DESC1*, IDXGIOutput*, IDXGISwapChain1**) override { return E_NOTIMPL; }
    UINT STDMETHODCALLTYPE GetCreationFlags() override { return m_realFactory->GetCreationFlags(); }
    HRESULT STDMETHODCALLTYPE EnumAdapterByLuid(LUID l, REFIID r, void** p) override { return m_realFactory->EnumAdapterByLuid(l, r, p); }
    HRESULT STDMETHODCALLTYPE EnumWarpAdapter(REFIID r, void** p) override { return m_realFactory->EnumWarpAdapter(r, p); }
    HRESULT STDMETHODCALLTYPE CheckFeatureSupport(DXGI_FEATURE f, void* d, UINT s) override { return m_realFactory->CheckFeatureSupport(f, d, s); }
    HRESULT STDMETHODCALLTYPE EnumAdapterByGpuPreference(UINT i, DXGI_GPU_PREFERENCE pref, REFIID r, void** p) override {
        return m_realFactory->EnumAdapterByGpuPreference(i, pref, r, p);
    }
    HRESULT STDMETHODCALLTYPE RegisterAdaptersChangedEvent(HANDLE e, DWORD* c) override { return m_realFactory->RegisterAdaptersChangedEvent(e, c); }
    HRESULT STDMETHODCALLTYPE UnregisterAdaptersChangedEvent(DWORD c) override { return m_realFactory->UnregisterAdaptersChangedEvent(c); }
};

extern "C" HRESULT WINAPI CreateDXGIFactory2(UINT Flags, REFIID riid, void** ppFactory) {
    HMODULE hReal = GetRealDxgi();
    if (!hReal) return E_FAIL;
    auto fn = reinterpret_cast<PFN_CreateDXGIFactory2>(GetProcAddress(hReal, "CreateDXGIFactory2"));
    IDXGIFactory7* pRealFactory = nullptr;
    HRESULT hr = fn(Flags, __uuidof(IDXGIFactory7), reinterpret_cast<void**>(&pRealFactory));
    if (SUCCEEDED(hr) && pRealFactory) {
        auto* pWrap = new NativeVkFactory(pRealFactory);
        hr = pWrap->QueryInterface(riid, ppFactory);
        pWrap->Release();
    }
    return hr;
}

extern "C" HRESULT WINAPI CreateDXGIFactory1(REFIID riid, void** ppFactory) {
    return CreateDXGIFactory2(0, riid, ppFactory);
}

extern "C" HRESULT WINAPI CreateDXGIFactory(REFIID riid, void** ppFactory) {
    return CreateDXGIFactory2(0, riid, ppFactory);
}

extern "C" HRESULT WINAPI DXGIGetDebugInterface1(UINT Flags, REFIID riid, void** pDebug) {
    HMODULE hReal = GetRealDxgi();
    if (!hReal) return E_NOINTERFACE;
    auto fn = reinterpret_cast<PFN_DXGIGetDebugInterface1>(GetProcAddress(hReal, "DXGIGetDebugInterface1"));
    return fn ? fn(Flags, riid, pDebug) : E_NOINTERFACE;
}
