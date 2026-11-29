// Projeto Girassol v3.1.0 — Lote 4: mundo vazio e sem povoamento automático.
#include "girassol/engine.hpp"
#include "girassol/world.hpp"
#include "test_util.hpp"

using namespace girassol;

TEST(lote4_world_config_zero_citizens_starts_without_humans_or_structures) {
    WorldConfig cfg;
    cfg.seed = 7001;
    cfg.gridSide = 18;
    cfg.foundingCitizens = 0;
    cfg.maxCitizens = 48;
    World world(cfg);

    CHECK(world.population() == 0);
    CHECK(world.citizens.empty());
    CHECK(world.structures.empty());
    for (const auto& cell : world.cells_) CHECK(cell.structureId < 0);

    world.stepN(48);
    CHECK(world.population() == 0);
    CHECK(world.citizens.empty());
    CHECK(world.structures.empty());
    CHECK(world.refoundations == 0);
}

TEST(lote4_production_engine_starts_with_zero_population) {
    DeviceProfile device;
    device.totalRamBytes = 4ULL << 30;
    device.availRamBytes = 2ULL << 30;
    device.bigCores = 4;
    Engine engine(7002, device);

    CHECK(engine.worldUnsafe().population() == 0);
    CHECK(engine.worldUnsafe().citizens.empty());
    CHECK(engine.worldUnsafe().structures.empty());
    CHECK(!engine.renderGraphicsFrame());
}
