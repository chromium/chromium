// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "components/spellcheck/common/spellcheck_features.h"
#include "components/spellcheck/common/spellcheck_result.h"
#include "components/spellcheck/renderer/empty_local_interface_provider.h"
#include "components/spellcheck/renderer/spellcheck.h"
#include "components/spellcheck/renderer/spellcheck_provider_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_text_checking_result.h"

namespace {

struct SpellcheckTestCase {
  // A string of text for checking.
  const wchar_t* input;
  // The position and the length of the first misspelled word, if any.
  size_t expected_misspelling_start;
  size_t expected_misspelling_length;
};

base::FilePath GetHunspellDirectory() {
  base::FilePath hunspell_directory;
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT,
                              &hunspell_directory)) {
    return base::FilePath();
  }

  hunspell_directory = hunspell_directory.AppendASCII("third_party");
  hunspell_directory = hunspell_directory.AppendASCII("hunspell_dictionaries");
  return hunspell_directory;
}

}  // namespace

class MultilingualSpellCheckTest : public testing::TestWithParam<bool> {
 public:
  MultilingualSpellCheckTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          spellcheck::kLazyInitializeSpellcheckCharAttribute);
    } else {
      feature_list_.InitAndDisableFeature(
          spellcheck::kLazyInitializeSpellcheckCharAttribute);
    }
  }

  void ReinitializeSpellCheck(const std::string& unsplit_languages) {
    spellcheck_ = new SpellCheck(&embedder_provider_);
    provider_ = std::make_unique<TestingSpellCheckProvider>(
        spellcheck_, &embedder_provider_);
    InitializeSpellCheck(unsplit_languages);
  }

  void InitializeSpellCheck(const std::string& unsplit_languages) {
    base::FilePath hunspell_directory = GetHunspellDirectory();
    EXPECT_FALSE(hunspell_directory.empty());
    std::vector<std::string> languages = base::SplitString(
        unsplit_languages, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);

    for (const auto& language : languages) {
      base::File file(
          spellcheck::GetVersionedFileName(language, hunspell_directory),
          base::File::FLAG_OPEN | base::File::FLAG_READ);
      spellcheck_->AddSpellcheckLanguage(std::move(file), language);
    }
  }

  ~MultilingualSpellCheckTest() override = default;
  TestingSpellCheckProvider* provider() { return provider_.get(); }

 private:
  base::test::ScopedFeatureList feature_list_;

 protected:
  void CheckSpellCheckWordResults(
      const std::string& languages,
      base::span<const SpellcheckTestCase> test_cases) {
    for (size_t i = 0; i < test_cases.size(); ++i) {
      size_t misspelling_start = 0;
      size_t misspelling_length = 0;
      static_cast<blink::WebTextCheckClient*>(provider())
          ->CheckSpelling(blink::WebString::FromUtf16(
                              base::WideToUTF16(test_cases[i].input)),
                          misspelling_start, misspelling_length, nullptr);

      EXPECT_EQ(test_cases[i].expected_misspelling_start, misspelling_start)
          << "Improper misspelling location found with the languages "
          << languages << " when checking \"" << test_cases[i].input << "\".";
      EXPECT_EQ(test_cases[i].expected_misspelling_length, misspelling_length)
          << "Improper misspelling length found with the languages "
          << languages << " when checking \"" << test_cases[i].input << "\".";
    }
  }

  void ExpectSpellCheckWordResults(
      const std::string& languages,
      base::span<const SpellcheckTestCase> test_cases) {
    ReinitializeSpellCheck(languages);
    CheckSpellCheckWordResults(languages, test_cases);
  }

  void ExpectSpellCheckWordResultsWithoutLanguages(
      const std::string& languages,
      base::span<const SpellcheckTestCase> test_cases) {
    spellcheck_ = new SpellCheck(&embedder_provider_);
    provider_ = std::make_unique<TestingSpellCheckProvider>(
        spellcheck_, &embedder_provider_);
    CheckSpellCheckWordResults(languages, test_cases);
  }

  void ExpectSpellCheckParagraphResults(
      const std::u16string& input,
      const std::vector<SpellCheckResult>& expected) {
    const std::vector<blink::WebTextCheckingResult> results =
        SpellCheckParagraphResults(input);

    EXPECT_EQ(expected.size(), results.size());
    size_t size = std::min(results.size(), expected.size());
    for (size_t i = 0; i < size; ++i) {
      EXPECT_EQ(blink::kWebTextDecorationTypeSpelling, results[i].decoration);
      EXPECT_EQ(expected[i].location, results[i].location);
      EXPECT_EQ(expected[i].length, results[i].length);
    }
  }

  // Returns the paragraph results for `input`, filtered by the provider's
  // per-document custom words.
  std::vector<blink::WebTextCheckingResult> SpellCheckParagraphResults(
      const std::u16string& input) {
    std::vector<blink::WebTextCheckingResult> results;
    spellcheck_->SpellCheckParagraph(input, provider_->GetSpellCheckHost(),
                                     &results,
                                     &provider_->document_custom_dictionary());
    return results;
  }

 private:
  base::test::TaskEnvironment task_environment_;
  spellcheck::EmptyLocalInterfaceProvider embedder_provider_;

  // Owned by |provider_|.
  raw_ptr<SpellCheck, DanglingUntriaged> spellcheck_;
  std::unique_ptr<TestingSpellCheckProvider> provider_;
};

