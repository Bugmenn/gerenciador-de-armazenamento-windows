#pragma once

#include "storagecleaner/HistoryEntry.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace storagecleaner {

// Persiste em %APPDATA%\StorageCleaner\history.json, escrita atômica
// (arquivo .tmp + rename) para não corromper o histórico se o processo
// cair no meio de uma gravação. `file` vazio = esse arquivo do usuário; os
// testes e os self-tests passam um arquivo próprio e nunca o tocam.
std::vector<HistoryEntry> LoadHistory(const std::filesystem::path& file = {});
void AppendHistoryEntry(const HistoryEntry& entry, const std::filesystem::path& file = {});

// Marca como restaurados os itens `itemPaths` da limpeza feita em
// `entryTimestamp` (comparado em segundos, a precisão gravada).
void MarkItemsRestored(std::chrono::system_clock::time_point entryTimestamp,
                       const std::vector<std::wstring>& itemPaths, const std::filesystem::path& file = {});

// Usado pelo agendador de limpeza automática para saber se já passou tempo
// suficiente desde a última execução, sobrevivendo a reinícios do app.
std::optional<std::chrono::system_clock::time_point> LastAutoCleanTimestamp();

} // namespace storagecleaner
