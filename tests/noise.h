// Random numbers for the drawn pictures, the same on every system. (The numbers of std::mt19937 are fixed by the
// standard, those of std::normal_distribution and std::uniform_real_distribution are not: libraries differ.)
#pragma once
#include <cmath>
#include <random>

struct Uniform {   // 53 bits from two numbers
    double a = 0, b = 1;
    Uniform(double from, double to) : a(from), b(to) {}
    double operator()(std::mt19937& rng) const {
        const double low = double(rng()), high = double(rng());
        const double u = (low + high * 4294967296.0) / 18446744073709551616.0;
        return a + (b - a) * (u < 1 ? u : std::nextafter(1.0, 0.0));
    }
};

struct Normal {   // Marsaglia's polar method; it makes two numbers at a time, and libraries differ in which one comes first
    double mean = 0, sd = 1;
    bool firstFirst = false;
    double spare = 0;
    bool has = false;
    Normal(double m, double s, bool first = false) : mean(m), sd(s), firstFirst(first) {}
    double operator()(std::mt19937& rng) {
        if (has) {
            has = false;
            return mean + sd * spare;
        }
        const Uniform uni(0, 1);
        double u, v, q;
        do {
            u = 2 * uni(rng) - 1;
            v = 2 * uni(rng) - 1;
            q = u * u + v * v;
        } while (q > 1 || q == 0);
        const double k = std::sqrt(-2 * std::log(q) / q);
        spare = (firstFirst ? v : u) * k, has = true;
        return mean + sd * (firstFirst ? u : v) * k;
    }
};
