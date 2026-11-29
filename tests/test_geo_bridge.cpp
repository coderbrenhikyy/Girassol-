// tests/test_geo_bridge.cpp — E25: ponte com um World simulado (mesmos nomes de campo do world.hpp real; não é o world.cpp).
#undef NDEBUG
#include "girassol/geo_bridge.hpp"
#include <cassert>
#include <iostream>
using namespace girassol::integrado;
struct Cell { float elevation = 10.f, slopeDeg = 5.f, faultStress = 0.f; double biomass = 20.0; double outro = 7.0; };
struct FakeWorld { int n; std::vector<Cell> c; 
    explicit FakeWorld(int n_) : n(n_), c(size_t(n_) * n_) {}
    int side() const { return n; } Cell& cell(int x, int y) { return c[size_t(y) * n + x]; } const Cell& cell(int x, int y) const { return c[size_t(y) * n + x]; } };
static FakeWorld mundo() {
    FakeWorld w(24);
    for (int y = 0; y < 24; ++y) for (int x = 0; x < 24; ++x) { auto& c = w.cell(x, y); c.faultStress = float(1.0 + 3.9 * ((x * 5 + y * 3) % 17) / 16.0);  // 1,0–4,9 MPa
        if (x < 12) { c.elevation = -2000.f; }
        c.slopeDeg = 33.f; }
    return w; }
int main() {
    ConfigPonte cfg; cfg.recorrencia_anos = 0.5; cfg.lambda_fundo_por_ano = 0.5;  // acelera para o teste
    auto roda = [&](uint64_t seed, FakeWorld& w) { PonteGeo<FakeWorld> p(w, seed, cfg); size_t ev = 0;
        for (int t = 0; t < 24 * 365; ++t) ev += p.passo(w).size();
        return std::make_pair(p.salvar(), ev); };
    FakeWorld w1 = mundo(), w2 = mundo(), w3 = mundo();
    auto r1 = roda(11, w1), r2 = roda(11, w2), r3 = roda(12, w3);
    assert(r1.first == r2.first && r1.second == r2.second);                 // determinismo (mesma semente)
    assert(r1.first != r3.first);                                             // semente muda o resultado
    assert(r1.second > 20);                                                   // houve eventos
    for (size_t i = 0; i < w1.c.size(); ++i) {                                // o World só recebe faultStress e biomass
        assert(w1.c[i].outro == 7.0 && w1.c[i].elevation == w2.c[i].elevation && std::isfinite(w1.c[i].faultStress));
        assert(w1.c[i].biomass <= 20.0 && w1.c[i].faultStress >= 0.f);
    }
    assert(w1.c[0].faultStress == w2.c[0].faultStress);
    // ponte restaurável: o blob volta ao motor com o grafo e continua idêntico
    auto m = MotorMundoIntegrado::carregar_tlv(r1.first, ParametrosFisicos{});
    assert(m.salvar_tlv() == r1.first && !m.grafo().nos().empty());
    bool tsunami = false, deslizou = false; for (const auto& n : m.grafo().nos()) { tsunami |= n.tipo == TipoEvento::TSUNAMI; deslizou |= n.tipo == TipoEvento::DESLIZAMENTO; }
    std::cout << "  eventos em 1 ano: " << r1.second << ", tsunami=" << tsunami << ", deslizamento=" << deslizou << ", nós=" << m.grafo().nos().size() << "\n";
    // ponte não consome nenhum RNG do mundo: o FakeWorld não tem RNG; a semente da ponte é derivada, não compartilhada
    std::cout << "OK: test_geo_bridge\n"; }
