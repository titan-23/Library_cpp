/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/euclidean_point_index.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/euclidean_kmeans.cpp"
using namespace std;
namespace titan23 {
/// @brief 固定したユークリッド点群の k-d 木。K-means++ の初期化と、行き先の中心までの二乗誤差の計算で使い回す
class EuclideanPointIndex {
    static constexpr int Block = 32;
    using S = SimdVec<double>;
    static_assert(Block >= S::LANES && Block % S::LANES == 0);
    struct Node {
        int l, r, left = -1, right = -1;
        double maximum = 0;
        long double sum = 0;
    };
    vector<Node> nodes_;
    vector<double> data_, lo_, hi_, weights_, center_;
    vector<int> order_, position_;
    vector<unsigned char> used_;
    int n_, d_;
    long double divisor_ = 1;
    double coord(int i, int a) const { return data_[((size_t)(i / Block) * d_ + a) * Block + i % Block]; }
    double lower(int id) const {
        double total = 0;
        const double* l = lo_.data() + (size_t)id * d_;
        const double* h = hi_.data() + (size_t)id * d_;
        for (int a = 0; a < d_; ++a) {
            double delta = max({l[a] - center_[a], center_[a] - h[a], 0.});
            total += delta * delta;
        }
        return total;
    }
    void sum_leaf(Node& node) {
        long double sum = 0;
        double greatest = 0;
        for (int i = node.l; i < node.r; ++i) {
            sum += weights_[i];
            greatest = max(greatest, weights_[i]);
        }
        if (divisor_ != 1) {
            sum = 0;
            for (int i = node.l; i < node.r; ++i)
                sum += (long double)weights_[i] / divisor_;
        }
        node.sum = sum;
        node.maximum = greatest;
    }
    void combine(Node& node) {
        node.sum = nodes_[node.left].sum + nodes_[node.right].sum;
        node.maximum = max(nodes_[node.left].maximum, nodes_[node.right].maximum);
    }
    // 直前の最近距離の最大値を、追加した中心までの下界が超える部分木は更新しない
    template <bool First> void update(int id) {
        auto& node = nodes_[id];
        if constexpr (!First) {
            if (!node.maximum)
                return;
            if (lower(id) > node.maximum * (1 + 8. * numeric_limits<double>::epsilon() * d_) +
                                8. * d_ * numeric_limits<double>::denorm_min())
                return;
        }
        if (node.left >= 0) {
            update<First>(node.left);
            update<First>(node.right);
            combine(node);
            return;
        }
        const double* tile = data_.data() + (size_t)node.l * d_;
        for (int j = 0; j < node.r - node.l; j += S::LANES) {
            auto sum = S::set1(0);
            for (int a = 0; a < d_; ++a) {
                auto dx = S::sub(S::loadu(tile + (size_t)a * Block + j), S::set1(center_[a]));
                sum = S::add(sum, S::mul_rounded(dx, dx));
            }
            if constexpr (!First) {
                auto old = S::loadu(weights_.data() + node.l + j);
                sum = S::select(S::lt(sum, old), sum, old);
            }
            S::storeu(weights_.data() + node.l + j, sum);
        }
        sum_leaf(node);
    }
    int draw(Random& rng) const {
        long double t = kmeans_detail::random_unit(rng) * nodes_[0].sum;
        int node = 0;
        while (nodes_[node].left >= 0) {
            int l = nodes_[node].left, r = nodes_[node].right;
            if (t < nodes_[l].sum || !nodes_[r].sum)
                node = l;
            else {
                t -= nodes_[l].sum;
                node = r;
            }
        }
        int last = -1;
        for (int i = nodes_[node].l; i < nodes_[node].r; ++i)
            if (weights_[i] > 0) {
                last = i;
                long double w = (long double)weights_[i] / divisor_;
                if (t < w)
                    return i;
                t -= w;
            }
        if (last < 0)
            throw logic_error("seed index: empty sampling interval");
        return last;
    }
    struct Row {
        const EuclideanPointIndex* index;
        int i;
        size_t size() const { return index->d_; }
        double operator[](size_t a) const { return index->coord(i, a); }
    };
    struct Rows {
        const EuclideanPointIndex& index;
        size_t size() const { return index.n_; }
        Row operator[](size_t i) const { return {&index, (int)i}; }
    };
    vector<int> next_labels_;
    kmeans_detail::CenterGrid2D grid_;
    bool wide_seeding_ = false, wide_query_ = false;
    // 高次元で候補をほとんど除けない場合は数回だけ全候補を SIMD で比較してから木を再評価する
    uint64_t query_work_ = 0;
    array<int, 2> probe_in_{}, previous_k_{};
    vector<long double> mean_, within_;
    vector<vector<int>> active_;
    vector<double> query_, middle_, extent_, middle_cost_;
    // 各節の先頭の点を原点とし、平均からの二乗誤差を子から親へ併合する
    void statistics() {
        if (!within_.empty())
            return;
        vector<long double> means(nodes_.size() * d_), inside(nodes_.size());
        for (int id = (int)nodes_.size() - 1; id >= 0; --id) {
            const auto& node = nodes_[id];
            auto* mean = means.data() + (size_t)id * d_;
            int size = node.r - node.l;
            if (node.left < 0) {
                for (int a = 0; a < d_; ++a) {
                    double origin = coord(node.l, a);
                    for (int i = node.l + 1; i < node.r; ++i)
                        mean[a] += (long double)coord(i, a) - origin;
                    mean[a] /= size;
                    for (int i = node.l; i < node.r; ++i) {
                        long double v = ((long double)coord(i, a) - origin) - mean[a];
                        inside[id] += v * v;
                    }
                }
            } else {
                const auto& left = nodes_[node.left];
                const auto& right = nodes_[node.right];
                int n1 = left.r - left.l, n2 = right.r - right.l;
                long double distance = 0;
                for (int a = 0; a < d_; ++a) {
                    long double m1 = means[(size_t)node.left * d_ + a], m2 = means[(size_t)node.right * d_ + a];
                    long double difference = ((long double)coord(right.l, a) - coord(left.l, a)) + (m2 - m1);
                    mean[a] = m1 + difference * n2 / size;
                    distance += difference * difference;
                }
                inside[id] = inside[node.left] + inside[node.right] + distance * n1 * n2 / size;
            }
        }
        middle_.resize(lo_.size());
        extent_.resize(lo_.size());
        for (size_t i = 0; i < lo_.size(); ++i) {
            middle_[i] = midpoint(lo_[i], hi_[i]);
            extent_[i] = max(middle_[i] - lo_[i], hi_[i] - middle_[i]);
        }
        mean_.swap(means);
        within_.swap(inside);
    }
    template <bool Labels, bool TrackWork = false>
    long double score_leaf(const Node& node, const vector<int>& candidates, vector<int>& result) {
        if constexpr (TrackWork)
            query_work_ += (uint64_t)(node.r - node.l) * candidates.size();
        long double sum = 0;
        const double* tile = data_.data() + (size_t)node.l * d_;
        constexpr int U = 4;
        for (int g = 0; g < node.r - node.l; g += U * S::LANES) {
            typename S::Vec nearest[U], cost[U];
            typename S::IVec chosen[U];
            for (int t = 0; t < U; ++t) {
                nearest[t] = S::set1(numeric_limits<double>::infinity());
                chosen[t] = S::iset1(-1);
            }
            for (int c : candidates) {
                const double* center = query_.data() + (size_t)c * d_;
                for (int t = 0; t < U; ++t)
                    cost[t] = S::set1(0);
                for (int a = 0; a < d_; ++a) {
                    auto x = S::set1(center[a]);
                    const double* row = tile + (size_t)a * Block + g;
                    for (int t = 0; t < U; ++t) {
                        auto v = S::sub(S::loadu(row + t * S::LANES), x);
                        cost[t] = S::add(cost[t], S::mul_rounded(v, v));
                    }
                }
                for (int t = 0; t < U; ++t) {
                    auto better = S::lt(cost[t], nearest[t]);
                    nearest[t] = S::select(better, cost[t], nearest[t]);
                    if constexpr (Labels)
                        chosen[t] = S::iselect(better, S::iset1(c), chosen[t]);
                }
            }
            for (int t = 0; t < U && g + t * S::LANES < node.r - node.l; ++t) {
                int i = g + t * S::LANES;
                double values[S::LANES];
                typename S::Idx ids[S::LANES];
                S::storeu(values, nearest[t]);
                if constexpr (Labels)
                    S::istoreu(ids, chosen[t]);
                for (int j = 0; j < min(S::LANES, node.r - node.l - i); ++j) {
                    if (isfinite(values[j]) && (!wide_query_ || values[j] >= numeric_limits<double>::min())) {
                        sum += values[j];
                        if constexpr (Labels)
                            result[order_[node.l + i + j]] = ids[j];
                    } else {
                        long double smallest = numeric_limits<long double>::infinity();
                        int nearest = -1;
                        for (int c : candidates) {
                            const double* center = query_.data() + (size_t)c * d_;
                            long double value = 0;
                            for (int a = 0; a < d_; ++a) {
                                long double delta = (long double)coord(node.l + i + j, a) - center[a];
                                value += delta * delta;
                            }
                            if (value < smallest) {
                                smallest = value;
                                nearest = c;
                            }
                        }
                        sum += smallest;
                        if constexpr (Labels)
                            result[order_[node.l + i + j]] = nearest;
                    }
                }
            }
        }
        return sum;
    }
    template <bool Labels, bool TrackWork = false> long double visit_query(int id, int depth, vector<int>& result) {
        const auto& node = nodes_[id];
        const auto& input = active_[depth];
        int owner = input.front();
        auto take = [&](int c) {
            if constexpr (Labels)
                for (int i = node.l; i < node.r; ++i)
                    result[order_[i]] = c;
            long double distance = 0;
            const auto* m = mean_.data() + (size_t)id * d_;
            const auto* center = query_.data() + (size_t)c * d_;
            for (int a = 0; a < d_; ++a) {
                long double v = ((long double)coord(node.l, a) - center[a]) + m[a];
                distance += v * v;
            }
            return within_[id] + (node.r - node.l) * distance;
        };
        if (input.size() == 1)
            return take(owner);
        if (node.left < 0 && input.size() <= 16)
            return score_leaf<Labels, TrackWork>(node, input, result);
        // 距離差は座標の一次関数。箱の中心から各軸の端へ動かしたときの変動幅で候補を除く
        if constexpr (TrackWork)
            query_work_ += uint64_t(input.size()) * 4 * S::LANES;
        const double* mid = middle_.data() + (size_t)id * d_;
        const double* half = extent_.data() + (size_t)id * d_;
        auto& remaining = active_[depth + 1];
        remaining.clear();
        double nearest = numeric_limits<double>::infinity();
        for (int c : input) {
            const double* x = query_.data() + (size_t)c * d_;
            double distance = 0;
            for (int a = 0; a < d_; ++a) {
                double delta = x[a] - mid[a];
                distance += delta * delta;
            }
            middle_cost_[c] = distance;
            if (distance < nearest) {
                nearest = distance;
                owner = c;
            }
        }
        const double* own = query_.data() + (size_t)owner * d_;
        double slack = 1 + 48. * d_ * numeric_limits<double>::epsilon();
        for (int c : input) {
            if (c == owner) {
                remaining.push_back(c);
                continue;
            }
            const double* rival = query_.data() + (size_t)c * d_;
            double variation = 0;
            for (int a = 0; a < d_; ++a)
                variation += half[a] * abs(rival[a] - own[a]);
            double limit = (nearest + 2 * variation) * slack + 48. * d_ * numeric_limits<double>::denorm_min();
            if (!isfinite(middle_cost_[c]) || !(middle_cost_[c] > limit))
                remaining.push_back(c);
        }
        if (remaining.size() == 1)
            return take(remaining[0]);
        if (node.left >= 0)
            return visit_query<Labels, TrackWork>(node.left, depth + 1, result) +
                   visit_query<Labels, TrackWork>(node.right, depth + 1, result);
        return score_leaf<Labels, TrackWork>(node, remaining, result);
    }
    template <bool Labels, class Center> long double evaluate(const vector<Center>& cs, vector<int>& labels) {
        if (cs.empty() || cs.size() > (size_t)numeric_limits<int>::max() || cs.size() > query_.max_size() / d_)
            throw invalid_argument("point index: invalid center count");
        wide_query_ = wide_seeding_;
        query_.resize(cs.size() * d_);
        middle_cost_.resize(cs.size());
        for (size_t c = 0; c < cs.size(); ++c) {
            if (cs[c].size() != (size_t)d_)
                throw invalid_argument("point index: invalid center dimension");
            for (int a = 0; a < d_; ++a) {
                double v = double(cs[c][a]);
                if (!isfinite(v))
                    throw invalid_argument("point index: nonfinite center");
                wide_query_ |= (abs(v) > 0x1p450 || (v != 0 && abs(v) < 0x1p-450));
                query_[c * d_ + a] = v;
            }
        }
        if constexpr (Labels)
            labels.resize(n_);
        // 点当たりの中心数が多い平面では、中心側の格子を使う方が候補を絞りやすい
        if (d_ == 2 && cs.size() >= 96 && (size_t)n_ < 8 * cs.size() && !wide_query_) {
            grid_.assign(cs);
            long double total = 0;
            for (int i = 0; i < n_; ++i) {
                double point[2] = {coord(i, 0), coord(i, 1)};
                auto [c, cost] = grid_.nearest_squared(point);
                total += cost;
                if constexpr (Labels)
                    labels[order_[i]] = c;
            }
            return total;
        }
        active_.resize(bit_width((unsigned)nodes_.size()) + 3);
        active_[0].resize(cs.size());
        iota(active_[0].begin(), active_[0].end(), 0);
        if (previous_k_[Labels] != (int)cs.size()) {
            previous_k_[Labels] = cs.size();
            probe_in_[Labels] = 0;
        }
        bool small = n_ <= 256 && cs.size() <= 16;
        long double answer = 0;
        query_work_ = 0;
        if (small || probe_in_[Labels] > 0) {
            for (const auto& node : nodes_)
                if (node.left < 0)
                    answer += score_leaf<Labels>(node, active_[0], labels);
            if (probe_in_[Labels] > 0)
                --probe_in_[Labels];
        } else {
            statistics();
            if (d_ >= 8) {
                answer = visit_query<Labels, true>(0, 0, labels);
                if (query_work_ > double(n_) * cs.size() * 1.2)
                    probe_in_[Labels] = 15;
            } else
                answer = visit_query<Labels, false>(0, 0, labels);
        }
        if (!isfinite(answer))
            throw overflow_error("point index: nonfinite cost");
        return answer;
    }

