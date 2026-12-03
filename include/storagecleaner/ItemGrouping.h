#pragma once

#include "storagecleaner/ScanResult.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace storagecleaner {

// Pasta e nome de um caminho, cortando no último '\' ou '/'. Caminho sem
// separador (ex.: "(Lixeira)", ID de shadow copy) não tem pasta: o nome é o
// caminho inteiro.
std::wstring_view ParentFolder(std::wstring_view path);
std::wstring_view FileNameOf(std::wstring_view path);

// Filtro da aba Resultados. `needle` vazio casa com tudo; a comparação ignora
// maiúsculas (inclusive acentuadas) e trata '/' como '\'.
struct ItemFilter {
    std::wstring needle;
    std::uint64_t minBytes = 0;
};
bool MatchesFilter(const ScanItem& item, const ItemFilter& filter);

enum class ItemSortKey { Size, Name };

// Itens de uma mesma pasta. `itemIndices` aponta para o vetor de itens
// original — a seleção da UI (vetor paralelo a ele) continua valendo.
struct ItemGroup {
    std::wstring folder;
    std::vector<std::size_t> itemIndices;
    std::uint64_t totalBytes = 0;
    // Grupo por nível (GroupItemsByExistenceChance); NotApplicable nos grupos
    // por pasta. Num grupo por nível, `folder` só serve de chave estável.
    ExistenceChance chance = ExistenceChance::NotApplicable;
};

// Agrupa por pasta só os itens que passam no filtro. Grupos são ordenados pelo
// total (Size) ou pela pasta (Name); os itens de cada grupo, pelo tamanho ou
// pelo nome do arquivo. Empates caem na ordem alfabética, para a lista não
// "pular" entre reconstruções.
std::vector<ItemGroup> GroupItemsByFolder(const std::vector<ScanItem>& items,
                                          const ItemFilter& filter, ItemSortKey sortKey,
                                          bool descending);

// Agrupa pela chance de o app ainda existir (categorias heurísticas): grupos
// sempre na ordem Baixa, Média, Alta — a ordem de risco não muda com a
// ordenação escolhida; ela só ordena os itens dentro de cada grupo. Grupos
// vazios não aparecem; item sem nível entra em Alta (o lado seguro).
std::vector<ItemGroup> GroupItemsByExistenceChance(const std::vector<ScanItem>& items,
                                                   const ItemFilter& filter, ItemSortKey sortKey,
                                                   bool descending);

// Itens marcados nas checkboxes (`selection` é paralelo a cada bucket), na
// ordem dos buckets — exatamente o que vai para CleanItems. Seleção menor que
// o bucket conta o resto como desmarcado.
std::vector<ScanItem> CollectSelectedItems(const ScanResult& result,
                                           const std::vector<std::vector<bool>>& selection);

// Bytes encontrados por letra de unidade (maiúscula), para a rosca de cada
// unidade no Painel. Itens sem caminho "X:\..." (Lixeira, shadow copies) não
// entram: não dá para saber de qual unidade vêm.
std::map<wchar_t, std::uint64_t> CleanableBytesByDrive(const std::vector<CategoryBucket>& buckets);

} // namespace storagecleaner
