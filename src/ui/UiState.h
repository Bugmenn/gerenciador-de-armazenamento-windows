#pragma once

#include "Theme.h"
#include "storagecleaner/Cleaner.h"
#include "storagecleaner/Config.h"
#include "storagecleaner/HistoryEntry.h"
#include "storagecleaner/ItemGrouping.h"
#include "storagecleaner/ProgressState.h"
#include "storagecleaner/RecycleRestore.h"
#include "storagecleaner/ScanResult.h"
#include "storagecleaner/Scanner.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace storagecleaner::ui {

// Opções do filtro "tamanho mínimo" da aba Resultados.
struct MinSizeOption {
    const char* label;
    std::uint64_t bytes;
};
inline constexpr MinSizeOption kMinSizeOptions[] = {
    {"Qualquer tamanho", 0},
    {"A partir de 1 MB", 1ull << 20},
    {"A partir de 10 MB", 10ull << 20},
    {"A partir de 100 MB", 100ull << 20},
};

enum class TriState { None, Some, All };

// Linha da tabela agrupada: cabeçalho de pasta (`item` == kGroupRow) ou item
// (índice em bucket.items). Grupo de um item só vira linha de item direta.
struct ResultRow {
    static constexpr std::size_t kGroupRow = static_cast<std::size_t>(-1);
    std::size_t group = 0;
    std::size_t item = kGroupRow;
};

// Lista agrupada/filtrada/ordenada de uma categoria, já "achatada" em linhas
// para o ImGuiListClipper. Reconstruída só quando a chave (versão do
// resultado, filtro, ordenação) muda — nunca a cada frame.
struct BucketView {
    std::vector<ItemGroup> groups;
    std::vector<ResultRow> rows;
    std::size_t visibleItems = 0;
    // Pastas cujo estado aberto/fechado o usuário inverteu em relação ao
    // padrão (fechado; aberto quando há texto no filtro).
    std::set<std::wstring> toggledFolders;
    ItemSortKey sortKey = ItemSortKey::Size;
    bool sortDescending = true;
    // A ordenação mudou fora do cabeçalho da tabela (self-test): o painel
    // reflete a seta no cabeçalho no próximo frame.
    bool sortChangedExternally = false;

    std::uint64_t builtVersion = static_cast<std::uint64_t>(-1);
    std::wstring builtNeedle;
    std::uint64_t builtMinBytes = 0;
    ItemSortKey builtSortKey = ItemSortKey::Size;
    bool builtSortDescending = true;
    bool rowsDirty = true;
};

// Geometria publicada pelos painéis só no --ui-selftest*, para o roteiro saber
// onde injetar o mouse (hover numa fatia da rosca, cliques em botões).
struct SelfTestProbe {
    ImVec2 donutCenter{};
    float donutRadius = 0.0f;
    int donutHovered = -1;
    struct Rect {
        ImVec2 min{}, max{};
    };
    // Widgets clicáveis do frame, por id ("limpar", "sel:<caminho>"...) —
    // ver UiState::ProbeLastItem.
    std::map<std::string, Rect> widgets;
};

// Resultado de um "Restaurar" do Histórico, absorvido pelo Tick().
struct RestoreOutcome {
    std::chrono::system_clock::time_point entryTimestamp;
    std::vector<std::wstring> paths;
    std::vector<RestoreStatus> statuses;
};

// Todo o estado que a janela ImGui lê/escreve a cada frame. Fica de propósito
// fora dos structs "puros" em include/storagecleaner — scanner e cleaner não
// sabem nada sobre seleção de checkbox ou aba ativa.
struct UiState {
    // Config editada nas Configurações; só é persistida (ConfigStore::SaveConfig)
    // quando o usuário clica em "Salvar", para não gravar estado parcial/errado
    // enquanto ele ainda está digitando.
    Config config;

