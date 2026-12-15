// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/icu_test_util.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace glic {

namespace {

using testing::ElementsAre;
using testing::Return;
using Tier = PinCandidateMatchTier;

class GlicPinCandidateSearchTest : public testing::Test {
 public:
  GlicPinCandidateSearchTest() {
    // String search depends on ICU, which must be initialized.
    base::test::InitializeICUForTesting();
  }
};

Tier Match(std::u16string_view query,
           std::u16string_view title,
           std::u16string_view domain = u"",
           std::u16string_view group_title = u"") {
  GlicPinCandidateQueryMatcher matcher(query);
  return matcher.Match(
      {.title = title, .domain = domain, .group_title = group_title});
}

TEST_F(GlicPinCandidateSearchTest, NormalizeQueryTrimsWhitespace) {
  EXPECT_EQ(u"", GlicPinCandidateQueryMatcher::NormalizeQuery(u""));
  EXPECT_EQ(u"", GlicPinCandidateQueryMatcher::NormalizeQuery(u" \t\n "));
  EXPECT_EQ(u"foo bar",
            GlicPinCandidateQueryMatcher::NormalizeQuery(u"  foo bar\t"));
  // Non-ASCII whitespace (ideographic space, no-break space) is trimmed too.
  EXPECT_EQ(u"foo",
            GlicPinCandidateQueryMatcher::NormalizeQuery(u"\u3000foo\u00A0"));
}

TEST_F(GlicPinCandidateSearchTest, NormalizeQueryCapsLength) {
  const std::u16string long_query(300, u'a');
  EXPECT_EQ(std::u16string(GlicPinCandidateQueryMatcher::kMaxQueryLength, u'a'),
            GlicPinCandidateQueryMatcher::NormalizeQuery(long_query));

  // Whitespace exposed by truncation is trimmed.
  const std::u16string spaced_query =
      base::StrCat({std::u16string(255, u'a'), u"  b"});
  EXPECT_EQ(std::u16string(255, u'a'),
            GlicPinCandidateQueryMatcher::NormalizeQuery(spaced_query));
}

TEST_F(GlicPinCandidateSearchTest, NormalizeQueryKeepsSurrogatePairsWhole) {
  // U+1F600 is encoded as the surrogate pair D83D DE00.
  constexpr std::u16string_view kEmoji = u"\U0001F600";
  ASSERT_EQ(2u, kEmoji.size());

  // A surrogate pair that fits exactly is kept.
  const std::u16string fits = base::StrCat({std::u16string(254, u'a'), kEmoji});
  EXPECT_EQ(fits, GlicPinCandidateQueryMatcher::NormalizeQuery(fits));

  // A surrogate pair straddling the cap is dropped entirely rather than split.
  const std::u16string straddles =
      base::StrCat({std::u16string(255, u'a'), kEmoji, u"bbb"});
  EXPECT_EQ(std::u16string(255, u'a'),
            GlicPinCandidateQueryMatcher::NormalizeQuery(straddles));
}

TEST_F(GlicPinCandidateSearchTest, LongQueryIsTruncatedBeforeMatching) {
  const std::u16string title(GlicPinCandidateQueryMatcher::kMaxQueryLength,
                             u'a');
  EXPECT_EQ(Tier::kTitlePrefix, Match(std::u16string(300, u'a'), title));
}

TEST_F(GlicPinCandidateSearchTest, EmptyQueryHasNoQuery) {
  for (std::u16string_view query : {u"", u"   ", u"\t\u3000"}) {
    SCOPED_TRACE(base::UTF16ToUTF8(query));
    GlicPinCandidateQueryMatcher matcher(query);
    EXPECT_FALSE(matcher.has_query());
    EXPECT_EQ(Tier::kNoMatch,
              matcher.Match({.title = u"alpha", .domain = u"alpha.com"}));
  }
}

TEST_F(GlicPinCandidateSearchTest, TitleTiers) {
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"gold", u"Goldfish Training"));
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"  gold  ", u"Goldfish Training"));
  EXPECT_EQ(Tier::kTitleWordPrefix, Match(u"train", u"Goldfish Training"));
  EXPECT_EQ(Tier::kTitleSubstring, Match(u"fish", u"Goldfish Training"));
  EXPECT_EQ(Tier::kNoMatch, Match(u"zebra", u"Goldfish Training"));
}

TEST_F(GlicPinCandidateSearchTest, TitleMatchIgnoresCaseAndAccents) {
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"CAFE", u"Café Menu"));
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"café", u"CAFE MENU"));
  EXPECT_EQ(Tier::kTitleWordPrefix, Match(u"resume", u"My Résumé"));
}