// Check that a string of different words is properly spellchecked for different
// combinations of different languages.
TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckWord) {
  static const SpellcheckTestCase kTestCases[] = {
      // An English, Spanish, Russian, and Greek word, all spelled correctly.
      {L"rocket destruyan \x0432\x0441\x0435\x0445 \x03C4\x03B9\x03C2", 0, 0},
      // A misspelled English word.
      {L"rocktt destruyan \x0432\x0441\x0435\x0445 \x03C4\x03B9\x03C2", 0, 6},
      // A misspelled Spanish word.
      {L"rocket destruynn \x0432\x0441\x0435\x0445 \x03C4\x03B9\x03C2", 7, 9},
      // A misspelled Russian word.
      {L"rocket destruyan \x0430\x0430\x0430\x0430 \x03C4\x03B9\x03C2", 17, 4},
      // A misspelled Greek word.
      {L"rocket destruyan \x0432\x0441\x0435\x0445 \x03B1\x03B1\x03B1\x03B1",
       22, 4},
      // An English word, then Russian, and then a misspelled English word.
      {L"rocket \x0432\x0441\x0435\x0445 rocktt", 12, 6},
  };

  // A sorted list of languages. This must start sorted to get all possible
  // permutations.
  std::string languages = "el-GR,en-US,es-ES,ru-RU";
  std::vector<std::string_view> permuted_languages = base::SplitStringPiece(
      languages, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);

  do {
    std::string reordered_languages = base::JoinString(permuted_languages, ",");
    ExpectSpellCheckWordResults(reordered_languages, kTestCases);
  } while (std::next_permutation(permuted_languages.begin(),
                                 permuted_languages.end()));
}

TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckWordEnglishSpanish) {
  static const SpellcheckTestCase kTestCases[] = {
      {L"", 0, 0},
      {L"head hand foot legs arms", 0, 0},
      {L"head hand foot legs arms zzzz", 25, 4},
      {L"head hand zzzz foot legs arms", 10, 4},
      {L"zzzz head hand foot legs arms", 0, 4},
      {L"zzzz head zzzz foot zzzz arms", 0, 4},
      {L"head hand foot arms zzzz zzzz", 20, 4},
      {L"I do not want a monstrous snake near me.", 0, 0},
      {L"zz do not want a monstrous snake near me.", 0, 2},
      {L"I do not want zz monstrous snake near me.", 14, 2},
      {L"I do not want a monstrous zz near me.", 26, 2},
      {L"I do not want a monstrou snake near me.", 16, 8},
      {L"I do not want a monstrous snake near zz.", 37, 2},
      {L"Partially Spanish is very bueno.", 0, 0},
      {L"Sleeping in the biblioteca is good.", 0, 0},
      {L"Hermano is my favorite name.", 0, 0},
      {L"hola hola hola hola hola hola", 0, 0},
      {L"sand hola hola hola hola hola", 0, 0},
      {L"hola sand sand sand sand sand", 0, 0},
      {L"sand sand sand sand sand hola", 0, 0},
      {L"sand hola sand hola sand hola", 0, 0},
      {L"hola sand hola sand hola sand", 0, 0},
      {L"hola:legs", 0, 9},
      {L"legs:hola", 0, 9},
  };
  ExpectSpellCheckWordResults("en-US,es-ES", kTestCases);
}

