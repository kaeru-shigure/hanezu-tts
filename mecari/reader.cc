// The host keeps the six external data buffers alive for the life of this
// instance. All strings crossing the WebAssembly boundary are UTF-8.
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "absl/strings/ascii.h"
#include "casing.h"
#include "measure.h"
#include "mecari/semiotic/japanese_number_verbalization.h"
#include "rank.h"
#include "uppercase.h"
#include "uppercase_usage.h"

namespace ft = mecari::foreign_to_kana;
namespace mecari::foreign_to_kana {
bool LoadRomaji(const uint8_t*, size_t);
}

namespace {
using namespace std;
using Dictionary = unordered_map<string_view, string_view>;
optional<hanezu::Converter> current, original;
Dictionary corrections, units;
string output;

bool load_table(string_view text, Dictionary& table) {
  Dictionary entries;
  while (!text.empty()) {
    size_t end = text.find('\n');
    auto row = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    if (row.ends_with('\r')) row.remove_suffix(1);
    if (row.empty() || row.starts_with('#')) continue;
    auto sep = row.find('\t');
    if (sep == 0 || sep == row.npos || sep + 1 == row.size() ||
        row.find('\t', sep + 1) != row.npos)
      return false;
    if (!entries.emplace(row.substr(0, sep), row.substr(sep + 1)).second)
      return false;
  }
  table.swap(entries);
  return true;
}

// Only a complete, standalone token gets the uppercase name and initialism
// rules. A possessive stem can still contain mixed-case word boundaries.
enum class WordContext { standalone, possessive, component, after_number };
string word_reading(string_view surface, WordContext context);

string_view fixed_piece(string_view surface) {
  auto it = corrections.find(surface);
  if (it != corrections.end()) return it->second;
  auto lower = absl::AsciiStrToLower(surface);
  it = corrections.find(lower);
  return it == corrections.end() ? string_view{} : it->second;
}

bool upper_word(string_view word) {
  return !word.empty() && all_of(word.begin(), word.end(),
                                 [](char c) { return c >= 'A' && c <= 'Z'; });
}

// Internal case transitions give reliable split points in service names.
// Preserve a well-attested unsplit name and reject runs of tiny fragments.
string case_reading(string_view word, string_view lower, string_view unsplit) {
  if (word.size() < 4 || word == lower || upper_word(word) ||
      hanezu::has_phones(lower))
    return {};
  vector<string_view> pieces;
  size_t start = 0;
  for (size_t i = 1; i < word.size(); ++i) {
    if (!absl::ascii_isupper(word[i])) continue;
    bool after_lower = absl::ascii_islower(word[i - 1]);
    bool before_lower = i + 1 < word.size() && absl::ascii_islower(word[i + 1]);
    if (!after_lower && !before_lower) continue;
    // In an all-caps prefix followed by an uncapitalized known component,
    // do not consume the last initial as part of the following syllable.
    if (!after_lower && word.size() - i >= 5 && i + 1 > start &&
        fixed_piece(word.substr(i)).empty() &&
        hanezu::frequency(lower.substr(i)) < 260 &&
        !fixed_piece(word.substr(i + 1)).empty() &&
        hanezu::frequency(lower.substr(i + 1)) >= 320) {
      ++i;
    }
    pieces.push_back(word.substr(start, i - start));
    start = i;
  }
  if (!start || pieces.size() > 4) return {};
  pieces.push_back(word.substr(start));
  string result;
  bool initials = false, known = false;
  int substantial = 0, missing = 0;
  for (auto part : pieces) {
    auto p = absl::AsciiStrToLower(part);
    bool caps = upper_word(part);
    if (part.size() < 3 && !caps && p != "i" && p != "e") return {};
    if (part.size() == 1 && part != "i" && part != "e" && part != "X" &&
        word.size() < 6)
      return {};
    auto fixed = fixed_piece(part);
    if (!caps && part.size() >= 3) {
      ++substantial;
      if (!fixed.empty() || hanezu::frequency(p) >= 240 ||
          hanezu::has_phones(p))
        known = true;
      else
        ++missing;
    }
    string reading = fixed.empty() ? word_reading(part, WordContext::component)
                                   : string(fixed);
    if (caps && part.size() <= 5) {
      auto spelled = hanezu::spell_letters(p);
      if (fixed.empty() && part.size() <= 2) reading = spelled;
      if (reading == spelled) initials = true;
    }
    result += reading;
  }
  if (!substantial || missing > 1 || (!known && !initials)) return {};
  if (unsplit == result) return {};
  if (!initials && hanezu::attestation(unsplit) > .6 &&
      hanezu::attestation(unsplit) > hanezu::attestation(result))
    return {};
  return result;
}

string compose(string_view w, string_view unsplit) {
  if (corrections.empty() || w.size() < 6 || w.size() > 32 ||
      hanezu::has_phones(w))
    return {};
  double best = .64;
  string reading;
  for (size_t i = 3; i + 3 <= w.size(); ++i) {
    auto first = corrections.find(w.substr(0, i));
    if (first == corrections.end()) continue;
    auto second = corrections.find(w.substr(i));
    if (second == corrections.end()) continue;
    auto x = first->second, y = second->second;
    if (unsplit.size() == x.size() + y.size() && unsplit.starts_with(x) &&
        unsplit.ends_with(y))
      return {};
    double score = hanezu::split_score(w, unsplit, i, x, y);
    if (score > best) {
      reading = string(x) + string(y);
      best = score;
    }
  }
  return reading;
}

// For initial J use kana evidence for the complete spelling, then the
// first two letters. An isolated J keeps its usual reading (ジェー).
string initial_reading(string_view lower) {
  auto usual = hanezu::spell_letters(lower);
  if (lower.size() > 1 && lower.size() <= 10 && lower.front() == 'j') {
    auto alternate = "ジェイ" + hanezu::spell_letters(lower.substr(1));
    auto a = hanezu::attestation(usual), b = hanezu::attestation(alternate);
    auto second = hanezu::spell_letters(lower.substr(1, 1));
    if (b > a || (a == b && hanezu::attestation("ジェイ" + second) >
                                hanezu::attestation("ジェー" + second)))
      return alternate;
  }
  return usual;
}

// A slash separates independent terms. Within each term, look up a
// dehyphenated spelling (Wi-Fi -> wifi) unless it joins two initials
// (A-N must not use the dictionary entry for "an"). No model is run on a
// guessed concatenation. Each pass removes an entire kind of separator.
string linked_reading(string_view surface, WordContext context) {
  char separator = surface.find('/') == surface.npos ? '-' : '/';
  if (separator == '-' && surface.size() != 3) {
    string joined(surface);
    erase(joined, '-');
    auto reading = fixed_piece(joined);
    if (!reading.empty()) return string(reading);
  }
  string result;
  while (!surface.empty()) {
    auto end = surface.find(separator);
    result += word_reading(surface.substr(0, end), context);
    if (end == surface.npos) break;
    surface.remove_prefix(end + 1);
    context = WordContext::standalone;
  }
  return result;
}

string word_reading(string_view surface, WordContext context) {
  auto exact = corrections.find(surface);
  if (exact != corrections.end()) return string(exact->second);
  auto lower = absl::AsciiStrToLower(surface);
  auto folded = corrections.find(lower);
  if (folded != corrections.end()) return string(folded->second);
  if (surface.find_first_of("-/") != surface.npos)
    return linked_reading(surface, context);
  if (surface.size() > 48) return string(surface);
  if (surface.size() > 1) {
    auto unit = units.find(surface);
    if (unit != units.end()) return string(unit->second);
  }
  if (context == WordContext::standalone && upper_word(surface)) {
    auto name = hanezu::uppercase_name(surface);
    if (!name.empty()) return string(name);
    if (hanezu::prefer_initials(surface)) return initial_reading(lower);
  }
  // An unfamiliar, fully spelled metric noun has a productive reading.
  // The exact dictionaries and ordinary English pronunciations take priority.
  if (context != WordContext::after_number && lower.size() >= 7 &&
      hanezu::has_spelling_model() && !hanezu::has_phones(lower)) {
    auto term = hanezu::measure::english(lower, true);
    if (!term.empty()) return term;
  }
  if (lower.size() > 2 && lower.ends_with("'s")) {
    auto stem = word_reading(
        surface.substr(0, surface.size() - 2),
        context == WordContext::standalone ? WordContext::possessive : context);
    return stem + (string_view("fktp").find(lower[lower.size() - 3]) !=
                           string_view::npos
                       ? "ス"
                       : "ズ");
  }
  // Bound the lattice of long identifiers and retain the spelling on failure.
  erase(lower, '\'');
  if (lower.empty()) return string(surface);
  // The spelling classifier has an unconditional decision for single
  // letters and no-vowel initialisms with no pronunciation record. Use it
  // before generating the lattice when there are no case boundaries.
  const bool can_spell =
      surface.size() == lower.size() && hanezu::has_spelling_model() &&
      (context != WordContext::after_number || lower.size() == 1);
  const bool direct =
      can_spell &&
      (lower.size() == 1 ||
       (lower.size() <= 10 && (upper_word(surface) || surface == lower) &&
        lower.find_first_of("aeiouy") == string::npos &&
        !hanezu::has_phones(lower)));
  auto guess = direct ? string() : hanezu::predict(lower, *current, *original);
  if (can_spell) {
    bool split = context == WordContext::standalone ||
                 context == WordContext::possessive;
    if (split) {
      auto joined = case_reading(surface, lower, guess);
      if (!joined.empty()) return joined;
    }
    bool upper = upper_word(surface);
    guess = hanezu::select_reading(lower, upper, std::move(guess));
    bool capitalized = absl::ascii_isupper(surface.front()) &&
                       surface.substr(1) == string_view(lower).substr(1);
    if (split && !guess.empty() &&
        (surface == lower || capitalized ||
         (upper && lower.size() >= 7 &&
          guess != hanezu::spell_letters(lower)))) {
      auto combined = compose(lower, guess);
      if (!combined.empty()) return combined;
    }
    if (split && upper && lower.size() > 1 && lower.size() <= 10 &&
        lower.front() == 'j' && guess == hanezu::spell_letters(lower))
      return initial_reading(lower);
  }
  return guess.empty() ? string(surface) : guess;
}

string number(string_view value, string& suffix) {
  using namespace mecari;
  bool decimal = value.find('.') != value.npos;
  auto parts = decimal ? VerbalizeArabicDecimal(value, "", false, false,
                                                PronType::kReadings)
                       : VerbalizeArabicCardinal(value, PronType::kReadings);
  if (!parts.ok()) return string(value);
  string out;
  for (const auto& unit : *parts) out.append(unit.pron);
  string kana = hanezu::katakana(out);
  // Subset of Mecari counter_suffix/suffix_word_verbalizer_rules.textproto
  // for Latin measures (KILO) and floors (KAI_FLOOR).
  bool hundred = kana.ends_with("ヒャク") || kana.ends_with("ビャク") ||
                 kana.ends_with("ピャク");
  if (!decimal && (suffix.starts_with("キロ") || suffix == "カイ")) {
    if (kana.ends_with("ロク") || hundred || kana.ends_with("ジュウ") ||
        (suffix == "カイ" && kana.ends_with("イチ")))
      kana.replace(kana.size() - 3, 3, "ッ");
    if (suffix == "カイ" && kana.ends_with("サン")) suffix = "ガイ";
  }
  if (!decimal &&
      (suffix == "ジカン" || suffix == "エン" ||
       suffix.starts_with("ジカンマイ") || suffix.starts_with("エンマイ")) &&
      kana.ends_with("ヨン"))
    kana.resize(kana.size() - 3);
  // UniDic フ混合 rule for minutes. Fractional readings keep the suffix.
  if (!decimal && (suffix == "フン" || suffix.starts_with("フンマイ"))) {
    if (kana.ends_with("イチ") || kana.ends_with("ロク") ||
        kana.ends_with("ハチ") || kana.ends_with("ジュウ") || hundred) {
      kana.replace(kana.size() - 3, 3, "ッ");
      suffix.replace(0, string_view("フン").size(), "プン");
    } else if (kana.ends_with("サン") || kana.ends_with("ヨン") ||
               kana.ends_with("セン") || kana.ends_with("マン")) {
      suffix.replace(0, string_view("フン").size(), "プン");
    }
  }
  return kana;
}

bool letter(char c) { return absl::ascii_isalpha(c); }
bool space(char c) { return c == ' ' || c == '\t'; }
bool link(char c) { return c == '-' || c == '/'; }

// Fold horizontal space around a link only when it connects two letters.
// A sign, a fraction, a repeated separator and a line break are not links.
string compact_links(string_view text) {
  string joined;
  size_t start = 0;
  for (size_t i = 1; i + 1 < text.size(); ++i) {
    if (!link(text[i]) || (!space(text[i - 1]) && !space(text[i + 1])))
      continue;
    size_t left = i, right = i + 1;
    while (left && space(text[left - 1])) --left;
    while (right < text.size() && space(text[right])) ++right;
    if (!left || !letter(text[left - 1]) || right == text.size() ||
        !letter(text[right]))
      continue;
    joined += text.substr(start, left - start);
    joined += text[i];
    start = right;
    i = right - 1;
  }
  if (start) joined += text.substr(start);
  return joined;
}

string convert(string_view text) {
  // The host has applied NFKC and the shared span regex. Only interpret the
  // first word as a case-sensitive unit if an actual number precedes it.
  auto compacted = compact_links(text);
  if (!compacted.empty()) text = compacted;
  string result;
  size_t i = 0;
  if (!text.empty() && absl::ascii_isdigit(text[0])) {
    auto n = text.find_first_not_of("0123456789,.");
    if (n == text.npos) return string(text);
    size_t j = n;
    while (j < text.size() && space(text[j])) ++j;
    size_t end = j;
    while (end < text.size() && letter(text[end])) ++end;
    if (end == j && !any_of(text.begin() + j, text.end(), letter))
      return string(text);
    string suffix;
    if (j < end && end < text.size() && end - j <= 32) {
      // Read one quotient or a power. Keep the input, including spaces,
      // untouched until the whole denominator has been recognized.
      size_t power_end = end;
      if (text[end] == '2' || text[end] == '3') ++power_end;
      size_t slash = power_end;
      while (slash < text.size() && space(text[slash])) ++slash;
      if (slash < text.size() && text[slash] == '/') {
        size_t first = slash + 1;
        while (first < text.size() && space(text[first])) ++first;
        size_t stop = first;
        while (stop < text.size() && (letter(text[stop]) || text[stop] == '/' ||
                                      absl::ascii_isdigit(text[stop])))
          ++stop;
        if (stop > first && stop - first <= 32 &&
            (stop == text.size() || space(text[stop]))) {
          auto compact = string(text.substr(j, power_end - j)) + "/" +
                         string(text.substr(first, stop - first));
          suffix = hanezu::measure::compound(compact, units);
          if (!suffix.empty()) end = stop;
        }
      } else if (power_end != end) {
        suffix = hanezu::measure::power(text.substr(j, power_end - j), units);
        if (!suffix.empty()) end = power_end;
      }
    }
    if (suffix.empty()) suffix = hanezu::measure::phrase(text, j, end, units);
    result = number(text.substr(0, n), suffix);
    result += suffix;
    i = suffix.empty() ? n : end;
  }
  while (i < text.size()) {
    if (!letter(text[i])) {
      // A recognized unit may already have consumed the left-hand term.
      if (!(link(text[i]) && i && i + 1 < text.size() && letter(text[i - 1]) &&
            letter(text[i + 1])))
        result += text[i];
      ++i;
      continue;
    }
    size_t start = i++;
    while (i < text.size() &&
           (letter(text[i]) || ((text[i] == '\'' || link(text[i])) &&
                                i + 1 < text.size() && letter(text[i + 1]))))
      ++i;
    // An unrecognized suffix touching a digit may be a serial number or
    // an ordinal. Avoid a new acronym decision or a split at a unit prefix.
    auto context = start && absl::ascii_isdigit(text[start - 1])
                       ? WordContext::after_number
                       : WordContext::standalone;
    result += word_reading(text.substr(start, i - start), context);
  }
  return result;
}
}  // namespace

extern "C" int initialize_reader(int index, const uint8_t* ptr, size_t size) {
  if (index == 0) return ft::LoadRomaji(ptr, size);
  if (index == 1 || index == 2) {
    flatbuffers::Verifier v(ptr, size);
    if (!ft::VerifyForeignToKanaModelDataBuffer(v)) return 0;
    auto m = ft::ForeignToKanaConverter::Create(ptr);
    if (!m.ok()) return 0;
    (index == 1 ? current : original).emplace(std::move(*m));
    return 1;
  }
  if (index == 3) return hanezu::initialize_rank(ptr, size);
  if (index == 4 || index == 5)
    return load_table({reinterpret_cast<const char*>(ptr), size},
                      index == 4 ? corrections : units);
  return 0;
}
extern "C" const char* read_span(const char* ptr, size_t size) {
  output = convert({ptr, size});
  return output.data();
}
extern "C" size_t result_size() { return output.size(); }
