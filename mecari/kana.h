// Character trigram evidence from the unpaired katakana list.
// All input readings use the compact byte representation of U+30xx.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace hanezu {
// The inventory counts characters, not morae. Initial and final boundary
// tokens make word-final and internal long vowels distinguishable. Back off
// from each trigram to a smoothed bigram, then to the marginal distribution.
// The model is derived in memory. No extra dictionary is serialized.
class KanaTrigrams {
  static constexpr int N = 87;  // sentinel, kana and long mark
  std::vector<uint32_t> uni, bi, tri;
  uint64_t mass = 0;
  static int id(unsigned char c) {
    return c == 0xfc ? 85 : (c >= 0xa1 && c <= 0xf4 ? c - 0xa0 : 86);
  }

 public:
  static constexpr int dimension = 12;
  void clear() {
    mass = 0;
    uni.assign(N, 0);
    bi.assign(N * N, 0);
    tri.assign(N * N * N, 0);
  }
  void observe(std::string_view x, int weight) {
    if (!weight || x.empty() || x.size() > 32) return;
    int i = 0, j = 0;
    for (size_t p = 0; p <= x.size(); p++) {
      int k = p == x.size() ? 0 : id(x[p]);
      tri[(i * N + j) * N + k] += weight;
      bi[j * N + k] += weight;
      uni[k] += weight;
      mass += weight;
      i = j;
      j = k;
    }
  }
  std::array<float, dimension> features(std::string_view x) const {
    int i = 0, j = 0;
    double total = 0, first = 0, last = 0, worst = 0, second = 0, bi_score = 0,
           unique = 0, low = 0, rare = 0, bad = 0, bad_pair = 0, log_count = 0;
    if (!mass || x.empty()) return {};
    double n = x.size() + 1;
    for (size_t p = 0; p <= x.size(); p++) {
      int k = p == x.size() ? 0 : id(x[p]);
      double unigram = (uni[k] + .05) / (mass + .05 * N);
      double count2 = bi[j * N + k], count3 = tri[(i * N + j) * N + k];
      double bigram = (count2 + 10 * unigram) / (uni[j] + 10);
      double trigram =
          (count3 + 24 * bigram) / (p == 0 ? uni[0] + 24 : bi[i * N + j] + 24);
      double l = std::log(trigram);
      if (!p) first = l;
      if (p + 1 == x.size() || p == x.size()) last += l;
      second = std::min(second, std::max(l, worst));
      worst = std::min(worst, l);
      total += l;
      bi_score += std::log(bigram);
      unique += std::log(unigram);
      low += (l < -6.5);
      rare += std::max(0., -5.5 - l);
      bad += (count3 == 0);
      bad_pair += (count2 == 0);
      log_count += std::log(count3 + 1.);
      i = j;
      j = k;
    }
    return {float(total),        float(total / n),      float(first),
            float(last),         float(worst),          float(second),
            float(bi_score / n), float(unique / n),     float(low),
            float(rare),         float(bad + bad_pair), float(log_count / n)};
  }
};
}  // namespace hanezu
