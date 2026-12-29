// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/keyword_provider.h"

#include <stddef.h>

#include <array>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_scheme_classifier.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "url/gurl.h"
#include "url/url_constants.h"

using base::ASCIIToUTF16;

namespace {

class TestingSchemeClassifier : public AutocompleteSchemeClassifier {
 public:
  metrics::OmniboxInputType GetInputTypeForScheme(
      const std::string& scheme) const override {
    DCHECK_EQ(scheme, base::ToLowerASCII(scheme));
    if (scheme == url::kHttpScheme || scheme == url::kHttpsScheme)
      return metrics::OmniboxInputType::URL;
    return metrics::OmniboxInputType::EMPTY;
  }
};

const TemplateURLService::Initializer kTestData[] = {
    {"aa", "aa.com?foo={searchTerms}", "aa"},
    {"aaaa", "http://aaaa/?aaaa=1&b={searchTerms}&c", "aaaa"},
    {"aaaaa", "{searchTerms}", "aaaaa"},
    {"ab", "bogus URL {searchTerms}", "ab"},
    {"weasel", "weasel{searchTerms}weasel", "weasel"},
    {"www", " +%2B?={searchTerms}foo ", "www"},
    {"nonsub", "http://nonsubstituting-keyword.com/", "nonsub"},
    {"z", "{searchTerms}=z", "z"},
    {"host.site.com", "http://host.site.com/?q={searchTerms}", "host.site.com"},
    {"ignoremelong.domain.com",
     "http://ignoremelong.domain.com/?q={searchTerms}",
     "ignoremelong.domain.com"},
    {"ignoreme.domain2.com", "http://ignoreme.domain2.com/?q={searchTerms}",
     "ignoreme.domain2.com"},
    {"fooshort.com", "http://fooshort.com/?q={searchTerms}", "fooshort.com"},
    {"foolong.co.uk", "http://foolong.co.uk/?q={searchTerms}", "foolong.co.uk"},
    {"cleantestv1.com", "http://cleantestv1.com?q={searchTerms}", "clean v1"},
    {"cleantestv2.com", "http://cleantestv2.com?q={searchTerms}", "clean v2"},
    {"www.cleantestv2.com", "http://www.cleantestv2.com?q={searchTerms}",
     "www clean v2"},
    {"www.cleantestv3.com", "http://www.cleantestv3.com?q={searchTerms}",
     "www clean v3"},
    {"http://cleantestv4.com", "http://cleantestv4.com?q={searchTerms}",
     "http clean v4"},
    {"cleantestv5.com", "http://cleantestv5.com?q={searchTerms}", "clean v5"},
    {"http://cleantestv5.com", "http://cleantestv5.com?q={searchTerms}",
     "http clean v5"},
    {"cleantestv6:", "http://cleantestv6.com?q={searchTerms}", "clean v6"},
    {"cleantestv7/", "http://cleantestv7slash.com?q={searchTerms}",
     "clean v7 slash"},
    {"cleantestv8/", "http://cleantestv8.com?q={searchTerms}", "clean v8"},
    {"cleantestv8", "http://cleantestv8slash.com?q={searchTerms}",
     "clean v8 slash"},
};

}  // namespace

class KeywordProviderTest : public testing::Test {
 protected:
  template <class ResultType>
  struct MatchType {
    const ResultType member;
    bool allowed_to_be_default_match;
  };

  template <class ResultType>
  struct TestData {
    const std::u16string input;
    const size_t num_results;
    const std::array<MatchType<ResultType>, 3> output;
  };

  KeywordProviderTest() : kw_provider_(nullptr) {}
  ~KeywordProviderTest() override = default;

  void SetUp() override;

  void AddStarterPack(const std::u16string& keyword,
                      template_url_starter_pack_data::StarterPackId id);
  std::vector<std::u16string> MatchKeywords(const std::u16string& text,
                                            bool allow_exact_keyword_match);

  template <class ResultType>
  void RunTest(base::span<TestData<ResultType>> keyword_cases,
               ResultType AutocompleteMatch::* member);

