// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/spellcheck/common/spellcheck_common.h"
#include "components/spellcheck/common/spellcheck_features.h"
#include "components/spellcheck/common/spellcheck_result.h"
#include "components/spellcheck/renderer/spellcheck.h"
#include "components/spellcheck/renderer/spellcheck_provider_test.h"
#include "components/spellcheck/spellcheck_buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_string.h"
#include "third_party/blink/public/web/web_text_checking_result.h"
#include "third_party/blink/public/web/web_text_decoration_type.h"

namespace {

using testing::IsEmpty;

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)
struct HybridSpellCheckTestCase {
  size_t language_count;
  size_t enabled_language_count;
  size_t expected_spelling_service_calls_count;
  size_t expected_text_check_requests_count;
};

struct CombineSpellCheckResultsTestCase {
  std::string browser_locale;
  std::string renderer_locale;
  const wchar_t* text;
  std::vector<SpellCheckResult> browser_results;
  bool use_spelling_service;
  std::vector<blink::WebTextCheckingResult> expected_results;
};

std::ostream& operator<<(std::ostream& out,
                         const CombineSpellCheckResultsTestCase& test_case) {
  out << "browser_locale=" << test_case.browser_locale
      << ", renderer_locale=" << test_case.renderer_locale << ", text=\""
      << test_case.text
      << "\", use_spelling_service=" << test_case.use_spelling_service;
  return out;
}
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)

class SpellCheckProviderCacheTest : public SpellCheckProviderTest {
 protected:
  void UpdateCustomDictionary() {
    SpellCheck* spellcheck = provider_.spellcheck();
    EXPECT_NE(spellcheck, nullptr);
    // Skip adding friend class - use public CustomDictionaryChanged from
    // |spellcheck::mojom::SpellChecker|
    static_cast<spellcheck::mojom::SpellChecker*>(spellcheck)
        ->CustomDictionaryChanged({}, {});
  }
};

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)
// Test fixture for testing hybrid check cases.
class HybridSpellCheckTest
    : public testing::TestWithParam<HybridSpellCheckTestCase> {
 public:
  HybridSpellCheckTest() : provider_(&embedder_provider_) {}
  ~HybridSpellCheckTest() override = default;

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  spellcheck::EmptyLocalInterfaceProvider embedder_provider_;
  TestingSpellCheckProvider provider_;
};

// Test fixture for testing combining results from both the native spell checker
// and Hunspell.
class CombineSpellCheckResultsTest
    : public testing::TestWithParam<CombineSpellCheckResultsTestCase> {
 public:
  CombineSpellCheckResultsTest() : provider_(&embedder_provider_) {}
  ~CombineSpellCheckResultsTest() override = default;

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
  spellcheck::EmptyLocalInterfaceProvider embedder_provider_;
  TestingSpellCheckProvider provider_;
};
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)

TEST_F(SpellCheckProviderCacheTest, SubstringWithoutMisspellings) {
  FakeTextCheckingResult result;
  FakeTextCheckingCompletion completion(&result);

  std::vector<blink::WebTextCheckingResult> last_results;
  provider_.SetLastResults(u"This is a test", last_results);
  EXPECT_TRUE(provider_.SatisfyRequestFromCache(u"This is a", &completion));
  EXPECT_EQ(result.completion_count_, 1U);
}

TEST_F(SpellCheckProviderCacheTest, SubstringWithMisspellings) {
  FakeTextCheckingResult result;
  FakeTextCheckingCompletion completion(&result);

  std::vector<blink::WebTextCheckingResult> last_results = {
      blink::WebTextCheckingResult(blink::kWebTextDecorationTypeSpelling, 5, 3,
                                   std::vector<blink::WebString>({"isq"}))};
  provider_.SetLastResults(u"This isq a test", last_results);
  EXPECT_TRUE(provider_.SatisfyRequestFromCache(u"This isq a", &completion));
  EXPECT_EQ(result.completion_count_, 1U);
}

TEST_F(SpellCheckProviderCacheTest, ShorterTextNotSubstring) {
  FakeTextCheckingResult result;
  FakeTextCheckingCompletion completion(&result);

  std::vector<blink::WebTextCheckingResult> last_results;
  provider_.SetLastResults(u"This is a test", last_results);
  EXPECT_FALSE(provider_.SatisfyRequestFromCache(u"That is a", &completion));
  EXPECT_EQ(result.completion_count_, 0U);
}

TEST_F(SpellCheckProviderCacheTest, ResetCacheOnCustomDictionaryUpdate) {
  FakeTextCheckingResult result;
  FakeTextCheckingCompletion completion(&result);

  std::vector<blink::WebTextCheckingResult> last_results;
  provider_.SetLastResults(u"This is a test", last_results);

  UpdateCustomDictionary();

  EXPECT_FALSE(provider_.SatisfyRequestFromCache(u"This is a", &completion));
  EXPECT_EQ(result.completion_count_, 0U);
}

