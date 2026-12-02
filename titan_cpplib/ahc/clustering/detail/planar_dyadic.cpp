/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/planar_dyadic.cpp
#pragma once
#include <boost/multiprecision/cpp_int.hpp>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include "titan_cpplib/ahc/clustering/detail/planar_sweep.cpp"
using namespace std;

namespace titan23::planar_two_means_detail {
using DyadicInteger = boost::multiprecision::cpp_int;

// 各座標を mantissa * 2^exponent として正確に取り出す。整数座標との混在にも対応する
struct DyadicCoordinate {
    __int128 mantissa;
    int exponent;
    template <class T> static DyadicCoordinate read(T value) {
        if constexpr (is_integral_v<T>) {
            static_assert(sizeof(T) <= 8);
            return {(__int128)value, 0};
        } else {
            static_assert(is_floating_point_v<T> && numeric_limits<T>::radix == 2 && numeric_limits<T>::digits < 127);
            if (!isfinite(value))
                throw invalid_argument("two means: nonfinite coordinate");
            if (value == 0)
                return {0, 0};
            int e;
            T fraction = frexp(value, &e);
            return {(__int128)scalbn(fraction, numeric_limits<T>::digits), e - numeric_limits<T>::digits};
        }
    }
};
inline long double dyadic_ratio(const DyadicInteger& value, long long den, int exp) {
    if (value == 0)
        return 0;
    DyadicInteger mag = value < 0 ? -value : value;
    int drop = max(0, (int)boost::multiprecision::msb(mag) - numeric_limits<long double>::digits - 3);
    long double v = ldexp((long double)(mag >> drop) / den, exp + drop);
    if (!isfinite(v))
        throw overflow_error("two means: result does not fit in long double");
    return value < 0 ? -v : v;
}
template <class Sum, class Axis, class Solver, class Stop>
PlanarTwoMeansResult finish_dyadic(const vector<array<Axis, 2>>& coords, const array<DyadicInteger, 2>& origin,
                                   int base_exp, int common, int low, int high, int bits, Stop stop, uint32_t seed,
                                   Solver solver) {
    auto result = solver(coords, low, high, bits, stop, seed);
    array<array<Sum, 2>, 2> sums{};
    Sum squares = 0;
    for (size_t i = 0; i < coords.size(); ++i)
        for (int a = 0; a < 2; ++a) {
            Sum v = coords[i][a];
            sums[result.labels[i]][a] += v;
            squares += v * v;
        }
    long long den = (long long)result.sizes[0] * result.sizes[1];
    Sum numerator = squares * den;
    for (int c = 0; c < 2; ++c)
        for (int a = 0; a < 2; ++a) {
            const auto& v = sums[c][a];
            numerator -= v * v * result.sizes[1 - c];
            DyadicInteger absolute = origin[a] * result.sizes[c] + (DyadicInteger(v) << common);
            result.centers[c][a] = dyadic_ratio(absolute, result.sizes[c], base_exp);
        }
    result.total_cost = dyadic_ratio(DyadicInteger(numerator), den, 2 * (base_exp + common));
    return result;
}
template <class Points, class X, class Y, class Stop, class Solver>
PlanarTwoMeansResult solve_dyadic(const Points& points, int low, int high, X& x, Y& y, Stop stop, uint32_t seed,
                                  Solver solver) {
    using Int = DyadicInteger;
    int n = points.size(), base_exp = numeric_limits<int>::max();
    vector<array<DyadicCoordinate, 2>> raw(n);
    for (int i = 0; i < n; ++i) {
        raw[i] = {DyadicCoordinate::read(x(points[i])), DyadicCoordinate::read(y(points[i]))};
        for (auto v : raw[i])
            if (v.mantissa)
                base_exp = min(base_exp, v.exponent);
    }
    if (base_exp == numeric_limits<int>::max())
        base_exp = 0;
    int absolute_bits = 0, nb = bit_width((unsigned)n);
    for (const auto& row : raw)
        for (auto v : row)
            if (v.mantissa)
                absolute_bits =
                    max(absolute_bits, bits128(v.mantissa < 0 ? -v.mantissa : v.mantissa) + v.exponent - base_exp);
    if (absolute_bits < 126) {
        vector<array<__int128, 2>> coords(n);
        array<__int128, 2> minimum{};
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a) {
                auto v = raw[i][a];
                coords[i][a] = v.mantissa ? v.mantissa * (__int128(1) << (v.exponent - base_exp)) : 0;
                if (!i || coords[i][a] < minimum[a])
                    minimum[a] = coords[i][a];
            }
        __uint128_t mask = 0;
        for (auto& xy : coords)
            for (int a = 0; a < 2; ++a) {
                xy[a] -= minimum[a];
                mask |= (__uint128_t)xy[a];
            }
        int common = !mask ? 0 : uint64_t(mask) ? countr_zero(uint64_t(mask)) : 64 + countr_zero(uint64_t(mask >> 64));
        int bits = bits128(mask) - common;
        if (bits + 2 * nb + 1 < 127 && bits + nb + 24 < 127) {
            if (common)
                for (auto& xy : coords)
                    for (auto& v : xy)
                        v >>= common;
            array<Int, 2> origin{Int(minimum[0]), Int(minimum[1])};
            int width = 2 * bits + 3 * nb + 2;
            if (width < 127)
                return finish_dyadic<__int128>(coords, origin, base_exp, common, low, high, bits, stop, seed, solver);
            if (width < 255)
                return finish_dyadic<boost::multiprecision::int256_t>(coords, origin, base_exp, common, low, high, bits,
                                                                      stop, seed, solver);
            return finish_dyadic<boost::multiprecision::int512_t>(coords, origin, base_exp, common, low, high, bits,
                                                                  stop, seed, solver);
        }
    }
    vector<array<Int, 2>> exact(n);
    array<Int, 2> origin;
    for (int i = 0; i < n; ++i)
        for (int a = 0; a < 2; ++a) {
            auto v = raw[i][a];
            if (v.mantissa)
                exact[i][a] = Int(v.mantissa) << (v.exponent - base_exp);
            if (i == 0 || exact[i][a] < origin[a])
                origin[a] = exact[i][a];
        }
    int common = numeric_limits<int>::max(), highest = 0;
    for (auto& xy : exact)
        for (int a = 0; a < 2; ++a) {
            xy[a] -= origin[a];
            if (xy[a] != 0) {
                common = min(common, (int)boost::multiprecision::lsb(xy[a]));
                highest = max(highest, (int)boost::multiprecision::msb(xy[a]) + 1);
            }
        }
    if (common == numeric_limits<int>::max())
        common = 0;
    int bits = highest - common;
    if (common)
        for (auto& xy : exact)
            for (auto& v : xy)
                v >>= common;
    if (bits + 2 * nb + 1 < 127 && bits + nb + 24 < 127) {
        vector<array<__int128, 2>> native(n);
        for (int i = 0; i < n; ++i)
            native[i] = {(__int128)exact[i][0], (__int128)exact[i][1]};
        return finish_dyadic<boost::multiprecision::int512_t>(native, origin, base_exp, common, low, high, bits, stop,
                                                              seed, solver);
    }
    return finish_dyadic<Int>(exact, origin, base_exp, common, low, high, bits, stop, seed, solver);
}
}
