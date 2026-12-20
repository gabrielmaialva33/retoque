# Instalação

## Requisitos

- Uma **GPU NVIDIA RTX**. O custo depende muito da arquitetura: `WorkingScale=auto` roda o modelo
  em escala cheia na RTX 40 e posteriores, e em meia escala nas RTX 20 e 30.
- **`nvngx_dlssnr.dll`**, o modelo de Neural Rendering. Nem o aplicativo nem os pacotes para jogos o incluem: importe
  o seu próprio ou confirme um download separado da comunidade quando o aplicativo de desktop oferecer um. O
  **310.9.16** original da NVIDIA exige Blackwell; RTX 20/30/40 precisam de uma build compatível, e o **Preset 2**
  seleciona os pesos de outubro (veja as
  [notas sobre o modelo](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md)). O antigo 310.8.2.0 é um patch da comunidade sobre o
  310.8.0.0, que dá falha.
- No aplicativo, **Componentes → Seus modelos**: importe o arquivo, escolha **Usar neste jogo…** e confirme a mudança
  de ajustes. O aplicativo guarda o arquivo na pasta de dados dele e define `[DlssNr] ModelFile` para a próxima
  inicialização. Com `ModelFile=auto`, você pode, em vez disso, colocar `nvngx_dlssnr.dll` ao lado do executável do
  jogo ou do proxy. A verificação de compatibilidade não prova que o jogo carregou o modelo.
- **`nvngx.dll_dlssnr.dll`**, o encaminhador (forwarder), feito por este projeto.
- Um jogo de Windows de 64 bits, no Windows ou no Linux com Proton, e um driver NVIDIA recente. As execuções no Linux
  estão documentadas nos drivers 615.78 e 620.73.04; nenhuma versão mínima de driver foi estabelecida.
