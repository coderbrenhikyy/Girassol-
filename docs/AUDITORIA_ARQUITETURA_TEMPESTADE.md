# Auditoria — "Arquitetura unificada: domo de tempestade, triplanar, texturas procedurais, erosão, bioma instanciado"

Este documento registra a revisão do segundo documento de arquitetura enviado. Ele propunha um vale de 480 m × 480 m
com lago, tornado, céu de tempestade e vegetação instanciada.

O código dele **não foi copiado**. O mundo do Girassol já é continental: 1.600 km × 1.600 km, coordenadas relativas
à câmera, CDLOD com 16 níveis e meteorologia física. Além disso, várias partes do código não compilam ou derrubam o
Filament 1.81 em tempo de execução. As **ideias** que faltavam foram reimplementadas dentro da arquitetura existente,
com testes.

## 1. Erros encontrados no código do documento

| Arquivo do documento | Problema | Efeito |
|---|---|---|
| `girassol_terrain.mat` | `sampler2d` usado como tipo de parâmetro de função GLSL (o tipo é `sampler2D`) | `matc` falha |
| `girassol_terrain.mat` | `material.normal` é escrito **depois** de `prepareMaterial()` | a normal de detalhe é ignorada pelo Filament |
| `girassol_terrain.mat` | altitude tirada de `getWorldPosition().y` | com renderização relativa à câmera (RTE), a "altura" é relativa à câmera; neve e margem mudam quando a câmera sobe |
| `girassol_terrain.mat` | ruído `fract(sin(x)·43758)` em `mediump` | faixas/padrões em GPUs Mali/Adreno |
| `girassol_sky_storm.mat` | domo de 650 m de raio | no mundo real (horizonte de centenas de km, montanha de 3.776 m) o domo corta o relevo e as nuvens |
| `girassol_water.mat` (trecho) | `waterNormalA`, `terrainHeightMap`, `shallowColor` e outros parâmetros não existem em nenhum material entregue | `setParameter` de parâmetro inexistente interrompe o Filament |
| `GirassolProceduralTextures.cpp` | `levels(0xFF)` + `generateMipmaps()` sem `Usage::GEN_MIPMAPPABLE` | *panic* do Filament (reproduzido aqui em versões anteriores) |
| `GirassolTerrainMeshBuilder.cpp` | erosão por gotas com alturas normalizadas [0,1] e "gravidade = 4"; erosão pontual sem pincel | a capacidade não tem unidade física; abre poços de um vértice |
| `GirassolBiomeScatterer.cpp` | `InstanceBuffer::Builder(n)` com até 12.000 transformações | o Filament limita o `InstanceBuffer` a 64 instâncias automáticas: *assert* |
| `GirassolBiomeScatterer.cpp` | copa de conífera feita de cones empilhados | primitiva geométrica de copa, proibida pela especificação continental (sem copas esféricas/ovais) |
| `GirassolWorldEngine.cpp` | `ColorGrading::Builder().shadows(...)` e `.highlights(...)` | não existem na API (é `shadowsMidtonesHighlights`): erro de compilação |
| `GirassolWorldEngine.cpp` | parâmetros `leafAlbedo`, `subsurfaceTint`, `windStrength`, `vortexNoise`, `dustColor`, `cloudColor` de materiais não fornecidos | interrupção em `setParameter` |
| `GirassolWorldEngine.cpp` | tornado com trajetória senoidal e relâmpago periódico (`fmod(t·3,7; 9)`) | desconectados da física: nenhum dos dois vem da meteorologia |
| `girassol_world_jni.cpp` | pacote `com.girassol.biosphere.FilamentWorldBridge` | a classe não existe no app; `GetByteArrayElements` sem checar nulo; `jint` convertido em enum sem validar |
| `CMakeLists.txt` | `-ffast-math` | quebra os testes de NaN (`waterSurface` devolve NaN em terra) e a matemática determinística entre ARM e x86 |
| `CMakeLists.txt` | `filament`, `backend`, … ligados por nome sem diretório nem alvo importado | não liga |
| comando `matc` | `-O` | não é uma opção do `matc` 1.81 (as opções são `-S`/`-Os` e `-g`/`-O0`) |

## 2. O que foi integrado (reimplementado)

