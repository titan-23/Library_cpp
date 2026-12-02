/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_partition.cpp
#pragma once
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>
using namespace std;
namespace titan23 {
/// @brief 各点の所属、各クラスタに所属する点の列、列内の位置を管理する
/// TITAN_DEBUG を定義すると点とクラスタの番号が範囲内かを確認する
class ClusteringPartition {
public:
    /// @brief point_count 点を cluster_count 個のクラスタに分ける所属 labels から構築する / O(n + k)
    ClusteringPartition(int point_count, int cluster_count, vector<int> labels)
        : labels_(move(labels)), members_(checked_cluster_size(point_count, cluster_count)), position_in_cluster_((size_t)point_count) {
        if (labels_.size() != (size_t)point_count) throw invalid_argument("ClusteringPartition: labels.size() must equal point_count");
        for (int point = 0; point < point_count; ++point) {
            int cluster = labels_[point];
            if (cluster < 0 || cluster >= cluster_count) throw invalid_argument("ClusteringPartition: label is out of range");
            position_in_cluster_[point] = (int)members_[cluster].size();
            members_[cluster].push_back(point);
        }
    }

    int point_count() const { return (int)labels_.size(); }
    int cluster_count() const { return (int)members_.size(); }
    /// @brief 点 point の所属を返す / O(1)
    int label(int point) const {
#ifdef TITAN_DEBUG
        check_point(point);
#endif
        return labels_[point];
    }
    /// @brief クラスタ cluster の点数を返す / O(1)
    int cluster_size(int cluster) const {
#ifdef TITAN_DEBUG
        check_cluster(cluster);
#endif
        return (int)members_[cluster].size();
    }
    /// @brief 点 point の members(label(point)) 内の位置を返す / O(1)
    int position_in_cluster(int point) const {
#ifdef TITAN_DEBUG
        check_point(point);
#endif
        return position_in_cluster_[point];
    }
    /// @brief 全点の所属を返す / O(1)
    const vector<int>& labels() const { return labels_; }
    /// @brief クラスタ cluster に所属する点の列を返す / 順序は更新で変化する / O(1)
    const vector<int>& members(int cluster) const {
#ifdef TITAN_DEBUG
        check_cluster(cluster);
#endif
        return members_[cluster];
    }

    /// @brief 指定した組のメンバー用の領域をあらかじめ確保する
    void reserve_members(int cluster, int capacity) {
        check_cluster(cluster);
        if (capacity < 0 || capacity > point_count())
            throw invalid_argument("ClusteringPartition: invalid capacity");
        members_[cluster].reserve(capacity);
    }

    /// @brief 点 point を target_cluster へ移動する / O(1)
    void move_point(int point, int target_cluster) {
#ifdef TITAN_DEBUG
        check_point(point);
        check_cluster(target_cluster);
#endif
        int source_cluster = labels_[point];
        if (source_cluster == target_cluster) return;
        members_[target_cluster].push_back(point);
        int source_position = position_in_cluster_[point];
        int moved_point = members_[source_cluster].back();
        members_[source_cluster][source_position] = moved_point;
        position_in_cluster_[moved_point] = source_position;
        members_[source_cluster].pop_back();
        labels_[point] = target_cluster;
        position_in_cluster_[point] = (int)members_[target_cluster].size() - 1;
    }

    /// @brief point1 と point2 の所属を入れ替える / 同じクラスタなら何もしない / O(1)
    void swap_points(int point1, int point2) {
#ifdef TITAN_DEBUG
        check_point(point1);
        check_point(point2);
#endif
        int cluster1 = labels_[point1];
        int cluster2 = labels_[point2];
        if (cluster1 == cluster2) return;
        int position1 = position_in_cluster_[point1];
        int position2 = position_in_cluster_[point2];
        members_[cluster1][position1] = point2;
        members_[cluster2][position2] = point1;
        labels_[point1] = cluster2;
        labels_[point2] = cluster1;
        position_in_cluster_[point1] = position2;
        position_in_cluster_[point2] = position1;
    }

    /// @brief point1 を point2 のクラスタへ、point2 を point3 のクラスタへ、point3 を point1 のクラスタへ移動する / O(1)
    /// 3 点の所属は互いに異なること
    /// 2 点の所属が同じなら invalid_argument を投げる
    void cycle_points(int point1, int point2, int point3) {
#ifdef TITAN_DEBUG
        check_point(point1);
        check_point(point2);
        check_point(point3);
#endif
        int cluster1 = labels_[point1];
        int cluster2 = labels_[point2];
        int cluster3 = labels_[point3];
        if (cluster1 == cluster2 || cluster2 == cluster3 || cluster3 == cluster1) throw invalid_argument("ClusteringPartition::cycle_points: points must belong to distinct clusters");
        int position1 = position_in_cluster_[point1];
        int position2 = position_in_cluster_[point2];
        int position3 = position_in_cluster_[point3];
        members_[cluster1][position1] = point3;
        members_[cluster2][position2] = point1;
        members_[cluster3][position3] = point2;
        labels_[point1] = cluster2;
        labels_[point2] = cluster3;
        labels_[point3] = cluster1;
        position_in_cluster_[point1] = position2;
        position_in_cluster_[point2] = position3;
        position_in_cluster_[point3] = position1;
    }

private:
    template <class> friend class ClusteringRefiner;
    // ids は選んだ組の全頂点、destinations は groups 内の番号。採択前に各組自身の領域を確保する。
    void replace_members(const vector<int>& groups, const vector<int>& ids, const vector<int>& destinations,
                         const vector<int>& sizes) {
        for (size_t j = 0; j < groups.size(); ++j)
            members_[groups[j]].reserve(sizes[j]);
        for (int c : groups)
            members_[c].clear();
        for (size_t j = 0; j < ids.size(); ++j) {
            int point = ids[j], c = groups[destinations[j]];
            labels_[point] = c;
            position_in_cluster_[point] = members_[c].size();
            members_[c].push_back(point);
        }
    }

    vector<int> labels_;
    vector<vector<int>> members_;
    vector<int> position_in_cluster_;

    static size_t checked_cluster_size(int point_count, int cluster_count) {
        if (point_count <= 0)
            throw invalid_argument("ClusteringPartition: point_count must be positive");
        if (cluster_count <= 0)
            throw invalid_argument("ClusteringPartition: cluster_count must be positive");
        return (size_t)cluster_count;
    }

    void check_point(int point) const {
        if (point < 0 || point >= point_count())
            throw out_of_range("ClusteringPartition: point is out of range");
    }

    void check_cluster(int cluster) const {
        if (cluster < 0 || cluster >= cluster_count()) throw out_of_range("ClusteringPartition: cluster is out of range");
    }
};
}
