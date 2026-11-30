# Biblioteca estática do núcleo (compartilhada entre host/CI e Android NDK).
set(GIRASSOL_CORE_DIR ${CMAKE_CURRENT_LIST_DIR})
add_library(girassol_core STATIC
  ${GIRASSOL_CORE_DIR}/src/detmath.cpp
  ${GIRASSOL_CORE_DIR}/src/memory_tier_manager.cpp
  ${GIRASSOL_CORE_DIR}/src/scales.cpp
  ${GIRASSOL_CORE_DIR}/src/climate.cpp
  ${GIRASSOL_CORE_DIR}/src/weather.cpp
  ${GIRASSOL_CORE_DIR}/src/ecology.cpp
  ${GIRASSOL_CORE_DIR}/src/pathogens.cpp
  ${GIRASSOL_CORE_DIR}/src/citizens.cpp
  ${GIRASSOL_CORE_DIR}/src/construction.cpp
  ${GIRASSOL_CORE_DIR}/src/crafting.cpp
  ${GIRASSOL_CORE_DIR}/src/hunting.cpp
  ${GIRASSOL_CORE_DIR}/src/romance.cpp
  ${GIRASSOL_CORE_DIR}/src/immunity.cpp
  ${GIRASSOL_CORE_DIR}/src/perception.cpp
  ${GIRASSOL_CORE_DIR}/src/llm_bridge.cpp
  ${GIRASSOL_CORE_DIR}/src/voice_ptbr.cpp
  ${GIRASSOL_CORE_DIR}/src/giraos.cpp
  ${GIRASSOL_CORE_DIR}/src/world.cpp
  ${GIRASSOL_CORE_DIR}/src/persistence.cpp
  ${GIRASSOL_CORE_DIR}/src/engine.cpp
  # Lote 3: checkpoint TLV+CRC32, gráficos adaptativos, MB-v1.0, cognição e GiraV10OmegaEngine
  ${GIRASSOL_CORE_DIR}/src/tlv.cpp
  ${GIRASSOL_CORE_DIR}/src/graphics.cpp
  ${GIRASSOL_CORE_DIR}/src/mbv1.cpp
  ${GIRASSOL_CORE_DIR}/src/cognition.cpp
  ${GIRASSOL_CORE_DIR}/src/cognition_io.cpp
  ${GIRASSOL_CORE_DIR}/src/omega_strata.cpp
  ${GIRASSOL_CORE_DIR}/src/omega_science.cpp
  ${GIRASSOL_CORE_DIR}/src/omega_senses.cpp
  ${GIRASSOL_CORE_DIR}/src/omega_engine.cpp
  ${GIRASSOL_CORE_DIR}/src/sky.cpp
  ${GIRASSOL_CORE_DIR}/src/proctex.cpp
  ${GIRASSOL_CORE_DIR}/src/japan_world.cpp
  ${GIRASSOL_CORE_DIR}/src/mesoscale_weather.cpp
  ${GIRASSOL_CORE_DIR}/src/botanical_system.cpp
  ${GIRASSOL_CORE_DIR}/src/local_physics.cpp
  ${GIRASSOL_CORE_DIR}/src/astronomy.cpp)
target_include_directories(girassol_core PUBLIC ${GIRASSOL_CORE_DIR}/include)
target_compile_features(girassol_core PUBLIC cxx_std_20)
# Determinismo bit a bit ARM64 x x86-64: proíbe fusão FMA (vale também no build Android, que reutiliza este arquivo)
target_compile_options(girassol_core PRIVATE -ffp-contract=off)
if(ANDROID)
  target_link_libraries(girassol_core PUBLIC z)
else()
  find_package(ZLIB REQUIRED)
  target_link_libraries(girassol_core PUBLIC ZLIB::ZLIB)
endif()
set_target_properties(girassol_core PROPERTIES POSITION_INDEPENDENT_CODE ON)   # linkável na .so JNI
target_compile_options(girassol_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Werror)

# SQLite: no host usa o pacote do sistema; no Android (sem libsqlite3 pública no NDK) usa o amalgamation
# vendorizado em third_party/sqlite (baixado pelo CI / script tools/fetch_sqlite.sh, sem segredos).
if(ANDROID)
  set(SQLITE_AMALGAMATION_DIR ${GIRASSOL_CORE_DIR}/../third_party/sqlite)
  add_library(girassol_sqlite STATIC ${SQLITE_AMALGAMATION_DIR}/sqlite3.c)
  target_include_directories(girassol_sqlite PUBLIC ${SQLITE_AMALGAMATION_DIR})
  target_compile_definitions(girassol_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_DEFAULT_WAL_SYNCHRONOUS=1 SQLITE_OMIT_LOAD_EXTENSION)
  target_compile_options(girassol_sqlite PRIVATE -w)
  target_link_libraries(girassol_core PUBLIC girassol_sqlite)
else()
  find_package(SQLite3 REQUIRED)
  target_link_libraries(girassol_core PUBLIC SQLite::SQLite3)
endif()

