# Como funciona

Como o OptiScaler, o Retoque é uma DLL que o jogo carrega com o nome de uma DLL do sistema. Ela repassa
tudo para a DLL de sistema real, menos as chamadas que lhe interessam: as chamadas ao upscaler do jogo e
os presents dele. É ali que o passe de Neural Rendering roda.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-routes.pt-BR.svg" width="100%" alt="O que o seu jogo tem e onde o Retoque roda o DLSS 5 Neural Rendering nele: depois do upscaler no D3D12 e no Vulkan, pela ponte D3D11 para D3D12, na apresentação em jogos sem upscaler, antes da geração de quadros; e o caminho padrão pelo encaminhador e pelo NVIDIA NGX até o modelo, que não vem incluído." />
</div>

> [!NOTE]
> **Por que um encaminhador?** O modelo só responde a quem chama a partir de um módulo cujo caminho contém
> `nvngx.dll`, então as chamadas dele passam por `nvngx.dll_dlssnr.dll`, uma pequena DLL feita por este
> projeto. Ela não contém nenhum código da NVIDIA. No D3D12, `[DlssNr] ModelLoader=direct` faz as mesmas
> chamadas a partir do `OptiScaler.dll`.

## Onde o passe roda

O Retoque roda o passe em um de dois posicionamentos alternativos: logo depois do upscaler, enquanto a imagem ainda é
linear e o HUD ainda não foi desenhado, ou no momento da apresentação, sobre a imagem finalizada, antes da geração de
quadros opcional.

```mermaid
flowchart LR
    game([Jogo]) --> render["Renderiza a cena"]
    render --> up["DLSS / FSR / XeSS"]
    up --> nr1{{"NR depois do upscale<br/>HookMethod=1"}}
    nr1 --> hud["Desenha o HUD"]
    hud --> fg["Geração de quadros opcional"]
    render --> finished["Termina o quadro e o HUD<br/>com ou sem upscaling"]
    finished --> nr2{{"NR na apresentação<br/>HookMethod=2"}}
    nr2 --> fg
    fg --> screen([Tela])

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class nr1,nr2 nr
```

São posicionamentos alternativos. No D3D12, `HookMethod=auto` fica em `1` (depois do upscale), o que deixa o HUD
intocado; `0` escolhe a rota automaticamente e `2` pede a apresentação, que cobre jogos sem upscaler e vê a imagem
finalizada, com o HUD. O Vulkan nativo usa `VulkanPresentHost` para a apresentação. Um `Stage=1` experimental pode
rodar o NR antes do upscaling. O carregador padrão usa o encaminhador incluído; o D3D12 também oferece
`ModelLoader=direct`.

A imagem acima responde **que rota o seu jogo segue**; o menu e o `OptiScaler.log` dizem qual ele seguiu de fato.

> [!TIP]
> Um jogo D3D11 sem upscaler roda o passe na swapchain da própria ponte com `HookMethod=2`; isso é
> decidido quando a swapchain é criada, então mudar exige reiniciar. Um jogo D3D11 que tem um
> upscaler recebe o passe quando o OptiScaler roda esse upscaler pela ponte (um dos upscalers "w/Dx12"
> no menu dele).

## Dentro do passe

O modelo nunca vê o quadro do jogo diretamente. O Retoque prepara uma entrada para ele, roda o modelo e compõe
a resposta de volta na imagem do próprio jogo, mantendo as cores e os realces do jogo.

```mermaid
flowchart LR
    frame["Quadro do jogo<br/>+ profundidade, vetores de movimento,<br/>exposição"] --> prep["Prepara a entrada<br/>ponto branco, escala de trabalho,<br/>compressão periférica"]
    prep --> model["Modelo DLSS 5 NR<br/>feature 18 do NGX"]
    model --> comp["Composição<br/>razão de luminância + matiz OkLab<br/>(design do RenoDX)"]
    frame -.->|"o quadro do jogo, preservado"| comp
    comp --> mix["Força de transferência<br/>0 = o quadro do jogo, bit a bit"]
    mix --> out["De volta ao quadro"]

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class model nr
```

Etapas opcionais, todas desligadas ou neutras por padrão:

- **Cadência do modelo** roda o modelo em um quadro a cada N e leva o resultado dele pelos vetores de movimento
  nos quadros intermediários. É uma opção de FPS; custa um pouco de estabilidade em movimento.
- **Estabilizador de saída** mantém estáveis os pixels parados, condicionado à entrada do modelo, de modo que pixels
  em movimento sempre mostram a resposta atual.
- **Recuperação de realces** (vem do RTX Remix) mantém os realces fortes mais próximos do quadro do jogo.
