// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/string_util.h"

namespace ttc {

namespace {

// TODO(crbug.com/593162546): Support languages other than English.
constexpr auto kEnglishWords = std::to_array<std::string_view>(
    {"here", "that", "there", "these", "this", "those"});

// Returns the deictic word list for `locale`'s primary language subtag, or an
// empty span if the language is not supported.
base::span<const std::string_view> WordsForLocale(std::string_view locale) {
  const std::string_view lang = locale.substr(0, locale.find_first_of("-_"));
  if (base::EqualsCaseInsensitiveASCII(lang, "en")) {
    return kEnglishWords;
  }
  return {};
}

// Splits `text` into lowercase ASCII words. Splitting on apostrophes turns
// contractions like "that's" and "here's" into ["that", "s"] and ["here", "s"],
// so they match without enumerating every contraction. Non-English languages
// will need Unicode word breaking when added.
std::vector<std::string> Tokenize(std::string_view text) {
  std::vector<std::string> tokens;
  size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && !base::IsAsciiAlphaNumeric(text[i])) {
      ++i;
    }
    const size_t start = i;
    while (i < text.size() && base::IsAsciiAlphaNumeric(text[i])) {
      ++i;
    }
    if (i > start) {
      tokens.push_back(base::ToLowerASCII(text.substr(start, i - start)));
    }
  }
  return tokens;
}

}  // namespace

DeicticWordDetector::Update::Update() = default;
DeicticWordDetector::Update::Update(const Update&) = default;
DeicticWordDetector::Update& DeicticWordDetector::Update::operator=(
    const Update&) = default;
DeicticWordDetector::Update::Update(Update&&) = default;
DeicticWordDetector::Update& DeicticWordDetector::Update::operator=(Update&&) =
    default;
DeicticWordDetector::Update::~Update() = default;

// static
bool DeicticWordDetector::IsLanguageSupported(std::string_view locale) {
  return !WordsForLocale(locale).empty();
}

DeicticWordDetector::DeicticWordDetector(std::string_view locale)
    : words_(WordsForLocale(locale)) {}

DeicticWordDetector::~DeicticWordDetector() = default;

DeicticWordDetector::Update DeicticWordDetector::ProcessHypothesis(
    std::string_view text,
    bool is_final) {
  Update update;
  if (words_.empty()) {
    return update;
  }

  const std::vector<std::string> tokens = Tokenize(text);

  std::erase_if(active_slots_, [&tokens](const ActiveSlot& slot) {
    return slot.token_index >= tokens.size() ||
           tokens[slot.token_index] != slot.word;
  });

  for (size_t i = 0; i < tokens.size(); ++i) {
    const auto it = std::ranges::find(words_, tokens[i]);
    if (it == words_.end()) {
      continue;
    }
    if (std::ranges::contains(active_slots_, i, &ActiveSlot::token_index)) {
      continue;
    }
    const uint64_t slot_id = next_slot_id_++;
    active_slots_.push_back(
        {.token_index = i, .slot_id = slot_id, .word = *it});
    update.detected.push_back({.slot_id = slot_id, .word = tokens[i]});
  }

  if (is_final) {
    Reset();
  }
  return update;
}

void DeicticWordDetector::Reset() {
  active_slots_.clear();
}

}  // namespace ttc