TEST_F(GlicPinCandidateSearchTest, QueryWithWhitespaceSkipsWordPrefix) {
  // "goldfish train" starts at a word boundary, but a query containing
  // whitespace can only be a title prefix or a substring.
  EXPECT_EQ(Tier::kTitleSubstring,
            Match(u"goldfish train", u"Advanced Goldfish Training"));
  EXPECT_EQ(Tier::kTitlePrefix,
            Match(u"advanced gold", u"Advanced Goldfish Training"));
}

TEST_F(GlicPinCandidateSearchTest, AllTokensMatch) {
  // Tokens may appear in any order.
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"training goldfish", u"Goldfish Training", u"example.com"));
  // Tokens may match the title or the domain.
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"goldfish example", u"Goldfish Training", u"example.com"));
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"exam GOLD", u"Goldfish Training", u"example.com"));
  // Every token must match.
  EXPECT_EQ(Tier::kNoMatch,
            Match(u"goldfish zebra", u"Goldfish Training", u"example.com"));
}

TEST_F(GlicPinCandidateSearchTest, AllTokensUsesAtMostMaxTokens) {
  std::u16string title;
  for (int i = 1; i <= 16; ++i) {
    base::StrAppend(&title, {u"w", base::NumberToString16(i), u" "});
  }

  // The first 16 tokens all match; the 17th is ignored.
  std::u16string query;
  for (int i = 16; i >= 1; --i) {
    base::StrAppend(&query, {u"w", base::NumberToString16(i), u" "});
  }
  EXPECT_EQ(Tier::kAllTokens, Match(base::StrCat({query, u"zebra"}), title));

  // A non-matching token among the first 16 prevents the match.
  EXPECT_EQ(Tier::kNoMatch, Match(base::StrCat({u"zebra ", query}), title));
}

TEST_F(GlicPinCandidateSearchTest, DomainMatch) {
  EXPECT_EQ(Tier::kSecondaryField,
            Match(u"example", u"Goldfish", u"example.com"));
  EXPECT_EQ(Tier::kSecondaryField,
            Match(u"example.com", u"Goldfish", u"example.com"));
  EXPECT_EQ(Tier::kSecondaryField, Match(u"BUCHER", u"Shop", u"bücher.de"));
  // A pasted host including "www." still matches.
  EXPECT_EQ(Tier::kSecondaryField,
            Match(u"www.example.com", u"Goldfish", u"www.example.com"));
  EXPECT_EQ(Tier::kNoMatch, Match(u"example", u"Goldfish", u""));
  // A title match outranks a domain match.
  EXPECT_EQ(Tier::kTitlePrefix,
            Match(u"example", u"Example Domain", u"example.com"));
}

TEST_F(GlicPinCandidateSearchTest, GroupTitleMatch) {
  EXPECT_EQ(Tier::kSecondaryField,
            Match(u"pets", u"Goldfish", u"example.com", u"My Pets"));
  EXPECT_EQ(Tier::kSecondaryField,
            Match(u"PÉT", u"Goldfish", u"example.com", u"My Pets"));
  EXPECT_EQ(Tier::kNoMatch, Match(u"pets", u"Goldfish", u"example.com", u""));
  // Every token may be found in the title, the domain or the group title.
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"gold pets", u"Goldfish", u"example.com", u"Pets"));
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"pets example", u"Goldfish", u"example.com", u"Pets"));
  EXPECT_EQ(Tier::kNoMatch,
            Match(u"gold zebra", u"Goldfish", u"example.com", u"Pets"));
  // A title match outranks a group title match.
  EXPECT_EQ(Tier::kTitleSubstring,
            Match(u"fish", u"Goldfish", u"example.com", u"Fish"));
  // ...but tokens matched one by one count the same in the title and the group
  // title, so these tie (and recency decides).
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"research sleep", u"Sleep and Research", u"", u""));
  EXPECT_EQ(Tier::kAllTokens,
            Match(u"research sleep", u"Goldfish", u"", u"Sleep research"));
  // A punctuation-only query doesn't match the group title either.
  EXPECT_EQ(Tier::kNoMatch,
            Match(u"-", u"Goldfish", u"example.com", u"Q3 - Planning"));
}

