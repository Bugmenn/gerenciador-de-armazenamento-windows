#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace storagecleaner {

struct ShadowCopyInfo {
    std::wstring id;           // GUID entre chaves (Win32_ShadowCopy.ID)
    std::wstring creationTime; // CIM_DATETIME do WMI: "yyyymmddHHMMSS.mmmmmm+UUU" (UUU = minutos do UTC)
    std::optional<std::uint64_t> sizeBytes;  // o WMI não informa o tamanho de cada shadow copy
};

// true quando o processo atual tem privilégios de administrador — necessário
// para consultar/remover pontos de restauração.
bool IsRunningElevated();

// Lista os shadow copies da unidade do sistema, mais antigos primeiro. Usa o
// WMI (Win32_ShadowCopy) em vez de ler a saída do vssadmin: o texto do
// vssadmin é traduzido ("Identificação da Cópia de Sombra" no Windows em
// português) e um parser de rótulos em inglês via sempre 0 pontos.
// Falha fechada — devolve vazio (nada vira candidato a exclusão permanente) se
// não elevado, se a consulta falhar, passar do prazo (WMI travado), for
// cancelada ou se a ordem por data não puder ser determinada.
std::vector<ShadowCopyInfo> ListShadowCopies(const std::atomic<bool>* cancel = nullptr);

// Remove um shadow copy específico pelo ID. Operação permanente, sem
// "desfazer" — ver IsPermanentCategory.
bool DeleteShadowCopy(const std::wstring& id);

// --- Lógica pura (testada em tests/test_shadow_copy_order.cpp) ---

// Segundos UTC desde 1970 de um CIM_DATETIME ("20261127200828.000000-180").
// O deslocamento é em minutos; sem ele a ordem erraria por uma hora em volta
// da troca de horário de verão. nullopt se o texto não seguir o formato.
inline std::optional<std::int64_t> CimDateTimeToUtcSeconds(const std::wstring& text) {
    if (text.size() < 25 || text[14] != L'.' || (text[21] != L'+' && text[21] != L'-')) return std::nullopt;
    auto number = [&](std::size_t at, std::size_t len) -> std::optional<int> {
        int value = 0;
        for (std::size_t i = at; i < at + len; ++i) {
            if (text[i] < L'0' || text[i] > L'9') return std::nullopt;
            value = value * 10 + (text[i] - L'0');
        }
        return value;
    };
    auto y = number(0, 4), mo = number(4, 2), d = number(6, 2), h = number(8, 2), mi = number(10, 2),
         s = number(12, 2), off = number(22, 3);
    if (!y || !mo || !d || !h || !mi || !s || !off || *mo < 1 || *mo > 12 || *d < 1 || *d > 31 || *h > 23 ||
        *mi > 59 || *s > 60)
        return std::nullopt;
    // Dias desde 1970-01-01 (algoritmo "days_from_civil", calendário gregoriano).
    std::int64_t yy = *y - (*mo <= 2 ? 1 : 0);
    std::int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    std::int64_t yoe = yy - era * 400;
    std::int64_t doy = (153 * (*mo + (*mo > 2 ? -3 : 9)) + 2) / 5 + *d - 1;
    std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    std::int64_t days = era * 146097 + doe - 719468;
    std::int64_t local = days * 86400 + *h * 3600 + *mi * 60 + *s;
    std::int64_t offsetSeconds = static_cast<std::int64_t>(*off) * 60 * (text[21] == L'-' ? -1 : 1);
    return local - offsetSeconds;
}

// "dd/mm/aaaa HH:MM" do horário local gravado no CIM_DATETIME (o WMI já o
// entrega no fuso da máquina). Vazio se o texto não seguir o formato.
inline std::string FormatCimLocal(const std::wstring& text) {
    if (!CimDateTimeToUtcSeconds(text)) return {};
    std::string out;
    auto put = [&](std::size_t at, std::size_t len) {
        for (std::size_t i = at; i < at + len; ++i) out.push_back(static_cast<char>(text[i]));
    };
    put(6, 2); out += '/'; put(4, 2); out += '/'; put(0, 4); out += ' '; put(8, 2); out += ':'; put(10, 2);
    return out;
}

// Oráculo dos testes: a contagem de "HarddiskVolumeShadowCopy" na saída do
// `vssadmin list shadows` só vale se ele de fato rodou. Com 0 pontos ele sai
// com 1 ("nenhum item encontrado", texto traduzido); o cabeçalho "vssadmin"
// prova que rodou sem depender do idioma.
inline bool VssadminCountIsValid(int exitCode, const std::string& output, std::size_t count) {
    if (output.find("vssadmin") == std::string::npos) return false;
    return exitCode == 0 || (exitCode == 1 && count == 0);
}

// Mais antigos primeiro. O WMI não garante ordem; se alguma data não for
// legível devolve false e não mexe na lista — quem chama não pode escolher
// "todos menos os N mais recentes" sobre uma ordem desconhecida.
inline bool OrderOldestFirst(std::vector<ShadowCopyInfo>& shadows) {
    std::vector<std::int64_t> keys;
    keys.reserve(shadows.size());
    for (const auto& shadow : shadows) {
        auto key = CimDateTimeToUtcSeconds(shadow.creationTime);
        if (!key) return false;
        keys.push_back(*key);
    }
    std::vector<std::size_t> order(shadows.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return keys[a] < keys[b]; });
    std::vector<ShadowCopyInfo> sorted;
    sorted.reserve(shadows.size());
    for (std::size_t i : order) sorted.push_back(std::move(shadows[i]));
    shadows = std::move(sorted);
    return true;
}

} // namespace storagecleaner
