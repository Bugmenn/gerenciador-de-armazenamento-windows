#include "storagecleaner/HistoryStore.h"
#include "storagecleaner/ScanItem.h"
#include "storagecleaner/Utils.h"

#include <windows.h>
#include <shlobj.h>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_set>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace storagecleaner {

namespace {

fs::path AppDataDir() {
    PWSTR path = nullptr;
    fs::path result;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path))) {
        result = fs::path(path) / L"StorageCleaner";
        ::CoTaskMemFree(path);
    }
    return result;
}

fs::path HistoryPath() { return AppDataDir() / L"history.json"; }

std::int64_t ToUnixSeconds(std::chrono::system_clock::time_point tp) {
    return std::chrono::duration_cast<std::chrono::seconds>(tp.time_since_epoch()).count();
}

std::chrono::system_clock::time_point FromUnixSeconds(std::int64_t seconds) {
    return std::chrono::system_clock::time_point(std::chrono::seconds(seconds));
}

json ToJson(const HistoryItemRecord& item) {
    json j;
    j["path"] = util::WideToUtf8(item.path);
    j["sizeBytes"] = item.sizeBytes;
    j["category"] = CategoryKey(item.category);
    if (item.restored) j["restored"] = true;
    return j;
}

HistoryItemRecord ItemFromJson(const json& j) {
    HistoryItemRecord item;
    item.path = util::Utf8ToWide(j.value("path", std::string()));
    item.sizeBytes = j.value("sizeBytes", std::uint64_t{0});
    Category category = Category::TempFiles;
    CategoryFromKey(j.value("category", std::string()), category);
    item.category = category;
    item.restored = j.value("restored", false);
    return item;
}

json ToJson(const HistoryEntry& entry) {
    json j;
    j["timestamp"] = ToUnixSeconds(entry.timestamp);
    j["totalBytesFreed"] = entry.totalBytesFreed;
    j["success"] = entry.success;
    j["errorSummary"] = entry.errorSummary;
    j["wasAutomatic"] = entry.wasAutomatic;
    j["itemsSkipped"] = entry.itemsSkipped;
    j["wasDryRun"] = entry.wasDryRun;

    json byCategory = json::object();
    for (const auto& [category, bytes] : entry.bytesFreedByCategory)
        byCategory[CategoryKey(category)] = bytes;
    j["bytesFreedByCategory"] = byCategory;

    for (const auto& item : entry.items) j["items"].push_back(ToJson(item));
    return j;
}

HistoryEntry EntryFromJson(const json& j) {
    HistoryEntry entry;
    entry.timestamp = FromUnixSeconds(j.value("timestamp", std::int64_t{0}));
    entry.totalBytesFreed = j.value("totalBytesFreed", std::uint64_t{0});
    entry.success = j.value("success", true);
    entry.errorSummary = j.value("errorSummary", std::string());
    entry.wasAutomatic = j.value("wasAutomatic", false);
    entry.itemsSkipped = j.value("itemsSkipped", std::size_t{0});
    entry.wasDryRun = j.value("wasDryRun", false);

    if (j.contains("bytesFreedByCategory")) {
        for (const auto& [key, value] : j["bytesFreedByCategory"].items()) {
            Category category;
            if (CategoryFromKey(key, category))
                entry.bytesFreedByCategory[category] = value.get<std::uint64_t>();
        }
    }
    if (j.contains("items"))
        for (const auto& item : j["items"]) entry.items.push_back(ItemFromJson(item));
    return entry;
}

// A limpeza e o "Restaurar" rodam em workers diferentes e os dois fazem
// ler -> alterar -> gravar no mesmo arquivo (e no mesmo .tmp): sem a trava,
// uma gravação apagaria a outra.
std::mutex& HistoryFileMutex() {
    static std::mutex mutex;
    return mutex;
}

// Escrita atômica: .tmp + rename, para não corromper o histórico se o
// processo cair no meio.
void SaveHistory(const std::vector<HistoryEntry>& entries, const fs::path& file) {
    json arr = json::array();
    for (const auto& e : entries) arr.push_back(ToJson(e));

    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    fs::path tmpPath = file;
    tmpPath += L".tmp";
    {
        std::ofstream out(tmpPath);
        out << arr.dump(2);
    }
    ::MoveFileExW(tmpPath.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}

} // namespace

std::vector<HistoryEntry> LoadHistory(const fs::path& file) {
    std::ifstream in(file.empty() ? HistoryPath() : file);
    if (!in.is_open()) return {};

    try {
        json j;
        in >> j;
        std::vector<HistoryEntry> entries;
        for (const auto& entryJson : j) entries.push_back(EntryFromJson(entryJson));
        return entries;
    } catch (const std::exception&) {
        return {};
    }
}

void AppendHistoryEntry(const HistoryEntry& entry, const fs::path& fileOrDefault) {
    const fs::path file = fileOrDefault.empty() ? HistoryPath() : fileOrDefault;
    std::lock_guard<std::mutex> lock(HistoryFileMutex());
    std::vector<HistoryEntry> entries = LoadHistory(file);

    HistoryEntry capped = entry;
    if (capped.items.size() > HistoryEntry::kMaxItemsPerEntry)
        capped.items.resize(HistoryEntry::kMaxItemsPerEntry);
    entries.push_back(capped);

    // Sem isso, history.json cresce para sempre — cada limpeza (mesmo as
    // automáticas diárias) reescreve o arquivo inteiro, então sem um teto no
    // NÚMERO de execuções (o kMaxItemsPerEntry só limita os itens dentro de
    // uma execução) o custo por limpeza cresce indefinidamente ao longo dos
    // meses/anos de uso. Mantém sempre as mais recentes.
    if (entries.size() > HistoryEntry::kMaxEntries) {
        entries.erase(entries.begin(),
                      entries.end() - static_cast<std::ptrdiff_t>(HistoryEntry::kMaxEntries));
    }

    SaveHistory(entries, file);
}

void MarkItemsRestored(std::chrono::system_clock::time_point entryTimestamp,
                       const std::vector<std::wstring>& itemPaths, const fs::path& file) {
    const fs::path target = file.empty() ? HistoryPath() : file;
    std::lock_guard<std::mutex> lock(HistoryFileMutex());
    std::vector<HistoryEntry> entries = LoadHistory(target);
    const std::int64_t wanted = ToUnixSeconds(entryTimestamp);
    const std::unordered_set<std::wstring> paths(itemPaths.begin(), itemPaths.end());
    bool changed = false;
    for (auto& entry : entries) {
        if (ToUnixSeconds(entry.timestamp) != wanted) continue;
        for (auto& item : entry.items)
            if (!item.restored && paths.count(item.path)) {
                item.restored = true;
                changed = true;
            }
    }
    if (changed) SaveHistory(entries, target);
}

std::optional<std::chrono::system_clock::time_point> LastAutoCleanTimestamp() {
    std::vector<HistoryEntry> entries = LoadHistory();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        // Uma simulação não limpou nada: não pode adiar a próxima limpeza real.
        if (it->wasAutomatic && !it->wasDryRun) return it->timestamp;
    }
    return std::nullopt;
}

} // namespace storagecleaner
