// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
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

// Boundaries of the unchanged prefix and suffix between two token sequences.
// Everything in `[common_prefix, old_suffix_start)` in the previous hypothesis
// was replaced by `[common_prefix, new_suffix_start)` in the new hypothesis.
struct UnchangedTokenBoundaries {
  size_t common_prefix = 0;
  size_t old_suffix_start = 0;
  size_t new_suffix_start = 0;
};

UnchangedTokenBoundaries FindUnchangedBoundaries(
    base::span<const std::string> old_tokens,
    base::span<const std::string> new_tokens) {
  size_t common_prefix = 0;
  while (common_prefix < old_tokens.size() &&
         common_prefix < new_tokens.size() &&
         old_tokens[common_prefix] == new_tokens[common_prefix]) {
    ++common_prefix;
  }
  size_t common_suffix = 0;
  while (common_suffix < old_tokens.size() - common_prefix &&
         common_suffix < new_tokens.size() - common_prefix &&
         old_tokens[old_tokens.size() - 1 - common_suffix] ==
             new_tokens[new_tokens.size() - 1 - common_suffix]) {
    ++common_suffix;
  }
  return {
      .common_prefix = common_prefix,
      .old_suffix_start = old_tokens.size() - common_suffix,
      .new_suffix_start = new_tokens.size() - common_suffix,
  };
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

// Splits `text` into lowercase ASCII words. Splitting on apostrophes turns
// contractions like "that's" and "here's" into ["that", "s"] and ["here", "s"],
// so they match without enumerating every contraction. Non-English languages
// will need Unicode word breaking when added.
// static
std::vector<std::string> DeicticWordDetector::Tokenize(std::string_view text) {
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

  std::vector<std::string> tokens = Tokenize(text);

  // Reconcile previously detected slots against the revised hypothesis.
  // Aligning the unchanged prefix and suffix handles one contiguous changed
  // region, letting a slot survive (with its index shifted) if words were
  // inserted or removed earlier in the utterance, while still retracting a
  // full rewrite (e.g. "this is nice" -> "no wait this").
  const UnchangedTokenBoundaries bounds =
      FindUnchangedBoundaries(last_tokens_, tokens);

  std::vector<ActiveSlot> surviving_slots;
  surviving_slots.reserve(active_slots_.size());
  for (ActiveSlot& slot : active_slots_) {
    if (slot.token_index < bounds.common_prefix) {
      // Token is in the unchanged prefix; keep it at the same index.
      surviving_slots.push_back(slot);
      continue;
    }
    if (slot.token_index >= bounds.old_suffix_start) {
      // Token is in the unchanged suffix; shift its index by the net number of
      // tokens inserted or removed before it.
      slot.token_index = (slot.token_index - bounds.old_suffix_start) +
                         bounds.new_suffix_start;
      surviving_slots.push_back(slot);
      continue;
    }
    if (slot.token_index < bounds.new_suffix_start &&
        tokens[slot.token_index] == slot.word) {
      // Token is inside the revised middle region, but the same deictic word is
      // still at the same position (for example, surrounding words changed).
      surviving_slots.push_back(slot);
      continue;
    }
    // The word was removed or replaced (for example, "there" -> "therefore").
    update.retracted_slot_ids.push_back(slot.slot_id);
  }
  active_slots_ = std::move(surviving_slots);
  update.surviving.reserve(active_slots_.size());
  for (const ActiveSlot& slot : active_slots_) {
    update.surviving.push_back({.slot_id = slot.slot_id,
                                .word = std::string(slot.word),
                                .token_index = slot.token_index});
  }

  // Detect any deictic words in the new hypothesis that are not already
  // tracked by a surviving slot at that token index.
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
    update.detected.push_back(
        {.slot_id = slot_id, .word = tokens[i], .token_index = i});
  }

  last_tokens_ = std::move(tokens);

  if (is_final) {
    Reset();
  }
  return update;
}

void DeicticWordDetector::Reset() {
  last_tokens_.clear();
  active_slots_.clear();
}

}  // namespace ttc
