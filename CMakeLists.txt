# Projeto Girassol v3.1.0 — build do núcleo C++20 (host/CI). No Android, app/src/main/cpp/CMakeLists.txt reutiliza core/.
cmake_minimum_required(VERSION 3.22)
project(girassol VERSION 3.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(GIRASSOL_SANITIZE "ASan + UBSan" OFF)
option(GIRASSOL_WITH_LLAMA "Liga llama.cpp (GGUF) — requer LLAMA_CPP_DIR" OFF)
option(GIRASSOL_WITH_FILAMENT "Backend Google Filament — requer FILAMENT_DIR" OFF)
option(GIRASSOL_BUILD_JNI "Biblioteca JNI host (requer JDK)" ON)
option(GIRASSOL_BUILD_TESTS "Testes" ON)

# Fase A: sem contração FMA => mesmo resultado em ARM64 e x86-64 (pré-requisito do determinismo bit a bit)
add_compile_options(-ffp-contract=off)   # inclui os testes
set(GIRASSOL_WARN -Wall -Wextra -Wpedantic -Wshadow -Wconversion-null -Werror)
if(GIRASSOL_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/core/girassol_core.cmake)

if(GIRASSOL_BUILD_TESTS)
  enable_testing()
  add_executable(girassol_tests tests/test_main.cpp tests/test_climate.cpp tests/test_weather.cpp tests/test_ecology.cpp
                 tests/test_citizens.cpp tests/test_voice_dialogue.cpp tests/test_scales_memory.cpp tests/test_persistence.cpp
                 tests/test_integration.cpp tests/test_construction.cpp tests/test_crafting.cpp tests/test_hunting.cpp
                 tests/test_romance.cpp tests/test_immunity.cpp tests/test_perception_voice.cpp tests/test_lote2_integration.cpp
                 tests/test_lote3_science.cpp tests/test_lote3_integrity.cpp tests/test_lote3_cognition.cpp
                 tests/test_lote3_integration.cpp tests/test_lote3_fechamento.cpp tests/test_lote4_world3d.cpp tests/test_lote4_giraos.cpp
                 tests/test_fase_a_validacao.cpp tests/test_fase_a2_detmath.cpp tests/test_sky.cpp tests/test_japan_world.cpp tests/test_mesoscale.cpp tests/test_botanical_physics.cpp
                 tests/test_astronomy.cpp)
  target_link_libraries(girassol_tests PRIVATE girassol_core)
  target_compile_options(girassol_tests PRIVATE ${GIRASSOL_WARN})
  add_test(NAME girassol_tests COMMAND girassol_tests)
  set_tests_properties(girassol_tests PROPERTIES TIMEOUT 1800)
  add_executable(fenomenos_tests tests/test_fenomenos_e_inferencia.cpp)
  target_include_directories(fenomenos_tests PRIVATE core/include)
  target_compile_options(fenomenos_tests PRIVATE ${GIRASSOL_WARN})
  add_test(NAME fenomenos_tests COMMAND fenomenos_tests)
  # Testes avulsos (cabeçalho único): fase A, v7.1, ponte geofísica e motor geofísico v8
  foreach(t test_phase_a_closure test_v71_omori_largura test_geo_bridge test_geo_v8)
    add_executable(${t} tests/${t}.cpp)
    target_include_directories(${t} PRIVATE core/include core)
    target_compile_options(${t} PRIVATE ${GIRASSOL_WARN})
  endforeach()
  add_test(NAME phase_a_closure COMMAND test_phase_a_closure)
  add_test(NAME v71_omori_largura COMMAND test_v71_omori_largura)
  add_test(NAME geo_bridge COMMAND test_geo_bridge)
  add_test(NAME geo_v8 COMMAND test_geo_v8 ${CMAKE_CURRENT_SOURCE_DIR}/data/usgs_mundo_1990_2021.csv)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME calibrar_constantes COMMAND ${Python3_EXECUTABLE} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tests -p "test_calibrar_constantes.py")
    add_test(NAME aether_ai COMMAND ${Python3_EXECUTABLE} -m unittest discover -s aether_ai -t . WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/aether)
  endif()
endif()

if(GIRASSOL_WITH_FILAMENT AND GIRASSOL_BUILD_TESTS)
  # Ferramenta: renderiza o mundo real em Vulkan/GL por software e grava PPMs (tools/render_capture.cpp)
  add_executable(render_capture tools/render_capture.cpp)
  target_link_libraries(render_capture PRIVATE girassol_core)
endif()

if(GIRASSOL_BUILD_JNI)
  # Só precisamos dos cabeçalhos jni.h/jni_md.h (a .so é carregada pela JVM; não linkamos libjvm/AWT).
  find_path(GIRASSOL_JNI_H jni.h HINTS "$ENV{JAVA_HOME}/include" /usr/lib/jvm/default-java/include)
  if(GIRASSOL_JNI_H)
    if(APPLE)
      set(GIRASSOL_JNI_MD "${GIRASSOL_JNI_H}/darwin")
    else()
      set(GIRASSOL_JNI_MD "${GIRASSOL_JNI_H}/linux")
    endif()
    add_library(girassol_jni SHARED core/jni/jni_bridge.cpp)
    target_include_directories(girassol_jni PRIVATE ${GIRASSOL_JNI_H} ${GIRASSOL_JNI_MD})
    target_link_libraries(girassol_jni PRIVATE girassol_core)
    target_compile_options(girassol_jni PRIVATE ${GIRASSOL_WARN})
  else()
    message(WARNING "JDK nao encontrado (defina JAVA_HOME): girassol_jni nao sera gerada")
  endif()
endif()
