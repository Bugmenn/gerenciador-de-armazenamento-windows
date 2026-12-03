#pragma once

#include "storagecleaner/HistoryEntry.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace storagecleaner {

// Um item na Lixeira do usuário atual, identificado pelo lugar de onde saiu.
struct RecycledFile {
    std::wstring originalPath;
    std::uint64_t sizeBytes = 0;
    std::int64_t deletedTicks = 0; // FILETIME UTC da exclusão
};

// Itens da Lixeira que saíram de dentro de `underFolder`. Pasta vazia devolve
// nada (nunca "a Lixeira inteira"): quem chama isto são os testes, que depois
// apagam o que vier — um caminho vazio por engano não pode virar esvaziar a
// Lixeira do usuário.
std::vector<RecycledFile> ListRecycledFiles(const std::wstring& underFolder);

enum class RestoreStatus {
    Restored,
    NotInRecycleBin,      // a Lixeira foi esvaziada ou o item já foi restaurado
    OriginalPathOccupied, // já existe algo no lugar original: nunca sobrescreve
    NotRestorable,        // categoria permanente (Lixeira esvaziada, ponto de restauração)
    Failed,               // inclui "cancelado" (app fechando)
};

// "Desfazer" da limpeza feita em `cleanedAt`: devolve cada item ao caminho
// original com o mesmo comando "Restaurar" do Explorer. Entre as cópias na
// Lixeira com o mesmo caminho, usa a primeira apagada a partir de `cleanedAt`
// — a desta limpeza, não a de uma limpeza posterior do mesmo arquivo; o
// tamanho só desempata (pasta muda de tamanho entre varredura e limpeza).
// Bloqueia (I/O e COM) — chamar fora da UI thread. `cancel` é checado a cada
// item. Um status por item, na mesma ordem.
std::vector<RestoreStatus> RestoreFromRecycleBin(const std::vector<HistoryItemRecord>& items,
                                                 std::chrono::system_clock::time_point cleanedAt,
                                                 const std::atomic<bool>* cancel = nullptr);

// Remove em definitivo UM item da Lixeira. Exceção deliberada a "CleanItems é
// o único ponto que exclui": só os testes chamam (test_clean_restore e o
// --ui-selftest-limpeza), para não deixar para trás os dummies que criaram.
bool PurgeRecycledFile(const RecycledFile& file);

// Também só para os testes: apaga o que sobrou de execuções anteriores que
// foram mortas antes da limpeza final (timeout, crash) — pastas
// `<tempDir>\<prefix><pid>-<tick>` e seus itens na Lixeira, só quando aquele
// pid não está mais rodando.
void SweepStaleTestLeftovers(const std::wstring& tempDir, const std::wstring& prefix);

// Forma longa do caminho (o %TEMP% pode vir em nome curto 8.3 e a Lixeira
// grava o longo — sem isso o teste não acharia os próprios itens).
std::wstring LongPath(const std::wstring& path);

} // namespace storagecleaner