// To check when no language is set, no spelling check and no crash.
TEST_P(MultilingualSpellCheckTest,
       MultilingualSpellCheckCustomDictionarySpellCheckWordWithoutLanguage) {
  static const SpellcheckTestCase kTestCases[] = {
      // An Pokemon name.
      {L"Pikachu destruyan", 0, 0},
      // A misspelled Spanish word.
      {L"hello destruynn", 0, 0},
  };
  ExpectSpellCheckWordResultsWithoutLanguages("", kTestCases);

  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Pikachu", "destruynn"}, {});
  static const SpellcheckTestCase kNewTestCases1[] = {
      // An Pokemon name.
      {L"Pikachu destruyan", 0, 0},
      // A misspelled Spanish word.
      {L"hello destruynn", 0, 0},
  };
  // Use the same SpellCheck instance.
  ExpectSpellCheckWordResultsWithoutLanguages("", kNewTestCases1);
}

TEST_P(MultilingualSpellCheckTest,
       MultilingualSpellCheckCustomDictionarySpellCheckWord) {
  static const SpellcheckTestCase kTestCases[] = {
      // An Pokemon name.
      {L"Pikachu destruyan", 0, 7},
      // A misspelled Spanish word.
      {L"hello destruynn", 6, 9},
  };
  // ReinitializeSpellCheck.
  ExpectSpellCheckWordResults("en-US,es-ES", kTestCases);

  // Insert the Pokemon name & misspelled word to SpellCheckDictionary.

  // Insert the Pokemon name and the misspelled Spanish word to
  // SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Pikachu", "destruynn"}, {});
  static const SpellcheckTestCase kNewTestCases1[] = {
      // An Pokemon name.
      {L"Pikachu destruyan", 0, 0},
      // A misspelled Spanish word.
      {L"hello destruynn", 0, 0},
  };
  // Use the same SpellCheck instance.
  CheckSpellCheckWordResults("en-US,es-ES", kNewTestCases1);

  // Remove the the misspelled Spanish word from SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({}, {"destruynn"});
  static const SpellcheckTestCase kNewTestCases2[] = {
      // An Pokemon name.
      {L"Pikachu destruyan", 0, 0},
      // A misspelled Spanish word.
      {L"hello destruynn", 6, 9},
  };
  CheckSpellCheckWordResults("en-US,es-ES", kNewTestCases2);
}

// Word added to the SpellCheckDictionary applies for all languages.
TEST_P(MultilingualSpellCheckTest,
       SpellCheckCustomDictionarySpellCheckWordRegardlessLang) {
  static const SpellcheckTestCase kTestCases[] = {
      // A Pokemon name in English.
      {L"Pikachu hola", 0, 7},
      // A Pokemon name in Spanish.
      {L"hello Pikachu", 6, 7},
  };
  // ReinitializeSpellCheck.
  ExpectSpellCheckWordResults("en-US,es-ES", kTestCases);

  // Insert the misspelled words to SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});

  static const SpellcheckTestCase kNewTestCases[] = {
      // A Pokemon name in English.
      {L"Pikachu hola", 0, 0},
      // A Pokemon name in Spanish.
      {L"hello Pikachu", 0, 0},
  };
  // Use the same SpellCheck instance - no initialization here.
  CheckSpellCheckWordResults("en-US,es-ES", kNewTestCases);
}

