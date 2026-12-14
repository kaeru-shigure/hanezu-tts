// Case-sensitive symbols and English unit names after a number.
// A single, fully spelled prefixed noun can also be a standalone loanword.
// The editable unit table always wins. Symbol case is significant.
#pragma once
#include <string>
#include <string_view>

namespace hanezu::measure {
using std::string;
using std::string_view;
struct Entry {
  string_view key;
  string_view kana;
};
template <size_t N>
inline string_view find(const Entry (&data)[N], string_view key) {
  for (const auto& row : data)
    if (row.key == key) return row.kana;
  return {};
}

// Restrict ordinary lowercase spellings. In particular, interpreting "as",
// "am" or "in" as units changes common English phrases.
inline string metric(string_view token) {
  static constexpr Entry prefixes[] = {
      {"da", "デカ"},  {"q", "クエクト"}, {"r", "ロント"},   {"y", "ヨクト"},
      {"Z", "ゼタ"},   {"Y", "ヨタ"},     {"R", "ロナ"},     {"Q", "クエタ"},
      {"z", "ゼプト"}, {"a", "アト"},     {"f", "フェムト"}, {"p", "ピコ"},
      {"n", "ナノ"},   {"u", "マイクロ"}, {"m", "ミリ"},     {"c", "センチ"},
      {"d", "デシ"},   {"h", "ヘクト"},   {"k", "キロ"},     {"M", "メガ"},
      {"G", "ギガ"},   {"T", "テラ"},     {"P", "ペタ"},     {"E", "エクサ"},
  };
  static constexpr Entry symbols[] = {
      {"A", "アンペア"},      {"Ah", "アンペアアワー"}, {"V", "ボルト"},
      {"W", "ワット"},        {"Wh", "ワットアワー"},   {"Hz", "ヘルツ"},
      {"J", "ジュール"},      {"N", "ニュートン"},      {"Pa", "パスカル"},
      {"F", "ファラド"},      {"H", "ヘンリー"},        {"T", "テスラ"},
      {"S", "ジーメンス"},    {"Wb", "ウェーバ"},       {"C", "クーロン"},
      {"Ohm", "オーム"},      {"ohm", "オーム"},        {"eV", "デンシボルト"},
      {"Bq", "ベクレル"},     {"Sv", "シーベルト"},     {"Gy", "グレイ"},
      {"K", "ケルビン"},      {"cd", "カンデラ"},       {"rad", "ラジアン"},
      {"sr", "ステラジアン"}, {"lm", "ルーメン"},       {"lx", "ルクス"},
      {"mol", "モル"},        {"bar", "バール"},        {"cal", "カロリー"},
      {"m", "メートル"},      {"g", "グラム"},          {"s", "ビョウ"},
      {"L", "リットル"},      {"l", "リットル"}};
  // Bare C, F and other single letters retain the external table's meanings.
  if (token.size() == 1 && token != "H" && token != "S" && token != "T")
    return {};
  if (auto suffix = find(symbols, token); !suffix.empty())
    return string(suffix);
  if (token.size() < 2 || token == "as" || token == "am") return {};
  auto prefix = token.substr(0, token.starts_with("da") ? 2 : 1);
  auto rest = token.substr(prefix.size());
  auto p = find(prefixes, prefix);
  if (p.empty()) return {};
  // Limit productive combinations, particularly acronyms following a count.
  // "3 RT", "4 PA" and "5 usr" need not denote physical quantities.
  auto permitted = [&](string_view initials) {
    return prefix.size() == 1 &&
           initials.find(prefix.front()) != string_view::npos;
  };
  if (rest == "m" || rest == "g") {
    if (!permitted("qryzafpnumcdhkMGTPEZYRQ") && prefix != "da") return {};
  } else if (rest == "l" || rest == "L") {
    if (!permitted("pnumcdhkM")) return {};
  } else if (rest == "s") {
    if (!permitted("zfpnumcdkMGT")) return {};
  } else if (rest == "sr" || rest == "cd" || rest == "lx" || rest == "lm") {
    if (!permitted("mk")) return {};
  } else if (rest == "ohm" || rest == "Ohm" || rest == "bar") {
    if (!permitted("numkMG")) return {};
  } else if (!permitted("fpnumkMGT") && !(rest == "Pa" && prefix == "h") &&
             !((rest == "Hz" || rest == "W") && permitted("PE"))) {
    return {};
  }
  auto suffix = find(symbols, rest);
  return suffix.empty() ? string() : string(p) + string(suffix);
}

inline string data_size(string_view token) {
  static constexpr Entry prefixes[] = {
      {"k", "キロ"},  {"K", "キロ"},  {"M", "メガ"},      {"G", "ギガ"},
      {"T", "テラ"},  {"P", "ペタ"},  {"E", "エクサ"},    {"Z", "ゼタ"},
      {"Y", "ヨタ"},  {"Ki", "キビ"}, {"Mi", "メビ"},     {"Gi", "ギビ"},
      {"Ti", "テビ"}, {"Pi", "ペビ"}, {"Ei", "エクスビ"}, {"Zi", "ゼビ"},
      {"Yi", "ヨビ"}};
  static constexpr Entry data[] = {{"b", "ビット"},
                                   {"B", "バイト"},
                                   {"bit", "ビット"},
                                   {"bits", "ビット"},
                                   {"byte", "バイト"},
                                   {"bytes", "バイト"},
                                   {"bps", "ビットマイビョウ"},
                                   {"Bps", "バイトマイビョウ"}};
  if (auto k = find(data, token); !k.empty()) return string(k);
  if (token.size() < 2) return {};
  size_t n = token[1] == 'i' ? 2 : 1;
  auto left = find(prefixes, token.substr(0, n));
  if (left.empty()) return {};
  auto right = find(data, token.substr(n));
  return right.empty() ? string() : string(left) + string(right);
}

inline string lowercase(string_view s) {
  string out(s);
  for (char& c : out)
    if ('A' <= c && c <= 'Z') c += 'a' - 'A';
  return out;
}

// "second" is a word outside of numeric context. Keep ordinary English
// distinct from measurements, including unprefixed words such as "bar".
inline string english(string_view token, bool standalone = false) {
  static constexpr Entry names[] = {{"sec", "ビョウ"},
                                    {"second", "ビョウ"},
                                    {"min", "フン"},
                                    {"minute", "フン"},
                                    {"hour", "ジカン"},
                                    {"hr", "ジカン"},
                                    {"foot", "フィート"},
                                    {"feet", "フィート"},
                                    {"yard", "ヤード"},
                                    {"yd", "ヤード"},
                                    {"mile", "マイル"},
                                    {"pound", "ポンド"},
                                    {"ounce", "オンス"},
                                    {"gallon", "ガロン"},
                                    {"gal", "ガロン"},
                                    {"ton", "トン"},
                                    {"tonne", "トン"},
                                    {"pixel", "ピクセル"},
                                    {"celsius", "ド"},
                                    {"inch", "インチ"},
                                    {"inches", "インチ"},
                                    {"amp", "アンペア"},
                                    {"ppb", "ピーピービー"},
                                    {"kph", "キロメートルマイジ"},
                                    {"kmh", "キロメートルマイジ"},
                                    {"rpm", "アールピーエム"}};
  static constexpr Entry bases[] = {
      {"meter", "メートル"},     {"metre", "メートル"},
      {"gram", "グラム"},        {"liter", "リットル"},
      {"litre", "リットル"},     {"watt", "ワット"},
      {"joule", "ジュール"},     {"volt", "ボルト"},
      {"ampere", "アンペア"},    {"amp", "アンペア"},
      {"hertz", "ヘルツ"},       {"second", "ビョウ"},
      {"bit", "ビット"},         {"byte", "バイト"},
      {"ohm", "オーム"},         {"pascal", "パスカル"},
      {"newton", "ニュートン"},  {"farad", "ファラド"},
      {"calorie", "カロリー"},   {"kelvin", "ケルビン"},
      {"lumen", "ルーメン"},     {"candela", "カンデラ"},
      {"mole", "モル"},          {"tesla", "テスラ"},
      {"sievert", "シーベルト"}, {"becquerel", "ベクレル"},
      {"weber", "ウェーバ"},     {"coulomb", "クーロン"}};
  static constexpr Entry prefixes[] = {
      {"quecto", "クエクト"}, {"ronto", "ロント"}, {"yocto", "ヨクト"},
      {"zepto", "ゼプト"},    {"atto", "アト"},    {"femto", "フェムト"},
      {"deca", "デカ"},       {"deka", "デカ"},    {"zetta", "ゼタ"},
      {"yotta", "ヨタ"},      {"ronna", "ロナ"},   {"quetta", "クエタ"},
      {"pico", "ピコ"},       {"nano", "ナノ"},    {"micro", "マイクロ"},
      {"milli", "ミリ"},      {"centi", "センチ"}, {"deci", "デシ"},
      {"hecto", "ヘクト"},    {"kilo", "キロ"},    {"mega", "メガ"},
      {"giga", "ギガ"},       {"tera", "テラ"},    {"peta", "ペタ"},
      {"exa", "エクサ"},      {"kibi", "キビ"},    {"mebi", "メビ"},
      {"gibi", "ギビ"},       {"tebi", "テビ"},    {"pebi", "ペビ"},
      {"exbi", "エクスビ"},   {"zebi", "ゼビ"},    {"yobi", "ヨビ"}};
  if (!standalone) {
    if (auto k = find(names, token); !k.empty()) return string(k);
    if (token.ends_with('s')) {
      token.remove_suffix(1);
      if (auto k = find(names, token); !k.empty()) return string(k);
    }
    if (auto k = find(bases, token); !k.empty()) return string(k);
  }
  for (auto& prefix : prefixes)
    if (token.starts_with(prefix.key)) {
      auto tail = token.substr(prefix.key.size());
      if (standalone && tail == "second")
        return string(prefix.kana) + "セカンド";
      auto k = find(bases, tail);
      if (k.empty()) continue;
      if (prefix.key.ends_with("bi") && tail != "bit" && tail != "byte")
        continue;
      return string(prefix.kana) + string(k);
    }
  return {};
}

template <class Map>
string simple(string_view s, const Map& units) {
  if (s.empty() || s.size() > 32) return {};
  if (auto it = units.find(s); it != units.end()) return string(it->second);
  if (auto a = data_size(s); !a.empty()) return a;
  if (auto a = metric(s); !a.empty()) return a;
  // Preserve the case of the prefix even when "hz" is written informally.
  if (s.size() == 3 && s.ends_with("hz") &&
      string_view("kKMGTP").find(s.front()) != s.npos)
    return metric(string(1, s.front() == 'K' ? 'k' : s.front()) + "Hz");
  // Expand English unit names only after processing all case-sensitive
  // symbols. A prefix such as m or M must retain its meaning.
  return s.size() >= 4 ? english(lowercase(s)) : english(s);
}

template <class Map>
string power(string_view s, const Map& units) {
  if (s.size() < 2 || !(s.ends_with('2') || s.ends_with('3'))) return {};
  auto base = s.substr(0, s.size() - 1);
  if (base != "m" && base != "mm" && base != "cm" && base != "km" &&
      base != "um" && base != "nm" && base != "dm" && base != "ft" &&
      base != "yd" && base != "mi")
    return {};
  string k = simple(base, units);
  return k.empty() ? string() : (s.back() == '2' ? "ヘイホウ" : "リッポウ") + k;
}

inline string_view rate(string_view unit) {
  if (unit == "s" || unit == "sec") return "マイビョウ";
  if (unit == "min") return "マイフン";
  if (unit == "h" || unit == "hr") return "マイジ";
  if (unit.size() < 4 || unit.size() > 7) return {};
  auto name = lowercase(unit);
  if (name == "second" || name == "seconds") return "マイビョウ";
  if (name == "minute" || name == "minutes") return "マイフン";
  if (name == "hour" || name == "hours") return "マイジ";
  return {};
}

inline bool can_divide(string_view left) {
  return !left.empty() && !left.ends_with("マイビョウ") &&
         !left.ends_with("マイジ") && !left.ends_with("マイフン") &&
         left != "エフピーエス" && left != "アールピーエム" && left != "カイ" &&
         left != "ド";
}

// Recognize a single quotient of known units, never an arbitrary path.
template <class Map>
string compound(string_view s, const Map& units) {
  if (s.empty() || s.size() > 40) return {};
  if (auto it = units.find(s); it != units.end()) return string(it->second);
  auto slash = s.find('/');
  if (slash == s.npos) return power(s, units);
  auto numerator = s.substr(0, slash), denom = s.substr(slash + 1);
  auto left = power(numerator, units);
  if (left.empty()) left = simple(numerator, units);
  if (!can_divide(left)) return {};
  if (auto r = rate(denom); !r.empty()) return left + string(r);
  if (denom == "s2" && left.ends_with("メートル"))
    return left + "マイビョウマイビョウ";
  auto right = power(denom, units);
  if (!right.empty()) return left + "マイ" + right;
  for (string_view key :
       {"kg", "g",  "mg", "m",   "km", "mm", "cm", "L", "l", "dL",
        "dl", "mL", "ml", "mol", "K",  "Hz", "W",  "A", "V", "mi"})
    if (denom == key) {
      right = simple(denom, units);
      if (!right.empty()) return left + "マイ" + right;
    }
  return {};
}

// Parse full English words only inside the host's numeric span.
// Commit the new boundary only after a complete unit phrase matches.
struct Words {
  string_view text;
  size_t pos;
  string_view next() {
    size_t i = pos;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
    if (i == pos) return {};
    size_t start = i;
    while (i < text.size() && (('A' <= text[i] && text[i] <= 'Z') ||
                               ('a' <= text[i] && text[i] <= 'z')))
      ++i;
    if (i == start || i - start > 32 ||
        (i < text.size() && text[i] != ' ' && text[i] != '\t'))
      return {};
    pos = i;
    return text.substr(start, i - start);
  }
};

template <class Map>
string dimension(string_view word, Words& tail, const Map& units) {
  if (word.size() > 6) return {};
  string name = lowercase(word);
  if (name != "square" && name != "cubic") return {};
  auto term = simple(tail.next(), units);
  if (!term.ends_with("メートル") && term != "フィート" && term != "インチ" &&
      term != "ヤード" && term != "マイル")
    return {};
  return (name == "square" ? "ヘイホウ" : "リッポウ") + term;
}

template <class Map>
string phrase(string_view text, size_t start, size_t& end, const Map& units) {
  auto word = text.substr(start, end - start);
  if (word.empty() || word.size() > 32) return {};
  auto left = simple(word, units);
  Words tail{text, end};
  if (left.empty()) {
    auto name = lowercase(word);
    if (name == "degree" || name == "degrees") {
      auto scale = lowercase(tail.next());
      if (scale != "celsius") return {};
      left = "ド";
    } else {
      left = dimension(word, tail, units);
      if (left.empty()) return {};
    }
    end = tail.pos;
  }
  if (tail.pos == text.size()) return left;
  auto middle = lowercase(tail.next());
  if ((middle == "hour" || middle == "hours") &&
      (left.ends_with("ワット") || left.ends_with("アンペア"))) {
    end = tail.pos;
    return left + "アワー";
  }
  if (middle != "per" || !can_divide(left)) return left;
  auto denom = tail.next();
  if (auto suffix = rate(denom); !suffix.empty()) {
    end = tail.pos;
    return left + string(suffix);
  }
  // "per liter" is comparable to "/L". Do not consume arbitrary nouns
  // following "per" or treat the next token as part of the denominator.
  if (denom.size() >= 4) {
    auto name = lowercase(denom);
    for (string_view unit :
         {"liter", "litre", "deciliter", "decilitre", "milliliter",
          "millilitre", "kilogram", "gram", "kilometer", "kilometre", "meter",
          "metre", "mile", "mole"}) {
      if (name == unit) {
        auto right = simple(denom, units);
        if (right.empty()) break;
        end = tail.pos;
        return left + "マイ" + right;
      }
    }
  }
  if (auto area = dimension(denom, tail, units); !area.empty()) {
    end = tail.pos;
    return left + "マイ" + area;
  }
  return left;
}
}  // namespace hanezu::measure