 protected:
  base::test::TaskEnvironment task_environment_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_{
      {.template_url_service_initializer = kTestData}};
  std::unique_ptr<MockAutocompleteProviderClient> client_;
  scoped_refptr<KeywordProvider> kw_provider_;
};

void KeywordProviderTest::SetUp() {
  client_ = std::make_unique<MockAutocompleteProviderClient>();
  client_->set_template_url_service(
      search_engines_test_environment_.template_url_service());
  kw_provider_ = new KeywordProvider(client_.get(), nullptr);
}

void KeywordProviderTest::AddStarterPack(
    const std::u16string& keyword,
    template_url_starter_pack_data::StarterPackId id) {
  TemplateURLData data;
  data.SetShortName(keyword);
  data.SetKeyword(keyword);
  data.SetURL("chrome://test/?q={searchTerms}");
  data.starter_pack_id = static_cast<int>(id);
  data.is_active = TemplateURLData::ActiveStatus::kTrue;
  client_->GetTemplateURLService()->Add(std::make_unique<TemplateURL>(data));
}

std::vector<std::u16string> KeywordProviderTest::MatchKeywords(
    const std::u16string& text,
    bool allow_exact_keyword_match) {
  AutocompleteInput input(text, metrics::OmniboxEventProto::OTHER,
                          TestingSchemeClassifier());
  input.set_allow_exact_keyword_match(allow_exact_keyword_match);
  kw_provider_->Start(input, /*minimal_changes=*/false);
  std::vector<std::u16string> keywords;
  for (const AutocompleteMatch& match : kw_provider_->matches()) {
    keywords.push_back(match.keyword);
  }
  return keywords;
}

template <class ResultType>
void KeywordProviderTest::RunTest(
    base::span<TestData<ResultType>> keyword_cases,
    ResultType AutocompleteMatch::* member) {
  ACMatches matches;
  for (size_t i = 0; i < keyword_cases.size(); ++i) {
    SCOPED_TRACE(keyword_cases[i].input);
    AutocompleteInput input(keyword_cases[i].input,
                            metrics::OmniboxEventProto::OTHER,
                            TestingSchemeClassifier());
    kw_provider_->Start(input, false);
    EXPECT_TRUE(kw_provider_->done());
    matches = kw_provider_->matches();
    ASSERT_EQ(keyword_cases[i].num_results, matches.size());
    for (size_t j = 0; j < matches.size(); ++j) {
      EXPECT_EQ(keyword_cases[i].output[j].member, matches[j].*member);
      EXPECT_EQ(keyword_cases[i].output[j].allowed_to_be_default_match,
                matches[j].allowed_to_be_default_match);
    }
  }
}

