// Projeto Girassol v3.1.0 — tools/gen_snapshot.cpp
// Gera a fixture app/src/test/resources/snapshot.json a partir do núcleo real (semente fixa, 8 GB, 72 h).
// Uso: g++ -std=c++20 -Icore/include tools/gen_snapshot.cpp build-rel/libgirassol_core.a -lsqlite3 -o /tmp/gen && /tmp/gen > snapshot.json
#include "girassol/engine.hpp"
#include <cstdio>

int main() {
    girassol::DeviceProfile d;
    d.totalRamBytes = 8ull << 30;
    d.availRamBytes = 5ull << 30;
    girassol::Engine e(20261128ull, d);
    (void)e.step(72);
    const std::string js = e.snapshotJson(12, 12);
    std::fwrite(js.data(), 1, js.size(), stdout);
    return 0;
}
