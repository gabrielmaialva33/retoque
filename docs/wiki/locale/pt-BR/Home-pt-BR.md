<div align="center">
<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering para jogos de PC.">
</div>

[English](Home) · **Português (Brasil)** · [Español](Home-es) · [简体中文](Home-zh-CN)

O **Retoque** roda o modelo DLSS 5 Neural Rendering da NVIDIA sobre a imagem de um jogo, em jogos que nunca vieram
com ele, no Linux (Proton) e no Windows. Ele é um fork do [OptiScaler](https://github.com/optiscaler/OptiScaler): uma
DLL proxy entre o jogo e a API gráfica, sem nenhum patch no jogo. O [README](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/README.pt-BR.md)
é a versão curta; estas páginas são os guias.

> [!IMPORTANT]
> **Nem o aplicativo nem os pacotes para jogos incluem `nvngx_dlssnr.dll`.** Importe o seu próprio modelo ou confirme
> um download separado da comunidade quando o aplicativo de desktop oferecer um. O Retoque usa um recurso não
> documentado do NGX e não tem suporte da NVIDIA. Não use em jogos online.

| Página | O que ela responde |
|:--|:--|
| [Instalação](Installation-pt-BR) | Requisitos, o aplicativo, os instaladores por script, a instalação manual, o Proton, o modelo |
| [Como usar o Retoque](Using-Retoque-pt-BR) | O menu dentro do jogo, os atalhos e as chaves `[DlssNr]` |
| [Como funciona](How-it-works-pt-BR) | Onde o passe roda, que rota um jogo segue, o que acontece dentro do passe |
| [Status](Status-pt-BR) | O que é coberto por API, e os jogos em que foi medido |
| [Problemas conhecidos](Known-issues-pt-BR) | Problemas com causa conhecida, e o que fazer |
| [O aplicativo de desktop](The-desktop-app-pt-BR) | Um tour pela biblioteca do aplicativo e pela página de um jogo |
| [Compilação e testes](Building-and-tests-pt-BR) | Como compilar a DLL, as camadas de teste e a estrutura do repositório |

As notas de design, os registros de evidências e as notas de versão continuam no
[`docs/`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) do repositório; uma
seleção de ajustes é explicada em
[`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md).