TEST_F(KeywordProviderTest, Edit) {
  const MatchType<std::u16string> kEmptyMatch = {std::u16string(), false};
  TestData<std::u16string> edit_cases[] = {
      // Searching for a nonexistent prefix should give nothing.
      {u"Not Found", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"aaaaaNot Found", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},

      // Check that tokenization only collapses whitespace between first tokens,
      // no-query-input cases have a space appended, and action is not escaped.
      {u"z", 1, {{{u"z ", true}, kEmptyMatch, kEmptyMatch}}},
      {u"z    \t", 1, {{{u"z ", true}, kEmptyMatch, kEmptyMatch}}},

      // Check that exact, substituting keywords with a verbatim search term
      // don't generate a result.  (These are handled by SearchProvider.)
      {u"z foo", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"z   a   b   c++", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},

      // Matches should be limited to three, and sorted in quality order, not
      // alphabetical.
      {u"aaa", 2, {{{u"aaaa ", false}, {u"aaaaa ", false}, kEmptyMatch}}},
      {u"a 1 2 3",
       3,
       {{{u"aa 1 2 3", false}, {u"ab 1 2 3", false}, {u"aaaa 1 2 3", false}}}},
      {u"www.a", 3, {{{u"aa ", false}, {u"ab ", false}, {u"aaaa ", false}}}},
      {u"foo hello",
       2,
       {{{u"fooshort.com hello", false},
         {u"foolong.co.uk hello", false},
         kEmptyMatch}}},
      // Exact matches should prevent returning inexact matches.  Also, the
      // verbatim query for this keyword match should not be returned.  (It's
      // returned by SearchProvider.)
      {u"aaaa foo", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"www.aaaa foo", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},

      // Matches should be retrieved by typing the prefix of the keyword, not
      // the
      // domain name.
      {u"host foo",
       1,
       {{{u"host.site.com foo", false}, kEmptyMatch, kEmptyMatch}}},
      {u"host.site foo",
       1,
       {{{u"host.site.com foo", false}, kEmptyMatch, kEmptyMatch}}},
      {u"site foo", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},

      // Clean up keyword input properly.  "http" and "https" are the only
      // allowed schemes.
      {u"www", 1, {{{u"www ", true}, kEmptyMatch, kEmptyMatch}}},
      {u"www.", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      // In this particular example, stripping the "www." from "www.FOO" means
      // we can allow matching against keywords that explicitly start with
      // "FOO", even if "FOO" happens to be "www".  It's a little odd yet it
      // seems reasonable.
      {u"www.w w",
       3,
       {{{u"www w", false},
         {u"weasel w", false},
         {u"www.cleantestv2.com w", false}}}},
      {u"http://www", 1, {{{u"www ", true}, kEmptyMatch, kEmptyMatch}}},
      {u"http://www.", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"ftp: blah", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"mailto:z", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"ftp://z", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"https://z", 1, {{{u"z ", true}, kEmptyMatch, kEmptyMatch}}},

      // Non-substituting keywords, whether typed fully or not
      // should not add a space.
      {u"nonsu", 1, {{{u"nonsub", false}, kEmptyMatch, kEmptyMatch}}},
      {u"nonsub", 1, {{{u"nonsub", true}, kEmptyMatch, kEmptyMatch}}},
  };

  RunTest<std::u16string>(edit_cases, &AutocompleteMatch::fill_into_edit);
}

TEST_F(KeywordProviderTest, URL) {
  const MatchType<GURL> kEmptyMatch = {GURL(), false};
  TestData<GURL> url_cases[] = {
      // No query input -> empty destination URL.
      {u"z", 1, {{{GURL(), true}, kEmptyMatch, kEmptyMatch}}},
      {u"z    \t", 1, {{{GURL(), true}, kEmptyMatch, kEmptyMatch}}},

      // Check that tokenization only collapses whitespace between first tokens
      // and query input, but not rest of URL, is escaped.
      {u"w  bar +baz",
       3,
       {{{GURL(" +%2B?=bar+%2Bbazfoo "), false},
         {GURL("bar+%2Bbaz=z"), false},
         {GURL("http://www.cleantestv2.com/?q=bar+%2Bbaz"), false}}}},

      // Substitution should work with various locations of the "%s".
      {u"aaa 1a2b",
       2,
       {{{GURL("http://aaaa/?aaaa=1&b=1a2b&c"), false},
         {GURL("1a2b"), false},
         kEmptyMatch}}},
      {u"a 1 2 3",
       3,
       {{{GURL("aa.com?foo=1+2+3"), false},
         {GURL("bogus URL 1+2+3"), false},
         {GURL("http://aaaa/?aaaa=1&b=1+2+3&c"), false}}}},
      {u"www.w w",
       3,
       {{{GURL(" +%2B?=wfoo "), false},
         {GURL("weaselwweasel"), false},
         {GURL("http://www.cleantestv2.com/?q=w"), false}}}},
  };

  RunTest<GURL>(url_cases, &AutocompleteMatch::destination_url);
}

TEST_F(KeywordProviderTest, Contents) {
  const MatchType<std::u16string> kEmptyMatch = {std::u16string(), false};
  TestData<std::u16string> contents_cases[] = {
      // No query input -> substitute "<Type search term>" into contents.
      {u"z", 1, {{{u"<Type search term>", true}, kEmptyMatch, kEmptyMatch}}},
      {u"z    \t",
       1,
       {{{u"<Type search term>", true}, kEmptyMatch, kEmptyMatch}}},

      // Exact keyword matches with remaining text should return nothing.
      {u"www.www www", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},
      {u"z   a   b   c++", 0, {kEmptyMatch, kEmptyMatch, kEmptyMatch}},

      // Exact keyword matches with remaining text when the keyword is an
      // extension keyword should return something.  This is tested in
      // chrome/browser/extensions/api/omnibox/omnibox_apitest.cc's
      // in OmniboxApiTest's Basic test.

      // There are two keywords that start with "aaa".  Suggestions will be
      // disambiguated by the description.  We do not test the description value
      // here because KeywordProvider doesn't set descriptions; these are
      // populated later by AutocompleteController.
      {u"aaa",
       2,
       {{{u"<Type search term>", false},
         {u"<Type search term>", false},
         kEmptyMatch}}},
      // When there is a search string, simply display it.
      {u"www.w w", 3, {{{u"w", false}, {u"w", false}, {u"w", false}}}},
      // Also, check that tokenization only collapses whitespace between first
      // tokens and contents are not escaped or unescaped.
      {u"a   1 2+ 3",
       3,
       {{{u"1 2+ 3", false}, {u"1 2+ 3", false}, {u"1 2+ 3", false}}}},
  };

  RunTest<std::u16string>(contents_cases, &AutocompleteMatch::contents);
}

TEST_F(KeywordProviderTest, AddKeyword) {
  TemplateURLData data;
  data.SetShortName(u"Test");
  std::u16string keyword(u"foo");
  data.SetKeyword(keyword);
  data.SetURL("http://www.google.com/foo?q={searchTerms}");
  TemplateURL* template_url = client_->GetTemplateURLService()->Add(
      std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(
      template_url ==
      client_->GetTemplateURLService()->GetTemplateURLForKeyword(keyword));
}

TEST_F(KeywordProviderTest, RemoveKeyword) {
  TemplateURLService* template_url_service = client_->GetTemplateURLService();
  template_url_service->Remove(
      template_url_service->GetTemplateURLForKeyword(u"aaaa"));
  ASSERT_TRUE(template_url_service->GetTemplateURLForKeyword(u"aaaa") ==
              nullptr);
}

TEST_F(KeywordProviderTest, GetTemplateUrlForText) {
  auto get_keyword = [&](std::u16string text) {
    TemplateURLService* template_url_service = client_->GetTemplateURLService();
    auto* turl =
        kw_provider_->GetTemplateUrlForText(text, template_url_service);
    return turl ? turl->keyword() : u"";
  };

  EXPECT_EQ(u"aa", get_keyword(u"aa"));
  EXPECT_EQ(std::u16string(), get_keyword(u"aafoo"));
  EXPECT_EQ(u"aa", get_keyword(u"aa foo"));
  EXPECT_EQ(u"cleantestv1.com", get_keyword(u"http://cleantestv1.com"));
  EXPECT_EQ(u"cleantestv1.com", get_keyword(u"www.cleantestv1.com"));
  EXPECT_EQ(u"cleantestv1.com", get_keyword(u"cleantestv1.com/"));
  EXPECT_EQ(u"cleantestv1.com", get_keyword(u"https://www.cleantestv1.com/"));
  EXPECT_EQ(u"cleantestv2.com", get_keyword(u"cleantestv2.com"));
  EXPECT_EQ(u"www.cleantestv2.com", get_keyword(u"www.cleantestv2.com"));
  EXPECT_EQ(u"cleantestv2.com", get_keyword(u"cleantestv2.com/"));
  EXPECT_EQ(u"www.cleantestv3.com", get_keyword(u"www.cleantestv3.com"));
  EXPECT_EQ(std::u16string(), get_keyword(u"cleantestv3.com"));
  EXPECT_EQ(u"http://cleantestv4.com", get_keyword(u"http://cleantestv4.com"));
  EXPECT_EQ(std::u16string(), get_keyword(u"cleantestv4.com"));
  EXPECT_EQ(u"cleantestv5.com", get_keyword(u"cleantestv5.com"));
  EXPECT_EQ(u"http://cleantestv5.com", get_keyword(u"http://cleantestv5.com"));
  EXPECT_EQ(u"cleantestv6:", get_keyword(u"cleantestv6:"));
  EXPECT_EQ(std::u16string(), get_keyword(u"cleantestv6"));
  EXPECT_EQ(u"cleantestv7/", get_keyword(u"cleantestv7/"));
  EXPECT_EQ(std::u16string(), get_keyword(u"cleantestv7"));
  EXPECT_EQ(u"cleantestv8/", get_keyword(u"cleantestv8/"));
  EXPECT_EQ(u"cleantestv8", get_keyword(u"cleantestv8"));
}

TEST_F(KeywordProviderTest, GetSubstitutingTemplateURLForInput) {
  struct Cases {
    const std::string text;
    const size_t cursor_position;
    const bool allow_exact_keyword_match;
    const std::string expected_url;
    const std::string updated_text;
    const size_t updated_cursor_position;
  };
  auto cases = std::to_array<Cases>({
      {"foo", std::u16string::npos, true, "", "foo", std::u16string::npos},
      {"aa foo", std::u16string::npos, true, "aa.com?foo={searchTerms}", "foo",
       std::u16string::npos},

      // Cursor adjustment.
      {"aa foo", std::u16string::npos, true, "aa.com?foo={searchTerms}", "foo",
       std::u16string::npos},
      {"aa foo", 4u, true, "aa.com?foo={searchTerms}", "foo", 1u},
      // Cursor at the end.
      {"aa foo", 6u, true, "aa.com?foo={searchTerms}", "foo", 3u},
      // Cursor before the first character of the remaining text.
      {"aa foo", 3u, true, "aa.com?foo={searchTerms}", "foo", 0u},

      // Trailing space.
      {"aa foo ", 7u, true, "aa.com?foo={searchTerms}", "foo ", 4u},
      // Trailing space without remaining text, cursor in the middle.
      {"aa  ", 3u, true, "aa.com?foo={searchTerms}", "", std::u16string::npos},
      // Trailing space without remaining text, cursor at the end.
      {"aa  ", 4u, true, "aa.com?foo={searchTerms}", "", std::u16string::npos},
      // Extra space after keyword, cursor at the end.
      {"aa  foo ", 8u, true, "aa.com?foo={searchTerms}", "foo ", 4u},
      // Extra space after keyword, cursor in the middle.
      {"aa  foo ", 3u, true, "aa.com?foo={searchTerms}", "foo ", 0},
      // Extra space after keyword, no trailing space, cursor at the end.
      {"aa  foo", 7u, true, "aa.com?foo={searchTerms}", "foo", 3u},
      // Extra space after keyword, no trailing space, cursor in the middle.
      {"aa  foo", 5u, true, "aa.com?foo={searchTerms}", "foo", 1u},

      // Disallow exact keyword match.
      {"aa foo", std::u16string::npos, false, "", "aa foo",
       std::u16string::npos},
  });
  for (size_t i = 0; i < std::size(cases); i++) {
    AutocompleteInput input(
        ASCIIToUTF16(cases[i].text), cases[i].cursor_position,
        metrics::OmniboxEventProto::OTHER, TestingSchemeClassifier());
    input.set_allow_exact_keyword_match(cases[i].allow_exact_keyword_match);
    const TemplateURL* url =
        AutocompleteInput::GetSubstitutingTemplateURLForInput(
            client_->GetTemplateURLService(), &input,
            /*is_off_the_record=*/false);
    if (cases[i].expected_url.empty())
      EXPECT_FALSE(url);
    else
      EXPECT_EQ(cases[i].expected_url, url->url());
    EXPECT_EQ(ASCIIToUTF16(cases[i].updated_text), input.text());
    EXPECT_EQ(cases[i].updated_cursor_position, input.cursor_position());
  }
}

// If extra query params are specified on the command line, they should be
// reflected (only) in the default search provider's destination URL.
TEST_F(KeywordProviderTest, ExtraQueryParams) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kExtraSearchQueryParams, "a=b");

  TestData<GURL> url_cases[] = {
      {u"a 1 2 3",
       3,
       {{{GURL("aa.com?a=b&foo=1+2+3"), false},
         {GURL("bogus URL 1+2+3"), false},
         {GURL("http://aaaa/?aaaa=1&b=1+2+3&c"), false}}}},
  };

  RunTest<GURL>(url_cases, &AutocompleteMatch::destination_url);
}

