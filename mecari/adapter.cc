// ASCII-only adaptations of Subako NLP grapheme_clusters.cc and Mecari
// romaji_to_hiragana_data.cc. Copyright 2026 Google LLC, Apache-2.0.
#include <optional>
#include <string_view>

#include "mecari/foreign_script/foreign_to_kana/invalid_romaji_bigrams.h"
#include "mecari/foreign_script/foreign_to_kana/romaji_to_hiragana_data.h"
#include "mecari/foreign_script/foreign_to_kana/short_string_prefix_map.lite.fbs.h"
#include "subako_nlp/unicode/grapheme_clusters.h"

namespace subako_nlp {
absl::StatusOr<std::vector<absl::string_view>> SplitGraphemeClusters(
    absl::string_view word) {
  std::vector<absl::string_view> out;
  for (size_t i = 0; i < word.size(); ++i) out.push_back(word.substr(i, 1));
  return out;
}
absl::StatusOr<gtl::UniqueArray<bool>> GetGraphemeClusterBoundariesSet(
    absl::string_view word, absl::Span<const absl::string_view> clusters) {
  auto b = gtl::MakeUniqueArray<bool>(word.size() + 1);
  for (size_t i = 0; i <= word.size(); ++i) b[i] = true;
  return b;
}
}  // namespace subako_nlp

namespace mecari::foreign_to_kana {
static std::optional<ShortStringPrefixMap> romaji;
bool LoadRomaji(const uint8_t* p, size_t n) {
  flatbuffers::Verifier verifier(p, n);
  if (!verifier.VerifyBuffer<ShortStringPrefixMapDataFb>(nullptr)) return false;
  const auto* data = flatbuffers::GetRoot<ShortStringPrefixMapDataFb>(p);
  auto map = ShortStringPrefixMap::Create(data);
  if (!map.ok() || !data->keys()) return false;
  // Mecari tools/extract_invalid_pairs_main.cc, computed from the same
  // external keys used by the converter. FlatBuffers stores keys in reverse.
  bool first[26] = {}, last[26] = {}, valid[26][26] = {};
  for (const auto* key : *data->keys()) {
    const auto n = key->length();
    if (!n || n > 7) return false;
    int prev = -1;
    for (int i = 0; i < n; ++i) {
      int c = key->data()->Get(6 - i);
      if (n == 1 && (c == '\'' || c == '-')) break;
      if (c < 'a' || c > 'z') return false;
      c -= 'a';
      if (i == 0)
        first[c] = true;
      else
        valid[prev][c] = true;
      if (i == n - 1) last[c] = true;
      prev = c;
    }
  }
  for (char c : std::string_view("bcdfghjkmprstvwz"))
    valid[c - 'a'][c - 'a'] = true;
  for (int a = 0; a < 26; ++a)
    for (int b = 0; b < 26; ++b)
      kInvalidBigrams[a][b] = !valid[a][b] && !(last[a] && first[b]);
  romaji.emplace(std::move(*map));
  return true;
}
// Upstream function name. Storage belongs to an external file loaded by the
// host.
const ShortStringPrefixMap& GetEmbeddedRomajiToHiraganaData() {
  return *romaji;
}
}  // namespace mecari::foreign_to_kana
