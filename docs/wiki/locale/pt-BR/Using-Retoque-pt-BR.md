# Como usar o Retoque

No `OptiScaler.ini`, altere as chaves existentes no próprio lugar. Não acrescente uma segunda cópia de uma chave: o
parser fica com a última.

```ini
[DlssNr]
Enabled=true
; Optional: F7 toggles NR. No key is bound by default.
ToggleKey=0x76
```

> [!TIP]
> * **`Home`** abre o menu com o ini da versão (`[Menu] ShortcutKey=0x24`); um ini preservado mantém
>   a tecla dele, e o padrão do repositório é **Insert**. A aba Neural Rendering do menu tem as opções
>   abaixo, as visualizações de comparação e a linha de tempo de GPU.
> * Com `[Log] LogToFile=true`, o `OptiScaler.log` ao lado do jogo diz que rota o passe seguiu e
>   por quê. Quando o modelo emite mensagens, elas aparecem como linhas `DLSS-NR model:`.
> * Outros padrões do menu: **Page Up** liga e desliga o overlay de FPS, **Page Down** alterna o layout dele e **End**
>   liga e desliga a geração de quadros, não o NR.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-simple.png" alt="O painel de Renderização neural do menu dentro do jogo na visualização simples: Ativar renderização neural marcado, a linha de status 'Em execução.', um preset de Visual, um controle deslizante de Força dos detalhes e um grupo Comparar com Aplicar o modelo, Congelar quadro, um modo de comparação e 'Capturar original e processado'." width="48%">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-advisor.png" alt="O mesmo painel com todos os ajustes à mostra e o assistente de custo do NR concluído: um FPS base desejado, uma tabela de opções de escala e cadência com os tempos de GPU mediano, médio e mais lento e a fatia do quadro que cabe ao NR, a opção medida e um botão 'Aplicar opção medida'." width="36%">
</div>

O painel de Neural Rendering do menu: a visualização simples à esquerda e, à direita, o assistente de custo
experimental (D3D12). Ele testa combinações de escala e cadência numa ordem de preferência fixa e sugere a primeira
que atinge as metas de tempo do quadro base dele, se alguma atingir: não a de menor tempo de GPU. Você decide se
aplica; ele só foi testado com fixtures no host. As duas imagens são o painel de produção desenhado pelo
[`tools/menu-preview`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/menu-preview/README.md)
com valores inventados e sem jogo, como diz o cabeçalho delas.

A tabela cobre uma seleção de chaves `[DlssNr]` e os valores `auto` delas antes de os perfis de jogo serem aplicados.
Uma seleção de ajustes é explicada em [`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md); o `OptiScaler.ini` comentado lista as chaves
distribuídas e os valores padrão.

| Chave | `auto` significa | O que faz |
|---|---|---|
| `Enabled` | false | Liga o módulo. |
| `ToggleKey` | nenhuma tecla | Atalho que liga e desliga o passe. |
| `HookMethod` | 1 (D3D12) | Onde o passe roda: 0 escolhe a rota, 1 depois do upscaler, 2 na apresentação. O Vulkan nativo usa `VulkanPresentHost` para a apresentação. |
| `TransferStrength` | 1.0 | O quanto o quadro se aproxima da imagem do modelo; 0 devolve exatamente o quadro do jogo. |
| `WorkingScale` | 1.0 na RTX 40+, 0.5 nas RTX 20/30 | A fração do quadro em que o modelo trabalha. |
| `WhitePointSource` | 1 | De onde vem o ponto branco: 0 branco de papel, 1 a exposição do jogo, 2 uma varredura de exposição. |
| `ModelLoader` | forwarder | `forwarder`, ou `direct` (o OptiScaler chama o modelo ele mesmo). |
| `HighlightRecovery` | false | Mantém os realces fortes mais próximos do quadro do jogo (vem do RTX Remix). |
| `Cadence` | 1 | Só no D3D12: roda o modelo em um quadro a cada N e leva o resultado dele aos quadros intermediários (1 é todo quadro). Precisa da profundidade e do movimento do jogo e normalmente pausa durante a geração de quadros. |
| `StabilizerStrength` | 0 | Só no D3D12: mantém estáveis os pixels parados (0 é desligado). |
| `GpuTiming` | false | Só no D3D12: tempo de GPU do passe, confirmado por fence. |
| `Compare` | 0 | 1 lado a lado, 2 divisão deslizante (0 é desligado). |