TEST_F(SpellCheckProviderCacheTest,
       ResetCacheOnSpellCheckCustomDictionaryUpdate) {
  FakeTextCheckingResult result;
  FakeTextCheckingCompletion completion(&result);

  std::vector<blink::WebTextCheckingResult> last_results;
  provider_.SetLastResults(u"This is a test", last_results);

  SpellCheck* spellcheck = provider_.spellcheck();
  EXPECT_NE(spellcheck, nullptr);

  provider_.spellcheck()->InitializeSpellCheckWithLanguage();
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({}, {});

  EXPECT_FALSE(provider_.SatisfyRequestFromCache(u"This is a", &completion));
  EXPECT_EQ(result.completion_count_, 0U);
}

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)
// Tests that the SpellCheckProvider does not call into the native spell checker
// on Windows when the native spell checker flags are disabled.
TEST_F(SpellCheckProviderTest, ShouldNotUseBrowserSpellCheck) {
  spellcheck::ScopedDisableBrowserSpellCheckerForTesting
      disable_browser_spell_checker;

  FakeTextCheckingResult completion;
  std::u16string text = u"This is a test";
  provider_.RequestTextChecking(
      text, /*spelling_markers=*/{},
      blink::WebTextCheckClient::ShouldForceRefreshTextCheckService::kNo,
      std::make_unique<FakeTextCheckingCompletion>(&completion));

  EXPECT_EQ(provider_.spelling_service_call_count_, 1U);
  EXPECT_EQ(provider_.text_check_requests_.size(), 0U);
  EXPECT_EQ(completion.completion_count_, 1U);
  EXPECT_EQ(completion.cancellation_count_, 0U);
}

static const HybridSpellCheckTestCase kSpellCheckProviderHybridTestsParams[] = {
    // No languages - should go straight to completion
    HybridSpellCheckTestCase{0U, 0U, 0U, 0U},
    // 1 disabled language - should go to browser
    HybridSpellCheckTestCase{1U, 0U, 0U, 1U},
    // 1 enabled language - should skip browser
    HybridSpellCheckTestCase{1U, 1U, 1U, 0U},
    // 1 disabled language, 1 enabled - should should go to browser
    HybridSpellCheckTestCase{2U, 1U, 0U, 1U},
    // 3 enabled languages - should skip browser
    HybridSpellCheckTestCase{3U, 3U, 1U, 0U},
    // 3 disabled languages - should go to browser
    HybridSpellCheckTestCase{3U, 0U, 0U, 1U},
    // 3 disabled languages, 3 enabled - should go to browser
    HybridSpellCheckTestCase{6U, 3U, 0U, 1U}};

// Tests that the SpellCheckProvider calls into the native spell checker only
// when needed.
INSTANTIATE_TEST_SUITE_P(
    SpellCheckProviderHybridTests,
    HybridSpellCheckTest,
    testing::ValuesIn(kSpellCheckProviderHybridTestsParams));

TEST_P(HybridSpellCheckTest, ShouldUseBrowserSpellCheckOnlyWhenNeeded) {
  const auto& test_case = GetParam();

  FakeTextCheckingResult completion;
  provider_.spellcheck()->SetFakeLanguageCounts(
      test_case.language_count, test_case.enabled_language_count);
  provider_.RequestTextChecking(
      u"This is a test",
      /*spelling_markers=*/{},
      blink::WebTextCheckClient::ShouldForceRefreshTextCheckService::kNo,
      std::make_unique<FakeTextCheckingCompletion>(&completion));

  EXPECT_EQ(provider_.spelling_service_call_count_,
            test_case.expected_spelling_service_calls_count);
  EXPECT_EQ(provider_.text_check_requests_.size(),
            test_case.expected_text_check_requests_count);
  EXPECT_EQ(completion.completion_count_,
            test_case.expected_text_check_requests_count > 0u ? 0u : 1u);
  EXPECT_EQ(completion.cancellation_count_, 0U);
}