TEST_F(KeywordProviderTest, DoesNotProvideMatchesOnFocus) {
  AutocompleteInput input(u"aaa", metrics::OmniboxEventProto::OTHER,
                          TestingSchemeClassifier());
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  kw_provider_->Start(input, false);
  ASSERT_TRUE(kw_provider_->matches().empty());
}

// Ensure that the KeywordProvider does not return a match based on a custom
// TemplateURL, which, after substituting user input, has an invalid destination
// URL.
TEST_F(KeywordProviderTest, TemplateSchemeKeyword) {
  TemplateURLData data;
  data.SetShortName(u"я");
  data.SetKeyword(u"я://я");
  data.SetURL("{searchTerms}://{searchTerms}");
  data.starter_pack_id = 1;
  client_->GetTemplateURLService()->Add(std::make_unique<TemplateURL>(data));

  TestData<void*> url_cases[] = {
      {u"я я", 0, {}},
      {u"я://я", 0, {}},
  };
  RunTest<void*>(url_cases, nullptr);
}

TEST_F(KeywordProviderTest, HistoryStarterPackDisabledInOffTheRecord) {
  AddStarterPack(u"@history",
                 template_url_starter_pack_data::StarterPackId::kHistory);
  AddStarterPack(u"@bookmarks",
                 template_url_starter_pack_data::StarterPackId::kBookmarks);

  ON_CALL(*client_, IsOffTheRecord()).WillByDefault(testing::Return(false));
  EXPECT_THAT(MatchKeywords(u"@history ", /*allow_exact_keyword_match=*/true),
              testing::ElementsAre(u"@history"));
  EXPECT_THAT(MatchKeywords(u"@hist foo", /*allow_exact_keyword_match=*/false),
              testing::ElementsAre(u"@history"));
  EXPECT_THAT(MatchKeywords(u"@bookmarks ", /*allow_exact_keyword_match=*/true),
              testing::ElementsAre(u"@bookmarks"));
  EXPECT_NE(nullptr, kw_provider_->GetTemplateUrlForText(
                         u"@history", client_->GetTemplateURLService()));

  ON_CALL(*client_, IsOffTheRecord()).WillByDefault(testing::Return(true));
  EXPECT_THAT(MatchKeywords(u"@history ", /*allow_exact_keyword_match=*/true),
              testing::IsEmpty());
  EXPECT_THAT(MatchKeywords(u"@hist foo", /*allow_exact_keyword_match=*/false),
              testing::IsEmpty());
  EXPECT_THAT(MatchKeywords(u"@bookmarks ", /*allow_exact_keyword_match=*/true),
              testing::ElementsAre(u"@bookmarks"));
  EXPECT_EQ(nullptr, kw_provider_->GetTemplateUrlForText(
                         u"@history", client_->GetTemplateURLService()));
}