TEST_F(GlicPinCandidateSearchTest, PunctuationOnlyQueryDoesNotMatchDomain) {
  EXPECT_EQ(Tier::kNoMatch, Match(u".", u"Goldfish", u"example.com"));
  EXPECT_EQ(Tier::kNoMatch, Match(u"-", u"Goldfish", u"foo-bar.com"));
  EXPECT_EQ(Tier::kNoMatch, Match(u"/.-", u"Goldfish", u"a/.-b.com"));
  // Punctuation still matches titles.
  EXPECT_EQ(Tier::kTitleSubstring, Match(u".", u"v1.2 notes", u"example.com"));
  // A punctuation-only token may not be satisfied by the domain either.
  EXPECT_EQ(Tier::kNoMatch,
            Match(u"goldfish .", u"Goldfish Training", u"example.com"));
}

TEST_F(GlicPinCandidateSearchTest, IgnorableOnlyQueryNeverMatches) {
  // ICU collation ignores these code points, so searching for them alone
  // yields zero-length matches, which must not count as hits.
  for (std::u16string_view query :
       {u"\u200B", u"\u0301", u"\u00AD", u"\uFEFF", u"\u200B\u00AD"}) {
    SCOPED_TRACE(base::UTF16ToUTF8(query));
    GlicPinCandidateQueryMatcher matcher(query);
    EXPECT_TRUE(matcher.has_query());
    EXPECT_EQ(Tier::kNoMatch, matcher.Match({.title = u"Goldfish Training",
                                             .domain = u"example.com",
                                             .group_title = u"Example"}));
  }
}

TEST_F(GlicPinCandidateSearchTest, IgnorableCodePointsInsideQueryAreIgnored) {
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"gold\u00ADfish", u"Goldfish Training"));
  EXPECT_EQ(Tier::kTitlePrefix, Match(u"gold\u200Bfish", u"Goldfish Training"));
}

TEST_F(GlicPinCandidateSearchTest, GetSearchableDomain) {
  EXPECT_EQ(u"www.example.com",
            GlicPinCandidateQueryMatcher::GetSearchableDomain(
                GURL("https://www.example.com/path?q=1")));
  EXPECT_EQ(u"sub.example.com",
            GlicPinCandidateQueryMatcher::GetSearchableDomain(
                GURL("https://sub.example.com/")));
  EXPECT_EQ(u"bücher.de", GlicPinCandidateQueryMatcher::GetSearchableDomain(
                              GURL("https://xn--bcher-kva.de/")));
  EXPECT_EQ(u"", GlicPinCandidateQueryMatcher::GetSearchableDomain(
                     GURL("data:text/html,example")));
  EXPECT_EQ(u"", GlicPinCandidateQueryMatcher::GetSearchableDomain(GURL()));
}

class GlicRankPinCandidatesTest : public ChromeRenderViewHostTestHarness {
 public:
  GlicRankPinCandidatesTest() {
    // String search depends on ICU, which must be initialized.
    base::test::InitializeICUForTesting();
  }

 protected:
  // Sets up `tab` with the given title, URL and last active time. The tab has
  // no WebContents, so its URL comes from `TabInterface::GetURL()`.
  void SetUpTab(tabs::MockTabInterface& tab,
                std::u16string title,
                GURL url,
                base::Time last_active_time) {
    EXPECT_CALL(tab, GetTitle()).WillRepeatedly(Return(title));
    EXPECT_CALL(tab, GetURL()).WillRepeatedly(Return(url));
    EXPECT_CALL(tab, GetContents()).WillRepeatedly(Return(nullptr));
    EXPECT_CALL(tab, GetGroup()).WillRepeatedly(Return(std::nullopt));
    EXPECT_CALL(tab, GetLastActiveTime())
        .WillRepeatedly(Return(last_active_time));
  }

  static mojom::GetPinCandidatesOptions MakeOptions(
      std::optional<std::string> query,
      uint32_t max_candidates = 10,
      bool exclude_non_matches = false) {
    mojom::GetPinCandidatesOptions options;
    options.max_candidates = max_candidates;
    options.query = std::move(query);
    options.exclude_non_matches = exclude_non_matches;
    return options;
  }

  tabs::MockTabInterface tab1_;
  tabs::MockTabInterface tab2_;
  tabs::MockTabInterface tab3_;
  tabs::MockTabInterface tab4_;
};

TEST_F(GlicRankPinCandidatesTest, SortsByTierThenRecencyAndTruncates) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"gamma", GURL("https://one.test/"), now);
  SetUpTab(tab2_, u"beta alpha", GURL("https://two.test/"),
           now - base::Seconds(1));
  SetUpTab(tab3_, u"alpha", GURL("https://three.test/"),
           now - base::Seconds(2));
  SetUpTab(tab4_, u"delta", GURL("https://four.test/"), now - base::Seconds(3));

  std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_, &tab3_,
                                                         &tab4_};
  RankPinCandidates(candidates, MakeOptions("al", /*max_candidates=*/10));
  EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab2_, &tab1_, &tab4_));

  RankPinCandidates(candidates, MakeOptions("al", /*max_candidates=*/2));
  EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab2_));

  RankPinCandidates(candidates,
                    MakeOptions(std::nullopt, /*max_candidates=*/0));
  EXPECT_TRUE(candidates.empty());
}

