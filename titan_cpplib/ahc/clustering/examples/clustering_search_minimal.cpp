/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/clustering_search_minimal.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<int, 2>> points{{0, 0}, {1, 0}, {2, 0}, {10, 0}};
    auto result = clustering_search(points, 2, 1.0);  // 2 組、探索予算 1 ms
    for (int label : result.labels) cout << label << ' ';
    cout << '\n';
}
