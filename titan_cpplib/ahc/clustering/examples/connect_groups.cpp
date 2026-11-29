/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/connect_groups.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_forest_2d.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> points{{0, 0}, {0, 1}, {8, 0}, {8, 1}, {8, 2}};
    vector<int> sizes{2, 3};
    auto result = clustering_forest_2d(points, sizes, 1.0);

    for (auto [u, v] : result.edges) cout << u << ' ' << v << '\n';
}