    void rescale() {
        divisor_ = nodes_[0].maximum;
        if (!isfinite(divisor_))
            throw overflow_error("seed index: nonfinite squared distance");
        if (!divisor_)
            divisor_ = 1;
        for (int j = (int)nodes_.size() - 1; j >= 0; --j) {
            auto& node = nodes_[j];
            if (node.left < 0)
                sum_leaf(node);
            else
                combine(node);
        }
    }

public:
    /// @brief 座標をコピーして構築する。元の点配列を破棄しても使用できる
    template <class Point> explicit EuclideanPointIndex(const vector<Point>& points) {
        euclidean_kmeans_detail::check_points(points, 1);
        n_ = points.size();
        d_ = points[0].size();
        int blocks = (n_ - 1) / Block + 1;
        size_t node_count = 2 * (size_t)blocks - 1, padded = (size_t)blocks * Block;
        if (padded > data_.max_size() / d_ || node_count > lo_.max_size() / d_)
            throw length_error("seed index: table too large");
        data_.assign(padded * d_, 0);
        lo_.resize(node_count * d_);
        hi_.resize(node_count * d_);
        nodes_.reserve(node_count);
        order_.resize(n_);
        position_.resize(n_);
        iota(order_.begin(), order_.end(), 0);
        weights_.resize(padded);
        center_.resize(d_);
        auto build = [&](auto&& self, int l, int r) -> int {
            int id = nodes_.size();
            nodes_.push_back({l, r});
            auto& v = nodes_[id];
            double* lo = lo_.data() + (size_t)id * d_;
            double* hi = hi_.data() + (size_t)id * d_;
            if (r - l > Block) {
                int sample = min(24, r - l), axis = 0;
                double maxspan = -1;
                for (int a = 0; a < d_; ++a) {
                    double low = double(points[order_[l]][a]), high = low;
                    for (int j = 1; j < sample; ++j) {
                        double x = double(points[order_[l + (long long)j * (r - l) / sample]][a]);
                        low = min(low, x);
                        high = max(high, x);
                    }
                    if (high - low > maxspan) {
                        axis = a;
                        maxspan = high - low;
                    }
                }
                int groups = (r - l - 1) / Block + 1, m = l + groups / 2 * Block;
                nth_element(order_.begin() + l, order_.begin() + m, order_.begin() + r, [&](int x, int y) {
                    return pair{double(points[x][axis]), x} < pair{double(points[y][axis]), y};
                });
                v.left = self(self, l, m);
                v.right = self(self, m, r);
                for (int a = 0; a < d_; ++a) {
                    lo[a] = min(lo_[(size_t)v.left * d_ + a], lo_[(size_t)v.right * d_ + a]);
                    hi[a] = max(hi_[(size_t)v.left * d_ + a], hi_[(size_t)v.right * d_ + a]);
                }
            } else {
                for (int a = 0; a < d_; ++a) {
                    double low = double(points[order_[l]][a]), high = low;
                    for (int i = l; i < r; ++i) {
                        double x = double(points[order_[i]][a]);
                        wide_seeding_ |= (abs(x) > 0x1p450 || (x != 0 && abs(x) < 0x1p-450));
                        data_[(size_t)l * d_ + (size_t)a * Block + i - l] = x;
                        low = min(low, x);
                        high = max(high, x);
                    }
                    lo[a] = low;
                    hi[a] = high;
                }
                for (int i = l; i < r; ++i)
                    position_[order_[i]] = i;
            }
            return id;
        };
        build(build, 0, n_);
        used_.resize(n_);
    }
    /// @brief 各点から最近中心への二乗距離の和を返す。空の組を許す
    template <class Center> long double assignment_cost(const vector<Center>& centers) {
        return evaluate<false>(centers, next_labels_);
    }
    /// @brief 二乗距離の和を返し、入力順の所属を labels に保存する。同距離なら中心番号の小さい方を選ぶ
    template <class Center> long double assign(const vector<Center>& centers, vector<int>& labels) {
        long double cost = evaluate<true>(centers, next_labels_);
        labels.swap(next_labels_);
        return cost;
    }

private:
    // 指数の幅が大きい点群では、共通倍率を掛けて long double で D² を求める
    vector<int> wide_seed_slots(int k, uint32_t seed, int trials, int voters) const {
        Random random(seed);
        vector<int> result;
        result.reserve(k);
        vector<unsigned char> used(n_);
        vector<long double> normalized((size_t)n_ * d_), weight(n_, numeric_limits<long double>::infinity()), cdf(n_);
        long double maximum = 0;
        for (int a = 0; a < d_; ++a)
            maximum = max({maximum, abs((long double)lo_[a]), abs((long double)hi_[a])});
        int e = maximum ? ilogb(maximum) : 0;
        for (int i = 0; i < n_; ++i)
            for (int a = 0; a < d_; ++a)
                normalized[(size_t)i * d_ + a] = scalbn((long double)coord(i, a), -e);
        auto squared = [&](int a, int b) {
            long double value = 0;
            const auto* x = normalized.data() + (size_t)a * d_;
            const auto* y = normalized.data() + (size_t)b * d_;
            for (int z = 0; z < d_; ++z) {
                long double delta = x[z] - y[z];
                value += delta * delta;
            }
            return value;
        };
        int h = position_[random.randrange(n_)];
        vector<int> choices(min(n_, trials)), sample(voters > 0 && voters < n_ ? voters : 0);
        for (int c = 0; c < k; ++c) {
            result.push_back(h);
            used[h] = 1;
            if (c + 1 == k)
                break;
            long double sum = 0;
            for (int i = 0; i < n_; ++i) {
                weight[i] = min(weight[i], squared(i, h));
                sum += weight[i];
                cdf[i] = sum;
            }
            if (!sum) {
                kmeans_detail::draw_zero_weight_points(
                    used, n_ - c - 1, k - c - 1, random, [] { return false; }, [&](int i) { result.push_back(i); });
                break;
            }
            auto draw = [&] {
                long double t = kmeans_detail::random_unit(random) * sum;
                auto it = upper_bound(cdf.begin(), cdf.end(), t);
                if (it != cdf.end())
                    return int(it - cdf.begin());
                int i = n_ - 1;
                while (!weight[i])
                    --i;
                return i;
            };
            for (int& i : choices)
                i = draw();
            h = choices[0];
            if (choices.size() == 1 || all_of(choices.begin(), choices.end(), [&](int x) { return x == h; }))
                continue;
            for (int& i : sample)
                i = draw();
            long double best = -1;
            for (int next : choices) {
                long double gain = 0;
                for (int t = 0; t < (sample.empty() ? n_ : (int)sample.size()); ++t) {
                    int i = sample.empty() ? t : sample[t];
                    if (weight[i] == 0)
                        continue;
                    long double dist = squared(i, next);
                    if (dist < weight[i])
                        gain += sample.empty() ? weight[i] - dist : (weight[i] - dist) / weight[i];
                }
                if (gain > best) {
                    best = gain;
                    h = next;
                }
            }
        }
        return result;
    }
    vector<int> seed_slots(int k, uint32_t seed, int trials, int voters) {
        kmeans_detail::check_lloyd_input(n_, k, 1);
        if (trials < 1 || voters < 0)
            throw invalid_argument("seed index: invalid trials or sample");
        if (wide_seeding_)
            return wide_seed_slots(k, seed, trials, voters);
        Random random(seed);
        int selected = position_[random.randrange(n_)];
        divisor_ = 1;
        fill(used_.begin(), used_.end(), 0);
        vector<int> result;
        result.reserve(k);
        auto emit = [&](int i) { result.push_back(i); };
        Rows view{*this};
        for (int c = 0; c < k; ++c) {
            used_[selected] = 1;
            emit(selected);
            if (c + 1 == k)
                break;
            for (int a = 0; a < d_; ++a)
                center_[a] = coord(selected, a);
            if (!c)
                update<true>(0);
            else
                update<false>(0);
            if (!isfinite(nodes_[0].sum) || (nodes_[0].sum == 0 && nodes_[0].maximum > 0))
                rescale();
            if (nodes_[0].sum == 0) {
                kmeans_detail::draw_zero_weight_points(
                    used_, n_ - c - 1, k - c - 1, random, [] { return false; }, emit);
                break;
            }
            selected = kmeans_detail::greedy_candidate(
                view, weights_, [&] { return draw(random); }, trials, voters, [] { return false; });
        }
        return result;
    }

public:
    /// @brief K-means++ の初期中心として選んだ k 個の入力点番号を返す。trials > 1 なら複数候補を比較する
    vector<int> kmeans_pp_indices(int k, uint32_t seed = 0, int trials = 1, int sample_size = 96) {
        auto slots = seed_slots(k, seed, trials, sample_size);
        for (int& i : slots)
            i = order_[i];
        return slots;
    }
    /// @brief K-means++ の初期中心を座標で返す。sample_size=0 では候補の利得を全点で比較する
    vector<vector<double>> kmeans_pp_centers(int k, uint32_t seed = 0, int trials = 1, int sample_size = 96) {
        auto slots = seed_slots(k, seed, trials, sample_size);
        vector<vector<double>> centers(k, vector<double>(d_));
        for (int c = 0; c < k; ++c)
            for (int a = 0; a < d_; ++a)
                centers[c][a] = coord(slots[c], a);
        return centers;
    }
};
}
