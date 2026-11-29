// tests/test_phase_a_closure.cpp
// Fecha a Fase A: medidores de fluxo (água/energia), iteração determinística de
// unordered_* e hash canônico do mundo. Executável autônomo: retorna 0 se tudo passa.
//
// Linhas de saída para o CI comparar entre plataformas:
//   CANARY_DIGEST <hex>     (só + − × ÷ sqrt: deve ser idêntico em ARM64 e x86-64)
//   LIBM_EXP_CANARY <hex>   (informativo: usa std::exp; divergência aponta libm)
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../core/determinism/det_hash.hpp"
#include "../core/determinism/det_order.hpp"
#include "../core/validation/flux_ledger.hpp"

using namespace girassol;

static int g_fail = 0;
static int g_total = 0;
#define CHECK(cond)                                                              \
  do {                                                                           \
    ++g_total;                                                                   \
    if (!(cond)) {                                                               \
      ++g_fail;                                                                  \
      std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                            \
  } while (0)

// LCG determinístico (Numerical Recipes), sem <random> (que varia por stdlib).
struct Lcg {
  std::uint32_t s;
  explicit Lcg(std::uint32_t seed) : s(seed) {}
  double next01() {
    s = s * 1664525u + 1013904223u;
    return static_cast<double>(s >> 8) / 16777216.0;  // [0,1), exato em double
  }
};

// ---------------------------------------------------------------- hash
static void test_hash_vectors() {
  det::Hasher e;
  CHECK(e.value() == 0xcbf29ce484222325ULL);  // FNV-1a 64, entrada vazia
  det::Hasher a;
  a.byte('a');
  CHECK(a.value() == 0xaf63dc4c8601ec8cULL);
  det::Hasher f;
  f.bytes("foobar", 6);
  CHECK(f.value() == 0x85944171f73967e8ULL);
  CHECK(det::to_hex(0x0123456789abcdefULL) == "0123456789abcdef");
}

static void test_hash_canonical() {
  // Little-endian explícito: u32 0x01020304 == bytes 04 03 02 01.
  det::Hasher h1, h2;
  h1.u32(0x01020304u);
  const std::uint8_t b[4] = {4, 3, 2, 1};
  h2.bytes(b, 4);
  CHECK(h1.value() == h2.value());

  // NaNs com payload/sinal diferentes (x86 vs ARM) -> mesmo hash.
  const double nan_pos = std::bit_cast<double>(0x7ff8000000000000ULL);
  const double nan_neg = std::bit_cast<double>(0xfff8000000000000ULL);
  const double nan_pay = std::bit_cast<double>(0x7ff8000000001234ULL);
  det::Hasher n1, n2, n3;
  n1.f64(nan_pos);
  n2.f64(nan_neg);
  n3.f64(nan_pay);
  CHECK(n1.value() == n2.value() && n2.value() == n3.value());

  // -0.0 e +0.0 continuam distintos.
  det::Hasher z1, z2;
  z1.f64(0.0);
  z2.f64(-0.0);
  CHECK(z1.value() != z2.value());

  // Strings com fronteira: ("ab","c") != ("a","bc").
  det::Hasher s1, s2;
  s1.str("ab");
  s1.str("c");
  s2.str("a");
  s2.str("bc");
  CHECK(s1.value() != s2.value());

  // Sensível a 1 ulp.
  det::Hasher u1, u2;
  u1.f64(1.0);
  u2.f64(std::nextafter(1.0, 2.0));
  CHECK(u1.value() != u2.value());
}

static void test_world_digest() {
  auto build = [](double tweak) {
    det::WorldDigest d;
    d.begin("clima").f64(1.5);
    d.begin("solo").f64(2.5 + tweak);
    d.begin("fauna").u64(7);
    return d;
  };
  det::WorldDigest a = build(0.0), b = build(0.0), c = build(1e-15);
  CHECK(a.total() == b.total());
  CHECK(a.report() == b.report());
  CHECK(a.total() != c.total());
  CHECK(det::WorldDigest::first_divergence(a, b).empty());
  CHECK(det::WorldDigest::first_divergence(a, c) == "solo");  // localiza o subsistema
  det::WorldDigest ck;
  const char buf[] = "checkpoint-fake";
  ck.add_buffer("checkpoint_tlv", buf, sizeof buf - 1);
  CHECK(ck.sections().size() == 1 && ck.sections()[0].bytes == sizeof buf - 1);
}

// ------------------------------------------------- iteração determinística
static void test_det_order() {
  // Mesmo conteúdo, ordens de inserção e bucket counts diferentes.
  std::unordered_map<int, double> m1, m2;
  m2.reserve(1000);
  for (int i = 0; i < 200; ++i) m1[i * 7919 % 1009] = i * 0.1;
  for (int i = 199; i >= 0; --i) m2[i * 7919 % 1009] = i * 0.1;
  CHECK(m1.size() == m2.size());
  auto sum_sorted = [](const std::unordered_map<int, double>& m) {
    validation::NeumaierSum s;
    double plain = 0.0;
    det::for_each_sorted(m, [&](int, double v) { plain += v; s.add(v); });
    return std::pair<double, double>(plain, s.value());
  };
  const auto r1 = sum_sorted(m1);
  const auto r2 = sum_sorted(m2);
  CHECK(std::memcmp(&r1.first, &r2.first, sizeof(double)) == 0);  // bit a bit
  CHECK(std::memcmp(&r1.second, &r2.second, sizeof(double)) == 0);
  CHECK(det::sorted_keys(m1) == det::sorted_keys(m2));
  std::unordered_set<std::uint32_t> s1{5, 3, 9, 1}, s2{1, 9, 3, 5};
  CHECK(det::sorted_values(s1) == det::sorted_values(s2));
  CHECK(det::sorted_values(s1).front() == 1u);
}

// ----------------------------------------------------- medidor de água
struct WaterWorld {
  double atmos = 5.0e3, soil = 2.0e4, river = 1.0e3;  // kg
  validation::FluxLedger led = validation::make_water_ledger();
  validation::NodeId n_atmos, n_soil, n_river, n_rain, n_sea;
  double leak = 0.0;  // kg/passo destruído SEM registrar (defeito injetado)
  Lcg rng{12345u};

  WaterWorld() {
    n_atmos = led.add_stock("atmosfera", atmos);
    n_soil = led.add_stock("solo", soil);
    n_river = led.add_stock("rio", river);
    n_rain = led.add_boundary("chuva_externa");
    n_sea = led.add_boundary("mar");
  }
  std::vector<double> state() const { return {atmos, soil, river}; }

  validation::StepReport step() {
    const double rain_in = 2.0 * rng.next01();   // entra pela fronteira
    const double evap = 1.5 * rng.next01();      // mar -> atmosfera
    const double precip = 0.1 * atmos;           // atmosfera -> solo
    const double runoff = 0.05 * soil;           // solo -> rio
    const double to_sea = 0.2 * river;           // rio -> mar

    atmos += rain_in + evap - precip;
    soil += precip - runoff - leak;
    river += runoff - to_sea;

    led.flow(n_rain, n_atmos, rain_in);
    led.flow(n_sea, n_atmos, evap);
    led.flow(n_atmos, n_soil, precip);
    led.flow(n_soil, n_river, runoff);
    led.flow(n_river, n_sea, to_sea);
    return led.close_step(state());
  }
};

static void test_water_ledger() {
  WaterWorld w;
  bool all_ok = true;
  for (int i = 0; i < 5000; ++i) all_ok = w.step().ok && all_ok;
  CHECK(all_ok);
  CHECK(std::fabs(w.led.global_closure(w.state())) < 1e-6);  // 5000 passos, kg
  CHECK(w.led.worst_cumulative_residual() < 1e-6);
  // Fronteira: chuva fornece (net negativo), mar recebe líquido do rio e fornece evap.
  CHECK(w.led.boundary_net(w.n_rain) < 0.0);

  // Defeito injetado: solo perde 1e-3 kg/passo sem registrar. Deve ser apontado.
  WaterWorld bad;
  bad.leak = 1e-3;
  const auto rep = bad.step();
  CHECK(!rep.ok);
  CHECK(!rep.stocks[1].ok && rep.stocks[1].name == "solo");
  CHECK(rep.stocks[0].ok && rep.stocks[2].ok);  // só o compartimento culpado falha
  CHECK(std::fabs(rep.stocks[1].step_residual + 1e-3) < 1e-9);
  CHECK(bad.led.summary(rep).find("solo") != std::string::npos);
}

static void test_ledger_structural_errors() {
  auto led = validation::make_water_ledger();
  auto a = led.add_stock("a", 1.0);
  auto b = led.add_stock("b", 1.0);
  led.flow(a, b, std::nan(""));
  led.flow(a, 99, 1.0);
  auto r = led.close_step({1.0, 1.0});
  CHECK(!r.ok && r.nonfinite_flows == 1 && r.bad_node_flows == 1);
  auto r2 = led.close_step({1.0});  // tamanho errado
  CHECK(!r2.ok && !r2.error.empty());
}

// --------------------------------------------------- medidor de energia
struct EnergyChain {
  static constexpr int N = 64;
  double E[N];
  validation::FluxLedger led = validation::make_energy_ledger();
  validation::NodeId id[N], sun, space;
  explicit EnergyChain(std::uint32_t seed) {
    Lcg r(seed);
    for (int i = 0; i < N; ++i) {
      E[i] = 3.0e5 * (1.0 + r.next01());  // J
      id[i] = led.add_stock("celula" + std::to_string(i), E[i]);
    }
    sun = led.add_boundary("sol");
    space = led.add_boundary("espaco");
  }
  std::vector<double> state() const { return std::vector<double>(E, E + N); }
  validation::StepReport step() {
    constexpr double C = 1.0e3, k = 0.3, dt = 1.0, S = 50.0, eps = 1e-4;
    double F[N - 1];
    for (int i = 0; i < N - 1; ++i) F[i] = k * (E[i] / C - E[i + 1] / C) * dt;  // J
    const double sw = S * dt, lw = eps * E[N - 1] * dt;
    E[0] += sw;
    led.flow(sun, id[0], sw);
    for (int i = 0; i < N - 1; ++i) {
      E[i] -= F[i];
      E[i + 1] += F[i];
      led.flow(id[i], id[i + 1], F[i]);
    }
    E[N - 1] -= lw;
    led.flow(id[N - 1], space, lw);
    return led.close_step(state());
  }
};

static void test_energy_ledger() {
  EnergyChain c(777u);
  bool ok = true;
  for (int i = 0; i < 20000; ++i) ok = c.step().ok && ok;
  CHECK(ok);
  CHECK(std::fabs(c.led.global_closure(c.state())) < 1e-3);  // J, em ~2e7 J totais
}

// ------------------------------------------------------------- canário
// Só operações IEEE exatas (+ − × ÷ sqrt) em um mapa caótico acoplado (expoente de
// Lyapunov > 0): qualquer diferença de 1 ulp (ex.: FMA contraído em ARM64 mas não
// em x86-64, -ffast-math, ordem de soma diferente) explode em poucas iterações e
// muda o digest. Um sistema dissipativo esconderia a diferença.
static std::string canary_digest() {
  Lcg r(2024u);
  double x[256];
  for (int i = 0; i < 256; ++i) x[i] = 0.1 + 0.8 * r.next01();
  double acc = 0.0;
  for (int it = 0; it < 2000; ++it) {
    for (int i = 0; i < 256; ++i) {
      const double a = x[i];
      const double nx = 3.99 * a - 3.99 * a * a;  // alvo de FMA: fma(-3.99*a, a, 3.99*a)
      x[i] = nx + 1.0e-3 * (x[(i + 1) & 255] - nx);
      acc += std::sqrt(x[i]);                      // ordem de soma fixa
    }
  }
  det::Hasher h;
  for (int i = 0; i < 256; ++i) h.f64(x[i]);
  h.f64(acc);
  return det::to_hex(h.value());
}

static std::string libm_exp_canary() {
  det::Hasher h;
  for (int i = 0; i < 4096; ++i) {
    const double v = -20.0 + 40.0 * (static_cast<double>(i) / 4096.0) + 1e-7 * i;
    h.f64(std::exp(v));
  }
  return det::to_hex(h.value());
}

int main() {
  test_hash_vectors();
  test_hash_canonical();
  test_world_digest();
  test_det_order();
  test_water_ledger();
  test_ledger_structural_errors();
  test_energy_ledger();

  const std::string c1 = canary_digest();
  const std::string c2 = canary_digest();
  CHECK(c1 == c2);  // repetível no mesmo processo
  std::printf("CANARY_DIGEST %s\n", c1.c_str());
  std::printf("LIBM_EXP_CANARY %s\n", libm_exp_canary().c_str());

  std::printf("test_phase_a_closure: %d/%d verificações ok\n", g_total - g_fail, g_total);
  return g_fail == 0 ? 0 : 1;
}
