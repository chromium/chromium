// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SPELLCHECK_RENDERER_DOCUMENT_CUSTOM_DICTIONARY_H_
#define COMPONENTS_SPELLCHECK_RENDERER_DOCUMENT_CUSTOM_DICTIONARY_H_

#include <stddef.h>

#include <string>
#include <string_view>
#include <vector>

#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

// The words a document adds through the SpellCheckCustomDictionary web API.
// Words in this dictionary are spelled correctly in that document. Each
// SpellCheckProvider owns one for its frame's document and clears it when a new
// document is created.
//
// Unlike CustomDictionaryEngine, which holds the profile's custom dictionary
// and is shared by every frame in the renderer, this dictionary is scoped to a
// single document and its size is capped (see Update()).
//
// Words are stored normalized (see Normalize()), so the same word typed with
// different code point sequences, e.g. by different keyboards or input
// methods, still matches.
class DocumentCustomDictionary {
 public:
  // A set of normalized words. It supports lookup by std::u16string_view
  // without building a std::u16string.
  using Words = absl::flat_hash_set<std::u16string>;

  DocumentCustomDictionary();

  DocumentCustomDictionary(const DocumentCustomDictionary&) = delete;
  DocumentCustomDictionary& operator=(const DocumentCustomDictionary&) = delete;

  ~DocumentCustomDictionary();

  // Normalizes `word` for the dictionary. In order:
  //  1. Removes every Default_Ignorable_Code_Point (soft hyphens, bidi marks,
  //     variation selectors, ...) other than U+200C ZERO WIDTH NON-JOINER and
  //     U+200D ZERO WIDTH JOINER, which are part of correct spelling in some
  //     scripts, and U+034F COMBINING GRAPHEME JOINER, which keeps combining
  //     marks in an order that NFC would otherwise change (e.g. in Hebrew).
  //  2. Replaces every code point whose compatibility decomposition is tagged
  //     <wide> or <narrow> with that decomposition, so full-width Latin maps to
  //     ordinary Latin and half-width katakana and Hangul to their ordinary
  //     forms. No other compatibility mappings are applied.
  //  3. Converts the result to Unicode Normalization Form C.
  // The result can be empty, e.g. when `word` has only ignorable code points.
  // `word` should be well-formed UTF-16: the normalizer replaces an unpaired
  // surrogate with U+FFFD. Lookups never match such words (see
  // WordsContain()).
  // `word` is taken by value so that callers can move a temporary in and a word
  // that is already normalized, the common case, is moved out without a copy.
  static std::u16string Normalize(std::u16string word);

  // Returns true if `word`, once normalized, is in `words`. Ill-formed UTF-16
  // (an unpaired surrogate) matches nothing; otherwise normalizing would turn
  // it into U+FFFD and match a stored word with U+FFFD in its place.
  static bool WordsContain(const Words& words, std::u16string_view word);

  // Removes `words_removed`, then adds `words_added`, normalizing each word
  // first. Words longer than
  // spellcheck::kMaxDocumentCustomDictionaryInputWordBytes as supplied are
  // skipped before normalizing. A word to add is also skipped if, once
  // normalized, it is empty, starts or ends with whitespace, or is longer than
  // spellcheck::kMaxDocumentCustomDictionaryWordBytes. Once the dictionary
  // holds spellcheck::kMaxDocumentCustomDictionaryWords words the remaining
  // additions are dropped. Because removals are applied first and shrink the
  // dictionary, the cap bounds the words held at any one time rather than the
  // number of changes.
  //
  // Returns the normalized words that this call inserted, after the removals.
  // A word that was already in the dictionary and is in both `words_removed`
  // and `words_added` is included.
  [[nodiscard]] Words Update(const std::vector<std::string>& words_added,
                             const std::vector<std::string>& words_removed);

  // Returns true if `word`, once normalized, is in the dictionary. Matching is
  // case-sensitive.
  bool Contains(std::u16string_view word) const {
    return WordsContain(words_, word);
  }

  // Returns the words in the dictionary, normalized and sorted.
  std::vector<std::u16string> GetWords() const;

  // Removes every word.
  void Clear();

  bool empty() const { return words_.empty(); }
  size_t size() const { return words_.size(); }

 private:
  Words words_;
};

#endif  // COMPONENTS_SPELLCHECK_RENDERER_DOCUMENT_CUSTOM_DICTIONARY_H_
