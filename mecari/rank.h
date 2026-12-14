#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include "mecari/foreign_script/foreign_to_kana/foreign_to_kana.h"

namespace hanezu {
using Converter = mecari::foreign_to_kana::ForeignToKanaConverter;
bool initialize_rank(const uint8_t* data, size_t length);
std::string predict(std::string_view word, const Converter& current,
                    const Converter& original);
std::string katakana(std::string_view text);
bool has_spelling_model();
int frequency(std::string_view word);
double split_score(std::string_view word, std::string_view unsplit, size_t pos,
                   std::string_view left, std::string_view right);
bool has_phones(std::string_view word);
double attestation(std::string_view text);
std::string select_reading(std::string_view lower, bool upper,
                           std::string guess);
}  // namespace hanezu