// Tests that the SpellCheckProvider can correctly combine results from the
// native spell checker and Hunspell.
INSTANTIATE_TEST_SUITE_P(
    SpellCheckProviderCombineResultsTests,
    CombineSpellCheckResultsTest,
    testing::Values(
        // Browser-only check, no browser results
        CombineSpellCheckResultsTestCase{"en-US",
                                         "",
                                         L"This has no misspellings",
                                         {},
                                         false,
                                         {}},

        // Browser-only check, no spelling service, browser results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})},

        // Browser-only check, no spelling service, browser results, some words
        // in character sets with no dictionaries enabled.
        CombineSpellCheckResultsTestCase{
            "en-US",
            "",
            L"Tihs has soem \x3053\x3093\x306B\x3061\x306F \x4F60\x597D "
            L"\xC548\xB155\xD558\xC138\xC694 "
            L"\x0930\x093E\x091C\x0927\x093E\x0928 words in different "
            L"character sets "
            L"(Japanese, Chinese, Korean, Hindi)",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              9,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              14,
                              5,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              20,
                              2,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              23,
                              5,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              29,
                              6,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})},

        // Browser-only check, spelling service, spelling-only browser results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            true,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})},

        // Browser-only check, spelling service, spelling and grammar browser
        // results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::GRAMMAR,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            true,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(blink::WebTextDecorationType::
                                                  kWebTextDecorationTypeGrammar,
                                              9,
                                              4)})},

        // Hybrid check, no browser results
        CombineSpellCheckResultsTestCase{"en-US",
                                         "en-US",
                                         L"This has no misspellings",
                                         {},
                                         false,
                                         {}},

        // Hybrid check, no spelling service, browser results that all coincide
        // with Hunspell results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "en-US",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})},

        // Hybrid check, no spelling service, browser results that partially
        // coincide with Hunspell results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "en-US",
            L"Tihs has soem misspellings",
            {
                SpellCheckResult(spellcheck::Decoration::SPELLING,
                                 0,
                                 4,
                                 {std::u16string(u"foo")}),
                SpellCheckResult(spellcheck::Decoration::SPELLING,
                                 5,
                                 3,
                                 {std::u16string(u"foo")}),
                SpellCheckResult(spellcheck::Decoration::SPELLING,
                                 9,
                                 4,
                                 {std::u16string(u"foo")}),
                SpellCheckResult(spellcheck::Decoration::SPELLING,
                                 14,
                                 12,
                                 {std::u16string(u"foo")}),
            },
            false,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})},

        // Hybrid check, no spelling service, browser results that don't
        // coincide with Hunspell results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "en-US",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              5,
                              3,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              14,
                              12,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>()},

        // Hybrid check, no spelling service, browser results with some that
        // that are in character set that does not have dictionary support (so
        // (are considered spelled correctly)
        CombineSpellCheckResultsTestCase{
            "en-US",
            "fr",
            L"Tihs mot is misspelled in Russian: "
            L"\x043C\x0438\x0440\x0432\x043E\x0439",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              5,
                              3,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              35,
                              6,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>(
                std::vector<blink::WebTextCheckingResult>(
                    {blink::WebTextCheckingResult(
                        blink::WebTextDecorationType::
                            kWebTextDecorationTypeSpelling,
                        0,
                        4)}))},

        // Hybrid check, no spelling service, text with some words in a
        // character set that only has a Hunspell dictionary enabled.
        CombineSpellCheckResultsTestCase{
            "en-US",
            "ru",
            L"Tihs \x0432\x0441\x0435\x0445 is misspelled in Russian: "
            L"\x043C\x0438\x0440\x0432\x043E\x0439",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              5,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              36,
                              6,
                              {std::u16string(u"foo")})},
            false,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     36,
                     6)})},

        // Hybrid check, spelling service, spelling and grammar browser results
        // that all coincide with Hunspell results
        CombineSpellCheckResultsTestCase{
            "en-US",
            "en-US",
            L"Tihs has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::GRAMMAR,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            true,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     0,
                     4),
                 blink::WebTextCheckingResult(blink::WebTextDecorationType::
                                                  kWebTextDecorationTypeGrammar,
                                              9,
                                              4)})},

        // Hybrid check, spelling service, spelling and grammar browser results
        // but some of the spelling results are correctly spelled in Hunspell
        // locales
        CombineSpellCheckResultsTestCase{
            "en-US",
            "en-US",
            L"This has soem misspellings",
            {SpellCheckResult(spellcheck::Decoration::SPELLING,
                              0,
                              4,
                              {std::u16string(u"foo")}),
             SpellCheckResult(spellcheck::Decoration::SPELLING,
                              9,
                              4,
                              {std::u16string(u"foo")})},
            true,
            std::vector<blink::WebTextCheckingResult>(
                {blink::WebTextCheckingResult(blink::WebTextDecorationType::
                                                  kWebTextDecorationTypeGrammar,
                                              0,
                                              4),
                 blink::WebTextCheckingResult(
                     blink::WebTextDecorationType::
                         kWebTextDecorationTypeSpelling,
                     9,
                     4)})}));

TEST_P(CombineSpellCheckResultsTest, ShouldCorrectlyCombineHybridResults) {
  const auto& test_case = GetParam();
  const bool has_browser_check = !test_case.browser_locale.empty();
  const bool has_renderer_check = !test_case.renderer_locale.empty();

  if (has_browser_check) {
    provider_.spellcheck()->InitializeSpellCheckForLocale(
        test_case.browser_locale, /*use_hunspell*/ false);
  }

  if (has_renderer_check) {
    provider_.spellcheck()->InitializeSpellCheckForLocale(
        test_case.renderer_locale, /*use_hunspell*/ true);
  }

  if (test_case.use_spelling_service) {
    for (auto& result : test_case.browser_results) {
      const_cast<SpellCheckResult&>(result).spelling_service_used = true;
    }
  }

  FakeTextCheckingResult completion;
  SpellCheckProvider::HybridSpellCheckRequestInfo request_info = {
      /*used_hunspell=*/has_renderer_check,
      /*used_native=*/has_browser_check, base::TimeTicks::Now()};

  int check_id = provider_.AddCompletionForTest(
      std::make_unique<FakeTextCheckingCompletion>(&completion), request_info);
  provider_.OnRespondTextCheck(check_id, base::WideToUTF16(test_case.text),
                               test_case.browser_results);

  // Should have called the completion callback without cancellation, and should
  // not have initiated more requests.
  ASSERT_EQ(completion.completion_count_, 1u);
  ASSERT_EQ(completion.cancellation_count_, 0U);
  ASSERT_EQ(provider_.spelling_service_call_count_, 0u);
  ASSERT_EQ(provider_.text_check_requests_.size(), 0u);

  // Should have the expected spell check results.
  ASSERT_EQ(test_case.expected_results.size(), completion.results_.size());

  for (size_t i = 0; i < test_case.expected_results.size(); ++i) {
    const auto& expected = test_case.expected_results[i];
    const auto& actual = completion.results_[i];

    ASSERT_EQ(expected.decoration, actual.decoration);
    ASSERT_EQ(expected.location, actual.location);
    ASSERT_EQ(expected.length, actual.length);

    if (has_renderer_check) {
      // Replacements should have been purged so Blink doesn't cache incomplete
      // suggestions.
      ASSERT_EQ(actual.replacements.size(), 0u);
    } else {
      // Replacements should have been kept since they are complete.
      ASSERT_GT(actual.replacements.size(), 0u);
    }
  }
}