// Cross-script counterpart of the above for the synchronous CheckSpelling()
// path.
TEST_P(MultilingualSpellCheckTest,
       MultilingualCrossScriptCustomDictionarySpellCheckWord) {
  // English is the first enabled language; the Cyrillic word below ("пикачу")
  // is in the script of the second language (ru-RU), which flags it as
  // misspelled.
  const wchar_t kCyrillicWord[] = L"\x043F\x0438\x043A\x0430\x0447\x0443";

  // Baseline: the word is flagged before it is added to the dictionary.
  const SpellcheckTestCase kFlagged[] = {{kCyrillicWord, 0, 6}};
  // ReinitializeSpellCheck.
  ExpectSpellCheckWordResults("en-US,ru-RU", kFlagged);

  // Add the Cyrillic word via the web API. It must now be accepted even though
  // the first enabled language (English) is in a different script.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({base::WideToUTF8(kCyrillicWord)},
                                          {});
  const SpellcheckTestCase kAccepted[] = {{kCyrillicWord, 0, 0}};
  // Use the same SpellCheck instance.
  CheckSpellCheckWordResults("en-US,ru-RU", kAccepted);

  // Removing it restores the misspelling.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({},
                                          {base::WideToUTF8(kCyrillicWord)});
  CheckSpellCheckWordResults("en-US,ru-RU", kFlagged);
}

// A word added in one Unicode normalization form matches text that spells it
// in another, for the synchronous CheckSpelling() path.
TEST_P(MultilingualSpellCheckTest,
       CustomDictionarySpellCheckWordMatchesAcrossNormalizationForms) {
  // "Pikachú" precomposed (U+00FA) and decomposed (u + U+0301).
  const wchar_t kComposed[] = L"Pikach\x00FA";
  const wchar_t kDecomposed[] = L"Pikachu\x0301";

  const SpellcheckTestCase kFlagged[] = {{kComposed, 0, 7},
                                         {kDecomposed, 0, 8}};
  // ReinitializeSpellCheck.
  ExpectSpellCheckWordResults("en-US,es-ES", kFlagged);

  const SpellcheckTestCase kAccepted[] = {{kComposed, 0, 0},
                                          {kDecomposed, 0, 0}};

  // Add the composed form; both spellings are accepted.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({base::WideToUTF8(kComposed)}, {});
  CheckSpellCheckWordResults("en-US,es-ES", kAccepted);

  // Removing the decomposed form removes the composed entry.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({}, {base::WideToUTF8(kDecomposed)});
  CheckSpellCheckWordResults("en-US,es-ES", kFlagged);

  // Add the decomposed form; both spellings are accepted.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({base::WideToUTF8(kDecomposed)}, {});
  CheckSpellCheckWordResults("en-US,es-ES", kAccepted);
}

// If there are no spellcheck languages, no text should be marked as misspelled.
TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckParagraphBlank) {
  ReinitializeSpellCheck(std::string());

  ExpectSpellCheckParagraphResults(
      // English, German, Spanish, and a misspelled word.
      u"rocket Schwarzkommando destruyan pcnyhon",
      std::vector<SpellCheckResult>());
}

// Make sure nothing is considered misspelled when at least one of the selected
// languages determines that a word is correctly spelled.
TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckParagraphCorrect) {
  ReinitializeSpellCheck("en-US,es-ES,de-DE");

  ExpectSpellCheckParagraphResults(
      // English, German, and Spanish words, all spelled correctly.
      u"rocket Schwarzkommando destruyan", std::vector<SpellCheckResult>());
}

// Make sure that all the misspellings in the text are found.
TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckParagraph) {
  ReinitializeSpellCheck("en-US,es-ES");
  std::vector<SpellCheckResult> expected;
  expected.emplace_back(spellcheck::Decoration::SPELLING, 7, 15);
  expected.emplace_back(spellcheck::Decoration::SPELLING, 33, 7);

  ExpectSpellCheckParagraphResults(
      // English, German, Spanish, and a misspelled word.
      u"rocket Schwarzkommando destruyan pcnyhon", expected);
}

