#include "storagecleaner/RecycleRestore.h"

#include "storagecleaner/PathExclusion.h"

#include <windows.h>
#include <propkey.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <thread>
#include <unordered_map>

namespace storagecleaner {

namespace {

using Microsoft::WRL::ComPtr;

// System.Recycle.DeletedFrom / System.Recycle.DateDeleted (PSGUID_DISPLACED,
// PID_DISPLACED_FROM = 2, PID_DISPLACED_DATE = 3): não constam no propkey.h
// do SDK em uso.
constexpr PROPERTYKEY kRecycleDeletedFrom = {
    {0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 2};
constexpr PROPERTYKEY kRecycleDateDeleted = {
    {0x9B174B33, 0x40FF, 0x11D2, {0xA2, 0x7E, 0x00, 0xC0, 0x4F, 0xC3, 0x08, 0x71}}, 3};

// 100 ns entre 1601 (FILETIME) e 1970 (system_clock).
constexpr std::int64_t kUnixEpochTicks = 116444736000000000LL;
constexpr std::int64_t kTicksPerSecond = 10000000LL;

// A worker que chama já pode ter COM inicializado (CoInitializeEx é contado
// por referência); RPC_E_CHANGED_MODE também serve para usar as APIs.
class ComScope {
public:
    ComScope() : hr_(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComScope() {
        if (SUCCEEDED(hr_)) ::CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT hr_;
};

struct BinItem {
    RecycledFile info;
    ComPtr<IShellItem> item;
};

std::wstring TakeCoString(PWSTR text) {
    std::wstring out = text ? text : L"";
    ::CoTaskMemFree(text);
    return out;
}

// Caminho original, tamanho e data exatos do arquivo de controle "$I..." que
// o Windows grava ao lado do "$R..." de cada item da Lixeira. O nome exibido
// pela Shell (PKEY_ItemNameDisplay) perde a extensão quando o Explorer está
// com "ocultar extensões" — não serve para casar com o caminho gravado.
// Formato: versão (8) + tamanho (8) + FILETIME (8) + caminho; na versão 2 o
// caminho vem precedido do número de caracteres (4); na 1, ocupa 520 bytes.
bool ReadRecycleInfo(const std::wstring& recycledPath, RecycledFile& out) {
    std::size_t slash = recycledPath.find_last_of(L'\\');
    if (slash == std::wstring::npos || recycledPath.compare(slash + 1, 2, L"$R") != 0) return false;
    std::wstring infoPath = recycledPath.substr(0, slash + 1) + L"$I" + recycledPath.substr(slash + 3);

    HANDLE file = ::CreateFileW(infoPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    unsigned char buffer[8192];
    DWORD read = 0;
    bool ok = ::ReadFile(file, buffer, sizeof(buffer), &read, nullptr) && read >= 28;
    ::CloseHandle(file);
    if (!ok) return false;

    auto u64 = [&](std::size_t at) {
        std::uint64_t v = 0;
        std::memcpy(&v, buffer + at, sizeof(v));
        return v;
    };
    std::uint64_t version = u64(0);
    std::size_t pathOffset = 0, chars = 0;
    if (version == 2) {
        std::uint32_t declared = 0;
        std::memcpy(&declared, buffer + 24, sizeof(declared));
        pathOffset = 28;
        // Caminho que não coube no que foi lido: melhor cair nas propriedades
        // da Shell do que casar um caminho truncado.
        if (declared == 0 || declared > (read - 28) / 2) return false;
        chars = declared;
    } else if (version == 1) {
        pathOffset = 24;
        chars = std::min<std::size_t>(260, (read - 24) / 2);
    } else {
        return false;
    }
    std::wstring path(chars, L'\0');
    std::memcpy(path.data(), buffer + pathOffset, chars * sizeof(wchar_t));
    path.resize(wcsnlen(path.c_str(), path.size())); // corta o terminador e o preenchimento
    if (path.empty()) return false;
    out.originalPath = path;
    out.sizeBytes = u64(8);
    out.deletedTicks = static_cast<std::int64_t>(u64(16));
    return true;
}

std::vector<BinItem> EnumerateBin() {
    std::vector<BinItem> result;
    ComPtr<IShellItem> bin;
    if (FAILED(::SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&bin))))
        return result;
    ComPtr<IEnumShellItems> items;
    if (FAILED(bin->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) return result;

    for (ComPtr<IShellItem> item; items->Next(1, &item, nullptr) == S_OK; item.Reset()) {
        PWSTR recycled = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &recycled))) {
            BinItem entry;
            if (ReadRecycleInfo(TakeCoString(recycled), entry.info)) {
                entry.item = item;
                result.push_back(std::move(entry));
                continue;
            }
        }
        // Sem o "$I" legível: propriedades da Shell (podem vir sem extensão).
        ComPtr<IShellItem2> item2;
        if (FAILED(item.As(&item2))) continue;
        PWSTR from = nullptr, name = nullptr;
        if (FAILED(item2->GetString(kRecycleDeletedFrom, &from))) continue;
        std::wstring folder = TakeCoString(from);
        if (FAILED(item2->GetString(PKEY_ItemNameDisplay, &name))) continue;
        std::wstring fileName = TakeCoString(name);
        while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();

        BinItem entry;
        entry.info.originalPath = folder + L"\\" + fileName;
        ULONGLONG size = 0;
        if (SUCCEEDED(item2->GetUInt64(PKEY_Size, &size))) entry.info.sizeBytes = size;
        FILETIME deleted{};
        if (SUCCEEDED(item2->GetFileTime(kRecycleDateDeleted, &deleted)))
            entry.info.deletedTicks = static_cast<std::int64_t>(
                (static_cast<std::uint64_t>(deleted.dwHighDateTime) << 32) | deleted.dwLowDateTime);
        entry.item = item;
        result.push_back(std::move(entry));
    }
    return result;
}

bool Exists(const std::wstring& path) { return ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Mesmo comando do Explorer ("Restaurar" no menu da Lixeira): devolve ao
// lugar original e limpa o registro interno da Lixeira junto.
bool InvokeUndelete(IShellItem* item) {
    ComPtr<IContextMenu> menu;
    if (FAILED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&menu)))) return false;
    HMENU popup = ::CreatePopupMenu();
    if (!popup) return false;
    bool ok = false;
    if (SUCCEEDED(menu->QueryContextMenu(popup, 0, 1, 0x7FFF, CMF_NORMAL))) {
        CMINVOKECOMMANDINFOEX info{};
        info.cbSize = sizeof(info);
        info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_FLAG_NO_UI;
        info.lpVerb = "undelete";
        info.lpVerbW = L"undelete";
        info.nShow = SW_HIDE;
        ok = SUCCEEDED(menu->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&info)));
    }
    ::DestroyMenu(popup);
    return ok;
}