// Verifies that the per-document custom word set is applied on the Windows
// hybrid path.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryFiltersHybridResults) {
  // Configure a hybrid check: one native locale and one Hunspell locale.
  provider_.spellcheck()->InitializeSpellCheckForLocale("en-US",
                                                        /*use_hunspell=*/false);
  provider_.spellcheck()->InitializeSpellCheckForLocale("en-US",
                                                        /*use_hunspell=*/true);

  // Push a custom word through the per-frame web API entry point.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});

  FakeTextCheckingResult completion;
  SpellCheckProvider::HybridSpellCheckRequestInfo request_info = {
      /*used_hunspell=*/true, /*used_native=*/true, base::TimeTicks::Now()};
  int check_id = provider_.AddCompletionForTest(
      std::make_unique<FakeTextCheckingCompletion>(&completion), request_info);

  // The native spell checker flags both "Pikachu" (offset 7) and "soem"
  // (offset 15). Only "Pikachu" is a custom word; "soem" is misspelled in the
  // en-US Hunspell dictionary as well.
  std::vector<SpellCheckResult> native_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/7, /*len=*/7),
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/15,
                       /*len=*/4)};
  provider_.OnRespondTextCheck(check_id, u"i love Pikachu soem",
                               native_results);

  EXPECT_EQ(completion.completion_count_, 1u);
  EXPECT_EQ(completion.cancellation_count_, 0u);

  // "Pikachu" was dropped by the custom word filter. "soem" went through the
  // Hunspell re-check, which agreed it is misspelled, so it is still reported.
  ASSERT_EQ(completion.results_.size(), 1u);
  EXPECT_EQ(completion.results_[0].location, 15);
  EXPECT_EQ(completion.results_[0].length, 4);
  EXPECT_EQ(completion.results_[0].decoration,
            blink::WebTextDecorationType::kWebTextDecorationTypeSpelling);
}
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(USE_BROWSER_SPELLCHECKER)

#if BUILDFLAG(USE_BROWSER_SPELLCHECKER) && !BUILDFLAG(IS_WIN)
// Verifies that a word added through the SpellCheckCustomDictionary web API is
// dropped from results returned by the browser-side platform spell checker
// (NSSpellChecker on macOS). Without the post-filter, the API would have no
// effect on these platforms because the platform spell checker has no
// knowledge of the per-document custom word set.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryFiltersPlatformResults) {
  // Push a custom word through the per-frame web API entry point.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});

  FakeTextCheckingResult completion_result;
  provider_.RequestTextChecking(
      u"i love Pikachu", /*spelling_markers=*/{},
      blink::WebTextCheckClient::ShouldForceRefreshTextCheckService::kNo,
      std::make_unique<FakeTextCheckingCompletion>(&completion_result));

  // The fake SpellCheckHost recorded the platform-spellcheck mojo request.
  ASSERT_EQ(provider_.text_check_requests_.size(), 1u);

  // Simulate the platform spell checker reporting "Pikachu" (offset 7,
  // length 7 in "i love Pikachu") as a misspelling.
  std::vector<SpellCheckResult> platform_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/7, /*len=*/7)};
  std::move(std::get<2>(provider_.text_check_requests_.back()))
      .Run(platform_results);

  // The mojo response callback posts back to this thread; wait for the
  // completion to fire before inspecting it.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return completion_result.completion_count_ > 0; }));

  // The post-filter dropped "Pikachu", so Blink sees no misspellings.
  EXPECT_EQ(completion_result.completion_count_, 1u);
  EXPECT_EQ(completion_result.cancellation_count_, 0u);
  EXPECT_THAT(completion_result.results_, IsEmpty());
}

// RTL analog of the test above: a right-to-left (Hebrew) custom word added
// through the web API must also suppress a platform-reported misspelling.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryFiltersPlatformResultsRtl) {
  // "שלוס" (U+05E9 U+05DC U+05D5 U+05E1), a Hebrew nonsense word; each letter
  // is 2 bytes in UTF-8. The u"" text below spells the same code points.
  const std::string kHebrewUtf8 = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\xA1";
  const std::u16string kHebrewUtf16 = u"שלוס";
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({kHebrewUtf8}, {});

  const std::u16string text = u"hi " + kHebrewUtf16;
  const size_t loc = text.find(kHebrewUtf16);
  ASSERT_NE(loc, std::u16string::npos);
  const size_t len = kHebrewUtf16.size();

  FakeTextCheckingResult completion_result;
  provider_.RequestTextChecking(
      text, /*spelling_markers=*/{},
      blink::WebTextCheckClient::ShouldForceRefreshTextCheckService::kNo,
      std::make_unique<FakeTextCheckingCompletion>(&completion_result));

  ASSERT_EQ(provider_.text_check_requests_.size(), 1u);

  // Simulate the platform spell checker flagging the Hebrew word.
  std::vector<SpellCheckResult> platform_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, static_cast<int>(loc),
                       static_cast<int>(len))};
  std::move(std::get<2>(provider_.text_check_requests_.back()))
      .Run(platform_results);

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return completion_result.completion_count_ > 0; }));

  // The post-filter recognized the RTL custom word and dropped it.
  EXPECT_EQ(completion_result.completion_count_, 1u);
  EXPECT_EQ(completion_result.cancellation_count_, 0u);
  EXPECT_THAT(completion_result.results_, IsEmpty());
}

