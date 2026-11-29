/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/choose_medoids.cpp
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/kmedoids.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<vector<int>> distance{{0, 1, 5, 6}, {1, 0, 4, 5}, {5, 4, 0, 1}, {6, 5, 1, 0}};
    auto result = kmedoids_search(4, 2, [&](int i, int j) { return distance[i][j]; }, 1.0);

    for (int vertex : result.medoids) cout << vertex << ' ';
    cout << '\n';
}
