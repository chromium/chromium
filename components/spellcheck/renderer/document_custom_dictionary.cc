// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/spellcheck/renderer/document_custom_dictionary.h"

#include <algorithm>

#include "base/strings/utf_string_conversions.h"
#include "components/spellcheck/common/spellcheck_common.h"

DocumentCustomDictionary::DocumentCustomDictionary() = default;

DocumentCustomDictionary::~DocumentCustomDictionary() = default;

std::vector<std::string> DocumentCustomDictionary::Update(
    const std::vector<std::string>& words_added,
    const std::vector<std::string>& words_removed) {
  for (const std::string& word : words_removed) {
    words_.erase(base::UTF8ToUTF16(word));
  }

  std::vector<std::string> added;
  added.reserve(words_added.size());
  for (const std::string& word : words_added) {
    if (word.size() > spellcheck::kMaxDocumentCustomDictionaryWordBytes) {
      continue;
    }
    if (words_.size() >= spellcheck::kMaxDocumentCustomDictionaryWords) {
      // Once the cap is reached every later word would be rejected.
      break;
    }
    if (words_.insert(base::UTF8ToUTF16(word)).second) {
      added.push_back(word);
    }
  }
  return added;
}

bool DocumentCustomDictionary::Contains(std::u16string_view word) const {
  return words_.contains(word);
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