TEST_P(MultilingualSpellCheckTest,
       MultilingualCustomDictionarySpellCheckParagraph) {
  ReinitializeSpellCheck("en-US,es-ES");
  std::vector<SpellCheckResult> expected;
  expected.emplace_back(spellcheck::Decoration::SPELLING, 7, 15);
  expected.emplace_back(spellcheck::Decoration::SPELLING, 33, 7);

  ExpectSpellCheckParagraphResults(
      // English, German, Spanish, and a misspelled word.
      u"rocket Schwarzkommando destruyan pcnyhon", expected);

  // Insert one of the misspelled word to SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Schwarzkommando"}, {});
  std::vector<SpellCheckResult> expected1;
  expected1.emplace_back(spellcheck::Decoration::SPELLING, 33, 7);
  ExpectSpellCheckParagraphResults(
      // English, German, Spanish, and a misspelled word.
      u"rocket Schwarzkommando destruyan pcnyhon", expected1);

  // Remove the inserted word from the SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({}, {"Schwarzkommando"});
  ExpectSpellCheckParagraphResults(
      // English, German, Spanish, and a misspelled word.
      u"rocket Schwarzkommando destruyan pcnyhon", expected);

  // Insert all the misspelled word to SpellCheckDictionary.
  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Schwarzkommando", "pcnyhon"}, {});

  ExpectSpellCheckParagraphResults(
      // English, German, and Spanish words, all spelled correctly.
      u"rocket Schwarzkommando destruyan pcnyhon",
      std::vector<SpellCheckResult>());
}

// Paragraph counterpart of
// CustomDictionarySpellCheckWordMatchesAcrossNormalizationForms.
TEST_P(MultilingualSpellCheckTest,
       CustomDictionarySpellCheckParagraphMatchesAcrossNormalizationForms) {
  ReinitializeSpellCheck("en-US,es-ES");
  // "rocket Pikachu Pikachu", each with an acute accent on the final "u":
  // precomposed (U+00FA), then decomposed (u + U+0301).
  const std::u16string kText = u"rocket Pikach\u00fa Pikachu\u0301";
  std::vector<SpellCheckResult> expected;
  expected.emplace_back(spellcheck::Decoration::SPELLING, 7, 7);
  expected.emplace_back(spellcheck::Decoration::SPELLING, 15, 8);
  ExpectSpellCheckParagraphResults(kText, expected);

  static_cast<blink::WebTextCheckClient*>(provider())
      ->SpellCheckCustomDictionaryChanged({"Pikachu\xCC\x81"}, {});
  ExpectSpellCheckParagraphResults(kText, std::vector<SpellCheckResult>());
}

// Ensure that suggestions are handled properly for multiple languages.
TEST_P(MultilingualSpellCheckTest, MultilingualSpellCheckSuggestions) {
  ReinitializeSpellCheck("en-US,es-ES");
  struct TestCases {
    // A string of text for checking.
    const wchar_t* input;
    // The position and the length of the first invalid word.
    size_t expected_misspelling_start;
    size_t expected_misspelling_length;
    // A comma separated string of suggested words that should occur, in their
    // expected order.
    const wchar_t* expected_suggestions;
  };
  static const auto kTestCases = std::to_array<TestCases>({
      {L"rocket", 0, 0},
      {L"destruyan", 0, 0},
      {L"rocet", 0, 5, L"rocket,roce,crochet,troce,rocen"},
      {L"jum", 0, 3, L"hum,jun,ju,um,juma"},
      {L"asdne", 0, 5, L"sadness,desasne"},
  });

  for (size_t i = 0; i < std::size(kTestCases); ++i) {
    std::vector<blink::WebString> suggestions;
    size_t misspelling_start;
    size_t misspelling_length;
    static_cast<blink::WebTextCheckClient*>(provider())
        ->CheckSpelling(
            blink::WebString::FromUtf16(base::WideToUTF16(kTestCases[i].input)),
            misspelling_start, misspelling_length, &suggestions);

    EXPECT_EQ(kTestCases[i].expected_misspelling_start, misspelling_start);
    EXPECT_EQ(kTestCases[i].expected_misspelling_length, misspelling_length);
    if (!kTestCases[i].expected_suggestions) {
      EXPECT_EQ(0UL, suggestions.size());
      continue;
    }

    std::vector<std::u16string> expected_suggestions = base::SplitString(
        base::WideToUTF16(kTestCases[i].expected_suggestions),
        std::u16string(1, ','), base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);

    EXPECT_EQ(expected_suggestions.size(), suggestions.size());
    for (size_t j = 0;
         j < std::min(expected_suggestions.size(), suggestions.size()); j++) {
      EXPECT_EQ(expected_suggestions[j], suggestions[j].Utf16());
    }
  }
}

