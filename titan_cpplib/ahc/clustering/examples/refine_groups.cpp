/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/refine_groups.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_refiner.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> points{{0, 0}, {1, 0}, {10, 0}, {11, 0}, {30, 0}, {31, 0}};
    vector<int> labels{0, 1, 0, 1, 2, 2};
    auto ranges = make_exact_clustering_size_ranges({2, 2, 2});
    ClusteringRefiner state(points, labels, ranges);

    vector<vector<int>> groups_to_try{{0, 1}, {1, 2}};
    for (const auto& groups : groups_to_try) {
        state.improve_groups(groups, 0.5);  // 1 回につき 0.5 ms、改善した分割を採択
    }
    for (int label : state.partition().labels()) cout << label << ' ';
    cout << '\n' << state.total_cost() << '\n';
}
