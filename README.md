## Projeto Girassol v3.1.0 — Lotes 1, 2 e 3

Simulação de mundo vivo para Android, 100 % offline-first, com núcleo em **C++20**, ponte **JNI/NDK**
blindada, persistência em **SQLite WAL**, inferência local opcional via **llama.cpp / GGUF** e interface em
**Kotlin + Jetpack Compose**, com viewport tridimensional nativo por **Google Filament** na aba Mundo.

O Mundo começa sem cidadãos, construções ou sociedade humana: há apenas o terreno natural e a mata nativa (Mata Atlântica). A população não é semeada automaticamente. Radiação, atmosfera, clima dinâmico
com 27 tipos de eventos extremos (chuva, granizo, tornado, furacão, terremoto, tsunami, tromba d'água, chuva ácida,
nevasca, incêndio, erupção, meteoro…), solo, hidrologia, mata, 21 grupos de fauna, 9 patógenos e os cidadãos
(fome, sede, curiosidade, ocas, casas, armas, remédios, caça, namoro, conversas com voz PT-BR, mudos e surdos em
LIBRAS) estão acoplados em um único passo determinístico.

O Lote 2 acrescenta obras de ocas e casas por etapas com modelo térmico RC exato, fabricação de armas e
remédios com resistência antimicrobiana, caça em seis etapas com balanço de massa, namoro com histerese,
imunidade intra-hospedeiro com farmacocinética, feridas e sintomas, percepção acessível para surdos e mudos,
timbre de voz distinto por cidadão, persistência SQLite incremental com snapshots, relógio contínuo com
serviço em primeiro plano e a interface OLED (Liquid Glass, barra em pílula, película 70 mm).

O Lote 3 integra o `GiraV10OmegaEngine` (V1–V10) à aba Mundo: solo em camadas e bacias (GiraStrata), fogo de
Rothermel na mata e nas ocas, Gompertz–Makeham, coevolução, economia termodinâmica de Leontief, marcos e justiça
restaurativa, laboratório microscópico, câmera observadora com Vigília Silenciosa, áudio procedural, FABRIK,
cognição (laço semântico, memória episódica, sonhos, ToM de 2ª ordem, duplo-cego, dialetos, Tsetlin, GBNF),
portão MB-v1.0 de LoRA, biosfera térmica, gráficos adaptativos 2–12+ GB (GiraSuperResolution, GiraFrameGen,
Filament opcional) e checkpoint binário TLV + CRC32. Ferramentas de ciência ficam só na aba Mundo; o GiraOS (Lote 4)
é restrito ao SO virtual.

### Estrutura

| Caminho | Conteúdo |
|---|---|
| `core/include/girassol/`, `core/src/` | núcleo C++20: clima, eventos, ecologia, patógenos, cidadãos, voz, LLM, escalas, memória, SQLite, engine |
| `core/jni/jni_bridge.cpp` | ponte JNI com guardas de `nullptr`, `ExceptionCheck` e liberação segura |
| `tests/` | 103 testes C++ (ASan/UBSan), inclusive todos os eventos juntos, em pares e as integrações dos Lotes 1 e 2 |
| `hosttest/` | teste JVM real da ponte JNI (`java -Xcheck:jni`) |
| `app/` | app Android (Compose): abas Mundo, Cidadãos, Natureza, Saúde e Diálogos; serviço em primeiro plano; voz TTS pt-BR com fallback PCM |
| `docs/DOCS_TEOREMAS_E_CIENCIA.md` | equações, teoremas, lemas, provas e referências |
| `docs/LOTE_1_CONSOLIDADO.md` | arquitetura, build, testes, CI e transição para o Lote 2 |
| `docs/DOCS_LOTE_2_TEOREMAS.md` | modelos, cálculos e teoremas T9–T15 do Lote 2 |
| `docs/LOTE_2_CONSOLIDADO.md` | contratos, interface, resultados e transição para o Lote 3 |
| `docs/DOCS_LOTE3_OMEGA_E_COGNICAO.md` | Omega V1–V10, cognição, MB-v1.0, gráficos; teoremas T16–T24, L9–L11 |
| `docs/DOCS_LOTE3_FECHAMENTO.md` | fechamento do Lote 3: Filament/llama.cpp reais, Thermal HAL, L9 completo, T20-S |
| `docs/LOTE_3_CONSOLIDADO.md` | árvore, contratos, testes, resultados e transição para o Lote 4 |
| `tools/` | download do SQLite, do llama.cpp e do Filament, compilação dos materiais (`matc`), gerador do documento único `.md` e do pacote `.zip` |
| `.github/workflows/girassol-ci.yml` | CI na `main`: ASan+UBSan, Clang, JNI, Android (APK), documento e zip |

### Build rápido (host)

```bash
sudo apt-get install -y cmake g++ libsqlite3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DGIRASSOL_SANITIZE=ON -DGIRASSOL_BUILD_JNI=OFF
cmake --build build -j
./build/girassol_tests
```

### Android

```bash
tools/fetch_sqlite.sh                 # amalgamação SQLite (domínio público)
gradle :app:testDebugUnitTest :app:assembleDebug   # backends Null/simbólico
```

Com os backends reais (como no CI; NDK 30.0.16248370):

```bash
tools/fetch_native_deps.sh && set -a && . third_party/native/paths.env && set +a
tools/compile_materials.sh
gradle -Pgirassol.llamaDir="$LLAMA_CPP_DIR" -Pgirassol.filamentDir="$FILAMENT_ANDROID_DIR" :app:assembleDebug
```

O modelo `.gguf` nunca vai no APK: copie-o para `<filesDir>/models/` no aparelho. O app escolhe o maior que cabe
no tier de RAM (2, 4, 8 ou 12 GB+) e usa o modo simbólico só quando não há `.gguf` utilizável.

### Documento único e pacote

```bash
python3 tools/build_master_md.py --out dist/GIRASSOL_V3_1_0_COMPLETO.md
python3 tools/package_zip.py     --out dist/Girassol-3.1.0-completo.zip
```

O CI publica os dois arquivos como artefato `girassol-3.1.0-completo` em cada push na `main`.

Nenhuma chave ou segredo real é usado. O app não pede permissão de Internet.


