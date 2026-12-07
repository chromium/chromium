// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/spellcheck/renderer/document_custom_dictionary.h"

#include <algorithm>
#include <utility>

#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/icubridge/normalizer.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "components/spellcheck/common/spellcheck_common.h"

namespace {

enum class WordForm {
  // Normalizing the word would leave it unchanged.
  kNormalized,
  // The word may change when normalized.
  kNeedsNormalization,
  // The word has an unpaired surrogate.
  kIllFormed,
};

// Classifies `word` without building a normalized copy, so that the common
// case of a word that is already normalized can skip full normalization
// (NormalizeFully()).
//
// One pass looks for unpaired surrogates. Otherwise the word is normalized
// exactly when it is already in NFC.
WordForm ClassifyWord(std::u16string_view word) {
  for (size_t i = 0; i < word.size(); ++i) {
    base_icu::UChar32 c;
    // Fails only on an unpaired surrogate.
    if (!base::ReadUnicodeCharacter(word, &i, &c)) {
      return WordForm::kIllFormed;
    }
  }
  if (!base::i18n::IcuBridge::GetInstance().normalizer().IsNormalized(
          base::i18n::IcuBridge::Normalizer::NormalizationForm::NFC, word)) {
    return WordForm::kNeedsNormalization;
  }
  return WordForm::kNormalized;
}

// Runs DocumentCustomDictionary::Normalize() on `word`, without first checking
// whether it is already normalized.
std::u16string NormalizeFully(std::u16string_view word) {
  return base::i18n::IcuBridge::GetInstance().normalizer().Normalize(
      base::i18n::IcuBridge::Normalizer::NormalizationForm::NFC, word);
}

// Returns the number of bytes `word` takes in UTF-8, without converting it.
size_t Utf8Length(std::u16string_view word) {
  size_t length = 0;
  for (size_t i = 0; i < word.size(); ++i) {
    base_icu::UChar32 c;
    if (!base::ReadUnicodeCharacter(word, &i, &c)) {
      // An unpaired surrogate, which UTF-8 conversion replaces with U+FFFD.
      // Defensive: Update() gets its words from UTF8ToUTF16(), which never
      // produces one.
      length += 3;
    } else if (c < 0x80) {
      length += 1;
    } else if (c < 0x800) {
      length += 2;
    } else if (c < 0x10000) {
      length += 3;
    } else {
      length += 4;
    }
  }
  return length;
}

}  // namespace

DocumentCustomDictionary::DocumentCustomDictionary() = default;

DocumentCustomDictionary::~DocumentCustomDictionary() = default;

// static
std::u16string DocumentCustomDictionary::Normalize(std::u16string word) {
  if (ClassifyWord(word) == WordForm::kNormalized) {
    return word;
  }
  return NormalizeFully(word);
}

// static
bool DocumentCustomDictionary::WordsContain(const Words& words,
                                            std::u16string_view word) {
  if (word.empty() || words.empty()) {
    return false;
  }
  switch (ClassifyWord(word)) {
    case WordForm::kNormalized:
      // The common case: look `word` up as it is, without building a string.
      return words.contains(word);
    case WordForm::kNeedsNormalization:
      // Already classified, so skip Normalize()'s check.
      return words.contains(NormalizeFully(word));
    case WordForm::kIllFormed:
      return false;
  }
  NOTREACHED();
}

DocumentCustomDictionary::Words DocumentCustomDictionary::Update(
    const std::vector<std::string>& words_added,
    const std::vector<std::string>& words_removed) {
  // Inputs over kMaxDocumentCustomDictionaryInputWordBytes are skipped before
  // normalizing, so a page can't make the renderer normalize arbitrarily long
  // strings. Below that, every input is normalized before the length limit is
  // checked, since normalizing can shrink a word.
  for (const std::string& word : words_removed) {
    if (word.size() > spellcheck::kMaxDocumentCustomDictionaryInputWordBytes) {
      continue;
    }
    words_.erase(Normalize(base::UTF8ToUTF16(word)));
  }

  Words added;
  for (const std::string& word : words_added) {
    if (words_.size() >= spellcheck::kMaxDocumentCustomDictionaryWords) {
      // Once the cap is reached every later word would be rejected.
      break;
    }
    if (word.size() > spellcheck::kMaxDocumentCustomDictionaryInputWordBytes) {
      continue;
    }
    // The length limit applies to the normalized form that is stored, so
    // spellings that normalize the same way are accepted or rejected alike. A
    // word that normalizes to the empty string is ignored. So is a word padded
    // with whitespace once normalized: this check uses Unicode White_Space,
    // deliberately broader than Blink's (ASCII space and bidi class WS), so it
    // also rejects words padded with e.g. U+00A0 NO-BREAK SPACE, which Blink
    // lets through. A padded word can never match a word in the text.
    std::u16string normalized_word = Normalize(base::UTF8ToUTF16(word));
    if (normalized_word.empty() ||
        base::TrimWhitespace(normalized_word, base::TRIM_ALL).size() !=
            normalized_word.size() ||
        Utf8Length(normalized_word) >
            spellcheck::kMaxDocumentCustomDictionaryWordBytes) {
      continue;
    }
    auto [it, inserted] = words_.insert(std::move(normalized_word));
    if (inserted) {
      added.insert(*it);
    }
  }
  return added;
}

std::vector<std::u16string> DocumentCustomDictionary::GetWords() const {
  std::vector<std::u16string> words(words_.begin(), words_.end());
  // `words_` is unordered, so sort to give callers a stable order.
  std::ranges::sort(words);
  return words;
}

void DocumentCustomDictionary::Clear() {
  words_.clear();
}
