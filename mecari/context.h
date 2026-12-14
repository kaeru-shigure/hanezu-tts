// Residual CTC model for candidate generation and scoring. It accepts an
// English spelling with an optional sequence of aligned CMUdict phones.
// Weights are int8 with one scale per output channel on disk.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace hanezu {
class Context {
  static constexpr int V = 86;  // blank, U+30A1..U+30F4, long vowel
  static char symbol(int c) { return char(c == 85 ? 0xfc : 0xa0 + c); }
  struct Matrix {
    int width = 0, height = 0;
    std::vector<float> w, bias;
    template <class R>
    void read(R& input, int h, int n, bool affine = true) {
      width = n;
      height = h;
      w.resize(h * n);
      bias.resize(h);
      for (int i = 0; i < h; ++i) {
        float scale = input.template get<float>();
        for (int j = 0; j < n; ++j) {
          float weight = input.template get<int8_t>() * scale;
          w[affine ? j * h + i : i * n + j] = weight;
        }
      }
      if (affine)
        for (float& v : bias) v = input.template get<float>();
    }
    void project(const float* x, float* y) const {
      // Tile only independent output channels. Accumulation order
      // within a channel is identical to that of the scalar reference.
      constexpr int block = 4;
      int i = 0;
      for (; i + block <= height; i += block) {
        std::array<float, block> sum;
        std::copy_n(bias.data() + i, block, sum.begin());
        for (int j = 0; j < width; ++j) {
          const float* p = w.data() + j * height + i;
          const float input = x[j];
          for (int k = 0; k < block; ++k) sum[k] += input * p[k];
        }
        std::copy_n(sum.begin(), block, y + i);
      }
      for (; i < height; ++i) {
        float acc = bias[i];
        for (int j = 0; j < width; ++j) acc += x[j] * w[j * height + i];
        y[i] = acc;
      }
    }
    const float* at(int index) const { return w.data() + width * index; }
  };
  struct Norm {
    std::vector<float> scale, offset;
    template <class R>
    void read(R& input, int h) {
      scale.resize(h);
      offset.resize(h);
      for (float& v : scale) v = input.template get<float>();
      for (float& v : offset) v = input.template get<float>();
    }
    void apply(float* y) const {
      float mean = 0, s = 0;
      int h = scale.size();
      for (int i = 0; i < h; ++i) mean += y[i];
      mean /= h;
      for (int i = 0; i < h; ++i) s += (y[i] - mean) * (y[i] - mean);
      float r = 1.f / std::sqrt(s / h + 1e-5f);
      for (int i = 0; i < h; ++i)
        y[i] = (y[i] - mean) * r * scale[i] + offset[i];
    }
  };
  struct Layer {
    Matrix mat;
    Norm norm;
  };
  int h = 0;
  Matrix embeddings, output;
  std::vector<Layer> layers;
  Norm finish;

