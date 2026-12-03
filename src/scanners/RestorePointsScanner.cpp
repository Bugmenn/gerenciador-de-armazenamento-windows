#include "storagecleaner/Scanner.h"
#include "storagecleaner/VssRestorePoints.h"

namespace storagecleaner {

std::vector<ScanItem> ScanRestorePoints(const Config& config, ProgressChannel& progress,
                                        std::atomic<bool>& cancel) {
    ProgressSnapshot snapshot;
    snapshot.phase = Phase::ScanningRestorePoints;
    progress.Update(snapshot);

    std::vector<ScanItem> items;

    // Sem elevação o ScanEngine nem chama este scanner (IsAdminRequiredCategory)
    // e a UI avisa; ListShadowCopies ainda devolve vazio por conta própria.

    // Mais antigos primeiro (ListShadowCopies já ordena pela data de criação e
    // devolve vazio se não conseguir — falha fechada para exclusão permanente).
    std::vector<ShadowCopyInfo> shadows = ListShadowCopies(&cancel);
    // Mantém as N mais recentes; o restante é candidato a remoção.
    // restorePointsToKeep já vem não-negativo (ver Config::SanitizeConfig).
    int toKeep = config.restorePointsToKeep;
    for (std::size_t i = 0; i < shadows.size(); ++i) {
        bool isAmongNewest = static_cast<int>(shadows.size() - i) <= toKeep;
        if (isAmongNewest) continue;

        ScanItem item;
        item.path = shadows[i].id;
        // O WMI não informa o tamanho de cada shadow copy — 0 aqui significa
        // "tamanho desconhecido", e a UI não deve inventar um número.
        item.sizeBytes = shadows[i].sizeBytes.value_or(0);
        item.category = Category::RestorePoints;
        item.isDirectory = false;
        // O ID (GUID) é o que a exclusão usa; a data é o que o usuário reconhece.
        if (std::string when = FormatCimLocal(shadows[i].creationTime); !when.empty())
            item.evidence = "criado em " + when;
        items.push_back(std::move(item));
    }

    snapshot.fractionComplete = 1.0f;
    progress.Update(snapshot);
    return items;
}

} // namespace storagecleaner
