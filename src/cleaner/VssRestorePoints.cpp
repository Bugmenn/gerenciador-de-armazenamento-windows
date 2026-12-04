#include "storagecleaner/VssRestorePoints.h"
#include "storagecleaner/Utils.h"

#include <windows.h>
#include <wbemidl.h>
#include <wrl/client.h>

#include <chrono>
#include <cwchar>

namespace storagecleaner {

using Microsoft::WRL::ComPtr;

bool IsRunningElevated() {
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return false;

    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    bool elevated = false;
    if (::GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size))
        elevated = elevation.TokenIsElevated != 0;

    ::CloseHandle(token);
    return elevated;
}

namespace {

// Variant de texto lido do WMI, liberado ao sair do escopo.
struct Variant {
    VARIANT v;
    Variant() { ::VariantInit(&v); }
    ~Variant() { ::VariantClear(&v); }
    Variant(const Variant&) = delete;
    Variant& operator=(const Variant&) = delete;
    std::wstring Text() const { return v.vt == VT_BSTR && v.bstrVal ? std::wstring(v.bstrVal) : std::wstring(); }
};

// "\\?\Volume{...}\" da unidade do Windows, no formato de Win32_ShadowCopy.VolumeName.
std::wstring SystemVolumeName() {
    wchar_t windowsDir[MAX_PATH];
    UINT len = ::GetWindowsDirectoryW(windowsDir, MAX_PATH);
    if (len < 3 || windowsDir[1] != L':') return {};
    wchar_t root[] = L"X:\\";
    root[0] = windowsDir[0];
    wchar_t volume[MAX_PATH];
    if (!::GetVolumeNameForVolumeMountPointW(root, volume, MAX_PATH)) return {};
    return volume;
}

} // namespace

std::vector<ShadowCopyInfo> ListShadowCopies(const std::atomic<bool>* cancel) {
    std::vector<ShadowCopyInfo> result;
    if (!IsRunningElevated()) return result;
    const std::wstring systemVolume = SystemVolumeName();
    if (systemVolume.empty()) return result;

    // Worker do ScanEngine: COM é por thread (contado por referência).
    HRESULT comInit = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool complete = false;
    {
        ComPtr<IWbemLocator> locator;
        ComPtr<IWbemServices> services;
        ComPtr<IEnumWbemClassObject> rows;
        BSTR ns = ::SysAllocString(L"ROOT\\CIMV2");
        BSTR wql = ::SysAllocString(L"WQL");
        BSTR query = ::SysAllocString(L"SELECT ID, InstallDate, VolumeName FROM Win32_ShadowCopy");
        bool ok = SUCCEEDED(::CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&locator))) &&
                  // MAX_WAIT: o ConnectServer desiste em ~2 min em vez de esperar
                  // para sempre um winmgmt travado.
                  SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                                   nullptr, nullptr, &services)) &&
                  // Sem CoInitializeSecurity no processo: a identidade de
                  // chamada vai direto no proxy.
                  SUCCEEDED(::CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                                RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr,
                                                EOAC_NONE)) &&
                  SUCCEEDED(services->ExecQuery(wql, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                                nullptr, &rows));
        ::SysFreeString(ns);
        ::SysFreeString(wql);
        ::SysFreeString(query);
        if (ok) {
            // Ferramenta do sistema sempre com prazo (evita travar um processo
            // elevado): espera em fatias curtas para atender ao cancelamento e
            // desiste no prazo total. Lista incompleta não serve — a escolha dos
            // N mais recentes depende de ver todos.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            for (ComPtr<IWbemClassObject> row; ; row.Reset()) {
                if ((cancel && cancel->load()) || std::chrono::steady_clock::now() > deadline) {
                    complete = false;
                    break;
                }
                ULONG returned = 0;
                HRESULT next = rows->Next(1000, 1, &row, &returned);
                if (next == WBEM_S_TIMEDOUT) continue;
                if (next != WBEM_S_NO_ERROR || returned == 0) {
                    complete = next == WBEM_S_FALSE;
                    break;
                }
                Variant id, date, volume;
                if (FAILED(row->Get(L"ID", 0, &id.v, nullptr, nullptr)) ||
                    FAILED(row->Get(L"InstallDate", 0, &date.v, nullptr, nullptr)) ||
                    FAILED(row->Get(L"VolumeName", 0, &volume.v, nullptr, nullptr)))
                    continue;
                if (_wcsicmp(volume.Text().c_str(), systemVolume.c_str()) != 0) continue;
                ShadowCopyInfo info;
                info.id = id.Text();
                info.creationTime = date.Text();
                if (!info.id.empty()) result.push_back(std::move(info));
            }
        }
    }
    if (SUCCEEDED(comInit)) ::CoUninitialize();

    if (!complete || !OrderOldestFirst(result)) result.clear();
    return result;
}

bool DeleteShadowCopy(const std::wstring& id) {
    if (!IsRunningElevated()) return false;

    std::wstring vssadminPath = util::SystemToolPath(L"vssadmin");
    if (vssadminPath.empty()) return false; // nao arrisca resolucao via PATH

    std::wstring commandLine = vssadminPath + L" delete shadows /shadow=" + id + L" /quiet";
    util::CommandResult cmd = util::RunCommandCaptureOutput(commandLine);
    return cmd.exitCode == 0;
}

} // namespace storagecleaner
