# Problemas conhecidos

> [!CAUTION]
> Mantenha **um proxy do OptiScaler** por pasta de jogo. Duas cópias do Retoque carregadas juntas brigavam pelos mesmos
> hooks até o jogo morrer na inicialização; agora a segunda só repassa os exports dela, e a primeira registra
> `Another OptiScaler loaded in this process and only forwards its exports` com o caminho dela. A linha de log
> `CheckWorkingMode OptiScaler working as <name>` diz qual delas está rodando.
>
> O sm86 é outro carregador, não uma segunda cópia do Retoque: deixe-o em `version.dll` ou `winmm.dll` e o Retoque em
> `dxgi.dll`. Para RT/RR, use **0.4.3-bugfix2** e `[DlssNr] ApplyAfterRR=true`; o NR pode continuar com FG 2x–4x do
> sm86. `[DLSSD] Sm86Passthrough=false` restaura o caminho antigo. Veja a [configuração do sm86](Installation-pt-BR#rt-e-reconstrução-de-raios-com-sm86).

- **Jogos D3D no Proton:** se o overlay de Vulkan entrar em conflito com o DLSS-G do Streamline no vkd3d-proton ou
  no DXVK, experimente `[Vulkan] SkipHooks=true` para usar o overlay de D3D. Não defina isso em jogos Vulkan nativos:
  eles não têm o overlay de D3D como alternativa.
- **Um prefixo sem `nvapi64.dll`** (o de Divinity é um deles) faz o NGX recusar o modelo com `FAIL_PlatformError`.
  Com o NR e os perfis de jogo ligados, o Retoque procura o `nvapi64.dll` do Proton quando o prefixo não tem um. Se
  a detecção falhar, defina `[Libraries] NvapiPath` como o `files/lib/wine/nvapi/x86_64-windows/nvapi64.dll` do Proton.
- **O passe na apresentação não tem a profundidade nem o movimento do jogo** em jogos sem upscaler, então o modelo
  pode deixar rastros (ghosting) quando a câmera se mexe. `[DlssNr] ZeroGuideReset=true` remove os rastros ao custo
  da suavização temporal; a ponte D3D11 usa os guias do DLSS nativo quando o jogo os tem.
- **Swapchains HDR10 e scRGB** são mostradas sem alteração no momento da apresentação, a menos que você ligue o
  experimental `[DlssNr] HdrPresent` (D3D12 e a ponte D3D11); os outros formatos HDR sempre ficam intocados.
- **O host de apresentação Vulkan** (`VulkanPresentHost`, para jogos Vulkan sem upscaler e jogos D3D no
  DXVK/vkd3d-proton) é um experimento: vem desligado por padrão e se desativa enquanto a geração de quadros roda.
- **DOOM Eternal no driver Linux 620.73.04 da NVIDIA** para com uma falha de GPU (Xid 13, às vezes Xid 109)
  depois de mais ou menos um minuto (RTX 4090, 2026-11-20). A falha também foi observada sem o Retoque; no 615.78 ele
  rodou.
- O **Windows** é testado em uma única RTX 3060. Relatos no Windows nativo são especialmente úteis, porque o Proton
  pode aceitar chamadas que o Windows rejeita.
