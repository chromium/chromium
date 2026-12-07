// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SPELLCHECK_COMMON_SPELLCHECK_COMMON_H_
#define COMPONENTS_SPELLCHECK_COMMON_SPELLCHECK_COMMON_H_

#include <stddef.h>

#include <string>
#include <string_view>
#include <vector>

#include "components/spellcheck/common/spellcheck_result.h"

namespace base {
class FilePath;
}

namespace spellcheck {

// Short type for holding word replacements per individual language.
using PerLanguageSuggestions = std::vector<std::vector<std::u16string>>;

// Max number of dictionary suggestions.
static const int kMaxSuggestions = 5;

// Maximum number of words in the custom spellcheck dictionary that can be
// synced.
static const size_t kMaxSyncableDictionaryWords = 1300;

// Maximum number of bytes in a word that can be added to the custom spellcheck
// dictionary. When changing this value, also change the corresponding value in
// chrome/browser/resources/settings/languages_page/edit_dictionary_page.js
static const size_t kMaxCustomDictionaryWordBytes = 99;

// Maximum number of words a single frame's per-document custom dictionary
// (populated via the SpellCheckCustomDictionary web API) may hold. Adds
// beyond this limit are silently dropped.
static const size_t kMaxDocumentCustomDictionaryWords = 20000;

// Maximum number of bytes in a word that can be added to a per-document custom
// dictionary via the SpellCheckCustomDictionary web API, measured in UTF-8
// after normalizing the word (see DocumentCustomDictionary::Normalize()).
static const size_t kMaxDocumentCustomDictionaryWordBytes = 128;

// Maximum number of bytes, in UTF-8 as supplied, of a word passed to the
// SpellCheckCustomDictionary web API's addWords() or removeWords(). Longer
// inputs are skipped before normalizing, which bounds the work a page can
// cause. It leaves room for invisible characters and decomposed forms that
// normalization removes or composes.
//
// The factor is how many times longer, in UTF-8, an input may be than the
// normalized word it becomes. The largest known shrinkage from width folding
// and NFC composition alone is 3.5x (e.g. full-width U+FF35 U+0308 U+0304, 7
// bytes, normalizes to U+01D5, 2 bytes). Removing default ignorable code points
// can shrink it by any amount, since a page can repeat them, so no factor
// covers every input: 8 allows that worst known case for folding and
// composition with as much again to spare for invisible characters. Longer
// inputs are skipped even if they would normalize to within the limit; this cap
// bounds work, not correctness.
inline constexpr size_t kDocumentCustomDictionaryInputExpansionFactor = 8;
inline constexpr size_t kMaxDocumentCustomDictionaryInputWordBytes =
    kDocumentCustomDictionaryInputExpansionFactor *
    kMaxDocumentCustomDictionaryWordBytes;

base::FilePath GetVersionedFileName(std::string_view input_language,
                                    const base::FilePath& dict_dir);

// Returns the spellcheck language that should be used for |language|. For
// example, converts "hu-HU" into "hu", because we have only one variant of
// Hungarian. Converts "en-US" into "en-US", because we have several variants of
// English dictionaries.
//
// Returns an empty string if no spellcheck language found. For example, there's
// no single dictionary for English, so this function returns an empty string
// for "en".
std::string GetCorrespondingSpellCheckLanguage(std::string_view language);

// Get SpellChecker supported languages.
std::vector<std::string> SpellCheckLanguages();

// Gets the ISO codes for the language and country of this |locale|. The
// |locale| is an ISO locale ID that may not include a country ID, e.g., "fr" or
// "de". This method converts the UI locale to a full locale ID and converts the
// full locale ID to an ISO language code and an ISO3 country code.
void GetISOLanguageCountryCodeFromLocale(const std::string& locale,
                                         std::string* language_code,
                                         std::string* country_code);

// Evenly fill |optional_suggestions| with a maximum of |kMaxSuggestions|
// suggestions from |suggestions_list|. suggestions_list[i][j] is the j-th
// suggestion from the i-th language's suggestions. |optional_suggestions|
// cannot be null.
void FillSuggestions(
    const std::vector<std::vector<std::u16string>>& suggestions_list,
    std::vector<std::u16string>* optional_suggestions);

}  // namespace spellcheck

#endif  // COMPONENTS_SPELLCHECK_COMMON_SPELLCHECK_COMMON_H_
