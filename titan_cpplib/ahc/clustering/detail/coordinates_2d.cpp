/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/coordinates_2d.cpp
#pragma once
#include <cstddef>
#include <stdexcept>
#include <tuple>
using namespace std;
namespace titan23::clustering_detail {
template <size_t Axis> struct Coordinate2D {
    template <class Point> auto operator()(const Point& p) const {
        if constexpr (requires { p[Axis]; }) {
            if constexpr (requires { p.size(); })
                if (p.size() < 2)
                    throw invalid_argument("clustering: two coordinates required");
            return p[Axis];
        } else if constexpr (requires {
                                 p.x;
                                 p.y;
                             }) {
            if constexpr (Axis == 0)
                return p.x;
            else
                return p.y;
        } else
            return get<Axis>(p);
    }
};
}
