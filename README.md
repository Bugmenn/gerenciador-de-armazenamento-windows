# Otimizador/Limpador de Armazenamento (Windows)

Aplicativo desktop em C++ (Dear ImGui) para Windows que varre o disco,
identifica arquivos e dados que podem ser removidos com segurança para
liberar espaço, e permite ao usuário revisar e limpar — manualmente ou de
forma agendada.

## Download

Não precisa compilar para usar: baixe `StorageCleaner.exe` na
[página de releases](https://github.com/Bugmenn/gerenciador-de-armazenamento-windows/releases/latest).

Requer o [Visual C++ Redistributable 2015-2022 (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe)
— a maioria dos PCs Windows já tem instalado. Pontos de restauração (VSS)
exigem rodar o `.exe` como Administrador; sem isso essa categoria é pulada
e a UI mostra um aviso em vez de falhar.

## O que ele varre

| Categoria | O que é | Exclusão |
|---|---|---|
| Arquivos temporários | `%TEMP%`, `C:\Windows\Temp`, `AppData\Local\Temp` de todos os usuários | Lixeira (reversível) |
| Cache de navegador | Chrome, Edge e Firefox — todos os perfis de cada navegador (não só um), incluindo `Cache` e `Code Cache` do Chromium; cada pasta vira um item separado nos resultados | Lixeira (reversível) |
| Arquivos duplicados | Documentos, Área de trabalho, Downloads e Imagens por padrão (customizável via `duplicateScanRoots` no `config.json`, sem campo na UI); agrupados por tamanho e depois por hash SHA-256, mantém sempre a cópia mais antiga | Lixeira (reversível) |
| Logs antigos | `*.log` mais antigos que um limite configurável, em `Windows\Logs`, `ProgramData` e `AppData\Local` | Lixeira (reversível) |
| Lixeira | Tamanho total ocupado pela própria Lixeira | **Permanente** (esvaziar não tem "desfazer") |
| Pontos de restauração | Shadow copies (VSS) além do número configurado a manter | **Permanente** (requer executar como Administrador) |
| Dados órfãos | Pastas em `AppData` de aplicativos que não aparecem mais na lista de programas instalados nem em `Program Files`, e que estão inativas há um tempo mínimo configurável, separadas pela chance de o app ainda existir (Baixa / Média / Alta) | Lixeira (reversível) |
| Cache do Windows Update | Conteúdo de `Windows\SoftwareDistribution\Download` sem atividade no último dia (a pasta em si é mantida) | Lixeira (reversível) — requer Administrador |
| Despejos e relatórios de erro | `Windows\Minidump`, `Windows\MEMORY.DMP`, `AppData\Local\CrashDumps` de cada usuário e relatórios do WER em `ProgramData` | Lixeira (reversível) |
| Cache de miniaturas | `thumbcache_*.db` e `iconcache_*.db` do Explorer (os que o Explorer estiver usando no momento são pulados) | Lixeira (reversível) |

**Sobre "Dados órfãos":** essa categoria é heurística. Primeiro descarta as
pastas cujo nome casa com um programa instalado (registro de desinstalação)
ou com uma pasta de `Program Files`, e as que tiveram escrita recente. Para
cada pasta que sobra, procura sinais de que o app ainda existe e separa em
três níveis:

| Chance de o app ainda existir | Quando |
|---|---|
| **Alta** (vermelho) | um programa está rodando de dentro da pasta, o Windows o inicia no logon (`Run`/`RunOnce`), há atalho no Menu Iniciar/Área de Trabalho apontando para ela, um app instalado aponta para ela, ou o nome da pasta é o fabricante de um app instalado |
| **Média** (amarelo) | só sinais fracos: há programas (`.exe`) dentro dela, existe configuração com o nome dela no registro, houve escrita há menos de 1 ano, ou a pasta é de outro perfil de usuário (os sinais disponíveis são os de quem roda o app, então não dá para ter certeza) |
| **Baixa** (verde) | nenhum sinal do app e sem escrita há 1 ano ou mais |

Cada pasta mostra os motivos ao lado do nome. A categoria vem ligada por
padrão e, na revisão manual, todos os níveis vêm marcados — a confirmação
avisa quantas pastas de chance Média/Alta estão marcadas. A **limpeza
automática só leva as de chance Baixa**. Tudo vai para a Lixeira.

## Como funciona

- **Varredura rápida**: a listagem de pastas já traz tamanho e data de cada
  arquivo (sem consultar arquivo por arquivo); em SSD, até 4 categorias são
  varridas ao mesmo tempo (em HD mecânico, uma por vez, porque leitura
  simultânea deixaria o disco mais lento). Na busca por duplicados, só os
  arquivos de mesmo tamanho são lidos, primeiro só o começo e o fim de cada
  um, e o conteúdo inteiro apenas quando essas partes coincidem; arquivos do
  OneDrive que estão só na nuvem não são lidos (não são baixados).

- **Revisão antes de excluir**: toda varredura mostra os itens encontrados,
  agrupados por categoria, com checkboxes — nada é apagado sem confirmação,
  a menos que a limpeza automática esteja configurada no modo "Excluir
  automaticamente".
- **Segundo plano**: o app pode iniciar junto com o Windows e ficar
  minimizado na bandeja do sistema, fazendo varreduras leves periódicas
  (só tamanhos agregados, sem hash de duplicados) para manter o Painel
  atualizado. Fechar a janela pela barra de título apenas a esconde; a saída
  real do processo é pelo item "Sair" no menu da bandeja.
- **Limpeza automática agendada**: configurável para rodar todo dia, a cada
  7 dias, a cada 15 dias ou uma vez por mês, num horário definido. Dois
  modos: excluir automaticamente o que for encontrado, ou apenas escanear e
  avisar por um balão na bandeja quanto foi encontrado. A exclusão automática
  nunca esvazia a Lixeira nem apaga pontos de restauração (não têm volta);
  isso só acontece numa limpeza manual, com confirmação. **O app nunca abre a
  janela nem rouba o foco sozinho** (o usuário pode estar jogando, digitando
  ou apresentando): a janela só abre se ele clicar no balão ou em "Abrir" no
  menu da bandeja. O próprio Windows adia os balões durante jogos em tela
  cheia, apresentações e "Não perturbe". Se a varredura não encontrar nada,
  ou se a janela já estiver aberta, não há balão.
- **Histórico**: toda limpeza executada (manual ou automática) fica
  registrada — data, espaço liberado por categoria, e a lista de itens
  removidos. Passar o mouse sobre o espaço liberado de uma entrada mostra
  o detalhamento por categoria; o status de cada execução pode ser "OK",
  "OK (N item(ns) ignorado(s))" — quando algum item selecionado sumiu ou
  mudou entre a varredura e a limpeza, sem ser erro — ou uma mensagem de
  erro específica quando algo falhou de fato.

### Bandeja do sistema

O ícone na bandeja (próprio do app, o mesmo usado na janela e na barra de
tarefas) tem um menu de contexto com três opções — **Abrir**, **Escanear
agora** e **Sair** — sem atalhos de teclado associados.

Avisos em balão (clicar em qualquer um abre a janela):

| Balão | Quando aparece |
|---|---|
| Varredura concluída | Varredura pedida pelo usuário (tela ou "Escanear agora") termina com a janela escondida na bandeja ou minimizada — inclusive quando não há nada a limpar. Cancelada não avisa. |
| Varredura agendada concluída | Agendamento no modo "pedir confirmação" encontrou algo e a janela está escondida na bandeja ou minimizada |
| Limpeza automática concluída | Agendamento no modo "excluir automaticamente" terminou (em `--dry-run`, mostra o que *seria* liberado) |
| Pouco espaço em disco | Unidade fixa abaixo do percentual configurado (uma vez por queda) |

Os avisos saem com pelo menos 8 segundos entre um e outro: o Windows troca um
balão pelo seguinte, então dois avisos seguidos fariam o primeiro sumir.

`StorageCleaner.exe --test-balloons` mostra os seis textos possíveis em
sequência, um a cada 8 segundos, com o título prefixado por "[Teste n/6]" —
serve para conferir que os avisos aparecem nesta máquina. Nesse modo o
agendamento fica parado e o modo simulação (`--dry-run`) é ligado junto, então
nada é excluído.

### Durante uma varredura

O Painel mostra um indicador circular de progresso, a fase atual, o
item sendo processado no momento, quantos itens já foram processados e
quantos bytes já foram encontrados. Fora de uma varredura, a mesma aba
mostra permanentemente dois totais atualizados automaticamente em segundo
plano: espaço ocupado pela Lixeira e por temporários do usuário atual.

### Confirmação antes de limpar

Ao clicar em "Limpar selecionados", um modal mostra quantos itens e quantos
bytes serão liberados, com o aviso padrão de que a maioria das categorias
vai para a Lixeira. Se algum item **permanente** (Lixeira ou pontos de
restauração) estiver entre os selecionados, aparece um aviso extra em
destaque avisando que aquela parte da remoção não tem "desfazer".

## Configurações e persistência

Tudo fica salvo em `%APPDATA%\StorageCleaner\` (`C:\Users\<usuário>\AppData\Roaming\StorageCleaner\`):

| Arquivo | Conteúdo |
|---|---|
| `config.json` | Configurações da aba "Configurações" (gravadas quando o usuário clica em "Salvar"); as pastas protegidas são gravadas na hora, e a posição/tamanho/maximizado da janela ao sair do app |
| `history.json` | Histórico de limpezas executadas |

O app não grava nada na pasta do `.exe` (versões anteriores deixavam um
`imgui.ini` ali ao fechar; pode ser apagado). Se a posição salva cair fora de
qualquer monitor (monitor desconectado, resolução menor), a janela abre na
posição padrão.

A escrita é sempre atômica (grava num arquivo `.tmp` e substitui o original
via `MoveFileExW`), para não corromper o arquivo se o app fechar no meio de
uma gravação.

**Valores padrão** (editáveis na aba Configurações):

| Configuração | Padrão |
|---|---|
| Tamanho mínimo de arquivo para contar como "removível" | 4 KB |
| Idade mínima de um arquivo temporário para virar candidato | 1 hora |
| Idade mínima de um log para virar "antigo" | 30 dias |
| Pontos de restauração a manter | 2 (os demais são candidatos a remoção) |
| Inatividade mínima para uma pasta de AppData virar "órfã" | 180 dias |
| Intervalo da varredura leve em segundo plano | 60 minutos (mínimo forçado: 5 minutos) |
| Alerta de pouco espaço (balão na bandeja, só unidades fixas) | ligado, abaixo de 10% livre (aceita 1-50%) |
| Pastas protegidas | nenhuma |
| Iniciar com o Windows | desligado |
| Minimizar para a bandeja ao fechar | ligado |
| Limpeza automática agendada | desligada; quando ligada, padrão é a cada 7 dias às 03:00, no modo "pedir confirmação" |

**Regras gerais de funcionamento:**
- **Instância única**: um mutex nomeado (`Local\StorageCleanerSingleInstance`)
  impede abrir uma segunda cópia do app — evita duas instâncias lendo/gravando
  `config.json`/`history.json` ao mesmo tempo e rodando varreduras/limpezas
  concorrentes sobre os mesmos arquivos.
- **Início com o Windows**: quando habilitado, o app é registrado para abrir
  já minimizado na bandeja (flag interna `--startup`), sem interromper o login
  com uma janela em primeiro plano.
- **Histórico com teto**: no máximo 500 execuções ficam guardadas em
  `history.json` (as mais antigas são descartadas); dentro de cada execução,
  no máximo 5.000 itens individuais são listados (os totais de bytes
  liberados continuam exatos mesmo quando a lista de itens é truncada).
- **Dados órfãos é a única categoria heurística**: cada pasta é classificada
  pela chance de o app ainda existir (Baixa / Média / Alta); a limpeza
  automática só leva as de chance Baixa, e na revisão manual a confirmação
  avisa quando há Média/Alta marcadas.
- **Pontos de restauração sem privilégio de Administrador**: a listagem e a
  remoção de shadow copies simplesmente retornam vazio/sem efeito na hora,
  sem chegar a chamar o `vssadmin` — e quando chamado, é sempre resolvido
  por caminho absoluto (nunca via busca no PATH do sistema), por segurança.

## Requisitos e como compilar

O projeto só compila e roda no **Windows**: usa Win32, COM/`IFileOperation`,
Shell APIs, WMI, `vssadmin` e DirectX 11.

### Para só usar o `.exe` (baixado da página de releases)

| O que | Observação |
|---|---|
| Windows 10 ou 11, 64 bits | |
| [Visual C++ Redistributable 2015-2022 (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe) | a maioria dos PCs já tem |
| Conta com permissão de Administrador | opcional: sem ela, pontos de restauração e cache do Windows Update ficam de fora (a tela avisa) |

### Para compilar a partir do código-fonte

| Dependência | Versão | Para quê |
|---|---|---|
| [Visual Studio 2022](https://visualstudio.microsoft.com/pt-br/vs/community/) (a edição Community é grátis) com a carga **"Desenvolvimento para desktop com C++"** | 17.x | traz o compilador MSVC v143 (C++20), o **Windows 10/11 SDK** e as **"Ferramentas CMake do C++ para Windows"** (CMake + Ninja). Confira no Visual Studio Installer que esses três itens estão marcados |
| [Git](https://git-scm.com/download/win) no PATH | qualquer recente | o CMake baixa as bibliotecas abaixo com `git clone` |
| Conexão com a internet | só no primeiro build | download das bibliotecas |

Quem não quiser o Visual Studio completo pode usar as
[Build Tools para Visual Studio 2022](https://visualstudio.microsoft.com/pt-br/downloads/#build-tools-for-visual-studio-2022)
(mesma carga de C++; o componente "Ferramentas CMake do C++ para Windows" já
traz o CMake) ou um [CMake](https://cmake.org/download/) 3.21 ou mais novo,
que é a primeira versão com o gerador do Visual Studio 2022.

Bibliotecas baixadas automaticamente pelo CMake (`FetchContent`), sem
instalar nada à mão: **Dear ImGui** v1.91.0 e **nlohmann::json** v3.11.3.

### Passo a passo

```powershell
git clone https://github.com/Bugmenn/gerenciador-de-armazenamento-windows.git
cd gerenciador-de-armazenamento-windows
```

**Pelo Visual Studio:** *Arquivo > Abrir > Pasta* na pasta clonada. O Visual
Studio detecta o `CMakeLists.txt` e configura sozinho, na configuração
`x64-Debug`. Para a versão otimizada, use a lista de configurações na barra
de ferramentas: *Gerenciar Configurações... > +* e adicione `x64-Release`.
Depois use *Compilar > Compilar Tudo* e escolha `StorageCleaner.exe` como item
de inicialização. O executável fica em `out\build\<configuração>\StorageCleaner.exe`.

**Pela linha de comando:** abra o **"Developer PowerShell for VS 2022"** (menu
Iniciar). Num PowerShell comum o compilador não fica no PATH. Rode:

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\build\Release\StorageCleaner.exe --dry-run   # modo simulação: não exclui nada
```

Ao abrir, o app pede elevação (aviso do UAC). Recusando, ele roda mesmo assim,
sem as categorias que exigem Administrador.

Alternativa com MinGW (não testada nas versões recentes):

```powershell
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
.\build\StorageCleaner.exe --dry-run
```

## Modo simulação

`StorageCleaner.exe --dry-run` faz tudo como de costume (varredura, revisão,
confirmação, histórico), mas a limpeza **não exclui nada**: o histórico
registra o que *seria* liberado, marcado como "(simulação)". Uma limpeza
automática simulada não adia a próxima limpeza automática real.

## Histórico e Restaurar

A aba Histórico lista cada limpeza (data, quanto liberou, manual ou
automática). Clicando numa limpeza, aparece a lista dos arquivos removidos,
com tamanho e categoria. Cada arquivo que foi para a Lixeira tem o botão
**Restaurar**, que o devolve ao lugar original, e cada limpeza tem
**Restaurar tudo**. Se já existir outro arquivo no lugar original, nada é
substituído; se a Lixeira já foi esvaziada, o app avisa. Lixeira esvaziada e
pontos de restauração não têm como voltar; simulações não removeram nada.

## Administrador

O app roda sempre como Administrador — é o que permite verificar pontos de
restauração, o cache do Windows Update e os relatórios de erro do sistema.
Ao abrir pelo atalho, o Windows mostra o aviso do UAC uma vez; recusando, o
app abre mesmo assim, só sem essas categorias (a tela avisa quais ficaram de
fora). Em conta sem permissão de Administrador o app não pede elevação (o
Windows pediria a senha de outra conta, e o app passaria a limpar os arquivos
dela); abre normalmente, sem essas categorias. Para depurar sem elevação:
`StorageCleaner.exe --no-elevate`.

"Iniciar com o Windows" cria uma tarefa no Agendador de Tarefas
("Otimizador de Armazenamento - Iniciar com o Windows") que abre o app na
bandeja, já como Administrador e sem aviso, ao entrar no Windows. Ligar essa
opção exige o app aberto como Administrador. Como a tarefa roda o programa com
permissão de Administrador sem perguntar, o recomendado é deixar o
`StorageCleaner.exe` em `C:\Program Files\Otimizador de Armazenamento\`
(pasta que só o Administrador altera) antes de ligar a opção — a tela de
Configurações avisa quando ele está em outro lugar.

## Pastas protegidas e alerta de espaço

Na aba Configurações dá para proteger pastas: nada dentro delas é oferecido
para limpeza, nem uma pasta que as contenha (apagar a pasta-pai levaria a
protegida junto). O Painel mostra cada unidade fixa ou removível numa rosca
dividida em uso / encontrado para limpar na última varredura (dourado) /
livre, e um balão na bandeja avisa quando uma unidade fixa cai abaixo do
percentual configurado — uma vez por queda, não a cada varredura.

## Aba Resultados

No topo, uma rosca com uma fatia colorida por categoria e a legenda ao lado
(tamanho e % do total); passar o mouse mostra detalhes e clicar abre a
categoria. Cada categoria lista os itens **agrupados por pasta** (pasta com o
total, expansível; o nome do arquivo em destaque e o caminho completo no
tooltip), ordenáveis por nome ou tamanho pelo cabeçalho. Um filtro por texto
(nome ou pasta) e por tamanho mínimo vale para todas as categorias; o
checkbox da pasta marca/desmarca a pasta inteira. Com filtro ativo, o rodapé
avisa quando há itens selecionados fora do que está à vista.

## Testes

Depois do build, no mesmo "Developer PowerShell":

```powershell
ctest --test-dir build -C Release
```

São 12 testes:
- **7 de lógica pura**, sem API do Windows: agrupamento de duplicados, chaves
  de categoria, pastas protegidas, progresso, agrupamento/filtro da aba
  Resultados, níveis dos dados órfãos e ordem dos pontos de restauração.
- **5 no Windows real:**
  - ciclo limpar → Histórico → Lixeira → Restaurar com arquivos criados pelo
    próprio teste;
  - listagem dos pontos de restauração (só leitura);
  - três roteiros pela tela, descritos abaixo.

Os testes que mexem na Lixeira apagam e restauram só arquivos que eles mesmos
criam em `%TEMP%`, e ao terminar não deixam nada para trás. Sem
Administrador, o teste dos pontos de restauração aparece como "Not Run" e o
roteiro de pontos registra "PULADO". Para cobri-los, rode o `ctest` num
PowerShell aberto como Administrador.

Os roteiros pela tela rodam o próprio `StorageCleaner.exe` com a janela
escondida e cliques injetados nos controles reais. Cada um salva um PNG por
passo e um `report.txt` na pasta indicada; o código de saída é o número de
falhas.

| Comando | O que faz |
|---|---|
| `--ui-selftest <pasta>` | percorre as telas com dados fictícios, sem ler nem gravar a configuração e sem excluir nada |
| `--ui-selftest-limpeza <pasta>` | limpa e restaura de verdade 3 arquivos criados pelo teste |
| `--ui-selftest-pontos <pasta>` | varre os pontos de restauração reais, abre a confirmação e cancela |

## Verificado

Build completo (MSVC 19.44, Debug e Release) já foi compilado e rodado numa
máquina Windows real: janela abre, renderização DirectX 11 funciona, varredura
de disco real (temporários, cache de navegador, duplicados, logs, dados
órfãos) encontra itens de verdade, seleção/limpeza pela UI funciona, e o
build sai com 0 erros/0 warnings. Também foi verificado rodando como
Administrador: os pontos de restauração aparecem num Windows em português,
porque a listagem é feita via WMI e não depende do idioma do `vssadmin`, e o
"Restaurar" usa a Lixeira do próprio usuário.

Ainda não verificado em uso real: a listagem de pontos de restauração em
outras versões do Windows (só o Windows 11 em português foi testado),
`IFileOperation` enviando para a Lixeira em
todos os cenários de permissão (arquivo em uso, sem permissão, etc.),
registro de início automático, e a limpeza automática agendada rodando por
um período longo sem supervisão.

## Créditos e licenças de terceiros

Bibliotecas baixadas automaticamente pelo CMake (`FetchContent`), ambas
sob licença MIT:
- [Dear ImGui](https://github.com/ocornut/imgui) (v1.91.0)
- [nlohmann::json](https://github.com/nlohmann/json) (v3.11.3)

Este repositório ainda não declara uma licença própria (sem arquivo
`LICENSE`).
