#include "universe/names.h"
#include "core/rng.h"
#include <cstdio>

std::string makeName(uint64_t seed, int minSyl, int maxSyl) {
    static const char* onset[] = {"b", "c", "d", "f", "g", "h", "k", "l", "m", "n", "p", "r", "s", "t", "v", "z",
                                  "br", "cr", "dr", "gr", "kr", "pr", "tr", "th", "sh", "ch", "st", "sk", "vel", "x", "y", ""};
    static const char* nucleus[] = {"a", "e", "i", "o", "u", "a", "e", "o", "ai", "ei", "au", "ou", "ae", "y", "ia", "eo"};
    static const char* coda[] = {"", "", "", "", "n", "r", "s", "l", "th", "x", "m", "nd", "rn", "st", "k", "ss"};
    Rng r(seed);
    int n = r.irange(minSyl, maxSyl);
    std::string s;
    for (int i = 0; i < n; i++) {
        s += onset[r.next() % 32];
        s += nucleus[r.next() % 16];
        if (i == n - 1 || r.chance(0.3)) s += coda[r.next() % 16];
    }
    if (!s.empty()) s[0] = (char)toupper(s[0]);
    return s;
}

std::string romanNumeral(int n) {
    static const char* r[] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X",
                              "XI", "XII", "XIII", "XIV", "XV", "XVI", "XVII", "XVIII", "XIX", "XX"};
    if (n >= 1 && n <= 20) return r[n - 1];
    return std::to_string(n);
}

std::string catalogName(const char* prefix, uint64_t id) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s %04u-%03u", prefix, (unsigned)((id >> 20) % 10000), (unsigned)(id % 1000));
    return buf;
}
