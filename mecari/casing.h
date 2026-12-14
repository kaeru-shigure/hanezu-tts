// Decide whether a spelling is likely to be read one letter at a time.
// Alphabet counts are reconstructed from the existing English phoneme table.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>

namespace hanezu {
inline std::string spell_letters(std::string_view lower) {
  static constexpr std::string_view names[] = {
      "エー",   "ビー",       "シー",     "ディー", "イー",  "エフ",   "ジー",
      "エイチ", "アイ",       "ジェー",   "ケー",   "エル",  "エム",   "エヌ",
      "オー",   "ピー",       "キュー",   "アール", "エス",  "ティー", "ユー",
      "ブイ",   "ダブリュー", "エックス", "ワイ",   "ゼット"};
  std::string result;
  for (char c : lower) {
    if (c < 'a' || c > 'z') return {};
    result += names[c - 'a'];
  }
  return result;
}

class SpellingModel {
  static constexpr int L = 28;
  std::array<unsigned, L> unigrams{};
  std::array<unsigned, L * L> bigrams{};
  std::array<unsigned, L * L * L> trigrams{};
  std::array<float, 22> coef{};
  bool active = false;

 public:
  bool ready() const { return active; }
  void reset() {
    active = false;
    unigrams.fill(0);
    bigrams.fill(0);
    trigrams.fill(0);
  }
  void observe(std::string_view word) {
    int a = 0, b = 0;
    for (size_t i = 0; i <= word.size(); ++i) {
      int c = i == word.size() ? 27 : word[i] - 'a' + 1;
      if (c <= 0 || c >= L) return;
      unigrams[b]++;
      bigrams[b * L + c]++;
      if (i) trigrams[(a * L + b) * L + c]++;
      a = b;
      b = c;
    }
  }
  template <class R>
  bool read(R& r) {
    if (r.take(4) != "SP01") return false;
    for (float& x : coef) {
      x = r.template get<float>();
      if (!std::isfinite(x)) return false;
    }
    active = r.valid;
    return active;
  }
  bool choose(std::string_view w, bool upper, bool has_phones, int freq,
              double usage, double spelling_usage) const {
    if (!active || w.empty() || w.size() > 10) return false;
    const int n = w.size();
    double vowels = 0, vowy = 0, longest = 0, run = 0;
    int a = 0, b = 0;
    double qb = 0, qc = 0, mb = 0, mc = 0, fb = 0, fc = 0, lb = 0, lc = 0,
           ib = 0, ic = 0;
    auto vowel = [](char x) {
      return std::string_view("aeiou").find(x) != std::string_view::npos;
    };
    for (int i = 0; i <= n; ++i) {
      int c = i == n ? 27 : w[i] - 'a' + 1;
      if (i < n) {
        if (c < 1 || c > 26) return false;
        vowels += vowel(w[i]);
        bool sound = vowel(w[i]) || w[i] == 'y';
        vowy += sound;
        run = sound ? 0 : run + 1;
        longest = std::max(longest, run);
      }
      double x = std::log((unigrams[b] + 7.) / (bigrams[b * L + c] + .25));
      qb += x;
      mb = std::max(mb, x);
      if (i == 0)
        fb = x;
      else if (i == n)
        lb = x;
      else
        ib = std::max(ib, x);
      if (i) {
        double y = std::log((bigrams[a * L + b] + 7.) /
                            (trigrams[(a * L + b) * L + c] + .25));
        qc += y;
        mc = std::max(mc, y);
        if (i == 1) fc = y;
        if (i == n) lc = y;
        if (i > 1 && i < n) ic = std::max(ic, y);
      }
      a = b;
      b = c;
    }
    double features[] = {double(n),
                         vowels,
                         vowy,
                         vowy / n,
                         double(vowel(w.front())),
                         double(vowel(w.back()) || w.back() == 'y'),
                         longest,
                         mb,
                         qb / (n + 1),
                         fb,
                         lb,
                         ib,
                         mc,
                         qc / n,
                         fc,
                         lc,
                         ic,
                         double(has_phones),
                         double(freq),
                         usage,
                         spelling_usage};
    double logit = coef[0];
    for (int i = 0; i < 21; ++i) logit += features[i] * coef[i + 1];
    if (!has_phones && !vowy) return true;
    if (upper) {
      // Short unknown all-cap strings skew towards initialisms. Retain
      // the higher decision threshold when the whole word is attested.
      return logit > (n <= 4 && usage < 2. ? .25 : .65);
    }
    return n <= 7 && !has_phones && logit > 2.;
  }
};
}  // namespace hanezu