// Checks, end to end through the word iterator and Hunspell, that a custom word
// matches text that spells it with invisible characters or in full width: the
// iterator must keep such a word whole for the match to happen. Also records
// where the iterator splits words instead, since no matching rule can help
// there.
TEST_P(MultilingualSpellCheckTest,
       CustomDictionaryMatchesAcrossIgnorablesAndWidthsInParagraph) {
  ReinitializeSpellCheck("en-US");

  struct Range {
    int location;
    int length;
  };
  struct TestCase {
    const char16_t* text;
    // Where the misspelled word(s) are flagged before "flimzzle" is added.
    std::vector<Range> flagged;
    // Whether adding "flimzzle" suppresses every flag.
    bool suppressed;
  };
  const TestCase kCases[] = {
      {u"a flimzzle b", {{2, 8}}, true},
      // Default ignorable code points inside the word: the iterator keeps the
      // word whole, and normalization removes them before matching.
      {u"a flim\u00adzzle b", {{2, 9}}, true},       // SOFT HYPHEN
      {u"a flim\u2060zzle b", {{2, 9}}, true},       // WORD JOINER
      {u"a flim\ufeffzzle b", {{2, 9}}, true},       // ZWNBSP (BOM)
      {u"a flim\u200ezzle b", {{2, 9}}, true},       // LEFT-TO-RIGHT MARK
      {u"a flim\u200fzzle b", {{2, 9}}, true},       // RIGHT-TO-LEFT MARK
      {u"a flim\u202azzle b", {{2, 9}}, true},       // LEFT-TO-RIGHT EMBEDDING
      {u"a flim\ufe0fzzle b", {{2, 9}}, true},       // VARIATION SELECTOR-16
      {u"a flim\U000e0100zzle b", {{2, 10}}, true},  // VARIATION SELECTOR-17
      {u"a flim\U000e0041zzle b", {{2, 10}}, true},  // TAG LATIN CAPITAL A
      // At the edges of the word: a leading mark is left outside the word, and
      // trailing ones are part of it.
      {u"a \u200eflimzzle b", {{3, 8}}, true},
      {u"a flimzzle\u00ad b", {{2, 9}}, true},
      {u"a flimzzle\ufe0f b", {{2, 9}}, true},
      // Full-width letters.
      {u"a \uff46\uff4c\uff49\uff4d\uff5a\uff5a\uff4c\uff45 b", {{2, 8}}, true},
      // ZERO WIDTH NON-JOINER and COMBINING GRAPHEME JOINER are kept by
      // normalization, so the word is a different spelling and stays flagged.
      {u"a flim\u200czzle b", {{2, 9}}, false},
      {u"a flim\u034fzzle b", {{2, 9}}, false},
      // The iterator splits words at ZERO WIDTH SPACE and ZERO WIDTH JOINER, so
      // neither half is "flimzzle", whatever the matching rules.
      {u"a flim\u200bzzle b", {{2, 4}, {7, 4}}, false},
      {u"a flim\u200dzzle b", {{2, 4}, {7, 4}}, false},
  };

  auto* client = static_cast<blink::WebTextCheckClient*>(provider());
  for (const TestCase& test_case : kCases) {
    const std::u16string text(test_case.text);
    SCOPED_TRACE(base::UTF16ToUTF8(text));

    client->SpellCheckCustomDictionaryChanged({}, {"flimzzle"});
    const std::vector<blink::WebTextCheckingResult> flagged =
        SpellCheckParagraphResults(text);
    ASSERT_EQ(test_case.flagged.size(), flagged.size());
    for (size_t k = 0; k < flagged.size(); ++k) {
      EXPECT_EQ(test_case.flagged[k].location, flagged[k].location);
      EXPECT_EQ(test_case.flagged[k].length, flagged[k].length);
    }

    client->SpellCheckCustomDictionaryChanged({"flimzzle"}, {});
    EXPECT_EQ(test_case.suppressed, SpellCheckParagraphResults(text).empty());
  }
}

INSTANTIATE_TEST_SUITE_P(All, MultilingualSpellCheckTest, testing::Bool());
