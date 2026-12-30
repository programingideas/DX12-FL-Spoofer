HMODULE WINAPI hooked_LoadLibraryExW(LPCWSTR lpLibFileName, HANDLE hFile, DWORD dwFlags) {
    if (g_UseVkd3d && g_Vkd3dModule && IsD3D12Dll(lpLibFileName)) {
        return g_Vkd3dModule;
    }
    return orig_LoadLibraryExW(lpLibFileName, hFile, dwFlags);
}

HMODULE WINAPI hooked_LoadLibraryW(LPCWSTR lpLibFileName) {
    if (g_UseVkd3d && g_Vkd3dModule && IsD3D12Dll(lpLibFileName)) {
        return g_Vkd3dModule;
    }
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

        std::wstring spoofBuf(16, L'\0');
        DWORD spoofLen = GetEnvironmentVariableW(L"SPOOFER_SPOOF_12_0", &spoofBuf[0], 16);
        if (spoofLen > 0) {
            spoofBuf.resize(spoofLen);
            if (spoofBuf == L"1") {
                g_Spoof12_0 = true;
            }
        }

        Log("=== SpooferDLL v0.3 (FL 11_0 Translation + Null-PSO Guard) Attached ===");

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