// Verifies that committing a new document drops the per-frame custom word
// set, so a word added before the navigation no longer suppresses platform
// misspellings reported for the next document.
TEST_F(SpellCheckProviderTest,
       DidCreateNewDocumentClearsDocumentCustomDictionary) {
  // Push a custom word, then simulate the RenderFrame creating a new document.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});
  provider_.DidCreateNewDocument();

  FakeTextCheckingResult completion_result;
  provider_.RequestTextChecking(
      u"i love Pikachu", /*spelling_markers=*/{},
      blink::WebTextCheckClient::ShouldForceRefreshTextCheckService::kNo,
      std::make_unique<FakeTextCheckingCompletion>(&completion_result));

  ASSERT_EQ(provider_.text_check_requests_.size(), 1u);

  // Platform spell checker flags "Pikachu" as misspelled.
  std::vector<SpellCheckResult> platform_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/7, /*len=*/7)};
  std::move(std::get<2>(provider_.text_check_requests_.back()))
      .Run(platform_results);

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return completion_result.completion_count_ > 0; }));

  // The custom word set was cleared on the new document, so the filter no
  // longer suppresses "Pikachu" and the misspelling reaches Blink.
  EXPECT_EQ(completion_result.completion_count_, 1u);
  EXPECT_EQ(completion_result.cancellation_count_, 0u);
  EXPECT_EQ(completion_result.results_.size(), 1u);
}

#endif  // BUILDFLAG(USE_BROWSER_SPELLCHECKER) && !BUILDFLAG(IS_WIN)

#if BUILDFLAG(USE_RENDERER_SPELLCHECKER) && !BUILDFLAG(IS_WIN)
// Verifies that a word added through the SpellCheckCustomDictionary web API is
// dropped from results returned via the enhanced spelling service path.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryFiltersSpellingServiceResults) {
  // Push a custom word through the per-frame web API entry point.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});

  FakeTextCheckingResult completion_result;
  int check_id = provider_.AddCompletionForTest(
      std::make_unique<FakeTextCheckingCompletion>(&completion_result));

  // Simulate the enhanced spelling service reporting "Pikachu" (offset 7,
  // length 7 in "i love Pikachu") as a misspelling.
  std::vector<SpellCheckResult> service_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/7, /*len=*/7)};
  provider_.OnRespondSpellingService(check_id, u"i love Pikachu",
                                     /*success=*/true, service_results);

  // The post-filter dropped "Pikachu", so Blink sees no misspellings.
  EXPECT_EQ(completion_result.completion_count_, 1u);
  EXPECT_EQ(completion_result.cancellation_count_, 0u);
  EXPECT_TRUE(completion_result.results_.empty());
}

// Companion to the test above: the post-filter must be selective. A word that
// is NOT in the per-document custom dictionary should still be reported as a
// misspelling.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryKeepsNonCustomSpellingServiceResults) {
  // Only "Pikachu" is in the document custom dictionary.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});

  FakeTextCheckingResult completion_result;
  int check_id = provider_.AddCompletionForTest(
      std::make_unique<FakeTextCheckingCompletion>(&completion_result));

  // The enhanced spelling service flags both words.
  std::vector<SpellCheckResult> service_results = {
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/0, /*len=*/7),
      SpellCheckResult(spellcheck::Decoration::SPELLING, /*loc=*/8, /*len=*/8)};
  provider_.OnRespondSpellingService(check_id, u"Pikachu Squirtle",
                                     /*success=*/true, service_results);

  // "Pikachu" was dropped, but "Squirtle" survives as a misspelling.
  EXPECT_EQ(completion_result.completion_count_, 1u);
  EXPECT_EQ(completion_result.cancellation_count_, 0u);
  ASSERT_EQ(completion_result.results_.size(), 1u);
  EXPECT_EQ(completion_result.results_[0].location, 8);
  EXPECT_EQ(completion_result.results_[0].length, 8);
}
#endif  // BUILDFLAG(USE_RENDERER_SPELLCHECKER) && !BUILDFLAG(IS_WIN)

// Verifies the WordCount histogram is emitted with the count of accepted API
// additions for the outgoing document when a new document is committed.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryRecordsWordCountUma) {
  base::HistogramTester histograms;
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({"alpha", "beta", "gamma"}, {});

  // Nothing recorded yet — the document is still alive.
  histograms.ExpectTotalCount("Spellcheck.DocumentCustomDictionary.WordCount",
                              0);

  // Committing a new document records the outgoing count.
  provider_.DidCreateNewDocument();
  histograms.ExpectUniqueSample("Spellcheck.DocumentCustomDictionary.WordCount",
                                3, 1);

  // A subsequent empty document does not add another sample.
  provider_.DidCreateNewDocument();
  histograms.ExpectTotalCount("Spellcheck.DocumentCustomDictionary.WordCount",
                              1);
}

