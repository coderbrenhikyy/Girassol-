// Projeto Girassol v3.1.0 — micro-framework de testes (sem dependências externas; compatível ASan/UBSan).
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace gt {
struct Case { const char* name; std::function<void()> fn; };
inline std::vector<Case>& registry() { static std::vector<Case> r; return r; }
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
struct Reg { Reg(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };
inline void fail(const char* file, int line, const std::string& msg) {
    ++failures();
    std::fprintf(stderr, "  FALHA %s:%d: %s\n", file, line, msg.c_str());
}
} // namespace gt

#define GT_CAT2(a, b) a##b
#define GT_CAT(a, b) GT_CAT2(a, b)
#define TEST(name) static void name(); static gt::Reg GT_CAT(reg_, name)(#name, name); static void name()
#define CHECK(c) do { ++gt::checks(); if (!(c)) gt::fail(__FILE__, __LINE__, "CHECK(" #c ")"); } while (0)
#define CHECK_MSG(c, m) do { ++gt::checks(); if (!(c)) gt::fail(__FILE__, __LINE__, std::string("CHECK(" #c ") ") + (m)); } while (0)
#define CHECK_NEAR(a, b, tol) do { ++gt::checks(); const double _a = (a), _b = (b); \
    if (!(std::fabs(_a - _b) <= (tol))) gt::fail(__FILE__, __LINE__, std::string(#a " ~ " #b ": ") + std::to_string(_a) + " vs " + std::to_string(_b)); } while (0)
#define CHECK_FINITE(x) CHECK_MSG(std::isfinite(static_cast<double>(x)), std::string(#x "=") + std::to_string(static_cast<double>(x)))
