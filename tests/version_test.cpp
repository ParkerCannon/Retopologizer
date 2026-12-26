#include "retopologizer/update/version.hpp"

#include <iostream>
#include <string>

namespace {

int failures = 0;

void expect(bool actual, bool expected, const char* what)
{
    if (actual == expected)
        return;
    std::cerr << "FAIL: " << what << " (expected " << (expected ? "true" : "false")
              << ", got " << (actual ? "true" : "false") << ")\n";
    ++failures;
}

void newer(const char* candidate, const char* current)
{
    expect(retopo::isNewerVersion(candidate, current), true, candidate);
}

void notNewer(const char* candidate, const char* current)
{
    expect(retopo::isNewerVersion(candidate, current), false, candidate);
}

} // namespace

int main()
{
    newer("0.1.1", "0.1.0");
    newer("0.2", "0.1.9");
    newer("1.0.0", "0.99.99");
    newer("v2.0.0", "1.9.9");
    newer("1.0.0.1", "1.0.0");
    newer("1.0.0", "1.0.0-rc1");
    newer("1.0.0-rc2", "1.0.0-rc1");
    newer("1.0.0-beta", "1.0.0-alpha");
    newer("1.0.0-10", "1.0.0-2");

    notNewer("0.1.0", "0.1.0");
    notNewer("v0.1.0", "0.1.0");
    notNewer("0.1", "0.1.0");
    notNewer("0.0.9", "0.1.0");
    notNewer("1.0.0-rc1", "1.0.0");
    notNewer("1.0.0-alpha", "1.0.0-beta");
    notNewer("1.0.0+build7", "1.0.0+build3");
    notNewer("", "0.1.0");
    notNewer("banana", "0.1.0");
    notNewer("1.2.x", "1.2.0");
    notNewer("0.2.0", "");
    notNewer("..", "0.1.0");

    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "version tests passed\n";
    return 0;
}