bool WaitUntilExists(const std::wstring& path) {
    for (int i = 0; i < 50; ++i) {
        if (Exists(path)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return Exists(path);
}

std::int64_t ToFileTimeTicks(std::chrono::system_clock::time_point tp) {
    using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
    return std::chrono::duration_cast<Ticks>(tp.time_since_epoch()).count() + kUnixEpochTicks;
}

} // namespace

std::vector<RecycledFile> ListRecycledFiles(const std::wstring& underFolder) {
    std::vector<RecycledFile> files;
    if (underFolder.empty()) return files;
    ComScope com;
    for (auto& entry : EnumerateBin()) {
        if (!IsExcludedPath(entry.info.originalPath, false, {underFolder})) continue;
        files.push_back(std::move(entry.info));
    }
    return files;
}

std::vector<RestoreStatus> RestoreFromRecycleBin(const std::vector<HistoryItemRecord>& items,
                                                 std::chrono::system_clock::time_point cleanedAt,
                                                 const std::atomic<bool>* cancel) {
    ComScope com;
    std::vector<RestoreStatus> statuses(items.size(), RestoreStatus::Failed);
    std::vector<BinItem> bin = EnumerateBin();
    // Índice por caminho normalizado: uma limpeza pode ter 5.000 itens e a
    // Lixeira dezenas de milhares.
    std::unordered_multimap<std::wstring, BinItem*> byPath;
    byPath.reserve(bin.size());
    for (auto& entry : bin) byPath.emplace(NormalizePathForCompare(entry.info.originalPath), &entry);

    // O histórico guarda o horário em segundos e a limpeza começa antes de a
    // primeira exclusão acontecer: 2 s de folga.
    const std::int64_t earliest = ToFileTimeTicks(cleanedAt) - 2 * kTicksPerSecond;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (cancel && cancel->load()) break;
        const HistoryItemRecord& record = items[i];
        if (IsPermanentCategory(record.category)) {
            statuses[i] = RestoreStatus::NotRestorable;
            continue;
        }
        BinItem* match = nullptr;
        auto [begin, end] = byPath.equal_range(NormalizePathForCompare(record.path));
        for (auto it = begin; it != end; ++it) {
            BinItem* candidate = it->second;
            if (!candidate->item || candidate->info.deletedTicks < earliest) continue;
            // A primeira exclusão depois desta limpeza é a dela; mesma data,
            // prefere o mesmo tamanho.
            bool better = !match || candidate->info.deletedTicks < match->info.deletedTicks ||
                          (candidate->info.deletedTicks == match->info.deletedTicks &&
                           candidate->info.sizeBytes == record.sizeBytes);
            if (better) match = candidate;
        }
        if (!match) {
            statuses[i] = RestoreStatus::NotInRecycleBin;
            continue;
        }
        // O "Restaurar" do Explorer perguntaria se substitui; sem tela, nunca
        // sobrescrever o que o usuário pôs no lugar depois.
        if (Exists(record.path)) {
            statuses[i] = RestoreStatus::OriginalPathOccupied;
            continue;
        }
        statuses[i] = InvokeUndelete(match->item.Get()) && WaitUntilExists(record.path) ? RestoreStatus::Restored
                                                                                         : RestoreStatus::Failed;
        match->item.Reset(); // não reusar o mesmo item da Lixeira para outro registro
    }
    return statuses;
}

