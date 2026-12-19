# Status

O que o Retoque cobre, pela API com que o jogo renderiza. "Medido" quer dizer que rodou nos jogos listados mais
abaixo; todo o resto diz o que é. [Capacidades e evidências](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/capabilities.md) tem o registro por trás de
cada linha.

| O jogo renderiza com | Tem upscaler (entradas DLSS, FSR ou XeSS) | Onde o passe roda | Situação |
|---|---|---|---|
| Direct3D 12 | sim | na saída do upscaler (`HookMethod=1`, o padrão) | Medido, com ray reconstruction e DLSS-G |
| Direct3D 12 | não | na apresentação (`HookMethod=2`) | Medido; ali não há profundidade nem movimento do jogo |
| Direct3D 11 | sim | pela ponte de D3D11 para D3D12 (um upscaler "w/Dx12") | Medido |
| Direct3D 11 | sim, mantendo o DLSS nativo | na saída do DLSS nativo (`Dx11SceneStage`) | Experimental, desligado por padrão |
| Direct3D 11 | não | na swapchain da própria ponte (`HookMethod=2`) | Medido em Divinity e The Witcher 3 (DX11) |
| Direct3D 11 | guias do DLSS nativo | ponte na apresentação (`HookMethod=2`) | Medido em Sons Of The Forest |
| Vulkan | sim | na saída do upscaler | Medido |
| Vulkan | não | na apresentação (`VulkanPresentHost`) | Experimental, desligado por padrão |
| Direct3D 9, Direct3D 10, OpenGL | | sem rota própria; no Proton, o DXVK transforma Direct3D 9 a 11 em Vulkan, que é o caso para o qual o host de apresentação Vulkan experimental foi pensado | Não coberto no Windows; não medido no Proton |
| Qualquer API, jogo de 32 bits | | | Não coberto: o aplicativo se recusa a instalar num jogo de 32 bits |
| Qualquer janela, sem hook no jogo | | um programa de captura separado (só no Windows) | Experimental; compilado, ainda não rodado no Windows |

Duas coisas dependem da rota. Passes sequenciais (`Passes`, até 10) rodam no Direct3D 12; o Vulkan nativo
roda um. O assistente de custo do menu cobre as rotas Direct3D 12 e a ponte D3D11, não o Vulkan nativo.

Exemplos por jogo e rota (Linux, Proton, RTX 4090). São observações em builds anteriores, não garantias de
compatibilidade com a versão mais recente. Veja as [execuções datadas em jogos](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/games.md) para detalhes de build,
plataforma e GPU.

| Jogo | Rota |
|---|---|
| Crimson Desert | depois do upscaler (D3D12), com DLSS-G |
| Cyberpunk 2077 | depois do upscaler (D3D12), com ray reconstruction e DLSS-G |
| Divinity: Original Sin 2 | ponte D3D11 na apresentação (sem upscaler), com geração de quadros sintetizada |
| The Witcher 3 (DirectX 11) | ponte D3D11 na apresentação (sem upscaler) |
| Sons Of The Forest | ponte D3D11 na apresentação, com os guias do DLSS nativo do jogo |
| DOOM Eternal | Vulkan, mais o overlay do menu |
| Hellraiser: Revival | perfil de apresentação D3D12 (`HookMethod=2`, `ZeroGuideReset=true`); cobertura de vídeos não confirmada |
| PCSX2 | passe de apresentação D3D12 |

[Perfis de jogo](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/game-profiles.md) embutidos definem os padrões de inicialização de alguns
jogos quando o NR está ligado, registrados no log como `DLSS-NR game profile:`. Ajustes explícitos têm prioridade. As builds também rodam no Windows nativo com uma
RTX 3060.

> [!NOTE]
> O Proton não é um validador de D3D12: ele aceita algumas chamadas que o Windows rejeita. Relatos no Windows
> são especialmente bem-vindos.