// Verifies removals shrink the live per-document set on every build: the cap
// tracks the resident set rather than lifetime additions, so removing words
// later frees room and the recorded WordCount reflects adds minus removals.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryRemovalDecrementsCount) {
  base::HistogramTester histograms;
  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({"alpha", "beta", "gamma"}, {});
  client->SpellCheckCustomDictionaryChanged(
      /*words_added=*/{},
      /*words_removed=*/{"alpha", "beta"});

  // Two of the three words were removed, leaving one in the live set. Under a
  // monotonic counter this would record 3.
  provider_.DidCreateNewDocument();
  histograms.ExpectUniqueSample("Spellcheck.DocumentCustomDictionary.WordCount",
                                1, 1);
}

// Verifies that API changes stay in the calling frame. SpellCheck is shared by
// every frame in the renderer process, so its dictionary observers stand in
// for the SpellCheckProviders of other frames.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryDoesNotNotifyOtherFrames) {
  class CountingObserver : public DictionaryUpdateObserver {
   public:
    void OnDictionaryUpdated(
        const std::vector<blink::WebString>& words_added) override {
      ++count;
    }
    int count = 0;
  } other_frame;
  provider_.spellcheck()->AddDictionaryUpdateObserver(&other_frame);

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({"Pikachu"}, {});
  client->SpellCheckCustomDictionaryChanged({}, {"Pikachu"});
  EXPECT_EQ(other_frame.count, 0);

  // The browser's custom dictionary is process-wide and still reaches every
  // frame.
  static_cast<spellcheck::mojom::SpellChecker*>(provider_.spellcheck())
      ->CustomDictionaryChanged({"Pikachu"}, {});
  EXPECT_EQ(other_frame.count, 1);

  provider_.spellcheck()->RemoveDictionaryUpdateObserver(&other_frame);
}

// Verifies that the words DevTools reads back are the current set, sorted.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryWordsAreSorted) {
  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  EXPECT_TRUE(client->GetSpellCheckCustomDictionaryWords().empty());

  client->SpellCheckCustomDictionaryChanged({"zeta", "alpha", "Pikachu"}, {});
  client->SpellCheckCustomDictionaryChanged(/*words_added=*/{"alpha"},
                                            /*words_removed=*/{"zeta"});

  EXPECT_THAT(client->GetSpellCheckCustomDictionaryWords(),
              testing::ElementsAre("Pikachu", "alpha"));
}

// Verifies that words are stored in NFC, and that canonically equivalent
// spellings are treated as the same word on insert and on removal.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryNormalizesWords) {
  // "Pikachú" precomposed (U+00FA) and decomposed (u + U+0301).
  const char kComposed[] = "Pikach\xC3\xBA";
  const char kDecomposed[] = "Pikachu\xCC\x81";

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({kDecomposed, kComposed}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre(kComposed));

  client->SpellCheckCustomDictionaryChanged({}, {kDecomposed});
  EXPECT_TRUE(client->GetSpellCheckCustomDictionaryWords().empty());
}

// Verifies that additions beyond kMaxDocumentCustomDictionaryWords are dropped
// on every platform.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryEnforcesWordCountCap) {
  // Supply one word beyond the cap; the last one is expected to be dropped.
  std::vector<std::string> words;
  words.reserve(spellcheck::kMaxDocumentCustomDictionaryWords + 1);
  for (size_t i = 0; i < spellcheck::kMaxDocumentCustomDictionaryWords + 1;
       ++i) {
    words.push_back("w" + base::NumberToString(i));
  }

  base::HistogramTester histograms;
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged(words, {});

  // Committing the document records the live set size, which is capped at the
  // limit rather than the number of words supplied.
  provider_.DidCreateNewDocument();
  histograms.ExpectUniqueSample("Spellcheck.DocumentCustomDictionary.WordCount",
                                spellcheck::kMaxDocumentCustomDictionaryWords,
                                1);
}

// Verifies that a word exceeding kMaxDocumentCustomDictionaryWordBytes is
// dropped on insert even when there is room in the per-document set.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryRejectsOverlongWord) {
  const std::string overlong(
      spellcheck::kMaxDocumentCustomDictionaryWordBytes + 1, 'a');
  base::HistogramTester histograms;
  // The overlong word is dropped; the well-formed word is accepted.
  static_cast<blink::WebTextCheckClient*>(&provider_)
      ->SpellCheckCustomDictionaryChanged({overlong, "valid"}, {});

  // Only the well-formed word remains in the live set.
  provider_.DidCreateNewDocument();
  histograms.ExpectUniqueSample("Spellcheck.DocumentCustomDictionary.WordCount",
                                1, 1);
}

#if BUILDFLAG(USE_RENDERER_SPELLCHECKER)
// Completion helper that invokes a callback inside `DidFinishCheckingText()`
// to simulate synchronous frame detachment during spellcheck marker updates.
class CallbackTextCheckingCompletion : public FakeTextCheckingCompletion {
 public:
  CallbackTextCheckingCompletion(FakeTextCheckingResult* result,
                                 base::OnceClosure on_finish)
      : FakeTextCheckingCompletion(result), on_finish_(std::move(on_finish)) {}

  void DidFinishCheckingText(
      const std::vector<blink::WebTextCheckingResult>& results) override {
    FakeTextCheckingCompletion::DidFinishCheckingText(results);
    if (on_finish_) {
      std::move(on_finish_).Run();
    }
  }

 private:
  base::OnceClosure on_finish_;
};

