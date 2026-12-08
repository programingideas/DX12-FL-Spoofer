#include <windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <d3d11.h>
#include <string>
#include <vector>

#pragma comment(lib, "d3d11.lib")

typedef HRESULT(WINAPI* PFN_CreateDXGIFactory)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT(WINAPI* PFN_CreateDXGIFactory2)(UINT, REFIID, void**);
typedef HRESULT(WINAPI* PFN_DXGIGetDebugInterface1)(UINT, REFIID, void**);

MIDL_INTERFACE("53cb5d8b-7121-472d-b65a-03363f9e7f3a")
ID3D12DXGISwapChainFactory : public IUnknown {
public:
    virtual HRESULT STDMETHODCALLTYPE CreateSwapChain(
        IDXGIFactory* pFactory, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1* pDesc,
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFullscreenDesc,
        IDXGIOutput* pRestrictToOutput, IDXGISwapChain1** ppSwapChain) = 0;
};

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
    ID3D12CommandAllocator* m_cmdAlloc = nullptr;
    ID3D12GraphicsCommandList* m_cmdList = nullptr;
    ID3D12Fence* m_fence = nullptr;
    HANDLE m_fenceEvent = nullptr;
    UINT64 m_fenceValue = 0;
    ID3D12Resource* m_readbackBuf = nullptr;
    UINT m_rowPitch = 0;
    std::vector<ID3D12Resource*> m_buffers;
    UINT m_currentBuffer = 0;

    // Hardware D3D11 presenter swapchain so Windows DWM displays WS_EX_NOREDIRECTIONBITMAP gameplay windows!
    ID3D11Device* m_d3d11Dev = nullptr;
    ID3D11DeviceContext* m_d3d11Ctx = nullptr;
    IDXGISwapChain* m_d3d11Swap = nullptr;
    ID3D11Texture2D* m_d3d11Staging = nullptr;

    void InitD3D11Presenter() {
        if (m_d3d11Swap || !m_hwnd) return;
        DXGI_SWAP_CHAIN_DESC scd = {};
        scd.BufferCount = 2;
        scd.BufferDesc.Width = m_desc.Width;
        scd.BufferDesc.Height = m_desc.Height;
        scd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.OutputWindow = m_hwnd;
        scd.SampleDesc.Count = 1;
        scd.Windowed = TRUE;
        scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
        if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1,
            D3D11_SDK_VERSION, &scd, &m_d3d11Swap, &m_d3d11Dev, nullptr, &m_d3d11Ctx)) && m_d3d11Dev) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = m_desc.Width;
            td.Height = m_desc.Height;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_STAGING;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            m_d3d11Dev->CreateTexture2D(&td, nullptr, &m_d3d11Staging);
        }
    }

    void ReleaseBuffers() {
        if (m_fence && m_queue && m_fenceEvent) {
            m_fenceValue++;
            m_queue->Signal(m_fence, m_fenceValue);
            if (m_fence->GetCompletedValue() < m_fenceValue) {
                m_fence->SetEventOnCompletion(m_fenceValue, m_fenceEvent);
                WaitForSingleObject(m_fenceEvent, 500);
            }
        }
        if (m_d3d11Staging) { m_d3d11Staging->Release(); m_d3d11Staging = nullptr; }
        if (m_d3d11Swap) { m_d3d11Swap->Release(); m_d3d11Swap = nullptr; }
        if (m_d3d11Ctx) { m_d3d11Ctx->Release(); m_d3d11Ctx = nullptr; }
        if (m_d3d11Dev) { m_d3d11Dev->Release(); m_d3d11Dev = nullptr; }
        if (m_readbackBuf) { m_readbackBuf->Release(); m_readbackBuf = nullptr; }
        for (auto* buf : m_buffers) if (buf) buf->Release();
        m_buffers.clear();
        m_currentBuffer = 0;
    }

    void AllocateBuffers() {
        if (!m_device) return;
        if (m_desc.Width == 0) m_desc.Width = 1280;
        if (m_desc.Height == 0) m_desc.Height = 720;
        if (m_desc.BufferCount == 0) m_desc.BufferCount = 2;

        DXGI_FORMAT safeFmt = DXGI_FORMAT_B8G8R8A8_UNORM;
        if (m_desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM || m_desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
            safeFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
        }
        m_desc.Format = safeFmt;

        D3D12_HEAP_PROPERTIES heapProps = {};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC resDesc = {};
        resDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        resDesc.Width = m_desc.Width;
        resDesc.Height = m_desc.Height;
        resDesc.DepthOrArraySize = 1;
        resDesc.MipLevels = 1;
        resDesc.Format = safeFmt;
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

        m_rowPitch = (m_desc.Width * 4 + 255) & ~255;
        D3D12_HEAP_PROPERTIES rbHeap = {};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc = {};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = static_cast<UINT64>(m_rowPitch) * m_desc.Height;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        m_device->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&m_readbackBuf));
    }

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
        if (m_device) {
            m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), reinterpret_cast<void**>(&m_cmdAlloc));
            if (m_cmdAlloc) {
                m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_cmdAlloc, nullptr,
                    __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&m_cmdList));
                if (m_cmdList) m_cmdList->Close();
            }
            m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&m_fence));
            m_fenceEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
            AllocateBuffers();
        }
    }
    ~NativeVkSwapChain() {
        ReleaseBuffers();
        if (m_fenceEvent) CloseHandle(m_fenceEvent);
        if (m_fence) m_fence->Release();
        if (m_cmdList) m_cmdList->Release();
        if (m_cmdAlloc) m_cmdAlloc->Release();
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
        if (!m_buffers.empty() && m_cmdAlloc && m_cmdList && m_readbackBuf && m_queue && m_fence) {
            if (!m_d3d11Swap) InitD3D11Presenter();

            ID3D12Resource* src = m_buffers.at(m_currentBuffer);
            if (src && SUCCEEDED(m_cmdAlloc->Reset()) && SUCCEEDED(m_cmdList->Reset(m_cmdAlloc, nullptr))) {
                D3D12_RESOURCE_BARRIER b1 = {};
                b1.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b1.Transition.pResource = src;
                b1.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                b1.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                b1.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                m_cmdList->ResourceBarrier(1, &b1);

                D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
                dstLoc.pResource = m_readbackBuf;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint.Footprint.Format = m_desc.Format;
                dstLoc.PlacedFootprint.Footprint.Width = m_desc.Width;
                dstLoc.PlacedFootprint.Footprint.Height = m_desc.Height;
                dstLoc.PlacedFootprint.Footprint.Depth = 1;
                dstLoc.PlacedFootprint.Footprint.RowPitch = m_rowPitch;

                D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
                srcLoc.pResource = src;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                m_cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

                D3D12_RESOURCE_BARRIER b2 = b1;
                b2.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                b2.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
                m_cmdList->ResourceBarrier(1, &b2);

                m_cmdList->Close();
                ID3D12CommandList* lists = m_cmdList;
                m_queue->ExecuteCommandLists(1, &lists);

                m_fenceValue++;
                m_queue->Signal(m_fence, m_fenceValue);
                if (m_fence->GetCompletedValue() < m_fenceValue) {
                    m_fence->SetEventOnCompletion(m_fenceValue, m_fenceEvent);
                    WaitForSingleObject(m_fenceEvent, 100);
                }

                void* pData = nullptr;
                D3D12_RANGE readRange = { 0, static_cast<SIZE_T>(m_rowPitch) * m_desc.Height };
                if (SUCCEEDED(m_readbackBuf->Map(0, &readRange, &pData)) && pData) {
                    if (m_d3d11Swap && m_d3d11Ctx && m_d3d11Staging) {
                        D3D11_MAPPED_SUBRESOURCE mapped = {};
                        if (SUCCEEDED(m_d3d11Ctx->Map(m_d3d11Staging, 0, D3D11_MAP_WRITE, 0, &mapped))) {
                            BYTE* srcRow = static_cast<BYTE*>(pData);
                            BYTE* dstRow = static_cast<BYTE*>(mapped.pData);
                            bool swapRB = (m_desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM);
                            for (UINT y = 0; y < m_desc.Height; ++y) {
                                if (!swapRB) {
                                    memcpy(dstRow + y * mapped.RowPitch, srcRow + y * m_rowPitch, m_desc.Width * 4);
                                } else {
                                    UINT32* sPx = reinterpret_cast<UINT32*>(srcRow + y * m_rowPitch);
                                    UINT32* dPx = reinterpret_cast<UINT32*>(dstRow + y * mapped.RowPitch);
                                    for (UINT x = 0; x < m_desc.Width; ++x) {
                                        UINT32 c = *(sPx + x);
                                        *(dPx + x) = (c & 0xFF00FF00u) | ((c & 0x00FF0000u) >> 16) | ((c & 0x000000FFu) << 16);
                                    }
                                }
                            }
                            m_d3d11Ctx->Unmap(m_d3d11Staging, 0);
                            ID3D11Texture2D* pBackBuf = nullptr;
                            if (SUCCEEDED(m_d3d11Swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&pBackBuf))) && pBackBuf) {
                                m_d3d11Ctx->CopyResource(pBackBuf, m_d3d11Staging);
                                pBackBuf->Release();
                            }
                            m_d3d11Swap->Present(0, 0);
                        }
                    }
                    D3D12_RANGE emptyRange = { 0, 0 };
                    m_readbackBuf->Unmap(0, &emptyRange);
                }
            }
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
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT) override {
        ReleaseBuffers();
        if (BufferCount > 0) m_desc.BufferCount = BufferCount;
        if (Width > 0) m_desc.Width = Width;
        if (Height > 0) m_desc.Height = Height;
        if (NewFormat != DXGI_FORMAT_UNKNOWN) m_desc.Format = NewFormat;
        AllocateBuffers();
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
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pFull, IDXGIOutput* pOut, IDXGISwapChain1** ppSwapChain) override {
        ID3D12DXGISwapChainFactory* pVkScFactory = nullptr;
        if (pDevice && SUCCEEDED(pDevice->QueryInterface(__uuidof(ID3D12DXGISwapChainFactory), reinterpret_cast<void**>(&pVkScFactory))) && pVkScFactory) {
            HRESULT hr = pVkScFactory->CreateSwapChain(this, hWnd, pDesc, pFull, pOut, ppSwapChain);
            pVkScFactory->Release();
            if (SUCCEEDED(hr)) return hr;
        }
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