namespace {

// "<prefix><pid>-<tick>" de um processo que já terminou?
bool IsStaleTestName(const std::wstring& name, const std::wstring& prefix) {
    if (name.rfind(prefix, 0) != 0) return false;
    DWORD pid = static_cast<DWORD>(std::wcstoul(name.c_str() + prefix.size(), nullptr, 10));
    if (pid == 0 || pid == ::GetCurrentProcessId()) return false;
    HANDLE process = ::OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) return ::GetLastError() != ERROR_ACCESS_DENIED; // sem acesso: pode estar vivo
    bool exited = ::WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    ::CloseHandle(process);
    return exited;
}

} // namespace

std::wstring LongPath(const std::wstring& path) {
    wchar_t buffer[MAX_PATH * 4];
    DWORD len = ::GetLongPathNameW(path.c_str(), buffer, MAX_PATH * 4);
    return (len > 0 && len < MAX_PATH * 4) ? std::wstring(buffer, len) : path;
}

void SweepStaleTestLeftovers(const std::wstring& tempDir, const std::wstring& prefix) {
    if (tempDir.empty() || prefix.empty()) return;
    const std::wstring root = NormalizePathForCompare(tempDir);
    for (const auto& file : ListRecycledFiles(tempDir)) {
        // Primeiro nível abaixo de %TEMP%: o nome da pasta do teste.
        std::wstring rest = NormalizePathForCompare(file.originalPath).substr(root.size());
        while (!rest.empty() && rest.front() == L'\\') rest.erase(0, 1);
        std::wstring top = rest.substr(0, rest.find(L'\\'));
        std::wstring lowerPrefix = NormalizePathForCompare(prefix);
        if (top.rfind(lowerPrefix, 0) == 0 && IsStaleTestName(prefix + top.substr(lowerPrefix.size()), prefix))
            PurgeRecycledFile(file);
    }
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(tempDir, ec)) {
        std::wstring name = entry.path().filename().wstring();
        if (entry.is_directory(ec) && IsStaleTestName(name, prefix)) std::filesystem::remove_all(entry.path(), ec);
    }
}

bool PurgeRecycledFile(const RecycledFile& file) {
    ComScope com;
    const std::wstring wanted = NormalizePathForCompare(file.originalPath);
    for (auto& entry : EnumerateBin()) {
        if (NormalizePathForCompare(entry.info.originalPath) != wanted || entry.info.sizeBytes != file.sizeBytes ||
            entry.info.deletedTicks != file.deletedTicks)
            continue;
        ComPtr<IFileOperation> op;
        if (FAILED(::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op)))) return false;
        // Sem FOF_ALLOWUNDO: sai da Lixeira em definitivo.
        op->SetOperationFlags(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI);
        if (FAILED(op->DeleteItem(entry.item.Get(), nullptr))) return false;
        return SUCCEEDED(op->PerformOperations());
    }
    return false;
}

} // namespace storagecleaner
