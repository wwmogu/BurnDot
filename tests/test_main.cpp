#include "test_runner.hpp"

#include <iostream>

int main() {
    int failed = 0;
    int passed = 0;
    for (const auto& test_case : test::registry()) {
        try {
            test_case.fn();
            ++passed;
            std::cout << "ok   " << test_case.name << "\n";
        } catch (const std::exception& ex) {
            ++failed;
            std::cout << "FAIL " << test_case.name << "\n  " << ex.what() << "\n";
        }
    }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
