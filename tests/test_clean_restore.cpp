// Ciclo real de limpeza e "Restaurar", só com arquivos-dummy criados aqui:
// seleção -> CleanItems (Lixeira de verdade) -> histórico -> Lixeira ->
// RestoreFromRecycleBin. Na Lixeira, só mexe nos itens que saíram da pasta
// deste teste (um a um, nunca esvazia), e ao terminar nada do teste pode
// existir — nem na pasta, nem na Lixeira — mesmo se algum passo falhar.
#include "storagecleaner/Cleaner.h"
#include "storagecleaner/HistoryStore.h"
#include "storagecleaner/ItemGrouping.h"
#include "storagecleaner/RecycleRestore.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace storagecleaner;

namespace {

int g_failures = 0;

void Check(bool condition, const char* description) {
    std::printf("%s  %s\n", condition ? "PASS " : "FALHA", description);
    if (!condition) ++g_failures;
}

std::string Content(char seed, std::size_t size) {
    std::string data(size, '\0');
    for (std::size_t i = 0; i < size; ++i) data[i] = static_cast<char>(seed + i % 23);
    return data;
}

void WriteFile(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// Sem exceção: um passo anterior que falhou não pode abortar o teste antes da
// limpeza final.
ScanItem TempItem(const fs::path& path) {
    std::error_code ec;
    std::uintmax_t size = fs::file_size(path, ec);
    return ScanItem{path.wstring(), ec ? 0 : static_cast<std::uint64_t>(size), Category::TempFiles, L"", false};
}

HistoryEntry Clean(const std::vector<ScanItem>& items) {
    ProgressChannel progress;
    std::atomic<bool> cancel{false};
    return CleanItems(items, progress, cancel, /*wasAutomatic=*/false, /*dryRun=*/false);
}

bool InBin(const std::vector<RecycledFile>& bin, const fs::path& path, std::uint64_t size) {
    for (const auto& f : bin)
        if (_wcsicmp(f.originalPath.c_str(), path.c_str()) == 0 && f.sizeBytes == size) return true;
    return false;
}

void RunCycle(const fs::path& dir) {
    const fs::path fileA = dir / L"documento-a.txt";
    const fs::path fileB = dir / L"planilha-b.bin";
    const fs::path fileC = dir / L"nao-selecionado-c.txt";
    const std::string dataA = Content('a', 1000), dataB = Content('B', 2500), dataC = Content('c', 777);
    WriteFile(fileA, dataA);
    WriteFile(fileB, dataB);
    WriteFile(fileC, dataC);

    // 1. Seleção: os três na varredura, só A e B marcados.
    ScanResult scan;
    scan.buckets.push_back(CategoryBucket{Category::TempFiles, {TempItem(fileA), TempItem(fileB), TempItem(fileC)}, 0});
    std::vector<std::vector<bool>> selection = {{true, true, false}};
    std::vector<ScanItem> selected = CollectSelectedItems(scan, selection);
    Check(selected.size() == 2, "seleção: só os 2 itens marcados vão para a limpeza");

    // 2-3. Limpeza real e lista de removidos.
    HistoryEntry entry = Clean(selected);
    Check(entry.success && entry.itemsSkipped == 0, "limpeza concluída sem itens ignorados");
    Check(entry.items.size() == 2 && entry.items[0].path == fileA.wstring() && entry.items[0].sizeBytes == 1000 &&
              entry.items[1].path == fileB.wstring() && entry.items[1].sizeBytes == 2500,
          "lista de removidos tem os 2 arquivos com o tamanho certo");
    Check(entry.totalBytesFreed == 3500, "total liberado = soma dos 2");

    // 4. Histórico (arquivo do teste, nunca o do usuário).
    const fs::path historyFile = dir / L"history.json";
    AppendHistoryEntry(entry, historyFile);
    std::vector<HistoryEntry> history = LoadHistory(historyFile);
    Check(history.size() == 1 && history[0].items.size() == 2 && !history[0].items[0].restored &&
              !history[0].items[1].restored,
          "histórico gravado com os 2 itens, ainda não restaurados");

    // 5. Disco.
    Check(!fs::exists(fileA) && !fs::exists(fileB), "os 2 arquivos saíram do lugar original");
    Check(fs::exists(fileC) && ReadFile(fileC) == dataC, "o não selecionado continua intacto");

    // 6. Lixeira.
    std::vector<RecycledFile> bin = ListRecycledFiles(dir.wstring());
    bool bothInBin = InBin(bin, fileA, 1000) && InBin(bin, fileB, 2500);
    Check(bothInBin, "os 2 estão na Lixeira com o caminho original e o tamanho");
    if (!bothInBin) std::printf("       (a Lixeira está desativada nesta unidade? sem ela a exclusão é definitiva)\n");

    // 7. Desfazer pelo mesmo caminho do botão "Restaurar".
    std::vector<RestoreStatus> statuses = RestoreFromRecycleBin(history[0].items, history[0].timestamp);
    Check(statuses.size() == 2 && statuses[0] == RestoreStatus::Restored && statuses[1] == RestoreStatus::Restored,
          "Restaurar devolve os 2");
    Check(fs::exists(fileA) && ReadFile(fileA) == dataA && fs::exists(fileB) && ReadFile(fileB) == dataB,
          "os 2 voltaram ao lugar original com o mesmo conteúdo");
    bin = ListRecycledFiles(dir.wstring());
    Check(!InBin(bin, fileA, 1000) && !InBin(bin, fileB, 2500), "e saíram da Lixeira");
    MarkItemsRestored(history[0].timestamp, {fileA.wstring(), fileB.wstring()}, historyFile);
    history = LoadHistory(historyFile);
    Check(history.size() == 1 && history[0].items[0].restored && history[0].items[1].restored,
          "histórico marca os 2 como restaurados");

    // 8. Lugar original ocupado: não sobrescreve, item continua na Lixeira.
    if (!fs::exists(fileA)) {
        Check(false, "lugar ocupado: pulado (o arquivo A não voltou no passo 7)");
        return;
    }
    HistoryEntry again = Clean({TempItem(fileA)});
    const std::string replacement = Content('Z', 300);
    WriteFile(fileA, replacement);
    statuses = RestoreFromRecycleBin(again.items, again.timestamp);
    Check(statuses.size() == 1 && statuses[0] == RestoreStatus::OriginalPathOccupied,
          "lugar ocupado: Restaurar recusa");
    Check(ReadFile(fileA) == replacement, "o arquivo novo no lugar não foi sobrescrito");
    Check(InBin(ListRecycledFiles(dir.wstring()), fileA, 1000), "o item continua na Lixeira");

    // 9. Arquivo em uso: não sai do lugar e não entra na lista de removidos.
    const fs::path fileD = dir / L"em-uso-d.txt";
    WriteFile(fileD, Content('d', 400));
    HANDLE lock = ::CreateFileW(fileD.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HistoryEntry locked = Clean({TempItem(fileD)});
    if (lock != INVALID_HANDLE_VALUE) ::CloseHandle(lock);
    Check(locked.items.empty() && locked.itemsSkipped == 1 && !locked.success,
          "arquivo em uso: não entra na lista de removidos e conta como ignorado");
    Check(fs::exists(fileD), "arquivo em uso continua no lugar");
}

} // namespace

int main() {
    wchar_t tempPath[MAX_PATH];
    if (::GetTempPathW(MAX_PATH, tempPath) == 0) return 1;
    // Forma longa: a Lixeira grava o caminho longo, e um %TEMP% em nome curto
    // (8.3) faria o teste não achar os próprios itens para retirar.
    const std::wstring temp = LongPath(tempPath);
    SweepStaleTestLeftovers(temp, L"StorageCleanerTeste-");
    const fs::path dir = fs::path(temp) / (L"StorageCleanerTeste-" + std::to_wstring(::GetCurrentProcessId()) +
                                           L"-" + std::to_wstring(::GetTickCount64()));
    fs::create_directories(dir);
    std::printf("Pasta do teste: %ls\n", dir.c_str());

    try {
        RunCycle(dir);
    } catch (const std::exception& e) {
        Check(false, "exceção no ciclo (a limpeza final roda mesmo assim)");
        std::printf("       %s\n", e.what());
    }

    // 10. Limpeza final, sempre: só os itens desta pasta, um a um.
    for (const auto& file : ListRecycledFiles(dir.wstring())) PurgeRecycledFile(file);
    std::error_code ec;
    fs::remove_all(dir, ec);

    // 11. Nada do teste pode sobrar.
    std::vector<RecycledFile> leftovers = ListRecycledFiles(dir.wstring());
    for (const auto& f : leftovers) std::printf("       sobrou na Lixeira: %ls\n", f.originalPath.c_str());
    Check(leftovers.empty(), "final: nada do teste na Lixeira");
    Check(!fs::exists(dir), "final: pasta do teste removida");

    if (g_failures == 0) {
        std::printf("Ciclo limpar -> Histórico -> Lixeira -> Restaurar: tudo certo.\n");
        return 0;
    }
    std::printf("%d verificação(ões) falharam.\n", g_failures);
    return 1;
}
