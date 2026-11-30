# Auditoria — "Cinco gargalos do aspecto artificial/CG" (v4.2.0)

Este é o terceiro documento de arquitetura enviado. Ele aponta cinco causas do aspecto "CG" e traz shaders e
módulos C++. Como nos anteriores, **o código não foi copiado**. Ele parte do vale de 480 m (o mundo do Girassol é
continental) e repete os erros já registrados: `InstanceBuffer` com milhares de instâncias,
`ColorGrading::Builder().shadows()/.highlights()` inexistentes, parâmetros de materiais que não existem, `sampler2d`
como tipo GLSL e `material.normal` escrito depois de `prepareMaterial()`. Além disso, `taa.feedback = 0.88` faz o
contrário do pretendido: no Filament o *feedback* é o peso do quadro novo, então 0,88 equivale a quase nenhum TAA.

| Gargalo do documento | Situação antes | O que foi feito na v4.2.0 | Teste |
|---|---|---|---|
| 1. Árvores em cones; copa iluminada como cartões planos | Árvores já eram botânicas (Murray, raminhos recortados), sem cones | **Normais esféricas da copa**: a normal de cada raminho mistura 75% da normal do elipsoide envolvente da copa (gradiente exato). Oclusão interna no miolo (0,45 → 1 na borda) | `botanica_normais_esfericas_da_copa_e_oclusao_interna` (cos médio 0,84–0,88) |
| 2. Mistura linear no solo | `mix` entre grama, solo, rocha, neve e umidade | **Height-blend** (`hbw`) com as alturas das camadas: a rocha aflora nas saliências, a umidade capilar e a lama enchem primeiro as frestas, e a neve assenta nas concavidades. As poças usam a altura do cascalho | cena `lago`, `cordilheira` |
| 3. Água "plástico" | Já tinha IOR 1,333, Beer–Lambert, refração em espaço de tela, Gerstner e SSR nos perfis de 8/12 GB | **Brilho subsuperficial** verde-azulado nas cristas finas ao olhar contra o sol (altura da onda passada do vértice), **espuma celular** (rendas F2−F1 + bolhas F1) e **cáusticas** Worley animadas no leito de 0–4 m, proporcionais ao sol direto | cenas `baia`, `lago_cima` |
| 4. Value noise borrado | Rocha com fBm + Voronoi F1 suave | `tileWorley` (F1/F2 periódico) no gerador: **fissuras nítidas** (F2−F1) em duas escalas na rocha. **Seixos celulares** no shader do terreno (cúpula, cor por seixo, ~35% de células só com areia, tamanhos variados, normal analítica) | `proctex_worley_celular_fraturas_nitidas` |
| 5. Sem sombras de contato nem TAA | Sombras de contato só no perfil de 12 GB, FXAA | **TAA** nos perfis de 8/12 GB (feedback 0,12, FXAA desligado com ele) e **sombras de contato** também no de 8 GB | `test_sky` (perfis) |

## Defeitos encontrados na própria renderização

- **Reflexo do sol saturando o fp16.** Com rugosidade 0,035 na água, o pico especular passava de 65.504 e virava Inf.
  O filtro do bloom transforma Inf em NaN e espalha pela tela: a baía saía toda branca. A rugosidade mínima da água
  passou para 0,06, o que equivale a micro-ondulação abaixo do pixel. A saída da água também descarta NaN.
- **Duas texturas extras deixavam o quadro branco.** Criar duas texturas a mais (seixos em 256²) bastava para a
  sequência prado → baía sair branca, no Vulkan por software. Foi isolado por bisseção arquivo a arquivo. A causa
  exata no driver não foi encontrada. A solução foi gerar os seixos no shader: sem memória extra, mesmo resultado,
  e o defeito some.
