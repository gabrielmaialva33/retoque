# O aplicativo de desktop

Um instalador e gerenciador, numa janela, para Linux e Windows. Ele encontra seus jogos (Steam, Heroic, Lutris, Epic,
GOG e pastas que você adicionar), instala, atualiza e remove o Retoque em cada um, muda os ajustes de um jogo, escolhe
o modelo NR dele e lê os logs dele. Revise as mudanças no jogo antes de aplicá-las: o aplicativo bloqueia instalações,
desinstalações e mudanças de ajustes enquanto o jogo está rodando. Ele é compilado a partir deste repositório e é
distribuído para Windows e Linux desde `retoque-v0.3.0`; para rodá-lo a partir de um checkout, use
`cd tools/app && cargo run -p retoque-app`.

As imagens são do aplicativo real (`retoque-app` 0.3.5) no Linux, em inglês, com os jogos da máquina do mantenedor.

## A biblioteca

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-library.png" width="100%" alt="A biblioteca: uma grade de capas de jogos sob 'Com Retoque 12', com uma caixa de busca e os controles 'Precisam de atenção', 'Só instalados', 'Adicionar pasta…' e 'Suas pastas'.">

O cabeçalho mostra a placa de vídeo que o aplicativo encontrou. **Precisam de atenção** mostra atualizações,
instalações incompletas ou não registradas e jogos com avisos ou erros na verificação de saúde; **Adicionar pasta…**
inclui um jogo que os launchers não conhecem.

## A página de um jogo

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-game.png" width="100%" alt="A página de Cyberpunk 2077: as ações Otimizar…, Jogar e Mais ações; blocos para a placa de vídeo, o Retoque, a Renderização neural, a geração de quadros e o DLSS; a aba Visão geral com a opção de inicialização da Steam para colar.">

Os blocos mostram o que o jogo tem: a placa de vídeo, o Retoque (atualizado ou não), o Neural Rendering e o modelo
dele, a geração de quadros e os arquivos DLSS do jogo. **Otimizar…** revisa num único plano os ajustes de que esta
placa e este jogo precisam. No Proton, a Visão geral mostra as instruções de inicialização; ela também reúne o ReShade.

**Visão geral** inclui instruções de inicialização e o ReShade. **Ajustes** explica uma seleção de opções e permite
desfazer a última alteração. **Componentes** cobre modelos NR, DLSS, sm86 e LSFG. **Antes e depois** compara pares de
capturas; **Capturar agora** grava um arquivo de pedido temporário enquanto o jogo roda. **Logs** mostra a sessão
atual e as anteriores.

## Ajustes

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-settings.png" width="100%" alt="A aba Ajustes: uma caixa de filtro, 'Somente alterados', 'Desfazer última alteração…' e a seção Renderização neural (NR) com Automático / Ligado / Desligado e o estágio do NR.">

Uma seleção de opções, agrupadas, com o que **Automático** significa em cada uma. As mudanças são salvas para a
próxima inicialização e ficam bloqueadas enquanto o jogo roda; **Desfazer última alteração…** volta um passo.

## Componentes

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-components.png" width="100%" alt="A aba Componentes: o modelo NR que este jogo usa, 310.9.16.0, vindo de Seus modelos, marcado como compatível com a placa de vídeo.">

O modelo NR do jogo, os arquivos DLSS do jogo, sm86 e LSFG. Em **Seus modelos**, importe um arquivo, escolha **Usar
neste jogo…** e confirme: o aplicativo guarda o arquivo na pasta de dados dele e define `[DlssNr] ModelFile` para a
próxima inicialização. A verificação de compatibilidade não prova que o jogo carregou o modelo. Os pacotes não
incluem shaders do Lossless Scaling: o aplicativo pode preparar uma cópia local licenciada ou, com confirmação, baixar
um pacote LSFG separado, sujeito aos termos do Lossless Scaling.

A build, as regras que o aplicativo segue e o que os testes dele não provam estão em
[`tools/app/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md).
