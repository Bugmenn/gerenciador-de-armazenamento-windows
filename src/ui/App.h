#pragma once

#include <string>

namespace storagecleaner::ui {

// Ponto de entrada da UI. `startMinimized` é usado quando o app é iniciado
// junto com o Windows (auto-inicio) — abre direto na bandeja, sem mostrar a
// janela, para não interromper o login do usuário com uma janela inesperada.
// `dryRun` (--dry-run) liga o modo simulação: nenhuma limpeza exclui nada.
// `testBalloons` (--test-balloons) mostra cada tipo de balão da bandeja em
// sequência, para conferir que aparecem.
// `selfTestDir` não vazio (--ui-selftest <pasta>) roda o roteiro automático
// da UI (SelfTest.h) com dados fictícios e devolve o nº de falhas.
// Screens (--ui-selftest): telas com dados fictícios. CleanRestore
// (--ui-selftest-limpeza): cliques que limpam e restauram de verdade
// arquivos-dummy do próprio teste. RestorePoints (--ui-selftest-pontos):
// varredura real, só de leitura, dos pontos de restauração (exige elevação).
enum class SelfTestKind { Screens, CleanRestore, RestorePoints };

int RunApp(bool startMinimized, bool dryRun, bool testBalloons, const std::wstring& selfTestDir = L"",
           SelfTestKind selfTestKind = SelfTestKind::Screens);

} // namespace storagecleaner::ui
