<div align="center">

<img src="docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering para jogos de PC. Uma pequena paisagem desenhada em pixels grossos de um lado e retocada do outro.">

<p>
  <a href="https://github.com/gabrielmaialva33/retoque/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/gabrielmaialva33/retoque?filter=retoque-v*&style=flat-square&label=release&labelColor=1C2026&color=F0A845&logo=github&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/actions/workflows/nr-tests.yml"><img alt="Tests" src="https://img.shields.io/github/actions/workflow/status/gabrielmaialva33/retoque/nr-tests.yml?branch=dlss-neural-rendering&style=flat-square&label=tests&labelColor=1C2026&logo=githubactions&logoColor=white"></a>
  <a href="#início-rápido"><img alt="Linux and Windows" src="https://img.shields.io/badge/platform-Linux_%7C_Windows-4ADE80?style=flat-square&labelColor=1C2026&logo=linux&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-pt-BR"><img alt="D3D12, D3D11 and Vulkan" src="https://img.shields.io/badge/API-D3D12_%7C_D3D11_%7C_Vulkan-404959?style=flat-square&labelColor=1C2026"></a>
  <a href="#requisitos"><img alt="NVIDIA RTX" src="https://img.shields.io/badge/GPU-NVIDIA_RTX-76B900?style=flat-square&labelColor=1C2026&logo=nvidia&logoColor=white"></a>
  <a href="LICENSE"><img alt="GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-8E97A4?style=flat-square&labelColor=1C2026"></a>
  <a href="https://github.com/optiscaler/OptiScaler"><img alt="Built on OptiScaler" src="https://img.shields.io/badge/built_on-OptiScaler-5865F2?style=flat-square&labelColor=1C2026&logo=github&logoColor=white"></a>
</p>

<p>
  <a href="README.md">English</a> · <b>Português (Brasil)</b> · <a href="README.es.md">Español</a> · <a href="README.zh-CN.md">简体中文</a>
</p>

*Esta é uma tradução do [README em inglês](README.md) (2026-12-19). Se as duas versões divergirem, vale a versão em inglês.*

