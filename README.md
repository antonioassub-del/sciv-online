# SCIV Online

Online para o **Soulcalibur IV** (Xbox 360) recompilado para Windows: partidas
pela internet com servidor de matchmaking próprio, no lugar do Xbox LIVE que foi
desligado.

O jogo roda **nativo** no PC (recompilado, não emulado), graças ao recomp do
[FluffyQuack](https://github.com/FluffyQuack/rexglue-SoulCaliburIV) feito com o
[ReXGlue](https://github.com/rexglue/rexglue-sdk). Este projeto acrescenta a
parte online.

> **Este repositório não tem nenhum arquivo do jogo** — nem o executável, nem o
> código recompilado. Você precisa da **sua própria cópia** do Soulcalibur IV de
> Xbox 360. O instalador monta tudo a partir dela, no seu PC.

## O que funciona

- Menu Xbox LIVE: conta online, criar partida, buscar partida, entrar, lobby.
- Luta online entre dois PCs (netcode original do jogo, por atraso).
- Servidor de partidas próprio (`sciv-server.exe`), sem banco de dados.
- Teste sozinho: dois jogos no mesmo PC (`online_instance = 1` no segundo).

Em desenvolvimento: **rollback**, abertura automática de porta (UPnP), detalhes
na lista de partidas (nome do host, modo), co-op na Tower of Lost Souls.

## Instalação

O jeito mais fácil: baixe o **`BAIXAR-SCIV-ONLINE.bat`** (postado no Discord ou
na raiz deste repositório) e dê dois cliques. Ele baixa este projeto e abre o
instalador. No fim, aparece o atalho **SCIV Online** na Área de Trabalho, que
abre o launcher: jogar, conta online, jogadores online, partidas abertas e
atualizações.

Você precisa de:

1. **Windows 10/11 64 bits**, ~15 GB livres e internet.
2. **Os arquivos do disco** do Soulcalibur IV (Xbox 360) extraídos numa pasta.
3. **O patch do jogo** (title update 2) copiado do seu Xbox 360: o
   `default.xexp`, na mesma pasta. Se o seu `default.xex` ainda não tiver o
   patch, coloque o `xextool.exe` na pasta que o instalador aplica sozinho.

Depois:

1. Baixe este repositório (**Code → Download ZIP**) e extraia.
2. Rode `instalador\INSTALAR-SCIV-ONLINE.bat` e siga as perguntas:
   - escolha a pasta do jogo;
   - informe o endereço do servidor (ou deixe vazio para usar o seu PC);
   - escolha o seu nome no online.
3. A primeira instalação baixa as ferramentas de compilação (Git, CMake, Ninja,
   LLVM e Visual Studio Build Tools) e compila o jogo: **30 min a 2 h**.

No fim, a pasta do jogo terá:

| Arquivo | Para quê |
| --- | --- |
| `SCIV-Online.exe` | o launcher (atalho na Área de Trabalho) |
| `JOGAR-ONLINE.bat` | abre o jogo direto |
| `INICIAR-SERVIDOR.bat` | abre o servidor de partidas (só quem hospeda) |
| `sciv.toml` | configuração (`online_server`, `online_gamertag`...) |
| `antes-sciv-online\` | o `sciv.exe` que você tinha antes, se havia um |

O instalador confere a versão do seu `default.xex` antes de compilar e recusa
versões diferentes (o recomp só funciona com a versão com o patch 2).

## Jogando online

1. Uma pessoa abre o **`INICIAR-SERVIDOR.bat`**. Quem for jogar pela internet
   precisa liberar a porta **TCP 36000** no roteador dessa pessoa.
2. Todos colocam o endereço dela em `online_server` no `sciv.toml`
   (ex.: `online_server = "203.0.113.10:36000"`).
3. Para lutar pela internet, quem cria a partida precisa liberar as portas
   **1000 e 1001 (UDP e TCP)** do jogo no roteador (até o UPnP ficar pronto).
4. No jogo: **Xbox LIVE → criar partida** ou **buscar partida**.

Sessões abertas no servidor: `http://ENDERECO-DO-SERVIDOR:36000/`.

### Testando sozinho (dois jogos no mesmo PC)

Copie a pasta do jogo e, no `sciv.toml` da cópia, coloque
`online_instance = 1`. Essa cópia usa as portas +10000, outra identidade
(`<seu nome>-2`) e outro MAC, e consegue entrar na partida da primeira.

## Como funciona

- `patches/sciv-online.patch` — todas as nossas mudanças em cima do projeto do
  FluffyQuack, no commit de `patches/BASE_COMMIT.txt`:
  - `src/kernel/xam/sciv_online.cpp` — sessões (criar/buscar/entrar/sair),
    endereços de rede (XNADDR), identidade online e cliente HTTP do servidor;
  - `src/system/xsocket.cpp` — correção da ordem de bytes do `sendto`/`recvfrom`
    e tradução de portas para várias instâncias;
  - `xam_user.cpp`, `xam_net.cpp`, `xgi_app.cpp`, `xlivebase_app.cpp` —
    perfil conectado ao Live, privilégios, XUID online, chaves de rede.
- `launcher/` — launcher (Dear ImGui + Direct3D 11): jogar, conta, servidor,
  jogadores online, partidas abertas e atualização pelo GitHub.
- `server/sciv_server.cpp` — servidor de partidas (HTTP + JSON), compatível com a
  API do [Xenia-WebServices](https://github.com/AdrianCassar/Xenia-WebServices).
- `tests/` — testes que simulam dois jogos (sessões e pacotes UDP).

## Créditos

- **FluffyQuack** — recomp do Soulcalibur IV para PC.
- **ReXGlue** — recompilador estático de Xbox 360.
- **Xenia** e **Xenia Canary Netplay** (AdrianCassar) — base da lógica de
  XNet/sessões; **Xenia-WebServices** — formato da API do servidor.

## Aviso legal

Projeto de fãs, sem fins lucrativos, sem ligação com a Bandai Namco ou a
Microsoft. Soulcalibur é marca da Bandai Namco. Nenhum arquivo, código
recompilado ou executável do jogo é distribuído aqui; cada pessoa usa a própria
cópia original. Se os detentores dos direitos pedirem, o projeto será retirado.
