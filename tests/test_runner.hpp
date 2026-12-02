#pragma once

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace test {

struct Fail : std::runtime_error {
    explicit Fail(const std::string& message) : std::runtime_error(message) {}
};

struct Case {
    const char* name;
    void (*fn)();
};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

struct Reg {
    Reg(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};

inline void check(bool ok, const char* expr, const char* file, int line) {
    if (!ok) throw Fail(std::string(file) + ":" + std::to_string(line) + "  " + expr);
}

template <typename A, typename B>
void check_eq(const A& left, const B& right, const char* a, const char* b, const char* file, int line) {
    if (left == right) return;
    std::ostringstream out;
    out << file << ":" << line << "\n  " << a << " == " << b << "\n  left=" << left << "\n  right=" << right;
    throw Fail(out.str());
}

inline void check_near(double left, double right, double eps, const char* file, int line) {
    if (std::fabs(left - right) <= eps) return;
    std::ostringstream out;
    out << file << ":" << line << "\n  " << left << " !~ " << right;
    throw Fail(out.str());
}

}  // namespace test

#define CHECK(expr) ::test::check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
#define CHECK_EQ(a, b) ::test::check_eq((a), (b), #a, #b, __FILE__, __LINE__)
#define CHECK_NEAR(a, b, eps) ::test::check_near((a), (b), (eps), __FILE__, __LINE__)
#define TEST(name)                               \
    static void name();                          \
    static ::test::Reg reg_##name(#name, &name); \
    static void name()
