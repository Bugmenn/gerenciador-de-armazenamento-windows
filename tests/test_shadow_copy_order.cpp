#include "storagecleaner/VssRestorePoints.h"

#include <cstdio>

using namespace storagecleaner;

namespace {

int g_failures = 0;

void Check(bool condition, const char* description) {
    if (!condition) {
        std::fprintf(stderr, "FALHOU: %s\n", description);
        ++g_failures;
    }
}

ShadowCopyInfo Shadow(const wchar_t* id, const wchar_t* when) { return ShadowCopyInfo{id, when, std::nullopt}; }

void TestCimParse() {
    auto epoch = CimDateTimeToUtcSeconds(L"19700101000000.000000+000");
    Check(epoch && *epoch == 0, "1970-01-01 00:00 UTC = 0");
    // 27/11/2026 20:08:28 no fuso -03:00 = 23:08:28 UTC.
    auto br = CimDateTimeToUtcSeconds(L"20261127200828.000000-180");
    auto utc = CimDateTimeToUtcSeconds(L"20261127230828.000000+000");
    Check(br && utc && *br == *utc, "deslocamento em minutos convertido para UTC");
    auto leap = CimDateTimeToUtcSeconds(L"20240229120000.000000+000");
    auto next = CimDateTimeToUtcSeconds(L"20240301120000.000000+000");
    Check(leap && next && *next - *leap == 86400, "29/02 de ano bissexto");
}

void TestCimInvalid() {
    Check(!CimDateTimeToUtcSeconds(L""), "vazio");
    Check(!CimDateTimeToUtcSeconds(L"27/11/2026 20:08:28"), "texto do vssadmin não é CIM");
    Check(!CimDateTimeToUtcSeconds(L"20261327200828.000000-180"), "mês 13");
    Check(!CimDateTimeToUtcSeconds(L"2026112720082X.000000-180"), "dígito inválido");
}

void TestFormatCimLocal() {
    Check(FormatCimLocal(L"20261127200828.998665-180") == "27/11/2026 20:08", "data local legível para a lista");
    Check(FormatCimLocal(L"lixo").empty(), "texto inválido não vira data");
}

void TestOrderOldestFirst() {
    std::vector<ShadowCopyInfo> shadows = {
        Shadow(L"{c}", L"20261203111233.000000-180"),
        Shadow(L"{a}", L"20261127200828.000000-180"),
        Shadow(L"{b}", L"20261201090000.000000-180"),
    };
    Check(OrderOldestFirst(shadows), "datas legíveis: ordem determinada");
    Check(shadows[0].id == L"{a}" && shadows[1].id == L"{b}" && shadows[2].id == L"{c}", "mais antigo primeiro");

    // Mesmo instante em fusos diferentes: a ordem real vem do UTC, não do texto.
    std::vector<ShadowCopyInfo> zones = {
        Shadow(L"{depois}", L"20261127210000.000000-120"), // 23:00 UTC
        Shadow(L"{antes}", L"20261127200000.000000-180"),  // 23:00 UTC - 0 -> mesmo
        Shadow(L"{primeiro}", L"20261127220000.000000+000"),
    };
    Check(OrderOldestFirst(zones), "fusos diferentes: ordem determinada");
    Check(zones[0].id == L"{primeiro}" && zones[1].id == L"{depois}" && zones[2].id == L"{antes}",
          "ordena pelo UTC e mantém a ordem recebida nos empates");

    std::vector<ShadowCopyInfo> broken = {Shadow(L"{x}", L"20261203111233.000000-180"), Shadow(L"{y}", L"???")};
    Check(!OrderOldestFirst(broken), "data ilegível: avisa que a ordem é desconhecida");
    Check(broken[0].id == L"{x}" && broken[1].id == L"{y}", "data ilegível: não mexe na lista");
}

void TestVssadminOracle() {
    const std::string ran = "vssadmin 1.1 - ...\r\n";
    Check(VssadminCountIsValid(0, ran + "HarddiskVolumeShadowCopy1", 1), "saída 0 com pontos: contagem vale");
    Check(VssadminCountIsValid(1, ran + "Nenhum item que atenda a consulta encontrado.", 0),
          "saída 1 sem pontos (Windows pt-BR): vale como 0");
    Check(!VssadminCountIsValid(1, ran + "HarddiskVolumeShadowCopy1", 1), "saída 1 com linhas: erro");
    Check(!VssadminCountIsValid(-1, "", 0), "não rodou: inválido");
    Check(!VssadminCountIsValid(2, ran, 0), "outro código de erro: inválido");
}

} // namespace

int main() {
    TestCimParse();
    TestCimInvalid();
    TestFormatCimLocal();
    TestOrderOldestFirst();
    TestVssadminOracle();
    if (g_failures == 0) {
        std::printf("Todos os testes de ordenação de pontos de restauração passaram.\n");
        return 0;
    }
    std::fprintf(stderr, "%d teste(s) falharam.\n", g_failures);
    return 1;
}
