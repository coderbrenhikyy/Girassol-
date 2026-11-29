// core/validation/flux_ledger.hpp
// Medidor de fluxo: livro-razão de conservação para água (kg) e energia (J).
//
// Modelo: o mundo é um grafo de nós. Nó "estoque" guarda quantidade (solo,
// atmosfera, rio, oceano...). Nó "fronteira" é o exterior (chuva que entra,
// radiação solar, escoamento para fora do domínio, radiação para o espaço).
// Cada processo físico registra flow(origem, destino, quantidade) com a MESMA
// quantidade que aplicou ao estado. No fim do passo, close_step() compara o
// estoque real de cada compartimento com o estoque esperado pelo livro-razão:
//
//   esperado_i(t) = inicial_i + Σ entradas_i − Σ saídas_i
//   resíduo_i(t)  = real_i(t) − esperado_i(t)
//
// Resíduo ≠ 0 localiza o compartimento que criou ou destruiu massa/energia.
// A deriva cumulativa mede a conservação de longo prazo.
// Somas com compensação de Neumaier (ordem fixa, sem unordered_*).
//
// Convenção de fronteira: boundary_net(b) = soma líquida RECEBIDA pela fronteira
// (negativo = a fronteira forneceu ao sistema).
// Fechamento global: Σ real − Σ inicial = −Σ boundary_net (dentro da tolerância).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace girassol::validation {

class NeumaierSum {
 public:
  void add(double x) noexcept {
    const double t = sum_ + x;
    if (std::fabs(sum_) >= std::fabs(x))
      comp_ += (sum_ - t) + x;
    else
      comp_ += (x - t) + sum_;
    sum_ = t;
  }
  [[nodiscard]] double value() const noexcept { return sum_ + comp_; }

 private:
  double sum_ = 0.0;
  double comp_ = 0.0;
};

using NodeId = std::size_t;

struct StockReport {
  std::string name;
  double actual = 0.0;
  double expected = 0.0;
  double step_residual = 0.0;        // criado/destruído neste passo
  double cumulative_residual = 0.0;  // deriva acumulada desde o início
  bool ok = true;
};

struct StepReport {
  std::uint64_t step = 0;
  std::vector<StockReport> stocks;
  double total_step_residual = 0.0;
  double total_cumulative_residual = 0.0;
  std::size_t nonfinite_flows = 0;  // fluxos NaN/Inf rejeitados (acumulado)
  std::size_t bad_node_flows = 0;   // fluxos com id inválido (acumulado)
  bool ok = true;
  std::string error;  // vazio se não houve erro estrutural
};

class FluxLedger {
 public:
  // rel_tol: tolerância relativa por compartimento; abs_tol: piso absoluto
  // (na unidade da grandeza). Passo ok se |resíduo| <= abs_tol + rel_tol*escala,
  // escala = max(|real|, |esperado|). A deriva cumulativa pode crescer até
  // essa mesma tolerância multiplicada pelo número de passos.
  FluxLedger(std::string quantity, std::string unit, double rel_tol, double abs_tol)
      : quantity_(std::move(quantity)), unit_(std::move(unit)), rel_tol_(rel_tol), abs_tol_(abs_tol) {}

  NodeId add_stock(std::string name, double initial) {
    Node n;
    n.name = std::move(name);
    n.boundary = false;
    n.acc.add(initial);
    n.initial = initial;
    nodes_.push_back(std::move(n));
    stock_ids_.push_back(nodes_.size() - 1);
    prev_cum_.push_back(0.0);
    return nodes_.size() - 1;
  }

  NodeId add_boundary(std::string name) {
    Node n;
    n.name = std::move(name);
    n.boundary = true;
    nodes_.push_back(std::move(n));
    return nodes_.size() - 1;
  }

  // Registra a transferência de `amount` (>= 0 por convenção; negativo inverte).
  void flow(NodeId from, NodeId to, double amount) noexcept {
    if (from >= nodes_.size() || to >= nodes_.size()) {
      ++bad_node_flows_;
      return;
    }
    if (!std::isfinite(amount)) {
      ++nonfinite_flows_;
      return;
    }
    if (from == to) return;
    nodes_[from].acc.add(-amount);  // fronteira: acc = líquido recebido (negativo = forneceu)
    nodes_[to].acc.add(amount);
  }

