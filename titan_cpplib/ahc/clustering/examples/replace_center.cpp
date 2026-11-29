/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/replace_center.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/euclidean_center_state.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<double, 2>> points{{0, 0}, {2, 0}, {10, 0}, {12, 0}};
    vector<array<double, 2>> centers{{1, 0}, {3, 0}};
    EuclideanCenterState state(points, centers);

    array<double, 2> candidate{11, 0};
    auto delta = state.prepare(1, candidate);  // 中心 1 を動かしたときの SSE の増分
    if (delta < 0) state.advance();
    else state.rollback();
    cout << state.total_cost() << '\n';
}
