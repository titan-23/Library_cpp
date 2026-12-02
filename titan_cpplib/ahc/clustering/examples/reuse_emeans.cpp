/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/examples/reuse_emeans.cpp
#include <array>
#include <iostream>
#include <vector>
#include "titan_cpplib/ahc/clustering/emeans.cpp"
using namespace std;
using namespace titan23;

int main() {
    vector<array<double, 2>> points{{0, 0}, {2, 0}, {10, 0}, {12, 0}};
    EMeansWorkspace work;
    auto result = work.fit(points, 2);
    cout << result.total_cost << '\n';

    points[0] = {0, 2};
    result = work.fit_from_centers(points, result.centers);
    cout << result.total_cost << '\n';
}