- O aplicativo para Linux v0.3.6 exige glibc 2.43 ou mais recente. Em distribuições mais antigas,
  [compile o aplicativo a partir do código-fonte](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md#build-and-run).

Faça backup da pasta do jogo antes de instalar e guarde as DLLs originais que você substituir.

## Com o aplicativo de desktop

Baixe o aplicativo da [versão mais recente](https://github.com/gabrielmaialva33/retoque/releases/latest): `Retoque-Setup-<version>.exe` no Windows (instala para o seu usuário, sem direitos de administrador; o SmartScreen pode pedir **Mais informações → Executar assim mesmo** porque o instalador não é assinado), ou `retoque-app-<version>-linux-x64.tar.gz` no Linux (extraia e execute `retoque-app`). 

1. Feche o jogo. O instalador do Windows já traz os arquivos de jogo do Retoque. No Linux, se os arquivos estiverem
   faltando, clique em **Arquivos do Retoque** na parte de baixo da janela, escolha **Baixar versão…** e confirme, ou
   selecione uma pasta local.
2. Selecione o jogo e clique em **Instalar e otimizar…**. Se for oferecido, revise à parte o download opcional do
   modelo da comunidade. Confira se o Neural Rendering está ligado no plano de instalação e confirme.
3. Se ainda precisar de um modelo, veja [Requisitos](#requisitos). No Proton, siga as instruções do launcher em
   **Visão geral**. Inicie o jogo e aperte **Home** com o INI da versão, ou a sua tecla de menu de antes se você manteve
   o seu INI.

O aplicativo e os instaladores por script registram as mudanças em `.retoque/receipt.txt` e guardam backups em
`.retoque/backup/`; a desinstalação preserva edições feitas depois. Veja [O aplicativo de desktop](The-desktop-app-pt-BR).

## Com os instaladores por script

<details open>
<summary><b>Linux (Proton)</b></summary>

1. Extraia o zip da versão numa pasta separada, feche o jogo e execute `bash install-linux.sh` ali.
2. Informe a pasta do executável do jogo e o nome do proxy. Aceite a pergunta sobre o NR para definir
   `[DlssNr] Enabled=true`. As chaves existentes são substituídas no lugar; um ini do usuário preservado ganha um
   backup para a desinstalação.
3. Coloque o seu próprio `nvngx_dlssnr.dll` ao lado do jogo. O instalador copia o `_nvngx.dll` do Wine que vem com o
   driver a partir dos locais padrão da NVIDIA; `--no-nvngx` desativa isso. Se ele estiver faltando, o instalador avisa.
   Rode o instalador de novo depois de atualizar o driver para renovar uma cópia que ele tenha instalado antes.
4. Para `dxgi.dll`, use as opções de inicialização da Steam `WINEDLLOVERRIDES="dxgi=n,b" %command%`.

Instalação pela linha de comando: `bash install-linux.sh --enable-nr "/path/to/game/bin64" dxgi.dll`.
Veja uma prévia com `--dry-run`; desfaça com `bash install-linux.sh --uninstall "/path/to/game/bin64"`.
O instalador recusa jogos em execução, arquivos desconhecidos em conflito e um segundo proxy do OptiScaler. Use
`--keep-reshade` para manter o ReShade, ou `--replace-foreign` só depois de conferir o conflito apontado.
Os arquivos substituídos ficam registrados em `.retoque/backup/`; a desinstalação os restaura e não mexe nas edições
que o usuário fez depois.

</details>

<details>
<summary><b>Windows</b></summary>

A partir de um zip da versão:

1. Extraia o zip em qualquer lugar, feche o jogo e dê dois cliques em `install-windows.cmd`. Informe a pasta que
   contém o executável do jogo (arraste-a para a janela) e escolha Install, Uninstall ou uma simulação (dry run).
   - Ele instala `OptiScaler.dll` como `dxgi.dll` (ou o nome que você informar), o encaminhador e a pasta
     `OptiScaler\`, e `OptiScaler.ini` só se o jogo ainda não tiver um.
   - Ele se recusa a continuar enquanto o jogo está rodando, quando um arquivo no caminho não é do OptiScaler
     (ReShade, outro mod) e quando outro nome de proxy na pasta já contém o OptiScaler. A mensagem cita a opção de
     linha de comando que contorna cada caso (`-KeepReShade`, `-ReplaceForeign`, `-AllowSecondProxy`).
   - Tudo o que ele substitui vai para `.retoque\backup\` na pasta do jogo, e o Uninstall põe de volta.
   - Ele nunca distribui, copia nem remove `nvngx_dlssnr.dll`; coloque o seu ao lado do executável do jogo.
2. Responda **yes** a **Turn Neural Rendering on?** (ligar o Neural Rendering?), ou passe `-EnableNR` na linha de
   comando. A linha `[DlssNr] Enabled` existente é substituída no lugar; a desinstalação restaura um ini preservado
   que o instalador editou.

Ou à mão:

1. Copie `OptiScaler.dll`, `OptiScaler.ini`, `nvngx.dll_dlssnr.dll` e o seu `nvngx_dlssnr.dll` para o lado
   do executável do jogo.
2. Renomeie `OptiScaler.dll` para um nome de proxy, como `dxgi.dll` ou `winmm.dll`. Para usar o `setup_windows.bat`
   no lugar disso, copie-o antes do ZIP de scripts para a mesma pasta.
3. Ligue o módulo no `OptiScaler.ini` (veja [Como usar o Retoque](Using-Retoque-pt-BR)). Uma instalação manual não tem
   registro: para desfazê-la, restaure os seus próprios backups.

</details>

> [!CAUTION]
> Mantenha **um** nome de proxy por pasta de jogo; veja [Problemas conhecidos](Known-issues-pt-BR).

## Referência rápida

Baixe um **zip do Retoque** com versão em [Releases](https://github.com/gabrielmaialva33/retoque/releases)
e extraia o arquivo inteiro numa pasta separada. Feche o jogo.

1. **Windows:** execute `install-windows.cmd`. **Linux / Proton:** abra um terminal na pasta extraída e
   execute `bash install-linux.sh` (a extração do zip pode perder as permissões de execução).
2. Informe a pasta que contém o executável do jogo, escolha um proxy (`dxgi.dll` por padrão) e responda
   **yes** a **Turn Neural Rendering on?** O instalador preserva os seus ajustes e registra como desinstalar.
3. Coloque o seu próprio **`nvngx_dlssnr.dll`** ao lado do executável do jogo. Ele não vem incluído. Com o
   **310.9.16**, o **Preset 2** seleciona os pesos de outubro; RTX 20/30/40 precisam da build compatível do modelo.
   Veja as
   [notas sobre compatibilidade do modelo e presets](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md) antes de escolher uma build.
4. No Proton, defina as opções de inicialização da Steam como `WINEDLLOVERRIDES="dxgi=n,b" %command%` (troque `dxgi`
   se você escolheu outro proxy). O instalador do Linux copia o `_nvngx.dll` do Wine que vem com o driver quando ele
   está disponível.

**Home** abre o menu com o ini da versão. Um ini preservado mantém a sua tecla de menu de antes (o padrão do
repositório é Insert). **O F7 só liga e desliga o NR se você definir `[DlssNr] ToggleKey=0x76`**; nenhuma tecla de
alternância vem definida por padrão. Se um mod já ocupa o nome de proxy, o instalador explica o conflito antes de
gravar qualquer coisa.