| Ideia do documento | Onde está agora | Teste |
|---|---|---|
| Triplanar nos penhascos | `girassol_ultra_pbr_pom.mat`: acima de ~32°, projeção triplanar com pesos `|n|⁴` da normal geométrica. O eixo vertical é a **altitude absoluta** (posição RTE + `camAlt`), módulo 512 m, sem emendas | cena `cordilheira` |
| Margem molhada e poças | Mesmo material. A faixa molhada acima da linha d'água de mar e lagos (`CUSTOM0.w` = altura sobre a água, calculada no C++) tem espraiamento animado. Poças planas e espelhadas (rugosidade 0,03, normal achatada) se formam em chão plano sob chuva e na margem, com anéis de gotas | cena `lago` |
| Rochas de margem | `bot::generateBoulder`: icosaedro cortado por 7 planos de fratura (faces planas e arestas vivas, não um elipsoide), base enterrada, eixos de Zingg, malha fechada. Instanciadas sem `InstanceBuffer` (tabela RGBA32F + `getInstanceIndex()`) nas margens, no tálus e nos campos de lava, com triplanar, musgo no topo e escurecimento quando molhadas | `rochas_facetadas_por_fratura_malha_fechada_e_nao_elipsoidal` |
| Erosão hidráulica por gotas | `phys::LocalPhysics::dropletErosion`, em metros e m³: gota com inércia, capacidade ∝ declive × velocidade × água, pincel radial e limite de corte pelo desnível à frente (sem poços). A massa se conserva com borda fechada. Também roda no motor durante chuva forte | `fisica_local_erosao_por_gotas_cava_ravinas_e_conserva_massa` |
| Mesociclone girando acima do tornado | `girassol_volumetric_cloud_tornado.mat`: a base da supercélula gira com ω = V/r (V ≈ 30 m/s) num mapa de fluxo de duas fases, sem acumular cisalhamento, e com a torre de cobertura no mesociclone | cena `tornado` |
| Relâmpagos | `meso::lightningAt`: processo de Poisson por tempestade **real** (taxas de Price & Rind 1992, continental e marinha), com 1 a 4 descargas de retorno de 40–80 ms (decaimento de 35 ms). A posição fica no flanco da supercélula ou na parede e nas bandas do furacão. O resultado ilumina a nuvem por dentro (forte à noite, discreto de dia), desenha o canal nuvem-solo ramificado como geometria emissiva (`girassol_lightning.mat`), acende uma luz pontual na nuvem e reforça o IBL à noite. O reforço reflete na água e nas poças. A taxa aparece no app (relâmpagos/min) | `meso_relampagos_poisson_price_rind_descargas_e_posicao` e cena `relampago` |

## 3. O que não foi integrado, e por quê

- **Vale de 480 m, malha única de 448² e domo de 650 m.** O mundo é continental. Trocar o mundo pelo vale seria regredir.
- **Cones de folhagem.** As árvores continuam botânicas: Lei de Murray e raminhos recortados.
- **`InstanceBuffer` com milhares de instâncias.** O limite do Filament torna isso impossível. A técnica usada continua
  sendo a tabela de instâncias em textura.
- **`setStormIntensity` manual.** A intensidade das tempestades vem da meteorologia de mesoescala (CAPE, helicidade,
  temperatura do mar). Um controle manual tiraria a ligação entre céu, vento, chuva, relâmpagos e terreno.
- **Texturas procedurais de grama, margem e água.** O terreno já sintetiza rocha e casca (`proctex`), e a grama é geometria
  instanciada. A água usa ondas de Gerstner com Beer–Lambert em vez de mapas de normal com repetição.

## 4. Defeitos antigos do próprio Girassol, revelados por esta integração

| Defeito | Como apareceu | Correção |
|---|---|---|
| Lagos recortados como cilindros: paredão vertical de 45–73 m entre a água e o terreno | Nenhuma faixa de margem nem rocha de margem aparecia, e a câmera do "lago" ficava 70 m acima da água, dentro das copas | Margem natural escavada: praia de 3° com 40–120 m e barranco de ~12° até o relevo, mais um piso de contenção. Teste: sem paredão (< 20°) nos primeiros 250 m e praia a menos de 2 m acima da água |
| Cordilheira suave: declive máximo de ~13° acima de 1.500 m | O teste "paredões > 38°" só passava por causa dos paredões falsos dos lagos | Relevo alpino com cristas de 7 km e 1,8 km e estratos irregulares (degraus de 70 m deformados por ruído, só em parte das encostas). Agora ~40% da área acima de 1.500 m passa de 20°, e há paredões de 50–64°. A área continua em 377.954 km² |
| Segunda luz direcional para o clarão (código desta mesma integração) | Suspeita inicial para o chão branco; não era a causa | O Filament admite uma única luz direcional (a do sol). O clarão virou luz pontual na nuvem |
| SSR junto com resolução dinâmica (perfis de 8 e 12 GB) | Depois de alguns quadros lentos a escala caía de 1,0 para 0,8. O SSR passava a reprojetar o histórico do quadro anterior com a escala errada: o chão molhado refletia outras partes da tela e, com o bloom, saturava em branco. Isolado com o perfil de 4 GB (sem SSR), desligando a resolução dinâmica, desligando o SSR e registrando a escala real quadro a quadro | O backend nunca combina os dois. Sem aquecimento, os perfis de 8 e 12 GB usam SSR em resolução cheia; aquecido, o SSR desliga e a resolução dinâmica do perfil assume. Teste em `test_sky` |
| `applyPlan` (plano do modo ilha) sobrescrevia as opções da View do mundo continental | Achado durante a mesma investigação: AO de 0,35 m e sombras da ilha | Uma troca de plano força a reaplicação do perfil continental no quadro seguinte |
| Canal do raio desenhado dentro da caixa de nuvens | A névoa do Filament é aplicada na profundidade da caixa (60 km) e apagava o canal, que está a 2,5–9 km. A verificação automática passava por engano, contando uma coluna de céu claro | O canal virou geometria própria (`girassol_lightning.mat`: fita aditiva em ziguezague por deslocamento de ponto médio, com um ramo, sempre voltada para a câmera), com névoa e profundidade corretas. A verificação agora segue uma linha fina mais clara que os vizinhos |
| `smoothstep` com bordas iguais no canal antigo | Divisão por zero → NaN quando o solo fica perto da base da nuvem | O canal antigo foi removido. As nuvens limitam a saída e descartam NaN; o terreno usa a normal geométrica com proteção contra triângulos degenerados |
| Câmera do lago dentro de um tronco | Cena `lago` | Clareira de 6 m em volta da câmera ao posicionar árvores; nenhuma árvore na praia ou no barranco baixo dos lagos |