TEST_F(GlicRankPinCandidatesTest, EmptyQuerySortsByRecency) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"alpha", GURL("https://one.test/"), now - base::Seconds(2));
  SetUpTab(tab2_, u"beta", GURL("https://two.test/"), now);
  SetUpTab(tab3_, u"gamma", GURL("https://three.test/"),
           now - base::Seconds(1));

  for (const std::optional<std::string>& query :
       {std::optional<std::string>(), std::optional<std::string>(""),
        std::optional<std::string>("   ")}) {
    SCOPED_TRACE(query.value_or("<none>"));
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_};
    RankPinCandidates(candidates, MakeOptions(query));
    EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab3_, &tab1_));
  }
}

// Candidates that rank equally keep their incoming order.
TEST_F(GlicRankPinCandidatesTest, TiesKeepIncomingOrder) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"alpha", GURL("https://one.test/"), now);
  SetUpTab(tab2_, u"alpha", GURL("https://two.test/"), now);
  SetUpTab(tab3_, u"alpha", GURL("https://three.test/"), now);

  for (const std::optional<std::string>& query :
       {std::optional<std::string>(), std::optional<std::string>("alp"),
        std::optional<std::string>("zebra")}) {
    SCOPED_TRACE(query.value_or("<none>"));
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab2_, &tab3_,
                                                           &tab1_};
    RankPinCandidates(candidates, MakeOptions(query));
    EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab3_, &tab1_));
  }
}

// Non-matching candidates are kept (ranked last, by recency) rather than
// filtered out.
TEST_F(GlicRankPinCandidatesTest, KeepsNonMatchingCandidates) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"gamma", GURL("https://one.test/"), now);
  SetUpTab(tab2_, u"delta", GURL("https://two.test/"), now - base::Seconds(1));
  SetUpTab(tab3_, u"alpha", GURL("https://three.test/"),
           now - base::Seconds(2));

  std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                         &tab3_};
  RankPinCandidates(candidates, MakeOptions("alpha"));
  EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab1_, &tab2_));
}

TEST_F(GlicRankPinCandidatesTest, DomainAndMultiTokenMatches) {
  const auto now = base::Time::Now();
  // Most recent first, but matches nothing.
  SetUpTab(tab1_, u"beta", GURL("https://other.test/"), now);
  // Domain match only.
  SetUpTab(tab2_, u"alpha", GURL("https://www.example.com/"),
           now - base::Seconds(1));
  // Title word prefix.
  SetUpTab(tab3_, u"my example notes", GURL("https://three.test/"),
           now - base::Seconds(2));

  std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                         &tab3_};
  RankPinCandidates(candidates, MakeOptions("example"));
  EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab2_, &tab1_));

  // "alpha example" is split across tab2's title and domain.
  RankPinCandidates(candidates, MakeOptions("alpha example"));
  EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab1_, &tab3_));
}

// A punctuation-only query doesn't match every domain, so recency decides.
TEST_F(GlicRankPinCandidatesTest, PunctuationQueryDoesNotMatchDomain) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"alpha", GURL("https://example.com/"),
           now - base::Seconds(1));
  SetUpTab(tab2_, u"beta", GURL("http://localhost/"), now);

  std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_};
  RankPinCandidates(candidates, MakeOptions("."));
  EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab1_));
}

// Like `CreateTabData()`, the title and domain are read from the tab's
// WebContents when present.
TEST_F(GlicRankPinCandidatesTest, UsesWebContentsTitleAndUrl) {
  std::unique_ptr<content::WebContents> contents = CreateTestWebContents();
  content::WebContentsTester* tester =
      content::WebContentsTester::For(contents.get());
  tester->NavigateAndCommit(GURL("https://www.example.com/"));
  tester->SetTitle(u"alpha");

  const auto now = base::Time::Now();
  // The TabInterface title and URL are stale and must be ignored.
  EXPECT_CALL(tab1_, GetTitle()).WillRepeatedly(Return(u"stale"));
  EXPECT_CALL(tab1_, GetURL())
      .WillRepeatedly(Return(GURL("https://stale.test/")));
  EXPECT_CALL(tab1_, GetContents()).WillRepeatedly(Return(contents.get()));
  EXPECT_CALL(tab1_, GetGroup()).WillRepeatedly(Return(std::nullopt));
  EXPECT_CALL(tab1_, GetLastActiveTime())
      .WillRepeatedly(Return(now - base::Seconds(1)));
  SetUpTab(tab2_, u"beta", GURL("https://other.test/"), now);

  for (const char* query : {"example", "alpha"}) {
    SCOPED_TRACE(query);
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab2_, &tab1_};
    RankPinCandidates(candidates, MakeOptions(query));
    EXPECT_THAT(candidates, ElementsAre(&tab1_, &tab2_));
  }
  {
    // The stale TabInterface title doesn't match.
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_};
    RankPinCandidates(candidates, MakeOptions("stale"));
    EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab1_));
  }
}

