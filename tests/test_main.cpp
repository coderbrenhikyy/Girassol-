// Projeto Girassol v3.1.0 — runner. Uso: girassol_tests [filtro]
#include "test_framework.hpp"

#include <chrono>
#include <cstring>

int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int ran = 0;
    for (auto& c : gt::registry()) {
        if (filter && !std::strstr(c.name, filter)) continue;
        const int before = gt::failures();
        const auto t0 = std::chrono::steady_clock::now();
        c.fn();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("[%s] %s (%.0f ms)\n", gt::failures() == before ? " OK " : "FALHA", c.name, ms);
        ++ran;
    }
    std::printf("\n%d testes, %d verificacoes, %d falhas\n", ran, gt::checks(), gt::failures());
    return gt::failures() == 0 && ran > 0 ? 0 : 1;
}
