// C++ inference port of readings-valid's lists, features, phones and reader.
// Adds a contextual sequence model and a second cross-fitted ranker.
#include "rank.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "casing.h"
#include "context.h"
#include "kana.h"
#include "mecari/foreign_script/foreign_to_kana/romaji_to_kana.h"
#include "subako_nlp/unicode/grapheme_clusters.h"

namespace hanezu {
using namespace std;
namespace ft = mecari::foreign_to_kana;
namespace {
using Table = absl::flat_hash_map<uint64_t, double>;
using Tokens = vector<uint8_t>;
struct Usage {
  double freq = 0, title = 0, wiki = 0, spans = 0, full = 0, first = 0,
         last = 0;
  double naist = 0, mozc = 0, sudachi = 0;
  double support() const {
    return double(naist > 0) + (mozc > 0) + (sudachi > 0);
  }
};
struct Node {
  int col;
  double value;
};
struct Entry {
  string_view key, value;
};
struct Reader {
  string_view data;
  bool valid = true;
  string_view take(size_t n) {
    if (n > data.size()) {
      valid = false;
      return {};
    }
    auto s = data.substr(0, n);
    data.remove_prefix(n);
    return s;
  }
  template <class T>
  T get() {
    T val = {};
    auto s = take(sizeof(T));
    if (valid) memcpy(&val, s.data(), sizeof(T));
    return val;
  }
  string_view str() { return take(get<uint8_t>()); }
};
vector<Entry> ja, en;
Context context;
SpellingModel speller;
array<float, 21> decomposition;
bool use_compounds = false;
bool extended = false;
float cost_scale = 1;
constexpr size_t kCore = 97;
constexpr size_t kColumns = kCore + KanaTrigrams::dimension;
KanaTrigrams kana_stats;
bool use_language = false;
using Features = array<float, kColumns>;
struct Split {
  uint8_t col;
  uint16_t skip;
  float value;
};
vector<vector<Split>> calibration;
double rerank(const Features& x) {
  double result = 0;
  for (auto& tree : calibration) {
    size_t p = 0;
    while (tree[p].col != 255)
      p += x[tree[p].col] <= tree[p].value ? 1 : tree[p].skip;
    result += tree[p].value;
  }
  return result;
}

Table phone;
double prior_weight;
vector<array<Node, 32>> trees;
string_view lookup(const vector<Entry>& index, string_view k) {
  auto it = lower_bound(index.begin(), index.end(), k,
                        [](auto& row, auto key) { return row.key < key; });
  return it != index.end() && it->key == k ? it->value : string_view{};
}
Usage parse_usage(string_view value) {
  Reader r{value};
  auto get = [&]() -> double { return r.get<uint32_t>(); };
  if (!extended) return {get(), get(), get(), get(), get(), get(), get()};
  auto meta = r.get<uint16_t>();
  Usage u;
  if (meta & 0x4000) {
    u.freq = get();
    u.title = get();
    u.wiki = get();
  }
  if (meta & 0x8000) {
    u.spans = get();
    u.full = get();
    u.first = get();
    u.last = get();
  }
  u.naist = meta & 63;
  u.mozc = (meta >> 6) & 63;
  u.sudachi = (meta >> 12) & 3;
  return u;
}
Usage usage(string_view k) { return parse_usage(lookup(ja, k)); }
// Compact kana are the low byte of U+30xx. Convert back only at the host
// boundary.
string pack(string_view s) {
  string k;
  for (size_t i = 0; i + 2 < s.size(); i += 3) {
    int c = (s[i + 1] & 63) * 64 + (s[i + 2] & 63);
    if (c >= 0x41 && c <= 0x96) c += 0x60;
    k += char(c);
  }
  return k;
}
string unpack(string_view k) {
  string s;
  for (unsigned char c : k) {
    s += char(0xe3);
    s += char(0x80 | (c >> 6));
    s += char(0x80 | (c & 63));
  }
  return s;
}

// Scores were serialized with six significant digits by the training tools.
double rounded(double x) {
  char buf[48];
  snprintf(buf, sizeof buf, "%.6g", x);
  return strtod(buf, nullptr);
}
double likelihood(const Tokens& x, string_view kana) {
  constexpr double arc[2][4] = {{.16, .64, .18, .02}, {.005, .55, .375, .07}};
  constexpr double uniform[] = {1, .017, .000289, .000004913};
  int n = x.size(), m = kana.size();
  if (!n || m > 3 * n) return -180;
  vector<double> f((n + 1) * (m + 1));
  f[0] = 1;
  for (int i = 0; i < n; i++)
    for (int j = max(0, m - 3 * (n - i)); j <= min(m, 3 * i); j++) {
      double a = f[i * (m + 1) + j];
      if (!a) continue;
      uint32_t left = 0;
      for (int l = 1; l <= 2 && i + l <= n; l++) {
        left = (left << 8) | x[i + l - 1];
        uint32_t right = 0;
        for (int h = 0; h <= 3 && j + h <= m; h++) {
          if (h) right = (right << 8) | uint8_t(kana[j + h - 1]);
          if (m - j - h > 3 * (n - i - l)) continue;
          auto it = phone.find((uint64_t(left) << 24) | right);
          double prob = it == phone.end() ? arc[l - 1][h] * uniform[h] * .004
                                          : it->second;
          f[(i + l) * (m + 1) + j + h] += a * (prob * (l == 1 ? .60 : .40));
        }
      }
    }
  return f.back() < 1e-160 ? -360 : rounded(log(f.back()));
}

struct Beam {
  string kana;
  double cost;
};
vector<Beam> decode(string_view word, const Converter& model, float scale = 1) {
  vector<absl::string_view> clusters;
  for (size_t i = 0; i < word.size(); i++)
    clusters.push_back(word.substr(i, 1));
  ft::G2PLattice lattice;
  if (!model.PopulateAndScoreLattice(lattice, word, clusters).ok()) return {};
  ft::DirectEdgeScorer edge(model.grapheme_edge_weights(),
                            model.vocabulary().num_spellings());
  using Search = subako_nlp::TextLatticeViterbiDecoder<ft::G2PLattice>;
  vector<Beam> beam;
  float best = 0;
  for (const auto& path : Search::NBest(lattice, 96, edge)) {
    if (path.empty()) continue;
    auto hira = ft::RomajiToHiragana(ft::GetRomajiFromPath(path));
    if (!hira.ok() || hira->empty()) continue;
    auto k = pack(*hira);
    if (any_of(beam.begin(), beam.end(), [&](auto& b) { return b.kana == k; }))
      continue;
    float score = 0;
    auto* prev = lattice.bos_node();
    for (auto* node : path) {
      score += edge(*prev, *node);
      prev = node;
    }
    score += edge(*prev, *lattice.eos_node());
    if (beam.empty()) best = score;
    beam.push_back({k, rounded(max(0.f, best - score) / scale)});
  }
  return beam;
}

struct Candidate {
  string k;
  int source;
  Usage u;
  double r = 99, d = 1, br = 99, bd = 1, p = 0, a = 0, evidence = 0,
         initial = 0, nn = 0, text = 0;
};

vector<Candidate> propose(const vector<Beam>& cur, const vector<Beam>& base,
                          const vector<string>& extra) {
  vector<Candidate> cs;
  auto add = [&](const string& k, int src, bool need_usage) {
    if (k.empty() || (need_usage && lookup(ja, k).empty())) return;
    if (any_of(cs.begin(), cs.end(), [&](auto& c) { return c.k == k; })) return;
    auto& c = cs.emplace_back(Candidate{k, src, usage(k)});
    for (size_t i = 0; i < cur.size(); i++)
      if (cur[i].kana == k) {
        c.r = i;
        c.d = cur[i].cost;
        break;
      }
    for (size_t i = 0; i < base.size(); i++)
      if (base[i].kana == k) {
        c.br = i;
        c.bd = base[i].cost;
        break;
      }
  };
  for (size_t i = 0; i < min<size_t>(30, cur.size()); i++)
    if (cur[i].cost <= .8) add(cur[i].kana, 0, false);
  for (size_t i = 0; i < base.size(); i++)
    if (base[i].cost <= .9) add(base[i].kana, 1, i >= 8);
  for (auto& b : cur)
    if (b.cost <= .9) add(b.kana, 1, true);
  constexpr char elong = 0xfc, tsu = 0xc3;
  for (size_t b = 0; b < min<size_t>(4, cur.size()); b++) {
    auto& k = cur[b].kana;
    for (size_t i = 0; i < k.size(); i++) {
      if (k[i] == tsu || k[i] == elong)
        add(string(k).erase(i, 1), 2, true);
      else if (k[i] != char(0xf3)) {
        add(string(k).insert(i + 1, 1, elong), 2, true);
        if (i &&
            pack("カキクケコサシスセソタチツテトパピプペポドグジバビブベボ")
                    .find(k[i]) != k.npos)
          add(string(k).insert(i, 1, tsu), 2, true);
      }
    }
    for (auto [from, to] : {pair{"ヴィ", "ビ"},
                            {"ヴァ", "バ"},
                            {"ヴェ", "ベ"},
                            {"ヴォ", "ボ"},
                            {"ヴ", "ブ"},
                            {"ウィ", "ウイ"},
                            {"ティ", "チ"}}) {
      auto a = pack(from), z = pack(to);
      for (int j = 0; j < 2; j++, a.swap(z)) {
        string s = k;
        for (size_t pos = 0; (pos = s.find(a, pos)) != s.npos; pos += z.size())
          s.replace(pos, a.size(), z);
        if (s != k) add(s, 2, true);
      }
    }
    for (size_t i = 1; i < k.size(); i++) {
      if (pack("エケセテネヘメレゲゼデベペェ").find(k[i - 1]) != k.npos &&
          (k[i] == elong || k[i] == char(0xa4)))
        add(string(k).replace(i, 1, 1, k[i] == elong ? char(0xa4) : elong), 2,
            true);
    }
  }
  for (auto& k : extra) {
    if (k.empty() || k.starts_with(elong) || k.starts_with(tsu) ||
        pack("ァィゥェォャュョ").find(k.front()) != k.npos)
      continue;
    add(k, 3, false);
  }
  return cs;
}

double evaluate(const array<double, 50>& x) {
  double z = prior_weight * float(x[7]);
  for (auto& tree : trees) {
    int i = 1;
    while (tree[i].col >= 0)
      i = 2 * i + (float(x[tree[i].col]) > tree[i].value);
    z += tree[i].value;
  }
  return z;
}
}  // namespace

bool initialize_rank(const uint8_t* data, size_t length) {
  Reader in{string_view(reinterpret_cast<const char*>(data), length)};
  auto magic = in.take(4);
  extended = magic == "HRK2";
  if (!extended && magic != "HRK1") return false;
  calibration.clear();
  speller.reset();
  use_compounds = false;
  use_language = false;
  kana_stats = KanaTrigrams{};
  cost_scale = 1;
  for (auto index : {&ja, &en}) {
    auto count = in.get<uint32_t>();
    if (count == 0 || count > 1000000) return false;
    index->clear();
    index->reserve(count);
    while (count--) {
      auto key = in.str();
      auto value = in.data;
      if (index == &ja) {
        if (extended) {
          auto meta = in.get<uint16_t>();
          if (meta & 0x4000) in.take(12);
          if (meta & 0x8000) in.take(16);
        } else {
          in.take(28);
        }
      } else {
        in.take(2);
        in.str();
        if (extended) in.str();
      }
      if (!in.valid || key.empty()) return false;
      index->push_back({key, value.substr(0, value.size() - in.data.size())});
    }
  }
  auto count = in.get<uint32_t>();
  if (count > 100000) return false;
  phone.clear();
  while (count--) {
    auto key = in.get<uint64_t>();
    phone[key] = in.get<double>();
  }
  prior_weight = in.get<double>();
  auto n = in.get<uint32_t>();
  if (n != 60) return false;
  trees.resize(n);
  for (auto& tree : trees)
    for (auto& node : tree) {
      node = {in.get<int8_t>(), in.get<double>()};
      if (node.col < -1 || node.col >= 50 ||
          (&node >= tree.data() + 16 && node.col >= 0))
        return false;
    }
  if (extended) {
    if (!context.read(in)) return false;
    int size = in.get<uint16_t>();
    if (size > 4096) return false;
    calibration.resize(size);
    for (auto& tree : calibration) {
      int len = in.get<uint16_t>();
      if (len < 1 || len > 2047) return false;
      tree.resize(len);
      for (int j = 0; j < len; ++j) {
        auto& s = tree[j];
        s = {in.get<uint8_t>(), in.get<uint16_t>(), in.get<float>()};
        if (s.col != 255 && s.col >= kCore) use_language = true;
        if (!in.valid || !isfinite(s.value) ||
            (s.col != 255 &&
             (s.col >= kColumns || s.skip < 2 || j + s.skip >= len)))
          return false;
      }
    }
  }
  if (use_language) {
    kana_stats.clear();
    for (const auto& item : ja) {
      auto u = parse_usage(item.value);
      int weight = 1 + int(3 * u.support()) + int(u.title > 0) +
                   int(u.freq > 230) + int(u.spans > 0);
      kana_stats.observe(item.key, weight);
    }
  }
  // Convert the tuned FTK0 scores to the units used when training the
  // HRK2 trees. Older rank files have no scale field.
  if (extended && in.data.starts_with("FT01")) {
    in.take(4);
    cost_scale = in.get<float>();
    if (!isfinite(cost_scale) || cost_scale < .1f || cost_scale > 10.f)
      return false;
  }
  if (extended && !in.data.empty()) {
    if (!speller.read(in)) return false;
    for (const auto& row : en) {
      Reader r{row.value};
      r.get<uint16_t>();
      if (!r.str().empty()) speller.observe(row.key);
    }
  }
  if (extended && !in.data.empty()) {
    if (in.take(4) != "CP01" || !speller.ready()) return false;
    for (auto& v : decomposition) {
      v = in.get<float>();
      if (!isfinite(v)) return false;
    }
    use_compounds = true;
  }
  return in.valid && in.data.empty();
}
// Each source letter contributes zero, one, two, or a shared phone.
// The original CMUdict phoneme sequence stays available to the EM model.
Tokens align_first(string_view code, const vector<Tokens>& variants, size_t n) {
  if (code.size() != 1 + (n + 3) / 4 || uint8_t(code[0]) >= variants.size())
    return {};
  const auto& seq = variants[uint8_t(code[0])];
  Tokens aligned(n * 2);
  size_t p = 0;
  for (size_t j = 0; j < n; ++j) {
    int c = (uint8_t(code[1 + j / 4]) >> ((j % 4) * 2)) & 3;
    if (c == 3) {
      if (!p) return {};
      aligned[j * 2 + 1] = seq[p - 1];
    } else {
      if (p + c > seq.size()) return {};
      for (int i = 0; i < c; ++i) aligned[j * 2 + i] = seq[p++];
    }
  }
  return p == seq.size() ? aligned : Tokens{};
}

double edits(string_view a, string_view b) {
  vector<int> d(b.size() + 1);
  iota(d.begin(), d.end(), 0);
  for (char c : a) {
    int prev = d[0]++;
    for (size_t i = 0; i < b.size(); ++i) {
      int x = min({prev + int(c != b[i]), d[i] + 1, d[i + 1] + 1});
      prev = d[i + 1];
      d[i + 1] = x;
    }
  }
  return d.back();
}

string katakana(string_view s) { return unpack(pack(s)); }
bool has_spelling_model() { return speller.ready(); }
int frequency(string_view w) {
  Reader r{lookup(en, w)};
  return r.get<uint16_t>();
}
bool has_phones(string_view w) {
  Reader r{lookup(en, w)};
  r.get<uint16_t>();
  return !r.str().empty();
}
double attestation(string_view text) {
  auto u = usage(pack(text));
  return clamp((u.freq - 100.) / 200., 0., 2.5) + .25 * min(4., log1p(u.wiki)) +
         u.title + .8 * double(u.naist > 0 || u.mozc > 0) +
         .4 * double(u.naist > 0 && u.mozc > 0);
}
// A fixed dictionary may also contain plausible but misleading substrings,
// e.g. a surname that looks like an English derivational suffix. Evaluate
// both pieces, their joined form and the original unsplit prediction.
double split_score(string_view w, string_view unsplit, size_t pos,
                   string_view x, string_view y) {
  if (!use_compounds || x.size() < 6 || y.size() < 6) return -1e9;
  auto a = w.substr(0, pos), b = w.substr(pos);
  double ea = frequency(a), eb = frequency(b);
  double sa = attestation(x), sb = attestation(y);
  auto left = pack(x), right = pack(y), h = pack(unsplit);
  auto q = left + right;
  double ca = log1p(usage(left).first), cb = log1p(usage(right).last);
  auto strip = [](string str) {
    erase(str, char(0xfc));
    erase(str, char(0xc3));
    return str;
  };
  constexpr string_view vowels = "aeiou";
  double features[] = {double(w.size()),
                       double(min(a.size(), b.size())),
                       min(ea, eb),
                       ea + eb,
                       min(sa, sb),
                       sa + sb,
                       min(ca, cb),
                       ca + cb,
                       double(has_phones(a) + has_phones(b)),
                       double(frequency(w)),
                       attestation(string(x) + string(y)),
                       attestation(unsplit),
                       log1p(usage(q).spans),
                       log1p(usage(h).spans),
                       double(q.size()) - h.size(),
                       edits(q, h),
                       edits(strip(q), strip(h)),
                       double(x.ends_with("ー")),
                       double(vowels.find(a.back()) != vowels.npos),
                       double(vowels.find(b.front()) != vowels.npos)};
  double z = decomposition[0];
  for (size_t j = 0; j < 20; ++j) z += decomposition[j + 1] * features[j];
  return z;
}

string select_reading(string_view lower, bool upper, string guess) {
  if (!speller.ready() || lower.empty() || lower.size() > 10) return guess;
  auto spelled = spell_letters(lower);
  if (spelled.empty()) return guess;
  if (lower.size() == 1) return !upper && lower == "a" ? "ア" : spelled;
  if (speller.choose(lower, upper, has_phones(lower), frequency(lower),
                     attestation(guess), attestation(spelled)))
    return spelled;
  return guess;
}

string predict(string_view w, const Converter& current,
               const Converter& original) {
  auto cur = decode(w, current, cost_scale);
  if (cur.empty()) return {};
  Reader r{lookup(en, w)};
  double freq = r.get<uint16_t>();
  vector<Tokens> variants;
  if (r.valid)
    for (unsigned char c : r.str()) {
      if (variants.empty()) variants.emplace_back();
      if (c)
        variants.back().push_back(c);
      else
        variants.emplace_back();
    }
  double phones = variants.empty() ? 1 : variants.front().size();
  auto aligned = extended ? align_first(r.str(), variants, w.size()) : Tokens{};
  auto nn = extended ? context.compute(w, aligned) : Context::Scores{};
  auto text = !aligned.empty() ? context.compute(w, {}) : Context::Scores{};
  auto extra = nn.best(5);
  auto more = text.best(2);
  extra.insert(extra.end(), more.begin(), more.end());
  auto base = decode(w, original);
  auto cs = propose(cur, base, extra);
  if (cs.empty()) return {};
  double max_nn = -1e9, max_text = -1e9, max_support = 0;
  double floor = .2;
  for (auto& c : cs)
    if (c.r < 99) floor = max(floor, c.d + .035);
  floor = min(floor, .72);
  double best = -1e9, phmax = -1e9, admax = -1e9, jamax = 0, fmax = 0,
         usemax = 0;
  size_t old = 0;
  for (size_t i = 0; i < cs.size(); i++) {
    auto& c = cs[i];
    auto& u = c.u;
    if (c.r == 99) c.d = floor + .12 * c.bd;
    if (extended) {
      c.nn = nn.score(c.k);
      c.text = aligned.empty() ? c.nn : text.score(c.k);
      max_nn = max(max_nn, c.nn);
      max_text = max(max_text, c.text);
      max_support = max(max_support, u.support());
    }
    if (!variants.empty()) {
      c.p = -1e9;
      for (auto& v : variants) c.p = max(c.p, likelihood(v, c.k));
      c.a = c.p + 1.5 * c.k.size();
    }
    c.evidence = (.55 * (u.freq > 0) + max(0., u.freq - 180) / 320 +
                  .8 * u.title + min(1., log1p(u.wiki) / 4)) *
                 clamp((c.k.size() - 1.8) * .42, 0., 1.);
    c.initial = -c.d + .16 * c.evidence + .025 * c.a;
    if (c.source == 0 && c.initial > cs[old].initial) old = i;
    best = max(best, c.initial);
    phmax = max(phmax, c.p);
    admax = max(admax, c.a);
    jamax = max(jamax, c.evidence);
    fmax = max(fmax, u.freq);
    usemax = max(usemax, u.spans);
  }
  vector<size_t> order(cs.size());
  iota(order.begin(), order.end(), 0);
  auto priority = [&](size_t i) {
    auto& c = cs[i];
    double adjusted = c.initial + .04 * log1p(c.u.spans);
    if (extended)
      adjusted += .17 * c.u.support() + .032 * max(-12., c.nn - max_nn);
    return pair{c.r == 0 || c.br == 0 || (extended && c.nn == max_nn),
                adjusted};
  };
  stable_sort(order.begin(), order.end(),
              [&](size_t i, size_t j) { return priority(i) > priority(j); });
  size_t limit = extended ? 18 : 12;
  if (order.size() > limit) order.resize(limit);
  if (find(order.begin(), order.end(), old) == order.end()) order.back() = old;
  sort(order.begin(), order.end());

  double top = -1e100;
  size_t winner = 0;
  auto without = [](string k, char c) {
    erase(k, c);
    return k;
  };
  constexpr char elong = 0xfc, tsu = 0xc3;
  auto& first = cs[0].k;
  double consonants = count_if(w.begin(), w.end(), [](char c) {
    return string_view("aeiouy").find(c) == string_view::npos;
  });
  double ei = w.ends_with('i'), ey = w.ends_with('y'), ea = w.ends_with('a');
  double er = w.ends_with("er") || w.ends_with("or") || w.ends_with("ar");
  auto ph = [&](int from_end) {
    return variants.empty() || variants[0].size() < size_t(from_end)
               ? 0
               : int(variants[0][variants[0].size() - from_end]);
  };
  int p1 = ph(1), p2 = ph(2);
  bool plosive = p1 == 40 || p1 == 44 || p1 == 31;
  bool short_like = (p2 >= 1 && p2 <= 6) || p2 == 17 || p2 == 18 || p2 == 26 ||
                    p2 == 27 || p2 == 46 || p2 == 47;
  double margin = cur.size() > 1 ? cur[1].cost : 1;
  double margin0 = base.size() > 1 ? base[1].cost : 1;
  double support_count =
      count_if(cs.begin(), cs.end(), [](auto& c) { return c.u.support() > 0; });
  for (size_t i : order) {
    auto& c = cs[i];
    auto& k = c.k;
    auto u = c.u;
    double n = k.size(), last = k.ends_with(elong),
           longs = count(k.begin(), k.end(), elong);
    auto small = pack("ァィゥェォャュョ");
    double nsmall = count_if(k.begin(), k.end(), [&](char a) {
      return small.find(a) != small.npos;
    });
    // Columns are in the order of the frozen reader's boost.json feature
    // schema.
    array<double, 50> original_features{
        c.d,
        c.r,
        c.bd,
        c.br,
        c.d - c.bd,
        c.d + c.bd,
        double(c.source),
        c.initial - best,
        c.p / n,
        c.p / phones,
        c.p - cs[0].p,
        c.a / phones,
        c.p - phmax,
        c.a - admax,
        u.freq,
        u.title,
        u.wiki,
        u.spans,
        u.full,
        u.first,
        u.last,
        max(u.first, u.last),
        u.freq - fmax,
        log((u.spans + 1) / (usemax + 1)),
        c.evidence,
        freq,
        u.freq - freq,
        c.evidence - jamax,
        n,
        double(w.size()),
        n / w.size(),
        n - first.size(),
        longs,
        last,
        longs - last,
        double(count(k.begin(), k.end(), tsu)),
        double(k.find(char(0xf4)) != k.npos),
        nsmall,
        double(string_view("aiueo").find(w.back()) != w.npos),
        ei,
        ey,
        ea,
        er,
        last * ei,
        last * ey,
        last * er,
        double(without(k, elong) == without(first, elong)),
        double(without(k, tsu) == without(first, tsu)),
        consonants,
        double(variants.size())};
    double value = evaluate(original_features);
    if (extended) {
      bool near_end = k.size() >= 2 && k[k.size() - 2] == tsu;
      bool has_ts = k.ends_with(pack("ツ")), has_z = k.ends_with(pack("ズ"));
      bool long_iy = p1 == 28 || p1 == 29;
      auto skeleton = [&](string s) {
        erase(s, elong);
        erase(s, tsu);
        return s;
      };
      array<double, kCore - 50> additional{
          value,
          u.naist,
          u.mozc,
          u.sudachi,
          u.support(),
          u.support() - max_support,
          max_support,
          c.nn,
          c.nn / n,
          c.nn - max_nn,
          c.nn - cs[0].nn,
          c.text,
          c.text / n,
          c.text - max_text,
          c.text - cs[0].text,
          margin,
          margin - c.d,
          margin0,
          support_count,
          double(long_iy && last),
          double(long_iy && ey),
          double(near_end),
          double(plosive && short_like),
          double(plosive && p2 && !short_like),
          double(near_end && plosive && short_like),
          double(near_end && plosive && p2 && !short_like),
          double(p2 == 44 && p1 == 42 && has_ts),
          double(p2 == 15 && p1 == 53 && has_z),
          double(has_ts),
          double(has_z),
          double(p1 == 42),
          double(p1 == 53),
          double(p1 == 31),
          double(p1 == 15),
          double(p1 == 44),
          double(p1 == 34),
          double(p1 == 32),
          double(p1 == 41),
          double(long_iy),
          double(p1 == 11 || p1 == 12),
          double(p1 == 36 || p1 == 37),
          double(skeleton(k) == skeleton(first)),
          edits(k, first),
          double(k.size() == first.size() &&
                 k.substr(0, k.size() - 1) ==
                     first.substr(0, first.size() - 1)),
          w.size() - consonants,
          double(c.r == 0) + double(c.br == 0) + double(c.nn == max_nn),
          double(u.support() > 0 && u.spans > 0)};
      Features x{};
      copy(original_features.begin(), original_features.end(), x.begin());
      copy(additional.begin(), additional.end(), x.begin() + 50);
      if (use_language) {
        auto features = kana_stats.features(k);
        copy(features.begin(), features.end(), x.begin() + kCore);
      }
      if (!calibration.empty()) value = rerank(x);
    }
    if (value > top) {
      top = value;
      winner = i;
    }
  }
  return unpack(cs[winner].k);
}
}  // namespace hanezu
