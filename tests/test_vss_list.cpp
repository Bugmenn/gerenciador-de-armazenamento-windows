// Pontos de restauração reais da unidade do sistema (só leitura): a listagem
// do app (WMI) tem de bater com uma contagem independente do idioma do
// Windows — as linhas "HarddiskVolumeShadowCopy" da saída do vssadmin. Sem
// Administrador não dá para consultar: sai com 77, que o ctest mostra como
// "Not Run" (SKIP_RETURN_CODE) em vez de "Passed".
#include "storagecleaner/Utils.h"
#include "storagecleaner/VssRestorePoints.h"

#include <windows.h>

#include <cstdio>
#include <string>

using namespace storagecleaner;

int main() {
    if (!IsRunningElevated()) {
        std::printf("PULADO: listar pontos de restauração exige Administrador.\n");
        return 77;
    }
    wchar_t windowsDir[MAX_PATH];
    ::GetWindowsDirectoryW(windowsDir, MAX_PATH);
    std::wstring tool = util::SystemToolPath(L"vssadmin");
    if (tool.empty()) {
        std::printf("FALHA  vssadmin não encontrado (sem contagem de referência)\n");
        return 1;
    }
    util::CommandResult cmd =
        util::RunCommandCaptureOutput(tool + L" list shadows /for=" + std::wstring(windowsDir, 2));
    std::size_t expected = 0;
    for (std::size_t pos = cmd.output.find("HarddiskVolumeShadowCopy"); pos != std::string::npos;
         pos = cmd.output.find("HarddiskVolumeShadowCopy", pos + 1))
        ++expected;
    // Sem o oráculo, "app=0, vssadmin=0" passaria sem ter testado nada. Com 0
    // pontos o vssadmin sai com 1 ("nenhum item encontrado"); vale como
    // contagem se ele de fato rodou (cabeçalho "vssadmin" na saída).
    if (!VssadminCountIsValid(cmd.exitCode, cmd.output, expected)) {
        std::printf("FALHA  vssadmin saiu com %d (sem contagem de referência)\n", static_cast<int>(cmd.exitCode));
        return 1;
    }

    std::vector<ShadowCopyInfo> shadows = ListShadowCopies();
    std::printf("pontos de restauração: app=%zu, vssadmin=%zu\n", shadows.size(), expected);
    int failures = 0;
    if (shadows.size() != expected) {
        std::printf("FALHA  a listagem do app não bate com o vssadmin\n");
        ++failures;
    }
    for (std::size_t i = 0; i < shadows.size(); ++i) {
        auto when = CimDateTimeToUtcSeconds(shadows[i].creationTime);
        std::printf("  %ls  %ls\n", shadows[i].id.c_str(), shadows[i].creationTime.c_str());
        if (!when || shadows[i].id.empty() || shadows[i].id.front() != L'{') {
            std::printf("FALHA  item sem ID ou data legível\n");
            ++failures;
        }
        if (i > 0 && when && CimDateTimeToUtcSeconds(shadows[i - 1].creationTime).value_or(0) > *when) {
            std::printf("FALHA  fora da ordem (mais antigo primeiro)\n");
            ++failures;
        }
    }
    if (failures == 0) std::printf("Listagem de pontos de restauração confere.\n");
    return failures == 0 ? 0 : 1;
}
