#include "retopologizer/update/version.hpp"

#include <cctype>
#include <string>
#include <vector>

namespace retopo {
namespace {

struct ParsedVersion {
    std::vector<int> numbers;
    bool hasPrerelease = false;
    std::string prerelease;
};

std::string trimmed(const std::string& value)
{
    std::size_t first = 0;
    while (first < value.size()
        && std::isspace(static_cast<unsigned char>(value[first]))) {
        ++first;
    }
    std::size_t last = value.size();
    while (last > first
        && std::isspace(static_cast<unsigned char>(value[last - 1]))) {
        --last;
    }
    return value.substr(first, last - first);
}

bool parse(const std::string& text, ParsedVersion* out)
{
    std::string value = trimmed(text);
    if (!value.empty() && (value[0] == 'v' || value[0] == 'V'))
        value.erase(value.begin());
    if (value.empty())
        return false;

    // Build metadata does not affect ordering.
    const std::size_t plus = value.find('+');
    if (plus != std::string::npos)
        value.erase(plus);

    const std::size_t dash = value.find('-');
    if (dash != std::string::npos) {
        out->hasPrerelease = true;
        out->prerelease = value.substr(dash + 1);
        value.erase(dash);
        if (out->prerelease.empty())
            return false;
    }

    // Allow a trailing dot ("1.2.") from sloppy feeds but reject empty parts.
    while (!value.empty() && value.back() == '.')
        value.pop_back();
    if (value.empty())
        return false;

    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t dot = value.find('.', start);
        const std::size_t end = dot == std::string::npos ? value.size() : dot;
        if (end == start)
            return false;
        int number = 0;
        for (std::size_t i = start; i < end; ++i) {
            const unsigned char c = static_cast<unsigned char>(value[i]);
            if (!std::isdigit(c))
                return false;
            if (number > (1000000000 - (c - '0')) / 10)
                return false; // absurdly large component
            number = number * 10 + (c - '0');
        }
        out->numbers.push_back(number);
        if (dot == std::string::npos)
            break;
        start = dot + 1;
    }
    return !out->numbers.empty();
}

std::vector<std::string> splitDots(const std::string& value)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t dot = value.find('.', start);
        const std::size_t end = dot == std::string::npos ? value.size() : dot;
        parts.push_back(value.substr(start, end - start));
        if (dot == std::string::npos)
            break;
        start = dot + 1;
    }
    return parts;
}

bool allDigits(const std::string& value)
{
    return !value.empty()
        && value.find_first_not_of("0123456789") == std::string::npos;
}

int compareNumeric(const std::string& a, const std::string& b)
{
    // Compare arbitrary-length numeric identifiers without overflow.
    std::size_t ai = a.find_first_not_of('0');
    std::size_t bi = b.find_first_not_of('0');
    const std::string as = ai == std::string::npos ? std::string("0") : a.substr(ai);
    const std::string bs = bi == std::string::npos ? std::string("0") : b.substr(bi);
    if (as.size() != bs.size())
        return as.size() < bs.size() ? -1 : 1;
    if (as == bs)
        return 0;
    return as < bs ? -1 : 1;
}

int comparePrerelease(const std::string& a, const std::string& b)
{
    if (a == b)
        return 0;
    if (a.empty())
        return 1; // final release is newer than a pre-release
    if (b.empty())
        return -1;

    // Dot-separated identifiers compare per SemVer: numeric identifiers
    // numerically, text identifiers case-insensitively, numeric sorts below
    // text, and a shorter identifier list sorts below a longer prefix match.
    const std::vector<std::string> ap = splitDots(a);
    const std::vector<std::string> bp = splitDots(b);
    const std::size_t count = ap.size() > bp.size() ? ap.size() : bp.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (i >= ap.size())
            return -1;
        if (i >= bp.size())
            return 1;

        const bool aNumeric = allDigits(ap[i]);
        const bool bNumeric = allDigits(bp[i]);
        if (aNumeric && bNumeric) {
            const int order = compareNumeric(ap[i], bp[i]);
            if (order != 0)
                return order;
        } else if (aNumeric != bNumeric) {
            return aNumeric ? -1 : 1;
        } else {
            std::string al = ap[i];
            std::string bl = bp[i];
            for (char& c : al)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : bl)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (al != bl)
                return al < bl ? -1 : 1;
        }
    }
    return 0;
}

} // namespace

bool isNewerVersion(const std::string& candidate, const std::string& current)
{
    ParsedVersion a;
    ParsedVersion b;
    if (!parse(candidate, &a) || !parse(current, &b))
        return false;

    const std::size_t count = a.numbers.size() > b.numbers.size()
        ? a.numbers.size()
        : b.numbers.size();
    for (std::size_t i = 0; i < count; ++i) {
        const int av = i < a.numbers.size() ? a.numbers[i] : 0;
        const int bv = i < b.numbers.size() ? b.numbers[i] : 0;
        if (av != bv)
            return av > bv;
    }

    if (a.hasPrerelease != b.hasPrerelease)
        return !a.hasPrerelease;
    if (!a.hasPrerelease)
        return false;
    return comparePrerelease(a.prerelease, b.prerelease) > 0;
}

} // namespace retopo