    // Varredura sob demanda (aba Dashboard/Resultados).
    // scanProgress precisa ser declarado antes de scanEngine: a destruição de
    // membros ocorre na ordem inversa da declaração, e ~ScanEngine() dá join()
    // na worker thread, que ainda referencia scanProgress enquanto roda — se
    // scanProgress fosse destruído primeiro, seria use-after-free.
    ProgressChannel scanProgress;
    ScanEngine scanEngine;
    ScanResult lastScanResult;
    // Um vetor de seleção paralelo a cada bucket de lastScanResult.
    std::vector<std::vector<bool>> selection;
    bool hasScanResult = false;

    // Aba Resultados: lista agrupada por pasta. `resultVersion` muda sempre
    // que lastScanResult muda (OnResultChanged), invalidando bucketViews.
    std::uint64_t resultVersion = 0;
    std::vector<BucketView> bucketViews;
    char resultsFilter[256] = {};
    int resultsMinSizeIdx = 0;
    // Categoria a abrir e rolar até ela no próximo frame (clique na rosca/legenda).
    std::optional<std::size_t> pendingOpenBucket;
    // Bytes da última varredura por letra de unidade (rosca das unidades).
    // Zerado quando uma limpeza real termina (ver Tick).
    std::map<wchar_t, std::uint64_t> cleanableByDrive;
    bool cleanWasRunning = false;
    // Cache de resultsFilter convertido para wide (CurrentItemFilter).
    mutable std::string filterUtf8Cache;
    mutable std::wstring filterWideCache;

    // Limpeza (compartilha o mesmo canal de progresso de "Cleaning").
    std::thread cleanThread;
    std::atomic<bool> cleaning{false};
    std::atomic<bool> cleanCancel{false};
    ProgressChannel cleanProgress;
    std::mutex cleanResultMutex;
    std::optional<HistoryEntry> pendingCleanResult;
    bool showCleanConfirmModal = false;

    // Histórico (aba Histórico), recarregado ao abrir a aba.
    std::vector<HistoryEntry> history;
    std::atomic<bool> historyLoaded{false};
    // Quantos itens de cada history[i] ainda dá para restaurar. Cache: a aba
    // desenha todo frame e o histórico pode ter 500 x 5000 itens. Chamar
    // RefreshHistoryRestorable() sempre que `history` mudar.
    std::vector<std::size_t> historyRestorable;
    void RefreshHistoryRestorable();
    // Arquivo do histórico; vazio = %APPDATA%\StorageCleaner\history.json. O
    // --ui-selftest-limpeza aponta para a pasta dele, nunca para a do usuário.
    std::filesystem::path historyPath;

    // "Restaurar" do Histórico: worker própria (COM + I/O na Lixeira).
    std::thread restoreThread;
    std::atomic<bool> restoring{false};
    // Ligado ao fechar o app: um "Restaurar tudo" longo para no próximo item.
    std::atomic<bool> restoreCancel{false};
    std::mutex restoreMutex;
    std::optional<RestoreOutcome> pendingRestore;
    // Resumo da última restauração, mostrado no topo da aba Histórico.
    std::string restoreSummary;
    bool restoreHadProblems = false;