  // `actual`: estoque real de cada compartimento, na ordem de add_stock().
  [[nodiscard]] StepReport close_step(const std::vector<double>& actual) {
    StepReport r;
    r.step = ++step_;
    r.nonfinite_flows = nonfinite_flows_;
    r.bad_node_flows = bad_node_flows_;
    if (actual.size() != stock_ids_.size()) {
      r.ok = false;
      r.error = "close_step: número de estoques diferente do registrado";
      return r;
    }
    NeumaierSum total_step, total_cum;
    for (std::size_t i = 0; i < stock_ids_.size(); ++i) {
      const Node& n = nodes_[stock_ids_[i]];
      StockReport s;
      s.name = n.name;
      s.actual = actual[i];
      s.expected = n.acc.value();
      s.cumulative_residual = s.actual - s.expected;
      s.step_residual = s.cumulative_residual - prev_cum_[i];
      prev_cum_[i] = s.cumulative_residual;
      const double scale = std::fmax(std::fabs(s.actual), std::fabs(s.expected));
      const double tol = abs_tol_ + rel_tol_ * scale;
      s.ok = std::isfinite(s.actual) && std::fabs(s.step_residual) <= tol &&
             std::fabs(s.cumulative_residual) <= tol * static_cast<double>(step_);
      if (!s.ok) r.ok = false;
      total_step.add(s.step_residual);
      total_cum.add(s.cumulative_residual);
      r.stocks.push_back(std::move(s));
    }
    r.total_step_residual = total_step.value();
    r.total_cumulative_residual = total_cum.value();
    if (nonfinite_flows_ != 0 || bad_node_flows_ != 0) r.ok = false;
    worst_cumulative_ = std::fmax(worst_cumulative_, std::fabs(r.total_cumulative_residual));
    return r;
  }

  // Fechamento global independente dos compartimentos:
  // Σ real − Σ inicial + Σ boundary_net, deve ser ~0.
  [[nodiscard]] double global_closure(const std::vector<double>& actual) const {
    NeumaierSum c;
    for (std::size_t i = 0; i < stock_ids_.size() && i < actual.size(); ++i) {
      c.add(actual[i]);
      c.add(-nodes_[stock_ids_[i]].initial);
    }
    for (const Node& n : nodes_)
      if (n.boundary) c.add(n.acc.value());  // acc da fronteira = líquido recebido
    return c.value();
  }

  [[nodiscard]] double boundary_net(NodeId b) const {
    return (b < nodes_.size() && nodes_[b].boundary) ? nodes_[b].acc.value() : 0.0;
  }
  [[nodiscard]] double worst_cumulative_residual() const noexcept { return worst_cumulative_; }
  [[nodiscard]] std::size_t stock_count() const noexcept { return stock_ids_.size(); }
  [[nodiscard]] const std::string& quantity() const noexcept { return quantity_; }
  [[nodiscard]] const std::string& unit() const noexcept { return unit_; }

  // Resumo de uma linha por compartimento reprovado (ou total, se tudo ok).
  [[nodiscard]] std::string summary(const StepReport& r) const {
    char buf[256];
    std::string out;
    if (!r.error.empty()) return quantity_ + ": " + r.error;
    for (const auto& s : r.stocks) {
      if (s.ok) continue;
      std::snprintf(buf, sizeof buf, "%s[%s] passo %llu: resíduo %.6e %s (deriva %.6e)\n",
                    quantity_.c_str(), s.name.c_str(), static_cast<unsigned long long>(r.step),
                    s.step_residual, unit_.c_str(), s.cumulative_residual);
      out += buf;
    }
    if (out.empty()) {
      std::snprintf(buf, sizeof buf, "%s: ok no passo %llu (resíduo total %.3e %s)\n",
                    quantity_.c_str(), static_cast<unsigned long long>(r.step),
                    r.total_step_residual, unit_.c_str());
      out = buf;
    }
    return out;
  }

 private:
  struct Node {
    std::string name;
    bool boundary = false;
    double initial = 0.0;
    NeumaierSum acc;  // estoque: esperado; fronteira: líquido recebido
  };
  std::string quantity_, unit_;
  double rel_tol_, abs_tol_;
  std::vector<Node> nodes_;
  std::vector<NodeId> stock_ids_;
  std::vector<double> prev_cum_;
  std::uint64_t step_ = 0;
  std::size_t nonfinite_flows_ = 0;
  std::size_t bad_node_flows_ = 0;
  double worst_cumulative_ = 0.0;
};

// Pares prontos para o mundo: mesmas classes, unidades fixas.
inline FluxLedger make_water_ledger(double rel_tol = 1e-12, double abs_tol = 1e-9) {
  return FluxLedger("agua", "kg", rel_tol, abs_tol);
}
inline FluxLedger make_energy_ledger(double rel_tol = 1e-12, double abs_tol = 1e-3) {
  return FluxLedger("energia", "J", rel_tol, abs_tol);
}

}  // namespace girassol::validation
