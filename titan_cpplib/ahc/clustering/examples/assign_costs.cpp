/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/assign_costs.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_auction.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> cost{{0, 8}, {1, 7}, {8, 0}, {7, 1}};
    vector<int> sizes{2, 2};
    auto result = clustering_auction_assignment(sizes, [&](int i, int c) { return cost[i][c]; });

    for (int label : result.labels) cout << label << ' ';
    cout << '\n' << result.total_cost << '\n';
}
