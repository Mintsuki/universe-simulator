// Deterministic hashing and random number generation. Every procedural object
// derives its own seed from its parent's seed and an index, so the whole
// universe is a pure function of the user's seed.
#pragma once

#include <cstdint>
#include <cmath>
#include <string>

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
inline uint64_t hashCombine(uint64_t a, uint64_t b) { return splitmix64(a ^ splitmix64(b + 0x632BE59BD9B4E019ull)); }
inline uint64_t hashCombine(uint64_t a, uint64_t b, uint64_t c) { return hashCombine(hashCombine(a, b), c); }
inline uint64_t hashCombine(uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return hashCombine(hashCombine(a, b, c), d); }

inline uint64_t hashString(const std::string& s) {
    // Pure numbers are used as-is so "42" and 42 give the same universe.
    bool numeric = !s.empty() && s.size() < 20;
    for (char ch : s) if (ch < '0' || ch > '9') numeric = false;
    if (numeric) return std::stoull(s);
    uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; }
    return h;
}

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(splitmix64(seed ^ 0xA0761D6478BD642Full)) {}
    uint64_t next() {
        s += 0x9E3779B97F4A7C15ull;
        uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform() { return (double)(next() >> 11) * (1.0 / 9007199254740992.0); }
    double range(double a, double b) { return a + (b - a) * uniform(); }
    int irange(int a, int b) { return a + (int)(uniform() * (double)(b - a + 1)) % (b - a + 1); } // inclusive
    bool chance(double p) { return uniform() < p; }
    double normal() {
        double u1 = uniform(), u2 = uniform();
        if (u1 < 1e-300) u1 = 1e-300;
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
    }
    double logUniform(double a, double b) { return std::exp(range(std::log(a), std::log(b))); }
    int poisson(double lambda) {
        if (lambda <= 0) return 0;
        if (lambda > 40.0) {
            double v = lambda + std::sqrt(lambda) * normal();
            return v < 0 ? 0 : (int)std::lround(v);
        }
        double L = std::exp(-lambda), p = 1.0;
        int k = 0;
        do { k++; p *= uniform(); } while (p > L);
        return k - 1;
    }
    double rayleigh(double sigma) {
        double u = uniform();
        if (u < 1e-300) u = 1e-300;
        return sigma * std::sqrt(-2.0 * std::log(u));
    }
};