**Gratuito e de código aberto** · 📖 **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-pt-BR)** ·
⬇️ **[Download](https://github.com/gabrielmaialva33/retoque/releases/latest)** ·
🧪 **[Nightly](https://github.com/gabrielmaialva33/retoque/releases/tag/nightly)**

> O Retoque roda o modelo DLSS 5 Neural Rendering da NVIDIA sobre a imagem de um jogo, em jogos que nunca vieram com ele.
> Uma DLL proxy entre o jogo e a API gráfica, nenhum patch no jogo, e um aplicativo de desktop que encontra seus jogos e
> o instala em cada um.

<img src="docs/images/retoque-app-library.png" width="88%" alt="A biblioteca do aplicativo Retoque no Linux: o cabeçalho com a RTX 4090, uma caixa de busca, os controles 'Precisam de atenção', 'Só instalados', 'Adicionar pasta…' e 'Suas pastas', e uma grade de capas de jogos sob 'Com Retoque 12'.">

</div>

> [!IMPORTANT]
> **Nem o aplicativo nem os pacotes para jogos incluem `nvngx_dlssnr.dll`.** Importe o seu próprio modelo ou confirme
> um download separado da comunidade quando o aplicativo de desktop oferecer um ([requisitos](#requisitos)). O Retoque
> usa um recurso não documentado do NGX e não tem suporte da NVIDIA.

> [!CAUTION]
> **Não use em jogos online.** Como qualquer DLL proxy, ele pode disparar o anticheat e fazer uma conta ser banida.
> O Retoque é gratuito, e este repositório é o único lugar dele: não existe site, página em loja nem versão paga.

## Conteúdo

- [Visão geral](#visão-geral)
- [Início rápido](#início-rápido)
- [Como funciona](#como-funciona)
- [O aplicativo de desktop](#o-aplicativo-de-desktop)
- [Requisitos](#requisitos)
- [Documentação](#documentação)
- [Para mantenedores](#para-mantenedores)
- [Créditos](#créditos)
- [Licença](#licença)

## Visão geral

<table>
<tr>
<td width="33%" valign="top">

### 🎨 Rotas do Neural Rendering

O modelo roda depois do upscaler do jogo em **D3D12** e **Vulkan**, em jogos **D3D11** por meio de uma ponte de D3D11
para D3D12, e **no momento da apresentação** em jogos sem upscaler, inclusive emuladores.

</td>
<td width="33%" valign="top">

### 🐧 Linux e Proton em primeiro lugar

O Retoque pode pular os hooks de Vulkan, passar o overlay pelo D3D e se coordenar com o DLSS-G no vkd3d-proton. Veja as
[execuções datadas em jogos](docs/games.md) para resultados no Proton e no Windows nativo.

</td>
<td width="33%" valign="top">

### 🖼️ A cor do próprio jogo

Composição no estilo do RenoDX, um ponto branco tirado da exposição do próprio jogo e recuperação opcional de realces.
Com força zero, o quadro volta **idêntico, bit a bit**.

</td>
</tr>
<tr>
<td valign="top">

### ⚡ Um custo que dá para medir

Escala de trabalho, compressão periférica e cadência do modelo. No D3D12, meça o tempo de GPU do NR e faça o perfil
dos grupos de kernels; o assistente experimental sugere a primeira combinação de escala e cadência que atinge as metas
de tempo do quadro base dele, se alguma atingir.

</td>
<td valign="top">

### 🎞️ Feito para a geração de quadros

O passe roda antes de a geração de quadros ver o quadro. As opções incluem um desbloqueio experimental do Multi Frame
Generation do DLSS-G na RTX 40, movimento sintetizado para jogos sem vetores de movimento e interpolação LSFG via
FSR-FG no D3D12 e na ponte D3D11.

</td>
<td valign="top">

### 🧰 Um aplicativo de desktop

Encontra seus jogos (Steam, Heroic, Lutris, Epic, GOG e as suas pastas) e instala, atualiza e remove o Retoque.
Revise as mudanças no jogo antes de aplicá-las; instalações e mudanças de ajustes ficam bloqueadas enquanto o jogo
está rodando.

</td>
</tr>
</table>

| | |
|---|---|
| **Comece por** | O aplicativo de desktop: `Retoque-Setup-<version>.exe` no Windows, `retoque-app-<version>-linux-x64.tar.gz` no Linux |
| **Carrega como** | Uma DLL proxy ao lado do executável do jogo (`dxgi.dll` por padrão), com o seu `OptiScaler.ini` |
| **O modelo** | Não vem incluído. O **310.9.16** original da NVIDIA exige Blackwell; RTX 20/30/40 precisam de uma build compatível. O Preset 2 seleciona os pesos de outubro |
| **Teclas no jogo** | **Home** abre o menu; `[DlssNr] ToggleKey=0x76` faz o **F7** ligar e desligar o passe (nenhuma tecla por padrão) |
| **Proton** | Opções de inicialização da Steam `WINEDLLOVERRIDES="dxgi=n,b" %command%`; a aba **Visão geral** do aplicativo mostra o que definir |
| **Desfazer** | O aplicativo e os instaladores por script registram as mudanças em `.retoque/receipt.txt` e guardam backups em `.retoque/backup/`; a desinstalação preserva edições feitas depois. Numa instalação manual, restaure os seus próprios backups |

## Início rápido

1. Baixe o aplicativo da [versão mais recente](https://github.com/gabrielmaialva33/retoque/releases/latest).
   **Windows:** execute `Retoque-Setup-<version>.exe` (ele instala para o seu usuário, sem direitos de administrador).
   **Linux:** extraia `retoque-app-<version>-linux-x64.tar.gz` e execute `retoque-app`.
2. Feche o jogo. O instalador do Windows já traz os arquivos de jogo do Retoque. No Linux, se os arquivos estiverem
   faltando, clique em **Arquivos do Retoque** na parte de baixo da janela, escolha **Baixar versão…** e confirme, ou
   selecione uma pasta local.
3. Selecione o jogo e clique em **Instalar e otimizar…**. Se for oferecido, revise à parte o download opcional do
   modelo da comunidade. Confira se o Neural Rendering está ligado no plano de instalação e confirme.
4. Se ainda precisar de um modelo, veja [Requisitos](#requisitos). No Proton, siga as instruções do launcher em
   **Visão geral**. Inicie o jogo e aperte **Home** com o INI da versão, ou a sua tecla de menu de antes se você manteve
   o seu INI.

Faça backup da pasta do jogo antes de instalar e guarde as DLLs originais que você substituir.

<details>
<summary><b>Sem o aplicativo: instaladores por script e instalação manual</b></summary>

`Retoque-v<version>.zip` traz os mesmos arquivos com instaladores por script. Extraia numa pasta separada e feche o
jogo, depois execute `install-windows.cmd` (Windows) ou `bash install-linux.sh` (Linux / Proton). Informe a pasta que
contém o executável do jogo, mantenha `dxgi.dll`, a menos que o jogo precise de outro nome de proxy, e responda
**yes** a **Turn Neural Rendering on?** (ligar o Neural Rendering?). Os dois recusam jogos em execução, arquivos que
não são do OptiScaler e um segundo proxy, e os dois mostram uma prévia com `--dry-run` / uma simulação (dry run).

As opções de linha de comando, a cópia manual e os detalhes do Proton estão em
[Instalação](https://github.com/gabrielmaialva33/retoque/wiki/Installation-pt-BR).

</details>

## Como funciona

Como o OptiScaler, o Retoque é uma DLL que o jogo carrega com o nome de uma DLL do sistema. Ela repassa tudo para a DLL
real, menos as chamadas que lhe interessam: as chamadas ao upscaler do jogo e os presents dele. É ali que o passe roda.

```mermaid
flowchart LR
  game([Jogo]) --> render["Renderiza a cena"]
  render --> up["DLSS / FSR / XeSS"]
  up --> nr1{{"NR depois do upscale"}}
  nr1 --> hud["Desenha o HUD"]
  hud --> fg["Geração de quadros opcional<br/>DLSS-G ou FSR-FG"]
  render --> finished["Termina o quadro e o HUD<br/>com ou sem upscaling"]
  finished --> nr2{{"NR na apresentação"}}
  nr2 --> fg
  fg --> screen([Tela])

  subgraph model["o modelo"]
    fwd["nvngx.dll_dlssnr.dll<br/>encaminhador"] --> ngx[("NVIDIA NGX<br/>nvngx_dlssnr.dll")]
  end
  nr1 -.-> fwd
  nr2 -.-> fwd

  classDef pass fill:#F0A845,stroke:#E07F2C,color:#1A140A
  classDef step fill:#2B323D,stroke:#404959,color:#D6DBE2
  classDef edge fill:#121418,stroke:#F0A845,color:#F8C66C
  classDef data fill:#404959,stroke:#8E97A4,color:#fff
  class nr1,nr2 pass
  class render,up,hud,fg,finished,fwd step
  class game,screen edge
  class ngx data
```

- São posicionamentos alternativos. Depois do upscaler (o padrão no D3D12), o passe vê uma imagem linear com a
  profundidade e o movimento do jogo, antes de o HUD ser desenhado; na apresentação, ele cobre jogos sem upscaler e vê
  a imagem finalizada.
- Jogos com DLSS, FSR 2/3 ou XeSS podem seguir a rota do upscaler, porque o OptiScaler transforma as chamadas deles no
  mesmo caminho. Veja o [README do OptiScaler](https://github.com/optiscaler/OptiScaler#readme) para troca de upscaler,
  geração de quadros e spoofing.
- O modelo só responde a quem chama a partir de um caminho que contém `nvngx.dll`, daí o pequeno encaminhador
  (forwarder), feito por este projeto sem nenhum código da NVIDIA. O D3D12 também oferece `ModelLoader=direct`.

As rotas por API, as etapas dentro do passe e os jogos medidos estão em
[Como funciona](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-pt-BR) e
[Status](https://github.com/gabrielmaialva33/retoque/wiki/Status-pt-BR).

## O aplicativo de desktop

<div align="center">
<img src="docs/images/retoque-app-game.png" width="88%" alt="A página de Cyberpunk 2077 no aplicativo Retoque: 'Retoque atualizado' com as ações Otimizar…, Jogar e Mais ações; blocos para a RTX 4090, o Retoque (atualizado), a Renderização neural (ligada, modelo 310.9.16.0), a geração de quadros (DLSS-G, a do próprio jogo) e o DLSS (SR, RR, FG); a aba Visão geral com a opção de inicialização da Steam para colar.">
</div>

A página de um jogo mostra o que ele tem (placa de vídeo, Retoque, Neural Rendering, geração de quadros, os arquivos
DLSS dele) acima de cinco abas. **Visão geral** inclui instruções de inicialização e o ReShade. **Ajustes** explica uma
seleção de opções e permite desfazer a última alteração. **Componentes** cobre modelos NR, DLSS, sm86 e LSFG.
**Antes e depois** compara pares de capturas; **Capturar agora** grava um arquivo de pedido temporário enquanto o jogo
roda. **Logs** mostra a sessão atual e as anteriores. As imagens são do aplicativo real no Linux, em inglês.

O aplicativo de desktop é compilado a partir deste repositório e é distribuído para Windows e Linux desde
`retoque-v0.3.0`. Para rodá-lo a partir de um checkout, use `cd tools/app && cargo run -p retoque-app`.

A build do aplicativo, as regras que ele segue e o que os testes dele não provam estão em
[`tools/app/README.md`](tools/app/README.md); um tour por todas as abas está em
[O aplicativo de desktop](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-pt-BR).

## Requisitos

- Uma **GPU NVIDIA RTX**. `WorkingScale=auto` roda o modelo em escala cheia na RTX 40 e posteriores e em meia escala
  nas RTX 20 e 30.
- **`nvngx_dlssnr.dll`**, o modelo de Neural Rendering. **310.9.16:** a build original da NVIDIA exige Blackwell.
  RTX 20/30/40 precisam de uma build compatível. O Preset 2 seleciona os pesos de outubro (veja as
  [notas sobre o modelo](docs/dlssnr/design/model-310-9-16.md)).
- Em **Componentes → Seus modelos**, importe o seu arquivo, escolha **Usar neste jogo…** e confirme a mudança de
  ajustes. O aplicativo guarda o arquivo na pasta de dados dele e define `[DlssNr] ModelFile` para a próxima
  inicialização. Com `ModelFile=auto`, você pode, em vez disso, colocar `nvngx_dlssnr.dll` ao lado do executável do
  jogo ou do proxy. A verificação de compatibilidade não prova que o jogo carregou o modelo.
- Um jogo de Windows de 64 bits, no Windows ou no Linux com Proton, e um driver NVIDIA recente. As execuções no Linux
  estão documentadas nos drivers 615.78 e 620.73.04; nenhuma versão mínima de driver foi estabelecida.
- O aplicativo para Linux v0.3.5 exige glibc 2.43 ou mais recente. Em distribuições mais antigas,
  [compile o aplicativo a partir do código-fonte](tools/app/README.md#build-and-run).

## Documentação

Os guias ficam na **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-pt-BR)**; as notas de design e as evidências
continuam em [`docs/`](docs/README.md).

| Você quer… | Página |
|:--|:--|
| Instalar por script ou à mão, e configurar o Proton | [Instalação](https://github.com/gabrielmaialva33/retoque/wiki/Installation-pt-BR) |
| Conhecer o menu, os atalhos e as chaves `[DlssNr]` | [Como usar o Retoque](https://github.com/gabrielmaialva33/retoque/wiki/Using-Retoque-pt-BR) |
| Ver que rota o seu jogo segue e o que o passe faz | [Como funciona](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-pt-BR) |
| Conferir o que foi medido, por API e por jogo | [Status](https://github.com/gabrielmaialva33/retoque/wiki/Status-pt-BR) · [capacidades e evidências](docs/capabilities.md) |
| Contornar um problema conhecido | [Problemas conhecidos](https://github.com/gabrielmaialva33/retoque/wiki/Known-issues-pt-BR) |
| Conhecer o aplicativo de desktop | [O aplicativo de desktop](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-pt-BR) |
| Compilar ou rodar os testes | [Compilação e testes](https://github.com/gabrielmaialva33/retoque/wiki/Building-and-tests-pt-BR) |
| Consultar um ajuste | Uma seleção de ajustes em [`Config.md`](Config.md); as chaves distribuídas e os valores padrão no `OptiScaler.ini` comentado |

## Para mantenedores

```bash
./build-local.sh Release                           # MSVC under Wine on Linux (Windows: OptiScaler.sln, x64)
python3 tests/run_all.py --tier host --jobs 4      # decision logic and contracts against fakes, no GPU
python3 tools/check_docs.py                        # documentation links and the generated test catalogue
cd tools/app && cargo test --workspace             # the desktop app
```

> [!WARNING]
> Não rode `git submodule update --init --recursive` às cegas: `external/FidelityFX-SDK` é muito grande e foi
> deixado parcial de propósito. Use o clang-format **22**.

A camada host não diz nada sobre qualidade de imagem nem desempenho; a camada Wine compila DLLs reais e exercita D3D12
e Vulkan de verdade. Comece por [`CLAUDE.md`](CLAUDE.md) para as regras de trabalho,
[`docs/maintenance.md`](docs/maintenance.md) para builds e merges do upstream, e [`tests/README.md`](tests/README.md)
para as suítes.

<details>
<summary><b>Estrutura do repositório</b></summary>

| Caminho | O que é |
|:--|:--|
| `retoque/` | Tudo o que este fork acrescenta: o módulo de Neural Rendering, a geração de quadros sintetizada, o LSFG, as traduções do menu, nos mesmos caminhos relativos que em `OptiScaler/` |
| `OptiScaler/` | A árvore do próprio OptiScaler com as nossas mudanças, nos caminhos do upstream para que os merges continuem fáceis |
| `tools/` | Build, deploy, instaladores, scripts de release e o aplicativo de desktop (`tools/app/`) |
| `tests/` | As suítes de teste e o executor delas; [`tests/CATALOG.md`](tests/CATALOG.md) é gerado |
| `docs/` | Notas de design por tema, registros de Linux / Proton, notas de versão e histórico |
| `Config.md` | Todas as chaves do INI |

</details>

## Créditos

O Retoque se apoia no trabalho de outras pessoas. Os textos completos das licenças estão em [`Licenses/`](Licenses/).

<details>
<summary><b>Projetos e pessoas cujo trabalho está no Retoque</b></summary>

- **[OptiScaler](https://github.com/optiscaler/OptiScaler)**, criado por [cdozdil](https://github.com/cdozdil), e
  seus contribuidores. GPL-3.0.
- **[OptiScaler_DLSSNR do Dagherbou](https://github.com/Dagherbou/OptiScaler_DLSSNR)**, o fork DLSS-NR do qual este
  módulo partiu.
- **[RenoDX](https://github.com/clshortfuse/renodx)** (clshortfuse): a composição de cor. clshortfuse também fez a
  build 310.8.2.0 do modelo com patch.
- **[NVIDIA RTX Remix](https://github.com/NVIDIAGameWorks/dxvk-remix)**: a etapa de recuperação de realces.
- **[optimizer-fps-dlss5](https://github.com/BeliyG3/optimizer-fps-dlss5)** (BeliyG3, MIT): o mapeamento da
  compressão periférica e o transporte do resultado na cadência do modelo.
- **[DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder)** (jlrouzies-fr, MIT): o gate do estabilizador de
  saída e as correções dos guias em escala reduzida.
- **[dlss5-bridge](https://github.com/NIGos/dlss5-bridge)** (NIGos, MIT): a rota da feature 18 no carregador do NGX.
- **[OptiScaler-DLSSNR-PreSR-Multipass](https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass)** (wilsjo2,
  GPL-3.0): o carregador direto do modelo, a ampliação com DLSS e a integração da compressão periférica.
- **[OptiScaler-F5-DLSSNR-Multipass](https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass)** (janblade,
  GPL-3.0): "Medir detalhe", escopos por thread, as ideias de cadência do modelo e de ViT-skip, o lock compartilhado do
  menu D3D12, o clamping entre passes / `PassFeedback` e a passagem com a mesma idade temporal (PRs #7, #18, #41, #55,
  #61), e a limpeza dos hooks de DLSS-G de um jogo quando o OptiScaler cria a swapchain de FG (PR #347).
- **[OptiScaler_DLSSNR do kkyleeb21](https://github.com/kkyleeb21/OptiScaler_DLSSNR)** (kkyleeb21, GPL-3.0): as
  proteções de pausa sem FG, a descoberta do caminho do DLSS na Unreal Engine e a remoção do jitter dos vetores de
  movimento depois do upscale (`D18`, adaptado).
- **ShyVortex** (via o OptiScaler do hhkbble): a correção da reentrada no present ao dar alt-tab.
  **[HelixSR-Scaler](https://github.com/lonewolf0622/HelixSR-Scaler)** (lonewolf0622, GPL-3.0): correções no tempo de
  vida dos objetos de FG. **ShyVortex**, a partir do trabalho de **wilsjo2**: a proteção contra presents externos no
  XeFG e a verificação de identidade COM.
- **[OptiScaler_DLSSNR do scottmudge](https://github.com/scottmudge/OptiScaler_DLSSNR)**: o hook de present e o reuso
  de descritores, reescritos aqui.
- **[Skynizz](https://github.com/Skynizz/optiscaler-dlss5)**, **hhkbble** e **sqmq13**: o latch de exposição, a
  transferência residual e as correções de valores com sinal, adaptados.
- **[KleberMotta](https://github.com/KleberMotta/OptiScaler-DLSS5-MFG-RTX40)**,
  [ImDreamt](https://github.com/ImDreamt/MFGAdaUnlock-RenoDx),
  [mavismmg](https://github.com/mavismmg/MFGAdaUnlock-RenoDx) e
  [dashdogy](https://github.com/dashdogy/RTX40MFG-Unlock): a regra do snippet do DLSS-G.
- **[AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** (partes MIT): o fluxo óptico
  por trás de `SynthMotion`.
- **[dxvk-nvapi](https://github.com/jp7677/dxvk-nvapi)** (jp7677): os headers do NVIDIA Optical Flow (MIT).
- **[lsfg-vk](https://github.com/PancakeTAS/lsfg-vk)** (PancakeTAS): a estrutura de passes do LSFG 3.1 que o estudo
  do LSFG segue, a partir de `v1.0.0` (MIT) e `8b0da266` (GPL-3.0-or-later). Nem o aplicativo nem os pacotes para
  jogos incluem shaders do Lossless Scaling: o aplicativo pode preparar uma cópia local licenciada ou, com
  confirmação, baixar um pacote LSFG separado, sujeito aos termos do Lossless Scaling.
- **y4my4my4m**, **RizziU** e **jackra1n**: correções de Linux/Proton dos pull requests deles no OptiScaler
  ([#1138](https://github.com/optiscaler/OptiScaler/pull/1138),
  [#1131](https://github.com/optiscaler/OptiScaler/pull/1131),
  [#1163](https://github.com/optiscaler/OptiScaler/pull/1163)).

</details>

## Licença

GPL-3.0, herdada do OptiScaler: veja [`LICENSE`](LICENSE). As partes de terceiros mantêm as próprias licenças,
listadas em [`Licenses/`](Licenses/). `Licenses/RenoDX_ATTRIBUTION.txt` precisa acompanhar qualquer build que você
distribuir.

DLSS, NVIDIA e RTX são marcas comerciais da NVIDIA Corporation. O Retoque é um projeto independente, sem afiliação
com a NVIDIA e sem endosso nem suporte dela. Os demais nomes pertencem aos seus donos.


<div align="center">
<img src="docs/images/retoque-footer.svg" width="100%" alt="">
</div>
