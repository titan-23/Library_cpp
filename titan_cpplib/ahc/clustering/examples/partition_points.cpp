/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/partition_points.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> points{{0, 0}, {2, 0}, {10, 0}, {12, 0}};
    vector<int> sizes{2, 2};
    auto result = clustering_search(points, sizes, 1.0);  // 探索時間は 1 ms

    for (int label : result.labels) cout << label << ' ';
    cout << '\n' << result.total_cost << '\n';
}