// Verifies that `OnRespondSpellingService()` exits safely without mutating
// cached members on `this` when `DidFinishCheckingText()` synchronously
// destroys the provider.
TEST_F(SpellCheckProviderTest,
       OnRespondSpellingServiceProviderDestroyedDuringCompletion) {
  auto owned_provider =
      std::make_unique<TestingSpellCheckProvider>(&embedder_provider_);
  FakeTextCheckingResult destroy_result;
  base::WeakPtr<SpellCheckProvider> weak_provider =
      owned_provider->GetWeakPtr();
  int completion_id = owned_provider->AddCompletionForTest(
      std::make_unique<CallbackTextCheckingCompletion>(
          &destroy_result,
          base::BindOnce(
              [](std::unique_ptr<TestingSpellCheckProvider>* ptr) {
                ptr->reset();
              },
              &owned_provider)));

  TestingSpellCheckProvider* raw_provider = owned_provider.get();
  raw_provider->OnRespondSpellingService(
      completion_id, u"updated_checked_text_exceeding_short_string_buffer",
      /*success=*/true, {});
  EXPECT_EQ(1U, destroy_result.completion_count_);
  EXPECT_FALSE(weak_provider);
  EXPECT_EQ(nullptr, owned_provider);
}
#endif  // BUILDFLAG(USE_RENDERER_SPELLCHECKER)

// Verifies that kMaxDocumentCustomDictionaryWordBytes applies to the NFC form
// of a word, so a decomposed spelling longer than the limit is accepted when
// its NFC form fits.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryWordLengthLimitAppliesToNfc) {
  // Fifteen Hangul syllables U+D55C, precomposed (3 bytes each) and spelled as
  // the conjoining jamo U+1112 U+1161 U+11AB (9 bytes each).
  std::string composed;
  std::string decomposed;
  for (int i = 0; i < 15; ++i) {
    composed += "\xED\x95\x9C";
    decomposed += "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB";
  }
  ASSERT_LE(composed.size(), spellcheck::kMaxDocumentCustomDictionaryWordBytes);
  ASSERT_GT(decomposed.size(),
            spellcheck::kMaxDocumentCustomDictionaryWordBytes);

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({decomposed}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre(composed));
}

// Verifies that the length limit doesn't reject a word with the largest known
// NFC shrinkage when its NFC form fits.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryAcceptsWorstCaseNfcShrinkage) {
  // U+1FBE GREEK PROSGEGRAMMENI (canonically U+03B9) + U+0308 + U+0301 is
  // 7 bytes and composes to U+0390 (2 bytes), a 3.5x shrinkage.
  const size_t kRepeat = spellcheck::kMaxDocumentCustomDictionaryWordBytes / 2;
  std::string decomposed;
  std::string composed;
  for (size_t i = 0; i < kRepeat; ++i) {
    decomposed += "\xE1\xBE\xBE\xCC\x88\xCC\x81";
    composed += "\xCE\x90";
  }
  ASSERT_EQ(composed.size(), spellcheck::kMaxDocumentCustomDictionaryWordBytes);
  ASSERT_GT(decomposed.size(),
            3 * spellcheck::kMaxDocumentCustomDictionaryWordBytes);

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({decomposed}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre(composed));
}

// Verifies that a word within kMaxDocumentCustomDictionaryWordBytes as supplied
// is rejected when its NFC form exceeds the limit.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryRejectsWordWhoseNfcExceedsLimit) {
  // U+0958 DEVANAGARI LETTER QA (3 bytes) is a composition exclusion, so NFC
  // keeps it decomposed as U+0915 U+093C (6 bytes).
  std::string expanding;
  for (size_t i = 0; i < spellcheck::kMaxDocumentCustomDictionaryWordBytes / 3;
       ++i) {
    expanding += "\xE0\xA5\x98";
  }
  ASSERT_LE(expanding.size(),
            spellcheck::kMaxDocumentCustomDictionaryWordBytes);

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({expanding, "valid"}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("valid"));
}

// Verifies that invisible characters are normalized away on insert and on
// removal, and that a word with no visible characters is ignored.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryNormalizesIgnorables) {
  // "Wol" SOFT HYPHEN "vic", LRM + "Wolvic", and ZWSP + VS16.
  const char kSoftHyphen[] = "Wol\xC2\xADvic";
  const char kLeftToRightMark[] = "\xE2\x80\x8EWolvic";
  const char kInvisible[] = "\xE2\x80\x8B\xEF\xB8\x8F";

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({kSoftHyphen, kInvisible}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("Wolvic"));

  client->SpellCheckCustomDictionaryChanged({}, {kLeftToRightMark});
  EXPECT_TRUE(client->GetSpellCheckCustomDictionaryWords().empty());
}

// Verifies that width variants are folded on insert and on removal.
TEST_F(SpellCheckProviderTest, DocumentCustomDictionaryNormalizesWidths) {
  // Full-width "Wolvic".
  const char kFullWidth[] =
      "\xEF\xBC\xB7\xEF\xBD\x8F\xEF\xBD\x8C\xEF\xBD\x96\xEF\xBD\x89"
      "\xEF\xBD\x83";

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({kFullWidth}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("Wolvic"));

  client->SpellCheckCustomDictionaryChanged({}, {kFullWidth});
  EXPECT_TRUE(client->GetSpellCheckCustomDictionaryWords().empty());
}