TEST_F(KeywordProviderTest, OnlyMatchesWinningEngineOnConflict) {
  TemplateURLService* turl_service = client_->GetTemplateURLService();

  // Insert a user-edited custom NORMAL engine first, then a higher-priority
  // OMNIBOX_API_EXTENSION sharing the same keyword. Both remain in
  // `keyword_to_turl_`, and KeywordProvider::Start() must match the winning
  // extension rather than returning early on the shadowed custom engine.
  TemplateURLData custom_data;
  custom_data.SetShortName(u"Custom");
  custom_data.SetKeyword(u"@conflict");
  custom_data.SetURL("https://custom.example.com/?q={searchTerms}");
  custom_data.safe_for_autoreplace = false;
  custom_data.is_active = TemplateURLData::ActiveStatus::kTrue;
  turl_service->Add(std::make_unique<TemplateURL>(custom_data));

  turl_service->RegisterExtensionControlledTURL(
      "ext_winner", "Winner Ext", "@conflict",
      "chrome-extension://ext_winner/?q={searchTerms}",
      base::Time::FromSecondsSinceUnixEpoch(100),
      /*unscoped_mode_allowed=*/false);
  ASSERT_EQ(
      turl_service->GetTemplateURLForKeyword(u"@conflict")->GetExtensionId(),
      "ext_winner");

  {
    AutocompleteInput input(u"@conflict hello",
                            metrics::OmniboxEventProto::OTHER,
                            TestingSchemeClassifier());
    input.set_allow_exact_keyword_match(true);
    kw_provider_->Start(input, false);
    ASSERT_EQ(kw_provider_->matches().size(), 1u);
    EXPECT_EQ(kw_provider_->matches()[0].destination_url,
              GURL("chrome-extension://ext_winner/?q=hello"));
  }

  // Insert an older extension before a newer extension sharing "@ext".
  turl_service->RegisterExtensionControlledTURL(
      "ext_old", "Old Ext", "@ext",
      "chrome-extension://ext_old/?q={searchTerms}",
      base::Time::FromSecondsSinceUnixEpoch(100),
      /*unscoped_mode_allowed=*/false);
  turl_service->RegisterExtensionControlledTURL(
      "ext_new", "New Ext", "@ext",
      "chrome-extension://ext_new/?q={searchTerms}",
      base::Time::FromSecondsSinceUnixEpoch(200),
      /*unscoped_mode_allowed=*/false);
  ASSERT_EQ(turl_service->GetTemplateURLForKeyword(u"@ext")->GetExtensionId(),
            "ext_new");

  {
    AutocompleteInput input(u"@ext hello", metrics::OmniboxEventProto::OTHER,
                            TestingSchemeClassifier());
    input.set_allow_exact_keyword_match(true);
    kw_provider_->Start(input, false);
    ASSERT_EQ(kw_provider_->matches().size(), 1u);
    EXPECT_EQ(kw_provider_->matches()[0].destination_url,
              GURL("chrome-extension://ext_new/?q=hello"));
  }

  // A deactivated starter pack still outranks an extension on "@tabs", so
  // neither should match.
  TemplateURLData inactive_starter;
  inactive_starter.SetShortName(u"Tabs");
  inactive_starter.SetKeyword(u"@tabs");
  inactive_starter.SetURL("chrome://tabs/?q={searchTerms}");
  inactive_starter.starter_pack_id =
      static_cast<int>(template_url_starter_pack_data::StarterPackId::kTabs);
  inactive_starter.is_active = TemplateURLData::ActiveStatus::kFalse;
  turl_service->Add(std::make_unique<TemplateURL>(inactive_starter));
  turl_service->RegisterExtensionControlledTURL(
      "ext_tabs", "Tabs Ext", "@tabs",
      "chrome-extension://ext_tabs/?q={searchTerms}",
      base::Time::FromSecondsSinceUnixEpoch(300),
      /*unscoped_mode_allowed=*/false);

  {
    AutocompleteInput input(u"@tabs hello", metrics::OmniboxEventProto::OTHER,
                            TestingSchemeClassifier());
    input.set_allow_exact_keyword_match(true);
    kw_provider_->Start(input, false);
    EXPECT_TRUE(kw_provider_->matches().empty());
  }
}