# ───────────── llama.cpp real (Lote 3 fechamento) ─────────────
# O CI clona llama.cpp fixado em ${GIRASSOL_LLAMA_TAG} (tools/fetch_native_deps.sh) e compila via add_subdirectory.
# O modelo .gguf NUNCA entra no APK: é lido sob demanda de <filesDir>/models (Engine::autoloadModel).
if(GIRASSOL_WITH_LLAMA)
  if(NOT DEFINED LLAMA_CPP_DIR OR NOT EXISTS ${LLAMA_CPP_DIR}/include/llama.h)
    message(FATAL_ERROR "GIRASSOL_WITH_LLAMA=ON requer -DLLAMA_CPP_DIR=<llama.cpp> (execute tools/fetch_native_deps.sh)")
  endif()
  foreach(_opt LLAMA_BUILD_TESTS LLAMA_BUILD_EXAMPLES LLAMA_BUILD_SERVER LLAMA_BUILD_TOOLS LLAMA_BUILD_COMMON LLAMA_BUILD_APP
               LLAMA_CURL LLAMA_OPENSSL LLAMA_BUILD_HTML LLAMA_BUILD_UI LLAMA_CONNECT LLAMA_SUBPROCESS GGML_BUILD_TESTS GGML_BUILD_EXAMPLES)
    set(${_opt} OFF CACHE BOOL "" FORCE)
  endforeach()
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(GGML_OPENMP OFF CACHE BOOL "" FORCE)        # threads próprios do ggml; evita empacotar libomp.so no APK
  if(NOT ANDROID)
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)     # binário reprodutível no CI (sem -march=native)
  endif()
  if(ANDROID)
    # Compatibilidade ARM: linha de base sem -march=native (nada de instruções que um Cortex-A53/A55 não tenha).
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
    if(ANDROID_ABI STREQUAL "armeabi-v7a")
      set(GGML_LLAMAFILE OFF CACHE BOOL "" FORCE)   # sgemm.cpp usa NEON FP16 (vld1q_f16), ausente no ARMv7 do NDK
    endif()
  endif()
  add_subdirectory(${LLAMA_CPP_DIR} ${CMAKE_BINARY_DIR}/llama.cpp EXCLUDE_FROM_ALL)
  # cabeçalhos de terceiros como SYSTEM: -Werror do núcleo não se aplica a llama.h/ggml.h
  target_include_directories(girassol_core SYSTEM PRIVATE ${LLAMA_CPP_DIR}/include ${LLAMA_CPP_DIR}/ggml/include)
  target_compile_definitions(girassol_core PUBLIC GIRASSOL_WITH_LLAMA=1)
  target_link_libraries(girassol_core PUBLIC llama)
endif()

# ───────────── Google Filament real (Lote 3 fechamento) ─────────────
# Distribuição binária fixada em ${GIRASSOL_FILAMENT_VERSION}: android-native (lib/arm64-v8a) no APK e
# linux (lib/x86_64) no CI host, onde o backend NOOP + swapchain headless valida o pipeline sem GPU.
if(GIRASSOL_WITH_FILAMENT)
  if(NOT DEFINED FILAMENT_DIR OR NOT EXISTS ${FILAMENT_DIR}/include/filament/Engine.h)
    message(FATAL_ERROR "GIRASSOL_WITH_FILAMENT=ON requer -DFILAMENT_DIR=<filament> (execute tools/fetch_native_deps.sh)")
  endif()
  target_sources(girassol_core PRIVATE ${GIRASSOL_CORE_DIR}/src/graphics_filament.cpp ${GIRASSOL_CORE_DIR}/src/graphics_continental.cpp)
  target_include_directories(girassol_core SYSTEM PUBLIC ${FILAMENT_DIR}/include)
  if(ANDROID)
    set(_fil_lib ${FILAMENT_DIR}/lib/${ANDROID_ABI})
    set(_fil_libs filament backend filabridge filaflat utils geometry smol-v ibl bluevk abseil zstd perfetto)
    set(_fil_sys EGL GLESv3 android log)
  else()
    set(_fil_lib ${FILAMENT_DIR}/lib/x86_64)
    set(_fil_libs filament backend bluegl bluevk webgpu_dawn filabridge filaflat utils geometry smol-v ibl abseil zstd perfetto)
    set(_fil_sys c++ c++abi X11 dl pthread)
  endif()
  foreach(_l ${_fil_libs})
    if(EXISTS ${_fil_lib}/lib${_l}.a)
      list(APPEND _fil_found ${_fil_lib}/lib${_l}.a)
    endif()
  endforeach()
  if(NOT EXISTS ${_fil_lib}/libfilament.a)
    message(FATAL_ERROR "libfilament.a ausente em ${_fil_lib}")
  endif()
  # grupo de ligação: as bibliotecas estáticas do Filament têm dependências circulares
  target_link_libraries(girassol_core PUBLIC "-Wl,--start-group" ${_fil_found} "-Wl,--end-group" ${_fil_sys})
  target_compile_definitions(girassol_core PUBLIC GIRASSOL_WITH_FILAMENT=1)
endif()