    // Segundo plano / bandeja. A varredura leve roda em worker thread própria
    // (mesmo padrão de scan/clean) porque, apesar do nome, ainda faz I/O
    // bloqueante (Shell API + varredura recursiva de %TEMP%) — rodar direto
    // em Tick() travaria a UI a cada intervalo (ver ScanEngine::RunLightBackgroundScan).
    std::thread lightScanThread;
    std::atomic<bool> lightScanInProgress{false};
    mutable std::mutex lightScanMutex;
    LightScanTotals lightTotals;
    std::chrono::steady_clock::time_point lastLightScan{};
    // Sinalizado pela worker da varredura leve; Tick() consome e roda o
    // alerta de disco cheio na UI thread.
    std::atomic<bool> lightScanFresh{false};
    // Unidades já avisadas por pouco espaço — evita repetir o balão a cada
    // varredura leve enquanto a unidade continua cheia.
    std::set<std::wstring> lowDiskAlerted;
    std::chrono::system_clock::time_point lastAutoCleanCheck{};
    bool windowVisible = true;
    // true quando o app subiu escondido (--startup) e a última sessão terminou
    // maximizada: o primeiro "Abrir" da bandeja abre maximizado (ver App.cpp).
    bool showMaximizedOnOpen = false;
    // Minimizada na barra de tarefas (WM_SIZE em App.cpp). Junto com
    // !windowVisible (escondida na bandeja), decide se o fim de uma varredura
    // manual merece balão.
    bool windowMinimized = false;
    // --test-balloons: enfileira cada tipo de balão uma vez (EnqueueBalloonTest)
    // e deixa o agendamento parado; main.cpp também liga dryRun junto.
    bool testBalloons = false;
    bool balloonTestQueued = false;
    // A última gravação automática das pastas protegidas foi pulada porque o
    // config.json existente estava ilegível (ver SettingsPanel).
    bool exclusionsSaveFailed = false;
    // Última tentativa de ligar/desligar o "Iniciar com o Windows" falhou
    // (registrar a tarefa agendada exige o app elevado).
    bool startupTaskFailed = false;
    // Calculado uma vez em RunApp (ExecutableInProtectedFolder): o .exe fora de
    // Program Files torna o auto-início elevado arriscado — a UI avisa.
    bool exeInProtectedFolder = true;
    bool requestExit = false;
    // --ui-selftest: dados fictícios, sem varredura leve, agendamento nem
    // alerta de disco (ver SelfTest.cpp).
    bool selfTest = false;
    SelfTestProbe selfTestProbe;
    // Populado uma unica vez em RunApp() (App.cpp) via Theme::LoadFonts(),
    // depois de ImGui::CreateContext() — os paineis so leem, nunca escrevem.
    AppFonts fonts;
    // true enquanto a varredura em andamento (ou a última concluída, até o
    // usuário agir) foi disparada pelo agendador de limpeza automática, e não
    // por um clique manual em "Escanear" — usado tanto para decidir se limpa
    // sozinho (modo AutoDelete) quanto para marcar o HistoryEntry resultante
    // como automático mesmo quando o usuário precisa confirmar manualmente
    // (modo AskConfirmation).
    bool currentScanIsAutoClean = false;
    // Armado logo antes de disparar uma limpeza automática (modo AutoDelete);
    // Tick() mostra um balão na bandeja quando ela terminar, já que nesse
    // fluxo o usuário pode nem estar olhando para a janela.
    bool autoCleanNotifyArmed = false;
    // Último disparo do agendador nesta execução do app (ver ShouldRunAutoClean).
    std::optional<std::chrono::system_clock::time_point> lastAutoCleanTrigger;

    // Aba a selecionar no próximo frame (-1 = deixa a do usuário); App.cpp
    // aplica com ImGuiTabItemFlags_SetSelected e volta para -1.
    int requestedTab = -1;
    // Definido uma vez em RunApp() a partir de --dry-run; repassado a
    // CleanItems() em toda limpeza (manual ou automática).
    bool dryRun = false;