TEST_F(KeywordProviderTest, AgentExtensionRequiresAtPrefixAndEligibility) {
  base::test::ScopedFeatureList features(
      omnibox::kFeaturedAgentExtensionSearch);
  FakeAutocompleteProviderClient fake_client;
  TemplateURLService* turl_service = fake_client.GetTemplateURLService();
  turl_service->Load();
  auto provider = base::MakeRefCounted<KeywordProvider>(&fake_client, nullptr);

  const base::Time install_time = base::Time::FromSecondsSinceUnixEpoch(100);
  turl_service->RegisterExtensionControlledTURL(
      "ext_agent", "My Agent", "myagent",
      "chrome-extension://ext_agent/?q={searchTerms}", install_time,
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/true);
  // Add invalid agent-marked TemplateURLs directly to exercise the defense-in-
  // depth keyword validity check independently of
  // RegisterExtensionControlledTURL().
  auto add_raw_agent = [&](const std::string& id,
                           const std::u16string& keyword) {
    TemplateURLData data;
    data.SetShortName(u"Invalid Agent");
    data.SetKeyword(keyword);
    data.SetURL("chrome-extension://" + id + "/?q={searchTerms}");
    ASSERT_NE(
        turl_service->Add(std::make_unique<TemplateURL>(
            data, TemplateURL::OMNIBOX_API_EXTENSION, id, install_time,
            /*wants_to_be_default_engine=*/false, /*is_agent_extension=*/true)),
        nullptr);
  };
  add_raw_agent("ext_bare_agent", u"bareagent");
  add_raw_agent("ext_bare_at", u"@");
  add_raw_agent("ext_double_at", u"@@agent");
  turl_service->RegisterExtensionControlledTURL(
      "ext_plain", "Plain Ext", "plain",
      "chrome-extension://ext_plain/?q={searchTerms}", install_time,
      /*unscoped_mode_allowed=*/false, /*is_agent_extension=*/false);
  fake_client.set_enabled_agent_extensions(
      {"ext_agent", "ext_bare_agent", "ext_bare_at", "ext_double_at"});

  auto start_exact = [&](const std::u16string& text) {
    AutocompleteInput input(text, metrics::OmniboxEventProto::OTHER,
                            TestingSchemeClassifier());
    input.set_allow_exact_keyword_match(true);
    provider->Start(input, false);
  };

  // Dual-registered agent matches both '@myagent' and its non-agent bare
  // 'myagent' entry; invalid agent-marked entries are rejected.
  ASSERT_TRUE(provider->GetTemplateUrlForText(u"@myagent", turl_service));
  ASSERT_TRUE(provider->GetTemplateUrlForText(u"myagent", turl_service));
  EXPECT_EQ(provider->GetTemplateUrlForText(u"bareagent", turl_service),
            nullptr);
  EXPECT_EQ(provider->GetTemplateUrlForText(u"@", turl_service), nullptr);
  EXPECT_EQ(provider->GetTemplateUrlForText(u"@@agent", turl_service), nullptr);
  ASSERT_TRUE(provider->GetTemplateUrlForText(u"plain", turl_service));

  start_exact(u"@myagent hello");
  ASSERT_EQ(provider->matches().size(), 1u);
  EXPECT_EQ(provider->matches()[0].destination_url,
            GURL("chrome-extension://ext_agent/?q=hello"));
  start_exact(u"myagent hello");
  ASSERT_EQ(provider->matches().size(), 1u);
  EXPECT_EQ(provider->matches()[0].destination_url,
            GURL("chrome-extension://ext_agent/?q=hello"));
  start_exact(u"bareagent hello");
  EXPECT_TRUE(provider->matches().empty());
  start_exact(u"@ hello");
  for (const AutocompleteMatch& match : provider->matches()) {
    EXPECT_NE(match.keyword, u"@");
    EXPECT_NE(match.keyword, u"@@agent");
  }
  start_exact(u"@@agent hello");
  EXPECT_TRUE(provider->matches().empty());

  // Ineligible agent extension (e.g., Incognito or disabled) is rejected.
  fake_client.set_enabled_agent_extensions({});
  EXPECT_EQ(provider->GetTemplateUrlForText(u"@myagent", turl_service),
            nullptr);
  start_exact(u"@myagent hello");
  EXPECT_TRUE(provider->matches().empty());

  // Disabling kFeaturedAgentExtensionSearch rejects agent-marked entries.
  fake_client.set_enabled_agent_extensions({"ext_agent"});
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(omnibox::kFeaturedAgentExtensionSearch);
    EXPECT_EQ(provider->GetTemplateUrlForText(u"@myagent", turl_service),
              nullptr);
    start_exact(u"@myagent hello");
    EXPECT_TRUE(provider->matches().empty());
  }
}