// Verifies that the length limit applies after invisible characters are
// removed, for an input up to kMaxDocumentCustomDictionaryInputWordBytes.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryWordLengthLimitAppliesAfterRemovingIgnorables) {
  // "Wolvic" followed by U+E0100 VARIATION SELECTOR-17 (4 bytes each) up to
  // the input limit, so the input is several times the word limit.
  std::string padded = "Wolvic";
  while (padded.size() + 4 <=
         spellcheck::kMaxDocumentCustomDictionaryInputWordBytes) {
    padded += "\xF3\xA0\x84\x80";
  }
  ASSERT_GT(padded.size(),
            4 * spellcheck::kMaxDocumentCustomDictionaryWordBytes);

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({padded}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("Wolvic"));

  // The same padded spelling removes the word.
  client->SpellCheckCustomDictionaryChanged({}, {padded});
  EXPECT_TRUE(client->GetSpellCheckCustomDictionaryWords().empty());
}

// Verifies that a word padded with whitespace once normalized is rejected,
// although the word as supplied passes Blink's padding check because an
// invisible character sits at the edge.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryRejectsWordPaddedAfterNormalizing) {
  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged(
      {
          // IDEOGRAPHIC SPACE, folded to U+0020, hidden by ZWSP.
          "foo\xE3\x80\x80\xE2\x80\x8B",
          // Ordinary space hidden by ZWSP.
          "foo \xE2\x80\x8B",
          // Leading space hidden by SOFT HYPHEN.
          "\xC2\xAD foo",
          // Whitespace only, between ZWSPs.
          "\xE2\x80\x8B \xE2\x80\x8B",
          "valid",
      },
      {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("valid"));
}

// Verifies that a word padded with Unicode White_Space that isn't bidi
// whitespace, which Blink's padding check lets through and normalization
// leaves alone, is rejected: the provider's check is deliberately broader than
// Blink's.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryRejectsWordPaddedWithNonBidiWhitespace) {
  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged(
      {
          "foo\xC2\xA0",  // U+00A0 NO-BREAK SPACE
          "\xE2\x80\xAF"
          "foo",              // U+202F NARROW NO-BREAK SPACE
          "foo\xE2\x80\xA9",  // U+2029 PARAGRAPH SEPARATOR
          "valid",
      },
      {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("valid"));
}

// Verifies that an input over kMaxDocumentCustomDictionaryInputWordBytes is
// skipped, on insert and on removal, even when it would normalize to a word
// within the length limit.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionarySkipsInputOverInputLimit) {
  // "Wolvic" followed by enough U+E0100 VARIATION SELECTOR-17 (4 bytes each)
  // to exceed the input limit; it would normalize to "Wolvic".
  std::string padded = "Wolvic";
  while (padded.size() <=
         spellcheck::kMaxDocumentCustomDictionaryInputWordBytes) {
    padded += "\xF3\xA0\x84\x80";
  }

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({padded, "valid"}, {});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("valid"));

  // Removal skips the over-limit input too, so it doesn't remove "Wolvic".
  client->SpellCheckCustomDictionaryChanged({"Wolvic"}, {});
  client->SpellCheckCustomDictionaryChanged({}, {padded});
  EXPECT_THAT(
      base::ToVector(client->GetSpellCheckCustomDictionaryWords(),
                     [](const blink::WebString& word) { return word.Utf8(); }),
      testing::ElementsAre("Wolvic", "valid"));
}

// Verifies that adding a word removes the markers under every spelling of it
// that normalizes the same way, and only those.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryAddRemovesMarkersUnderEquivalentSpellings) {
  provider_.marker_texts_ = {
      u"Wolvic",
      u"Wol\u00advic",                          // SOFT HYPHEN
      u"\uff37\uff4f\uff4c\uff56\uff49\uff43",  // Full width
      u"\u200eWolvic\ufe0f",                    // LRM and VS16
      u"wolvic",                                // Different case
      u"Wolvik",                                // Different word
      u"Pikachu\u0301",                         // Decomposed
  };

  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({"Wolvic"}, {});
  EXPECT_THAT(provider_.marker_texts_,
              testing::ElementsAre(u"wolvic", u"Wolvik", u"Pikachu\u0301"));

  // A word added in another form removes the markers under every form.
  client->SpellCheckCustomDictionaryChanged({"Pikach\xC3\xBA"}, {});
  EXPECT_THAT(provider_.marker_texts_,
              testing::ElementsAre(u"wolvic", u"Wolvik"));
}

// Verifies that markers are left alone when nothing is added: on a
// removal-only change, or when every added word is rejected or already present.
TEST_F(SpellCheckProviderTest,
       DocumentCustomDictionaryKeepsMarkersWhenNothingIsAdded) {
  auto* client = static_cast<blink::WebTextCheckClient*>(&provider_);
  client->SpellCheckCustomDictionaryChanged({"Wolvic"}, {});

  // Markers that appear after the word was added, e.g. from a check that was
  // already in flight.
  provider_.marker_texts_ = {u"Wolvic", u"\u200b"};

  client->SpellCheckCustomDictionaryChanged({}, {"other"});
  // Already present, and only invisible characters.
  client->SpellCheckCustomDictionaryChanged({"Wolvic", "\xE2\x80\x8B"}, {});
  EXPECT_THAT(provider_.marker_texts_,
              testing::ElementsAre(u"Wolvic", u"\u200b"));
}

}  // namespace
