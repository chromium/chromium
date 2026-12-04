// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/spellcheck/renderer/document_custom_dictionary.h"

#include <string>
#include <tuple>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(DocumentCustomDictionaryTest, StartsEmpty) {
  DocumentCustomDictionary dictionary;
  EXPECT_TRUE(dictionary.empty());
  EXPECT_EQ(0u, dictionary.size());
  EXPECT_FALSE(dictionary.Contains(u"Pikachu"));
  EXPECT_THAT(dictionary.GetWords(), IsEmpty());
}

TEST(DocumentCustomDictionaryTest, AddAndRemove) {
  DocumentCustomDictionary dictionary;
  EXPECT_THAT(dictionary.Update({"Pikachu", "destruynn"}, {}),
              ElementsAre("Pikachu", "destruynn"));
  EXPECT_EQ(2u, dictionary.size());
  EXPECT_TRUE(dictionary.Contains(u"Pikachu"));
  EXPECT_TRUE(dictionary.Contains(u"destruynn"));

  EXPECT_THAT(dictionary.Update({}, {"destruynn"}), IsEmpty());
  EXPECT_EQ(1u, dictionary.size());
  EXPECT_TRUE(dictionary.Contains(u"Pikachu"));
  EXPECT_FALSE(dictionary.Contains(u"destruynn"));
}

TEST(DocumentCustomDictionaryTest, MatchesExactly) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"Pikachu"}, {});
  EXPECT_FALSE(dictionary.Contains(u"pikachu"));
  EXPECT_FALSE(dictionary.Contains(u"PIKACHU"));
  EXPECT_FALSE(dictionary.Contains(u"Pikach"));
  EXPECT_FALSE(dictionary.Contains(u"Pikachus"));
  EXPECT_FALSE(dictionary.Contains(u""));
}

TEST(DocumentCustomDictionaryTest, MatchesNonAsciiWords) {
  DocumentCustomDictionary dictionary;
  // "привет" in UTF-8.
  std::ignore = dictionary.Update(
      {"\xD0\xBF\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82"}, {});
  EXPECT_TRUE(dictionary.Contains(u"привет"));
}

TEST(DocumentCustomDictionaryTest, ReturnsOnlyNewWords) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha"}, {});
  EXPECT_THAT(dictionary.Update({"alpha", "beta", "beta"}, {}),
              ElementsAre("beta"));
  EXPECT_EQ(2u, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, AppliesRemovalsBeforeAdditions) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha"}, {});
  // A word both removed and added in one update ends up in the dictionary,
  // and is reported as added.
  EXPECT_THAT(dictionary.Update({"alpha"}, {"alpha"}), ElementsAre("alpha"));
  EXPECT_TRUE(dictionary.Contains(u"alpha"));
}

TEST(DocumentCustomDictionaryTest, SkipsOverlongWords) {
  DocumentCustomDictionary dictionary;
  const std::string longest(spellcheck::kMaxDocumentCustomDictionaryWordBytes,
                            'a');
  const std::string overlong(
      spellcheck::kMaxDocumentCustomDictionaryWordBytes + 1, 'b');
  EXPECT_THAT(dictionary.Update({overlong, longest, "valid"}, {}),
              ElementsAre(longest, "valid"));
  EXPECT_EQ(2u, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, EnforcesWordCountCap) {
  DocumentCustomDictionary dictionary;
  std::vector<std::string> words;
  words.reserve(spellcheck::kMaxDocumentCustomDictionaryWords + 1);
  for (size_t i = 0; i < spellcheck::kMaxDocumentCustomDictionaryWords + 1;
       ++i) {
    words.push_back("word" + base::NumberToString(i));
  }
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords,
            dictionary.Update(words, {}).size());
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords, dictionary.size());
  EXPECT_FALSE(dictionary.Contains(
      u"word" +
      base::NumberToString16(spellcheck::kMaxDocumentCustomDictionaryWords)));

  // The cap bounds the words held at once, so removing a word makes room.
  EXPECT_THAT(dictionary.Update({"extra"}, {"word0"}), ElementsAre("extra"));
  EXPECT_EQ(spellcheck::kMaxDocumentCustomDictionaryWords, dictionary.size());
}

TEST(DocumentCustomDictionaryTest, GetWordsIsSorted) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"zeta", "alpha", "Pikachu"}, {});
  EXPECT_THAT(dictionary.GetWords(),
              ElementsAre(u"Pikachu", u"alpha", u"zeta"));
}

TEST(DocumentCustomDictionaryTest, Clear) {
  DocumentCustomDictionary dictionary;
  std::ignore = dictionary.Update({"alpha", "beta"}, {});
  dictionary.Clear();
  EXPECT_TRUE(dictionary.empty());
  EXPECT_FALSE(dictionary.Contains(u"alpha"));
}

}  // namespace