// No work is done, and nothing is returned, when no results are wanted.
TEST_F(GlicRankPinCandidatesTest, ZeroMaxCandidatesReturnsNothing) {
  EXPECT_CALL(tab1_, GetTitle()).Times(0);
  EXPECT_CALL(tab1_, GetLastActiveTime()).Times(0);
  std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_};
  RankPinCandidates(candidates, MakeOptions("alpha", /*max_candidates=*/0));
  EXPECT_TRUE(candidates.empty());
}

TEST_F(GlicRankPinCandidatesTest, ExcludeNonMatchesOmitsNonMatchingCandidates) {
  const auto now = base::Time::Now();
  // Most recent, but matches nothing for "al".
  SetUpTab(tab1_, u"gamma", GURL("https://one.test/"), now);
  // Title word prefix.
  SetUpTab(tab2_, u"beta alpha", GURL("https://two.test/"),
           now - base::Seconds(1));
  // Title prefix.
  SetUpTab(tab3_, u"alpha", GURL("https://three.test/"),
           now - base::Seconds(2));
  // Domain match only.
  SetUpTab(tab4_, u"delta", GURL("https://al.example.test/"),
           now - base::Seconds(3));

  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates, MakeOptions("al", /*max_candidates=*/10,
                                              /*exclude_non_matches=*/true));
    EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab2_, &tab4_));
  }

  // Truncation applies after omitting non-matches and sorting matches.
  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates, MakeOptions("al", /*max_candidates=*/2,
                                              /*exclude_non_matches=*/true));
    EXPECT_THAT(candidates, ElementsAre(&tab3_, &tab2_));
  }

  // Zero matches yields an empty result.
  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates, MakeOptions("zebra", /*max_candidates=*/10,
                                              /*exclude_non_matches=*/true));
    EXPECT_TRUE(candidates.empty());
  }

  // Ignorable-only queries have a query but match nothing, yielding empty.
  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates,
                      MakeOptions("\xE2\x80\x8B", /*max_candidates=*/10,
                                  /*exclude_non_matches=*/true));
    EXPECT_TRUE(candidates.empty());
  }

  // Multi-token match across title and domain is retained, non-matches omitted.
  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates,
                      MakeOptions("delta example", /*max_candidates=*/10,
                                  /*exclude_non_matches=*/true));
    EXPECT_THAT(candidates, ElementsAre(&tab4_));
  }

  // Punctuation-only query omits domain-only dots.
  {
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_, &tab4_};
    RankPinCandidates(candidates, MakeOptions(".", /*max_candidates=*/10,
                                              /*exclude_non_matches=*/true));
    EXPECT_TRUE(candidates.empty());
  }
}

TEST_F(GlicRankPinCandidatesTest,
       ExcludeNonMatchesEmptyOrWhitespaceQueryReturnsAllByRecency) {
  const auto now = base::Time::Now();
  SetUpTab(tab1_, u"alpha", GURL("https://one.test/"), now - base::Seconds(2));
  SetUpTab(tab2_, u"beta", GURL("https://two.test/"), now);
  SetUpTab(tab3_, u"gamma", GURL("https://three.test/"),
           now - base::Seconds(1));

  for (const std::optional<std::string>& query :
       {std::optional<std::string>(), std::optional<std::string>(""),
        std::optional<std::string>("   "),
        std::optional<std::string>("\t\xE3\x80\x80")}) {
    SCOPED_TRACE(query.value_or("<none>"));
    std::vector<raw_ptr<tabs::TabInterface>> candidates = {&tab1_, &tab2_,
                                                           &tab3_};
    RankPinCandidates(candidates, MakeOptions(query, /*max_candidates=*/10,
                                              /*exclude_non_matches=*/true));
    EXPECT_THAT(candidates, ElementsAre(&tab2_, &tab3_, &tab1_));
  }
}

}  // namespace

}  // namespace glic
