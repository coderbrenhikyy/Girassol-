// core/determinism/det_order.hpp
// Iteração determinística sobre unordered_map/unordered_set.
//
// Por que existe: a ordem de iteração de std::unordered_* depende da
// implementação (libc++ no NDK do Android, libstdc++ no CI x86-64) e do
// histórico de inserções/rehash. Somar doubles ou sortear agentes nessa ordem
// muda o resultado nos últimos bits, ou muda o resultado inteiro.
// Lookup (find/at/count/operator[]) é seguro; só a ITERAÇÃO precisa passar por aqui.
#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace girassol::det {

// Ponteiros para os pares (chave, valor), ordenados por chave (operator<).
// Os ponteiros valem enquanto o mapa não sofrer inserção/remoção.
template <class Map>
[[nodiscard]] std::vector<const typename Map::value_type*> sorted_items(const Map& m) {
  using Ptr = const typename Map::value_type*;
  std::vector<Ptr> v;
  v.reserve(m.size());
  for (const auto& kv : m) v.push_back(&kv);  // det-ok: ordenado logo abaixo
  std::sort(v.begin(), v.end(), [](Ptr a, Ptr b) { return a->first < b->first; });
  return v;
}

// Chaves de um unordered_map ordenadas.
template <class Map>
[[nodiscard]] std::vector<typename Map::key_type> sorted_keys(const Map& m) {
  std::vector<typename Map::key_type> v;
  v.reserve(m.size());
  for (const auto& kv : m) v.push_back(kv.first);  // det-ok: ordenado logo abaixo
  std::sort(v.begin(), v.end());
  return v;
}

// Elementos de um unordered_set ordenados.
template <class Set>
[[nodiscard]] std::vector<typename Set::value_type> sorted_values(const Set& s) {
  std::vector<typename Set::value_type> v;
  v.reserve(s.size());
  for (const auto& x : s) v.push_back(x);  // det-ok: ordenado logo abaixo
  std::sort(v.begin(), v.end());
  return v;
}

// for_each em ordem de chave: f(const Key&, const Value&).
template <class Map, class F>
void for_each_sorted(const Map& m, F&& f) {
  for (const auto* kv : sorted_items(m)) f(kv->first, kv->second);
}

}  // namespace girassol::det
