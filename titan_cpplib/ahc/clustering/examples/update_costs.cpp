/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/update_costs.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/dynamic_clustering_assignment.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> cost{{0, 8}, {1, 7}, {8, 0}, {7, 1}};
    vector<int> sizes{2, 2};
    DynamicClusteringAssignment state(sizes, [&](int i, int c) { return cost[i][c]; });
    cout << state.total_cost() << '\n';  // 変更前の最小コストは 2

    cost[0] = {10, 0};
    state.set_row(0, [&](int c) { return cost[0][c]; });
    cout << state.total_cost() << '\n';  // 変更後は 8
}