    void StartScan(bool triggeredByAutoClean = false);
    void StartClean(const std::vector<ScanItem>& selected, bool automatic);
    // Devolve da Lixeira os itens `itemIndices` da limpeza history[historyIndex].
    void StartRestore(std::size_t historyIndex, const std::vector<std::size_t>& itemIndices);
    // --ui-selftest*: guarda o retângulo do último widget desenhado com `id`,
    // para o roteiro clicar nele. Fora do self-test não faz nada.
    void ProbeLastItem(const std::string& id);
    // Chamado uma vez por frame: absorve resultados prontos das worker
    // threads e roda o timer de agendamento. Mantém toda a lógica de estado
    // fora dos arquivos *Panel.cpp, que só desenham.
    void Tick();
    void CheckLowDiskAlert();
    void EnqueueBalloonTest();
    // Tira do resultado já exibido o que passou a estar protegido depois da
    // varredura, para a revisão e o modal de confirmação não mostrarem itens
    // que a limpeza vai descartar.
    void ApplyExclusionsToLastResult();
    // Adota um resultado de varredura: seleção inicial (tudo marcado, menos
    // as categorias heurísticas), listas recomeçadas e aba Resultados.
    void AdoptScanResult(ScanResult result);
    // Chamar sempre que lastScanResult/selection forem substituídos ou
    // alterados: invalida as listas agrupadas e recalcula cleanableByDrive.
    void OnResultChanged();

    // Lista agrupada da categoria `bucketIdx`, reconstruída se preciso.
    BucketView& GetBucketView(std::size_t bucketIdx);
    ItemFilter CurrentItemFilter() const;
    bool IsFilterActive() const;
    bool IsGroupOpen(const BucketView& view, std::size_t groupIdx) const;
    // As ações abaixo são chamadas pelo ResultsPanel e pelo self-test — o
    // self-test exercita o mesmo caminho do clique.
    void ToggleGroup(std::size_t bucketIdx, std::size_t groupIdx);
    void SetGroupSelected(std::size_t bucketIdx, std::size_t groupIdx, bool selected);
    void SetVisibleSelected(std::size_t bucketIdx, bool selected);
    TriState GroupSelectionState(std::size_t bucketIdx, std::size_t groupIdx);
    TriState VisibleSelectionState(std::size_t bucketIdx);
    void SetResultsSort(std::size_t bucketIdx, ItemSortKey key, bool descending, bool fromHeader);
    void RequestOpenCategory(std::size_t bucketIdx) { pendingOpenBucket = bucketIdx; }

    std::vector<ScanItem> CollectSelectedItems() const;

    struct SelectionSummary {
        std::uint64_t bytes = 0;
        std::size_t count = 0;
        bool anyPermanent = false;
        // Órfãos marcados com chance Média/Alta de o app ainda existir.
        std::size_t riskyHeuristic = 0;
        // Pontos de restauração: o WMI não informa o tamanho (0 = desconhecido).
        std::size_t unknownSize = 0;
    };
    // Resumo da seleção sem copiar ScanItem (que carrega dois wstring cada) —
    // usado nos pontos desenhados a cada frame (total selecionado, modal de
    // confirmação aberto) para não pagar milhares de alocações de string só
    // para somar bytes. CollectSelectedItems() continua existindo para os
    // caminhos que realmente precisam da lista de itens (ex: clique em
    // "Confirmar e limpar").
    SelectionSummary GetSelectionSummary() const;

    // Thread-safe: lightTotals é escrito pela worker thread da varredura
    // leve (ver Tick()), então painéis de UI devem ler por aqui, nunca o
    // campo diretamente.
    LightScanTotals GetLightTotals() const {
        std::lock_guard<std::mutex> lock(lightScanMutex);
        return lightTotals;
    }

    ~UiState() {
        // Precisa parar as duas worker threads (scan e clean) ANTES que
        // qualquer membro comece a ser destruído: ambas capturam referências
        // a ProgressChannel/Config/etc. desta struct, e a ordem de
        // destruição de membros por si só não seria uma garantia segura o
        // suficiente (é frágil a reordenações futuras dos campos abaixo).
        scanEngine.StopAndWait();
        if (cleanThread.joinable()) {
            cleanCancel.store(true);
            cleanThread.join();
        }
        if (lightScanThread.joinable()) {
            lightScanThread.join();
        }
        if (restoreThread.joinable()) {
            restoreCancel.store(true);
            restoreThread.join();
        }
    }
};

} // namespace storagecleaner::ui
