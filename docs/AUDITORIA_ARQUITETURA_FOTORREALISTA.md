# Auditoria do documento "Arquitetura Fotorrealista Google Filament — Projeto Girassol"

Cada bloco de código do documento foi extraído e testado de verdade: cabeçalhos C++ compilados com
`clang++ -std=c++20` contra os cabeçalhos do Filament 1.81.0 (a versão fixada no projeto) e materiais
passados pelo `matc -p mobile -a opengl -a vulkan`.

## Resultado do teste

| Bloco | Compila? | Problema encontrado | Decisão |
|---|---|---|---|
| `GirassolAdaptiveEngine.hpp` | não (15 erros) | usa APIs que não existem no Filament (`View::VolumetricFogOptions`, `FogOptions::absorption/scattering/nu`), `math::normalize` como membro de namespace | não integrado; o projeto já tem plano gráfico por RAM/SoC/térmico (`graphics.cpp`) e controle térmico (`mbv1`) testados |
| `GirassolSkyIBL.hpp` | sim | — | não integrado: o céu do projeto (`sky.cpp`) gera skybox + irradiância por convolução e foi validado em imagem; ver testes `sky_*` |
| `GirassolProceduralTextures.hpp` | sim, mas trava em execução | `generateMipmaps` sem `Usage::GEN_MIPMAPPABLE` (PreconditionPanic = aborto nativo); casca com escala não inteira (`v*0.5`) gera emenda visível | **integrado e corrigido** em `core/src/proctex.cpp` (rocha e casca; pele, metal e pneu removidos); teste `proctex_*` |
| `GirassolBotanicalSystem.hpp` | não (12 erros) | `TextureSampler` incompleto, `math::cross/normalize` | não integrado; as árvores atuais têm normais corretas, variação e casca texturizada |
| `GirassolDynamicTerrain.hpp` | não (2 erros) | `math::normalize` | não integrado: a erosão e os deslizamentos do mundo já vêm do núcleo (`omega_strata`, `weather`) |
| `GirassolAtmospherePhysics.hpp` | sim | — | não integrado (alimenta só as nuvens volumétricas, ver abaixo) |
| `GirassolVehicleAndRigidBodyPhysics.hpp` | não (14 erros) | `setTransform` com tipo errado, `transpose` inexistente | **fora do escopo**: o mundo começa sem cidadãos nem sociedade; veículos e sulcos de pneus seriam artefatos inventados |
| `girassol_ultra_pbr_pom.mat` | não | `getInstanceIndex()` não existe nesse domínio | não integrado |
| `girassol_terrain_strata.mat` | não | erro de sintaxe na assinatura com `sampler2d` | **ideias integradas** em `terrain.mat` reescrito: projeção triplanar, normal de detalhe, poças com anéis de chuva, oclusão e rugosidade por textura |
| `girassol_volumetric_cloud_tornado.mat` | sim | raymarching 3D por pixel | não integrado: caro demais para Adreno 619/Mali de entrada; no lugar, nuvens cúmulos procedurais no céu (custo zero por quadro) |
| `girassol_dehancer_post.mat` | não | `getUV0()` indisponível; o Filament não tem gancho público para inserir material de pós-processamento na `View` | não integrado; a película já existe (`FilmLook` AGSL + `ColorGrading` fílmico) |
| `GirassolHardwareBridge.kt`, `GirassolEngineView.kt`, `girassol_jni_bridge.cpp` | — | duplicam a ponte JNI e o `SimulationHub` que já funcionam e estão testados | não integrados |

## O que mudou no app por causa do documento

- Texturas PBR procedurais (rocha 512² ou 256² conforme o aparelho, casca 256²/128²) geradas no início, com mips.
- `terrain.mat`: triplanar sem UV, rocha nas encostas, neve acima da linha de neve, solo úmido, poças com
  anéis de gotas na chuva, casca nos troncos — com 4 samplers (limite seguro no OpenGL ES 3.0).
- Céu com camada de nuvens cúmulos que acompanha a cobertura do clima e fica dourada no crepúsculo.

Tudo verificado com `tools/render_capture` (render real em Vulkan por software) e `tools/check_render.py`.