 public:
  struct Scores {
    std::vector<std::array<float, V>> prob;
    // The likelihood sums all paths, including blanks between identical
    // kana. Each time step may stay, advance by one, or skip a blank.
    double score(std::string_view k) const {
      if (k.empty() || k.size() > prob.size()) return -180.;
      const int m = int(k.size()) * 2 + 1;
      std::vector<double> a(m);
      std::vector<int> labels(m);
      for (int j = 1; j < m; j += 2) {
        int c = uint8_t(k[j / 2]);
        int v = c == 0xfc ? 85 : c - 0xa0;
        if (v <= 0 || v >= V) return -180.;
        labels[j] = v;
      }
      a[0] = 1.;
      int end = 0;
      for (const auto& frame : prob) {
        end = std::min(end + 2, m - 1);
        for (int j = end; j >= 0; --j) {
          double s = a[j];
          if (j) s += a[j - 1];
          if (j >= 2 && labels[j] && labels[j] != labels[j - 2]) s += a[j - 2];
          a[j] = s * frame[labels[j]];
        }
      }
      return std::max(-180., std::log(std::max(1e-100, a[m - 1] + a[m - 2])));
    }
    // CTC prefix beam with separate blank and nonblank paths.
    std::vector<std::string> best(int width) const {
      struct State {
        std::string k;
        double b = 0., t = 0.;
        double mass() const { return b + t; }
      };
      std::vector<State> beam(1), next;
      beam[0].b = 1;
      for (const auto& frame : prob) {
        next.clear();
        auto find = [&](const std::string& k) -> State& {
          for (auto& v : next)
            if (v.k == k) return v;
          next.push_back(State{k});
          return next.back();
        };
        float pmax = *std::max_element(frame.begin(), frame.end());
        for (auto& s : beam) {
          find(s.k).b += s.mass() * frame[0];
          for (int z = 1; z < V; ++z) {
            float p = frame[z];
            if (p < pmax * .003f) continue;
            char c = symbol(z);
            bool same = s.k.ends_with(c);
            if (same) find(s.k).t += s.t * p;
            double v = same ? s.b : s.mass();
            if (v > 0.) find(s.k + c).t += v * p;
          }
        }
        auto order = [](auto& a, auto& b) { return a.mass() > b.mass(); };
        if (int(next.size()) > width) {
          std::partial_sort(next.begin(), next.begin() + width, next.end(),
                            order);
          next.resize(width);
        } else
          std::sort(next.begin(), next.end(), order);
        beam.swap(next);
      }
      std::vector<std::string> keys;
      for (auto& s : beam)
        if (!s.k.empty()) keys.push_back(s.k);
      return keys;
    }
  };
  template <class R>
  bool read(R& input) {
    h = input.template get<uint16_t>();
    int n = input.template get<uint8_t>();
    if (h < 8 || h > 128 || n < 1 || n > 12) return false;
    embeddings.read(input, 29 + 56 + 56, h, false);
    layers.resize(n);
    for (auto& layer : layers) {
      layer.mat.read(input, h, h * 3);
      layer.norm.read(input, h);
    }
    finish.read(input, h);
    output.read(input, V * 2, h);
    return input.valid;
  }
  Scores compute(std::string_view word,
                 const std::vector<uint8_t>& aligned) const {
    Scores out;
    int n = int(word.size());
    if (!h || !n || n > 48) return out;
    std::vector<float> x((n + 4) * h), y(x.size());
    bool use = int(aligned.size()) == 2 * n;
    for (int j = 0; j < n + 2; ++j) {
      int letter = j == 0 ? 27 : j == n + 1 ? 28 : word[j - 1] - 'a' + 1;
      if (letter < 1 || letter > 28) return out;
      const float* a = embeddings.at(letter);
      float* z = &x[(j + 1) * h];
      if (!use || !j || j == n + 1) {
        std::copy(a, a + h, z);
        continue;
      }
      int p = aligned[2 * j - 2], q = aligned[2 * j - 1];
      if (p > 54 || q > 54) return out;
      const float* b = embeddings.at(29 + p + 1);
      const float* c = embeddings.at(29 + 56 + q + 1);
      for (int i = 0; i < h; ++i) z[i] = a[i] + .75f * b[i] + .5f * c[i];
    }
    for (auto& layer : layers) {
      for (int j = 1; j <= n + 2; ++j) {
        float* z = &y[j * h];
        layer.mat.project(&x[(j - 1) * h], z);
        layer.norm.apply(z);
        for (int i = 0; i < h; ++i)
          z[i] = x[j * h + i] + z[i] / (1.f + std::exp(-z[i]));
      }
      x.swap(y);
    }
    out.prob.resize(n * 2);
    std::array<float, V * 2> logits;
    for (int j = 0; j < n; ++j) {
      float* z = &x[(j + 2) * h];
      finish.apply(z);
      output.project(z, logits.data());
      for (int step = 0; step < 2; ++step) {
        auto& p = out.prob[j * 2 + step];
        float* row = logits.data() + step * V;
        float mx = *std::max_element(row, row + V), sum = 0;
        for (int i = 0; i < V; ++i) sum += p[i] = std::exp(row[i] - mx);
        for (float& value : p) value /= sum;
      }
    }
    return out;
  }
};
}  // namespace hanezu
