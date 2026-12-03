#include "Panels.h"
#include "Theme.h"
#include "storagecleaner/HistoryStore.h"
#include "storagecleaner/Utils.h"

#include <imgui.h>

#include <algorithm>
#include <ctime>
#include <string>
#include <vector>

namespace storagecleaner::ui {

namespace {

std::string FormatTimestamp(std::chrono::system_clock::time_point tp) {
    std::time_t t = std::chrono::system_clock::to_time_t(tp);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d/%m/%Y %H:%M", &tmBuf);
    return buf;
}

// Dá para devolver da Lixeira: não é simulação (nada saiu do lugar), não é
// categoria permanente e ainda não foi restaurado.

void DrawStatus(const HistoryEntry& entry) {
    if (entry.success && entry.itemsSkipped == 0) {
        ImGui::TextColored(theme::kSuccess, "OK");
    } else if (entry.success) {
        // Concluida sem erro, mas alguns itens sumiram/mudaram entre o scan e
        // a limpeza (ver Cleaner::SendToRecycleBin) — nao e' uma falha, mas o
        // usuario deve saber que nem tudo que foi selecionado acabou removido.
        ImGui::TextColored(theme::kWarning, "OK (%zu item(s) ignorado(s))", entry.itemsSkipped);
    } else {
        ImGui::TextColored(theme::kDanger, "%s", entry.errorSummary.c_str());
    }
}

void DrawItemsTable(UiState& state, std::size_t entryIndex) {
    const HistoryEntry& entry = state.history[entryIndex];
    if (entry.items.empty()) {
        ImGui::TextDisabled("Nenhum arquivo registrado nesta limpeza.");
        return;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    float rowH = ImGui::GetFrameHeight() + style.CellPadding.y * 2.0f;
    float headerH = ImGui::GetTextLineHeight() + style.CellPadding.y * 2.0f;
    float tableH = std::min(headerH + rowH * static_cast<float>(entry.items.size()) + 2.0f, 320.0f);
    if (!ImGui::BeginTable("itens", 4,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY,
                           ImVec2(0, tableH)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Arquivo", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Tamanho", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 6.0f);
    ImGui::TableSetupColumn("Categoria", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 11.0f);
    ImGui::TableSetupColumn("##acao", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 7.0f);
    ImGui::TableHeadersRow();

    // Uma limpeza pode ter até 5.000 itens (HistoryEntry::kMaxItemsPerEntry).
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(entry.items.size()), rowH);
    while (clipper.Step()) {
        for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
            const HistoryItemRecord& item = entry.items[r];
            ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH - style.CellPadding.y * 2.0f);
            ImGui::PushID(r);

            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            std::string name = util::WideToUtf8(std::wstring(FileNameOf(item.path)));
            ImGui::TextUnformatted(name.c_str());
            bool hovered = ImGui::IsItemHovered();
            ImGui::SameLine();
            ImGui::TextDisabled("%s", util::WideToUtf8(std::wstring(ParentFolder(item.path))).c_str());
            if (hovered || ImGui::IsItemHovered()) ImGui::SetTooltip("%s", util::WideToUtf8(item.path).c_str());

            ImGui::TableSetColumnIndex(1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(util::FormatSize(item.sizeBytes).c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(CategoryName(item.category));

            ImGui::TableSetColumnIndex(3);
            if (entry.wasDryRun) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("simulação");
            } else if (IsPermanentCategory(item.category)) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("Não restaurável");
            } else if (item.restored) {
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(theme::kSuccess, "Restaurado");
            } else {
                ImGui::BeginDisabled(state.restoring.load() || state.dryRun);
                if (ImGui::Button("Restaurar")) state.StartRestore(entryIndex, {static_cast<std::size_t>(r)});
                ImGui::EndDisabled();
                if (state.dryRun && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("Indisponível no modo simulação.");
                if (state.selfTest) state.ProbeLastItem("restaurar:" + util::WideToUtf8(item.path));
            }
            ImGui::PopID();
        }
    }
    clipper.End();
    ImGui::EndTable();
}

} // namespace

void DrawHistoryPanel(UiState& state) {
    if (!state.historyLoaded) {
        state.history = LoadHistory(state.historyPath);
        state.RefreshHistoryRestorable();
        state.historyLoaded = true;
    }

    if (ImGui::Button("Atualizar")) state.historyLoaded = false;
    if (state.restoring.load()) {
        ImGui::SameLine();
        ImGui::TextDisabled("Restaurando da Lixeira...");
    } else if (!state.restoreSummary.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(state.restoreHadProblems ? theme::kWarning : theme::kSuccess, "%s",
                           state.restoreSummary.c_str());
    }

    if (state.history.empty()) {
        ImGui::TextUnformatted("Nenhuma limpeza registrada ainda.");
        return;
    }

    // Mais recentes primeiro; `shown` é a posição na tela (id do self-test).
    std::size_t shown = 0;
    for (std::size_t idx = state.history.size(); idx-- > 0; ++shown) {
        const HistoryEntry& entry = state.history[idx];
        ImGui::PushID(static_cast<int>(idx));

        std::string title = FormatTimestamp(entry.timestamp) + "  -  " + util::FormatSize(entry.totalBytesFreed) +
                            (entry.wasDryRun ? " seriam liberados" : " liberados") + "  -  " +
                            (entry.wasAutomatic ? "Automática" : "Manual") + "  -  " +
                            std::to_string(entry.items.size()) + (entry.items.size() == 1 ? " arquivo" : " arquivos");
        bool open = ImGui::TreeNodeEx("##limpeza", ImGuiTreeNodeFlags_FramePadding, "%s", title.c_str());
        if (state.selfTest) state.ProbeLastItem("hist:" + std::to_string(shown));
        if (ImGui::IsItemHovered() && !entry.bytesFreedByCategory.empty()) {
            ImGui::BeginTooltip();
            for (const auto& [category, bytes] : entry.bytesFreedByCategory)
                ImGui::Text("%s: %s", CategoryName(category), util::FormatSize(bytes).c_str());
            ImGui::EndTooltip();
        }
        ImGui::SameLine();
        if (entry.wasDryRun) {
            ImGui::TextColored(theme::kAccentGold, "(simulação)");
            ImGui::SameLine();
        }
        DrawStatus(entry);

        std::size_t restorableCount = idx < state.historyRestorable.size() ? state.historyRestorable[idx] : 0;
        if (restorableCount > 0) {
            ImGui::SameLine();
            ImGui::BeginDisabled(state.restoring.load() || state.dryRun);
            std::string label = "Restaurar tudo (" + std::to_string(restorableCount) + ")";
            if (ImGui::SmallButton(label.c_str())) {
                // Lista de índices só no clique, não a cada frame.
                std::vector<std::size_t> restorable;
                for (std::size_t i = 0; i < entry.items.size(); ++i)
                    if (CanRestoreItem(entry, entry.items[i])) restorable.push_back(i);
                state.StartRestore(idx, restorable);
            }
            ImGui::EndDisabled();
            if (state.selfTest) state.ProbeLastItem("restaurar-tudo:" + std::to_string(shown));
        }

        if (open) {
            ImGui::Indent();
            // Acima do teto gravado por limpeza, o resto não tem como voltar
            // por aqui: avisa em vez de parecer que a lista está completa.
            if (entry.items.size() >= HistoryEntry::kMaxItemsPerEntry)
                ImGui::TextColored(theme::kWarning,
                                   "Lista limitada aos primeiros %zu arquivos; os demais só pela Lixeira do Windows.",
                                   HistoryEntry::kMaxItemsPerEntry);
            DrawItemsTable(state, idx);
            ImGui::Unindent();
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

} // namespace storagecleaner::ui
