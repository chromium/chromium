// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_bookmark_iph_controller.h"

#include <memory>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/dino/dino_features.h"
#include "chrome/browser/dino/dino_metrics.h"
#include "chrome/browser/dino/dino_prefs.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace dino {

namespace {

constexpr char kOfflineExampleUrl[] = "https://offline-dino.example/";

class DinoBookmarkIphControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                              BookmarkModelFactory::GetDefaultFactory());
    profile_ = builder.Build();
    bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model());

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    web_contents_->WasShown();
    ON_CALL(tab_, GetContents())
        .WillByDefault(testing::Return(web_contents_.get()));
  }

  void TearDown() override {
    if (PrefService* local_state =
            TestingBrowserProcess::GetGlobal()->local_state()) {
      local_state->SetBoolean(::prefs::kPromotionsEnabled, true);
    }
    web_contents_.reset();
    profile_.reset();
  }

  void NavigateToOfflineErrorPage(content::WebContents* contents,
                                  const GURL& url = GURL(kOfflineExampleUrl)) {
    auto navigation =
        content::NavigationSimulator::CreateBrowserInitiated(url, contents);
    navigation->Fail(net::ERR_INTERNET_DISCONNECTED);
    navigation->CommitErrorPage();
  }

  TestingProfile* profile() { return profile_.get(); }
  content::WebContents* web_contents() { return web_contents_.get(); }
  tabs::TabInterface& tab() { return tab_; }

  bookmarks::BookmarkModel* bookmark_model() {
    return BookmarkModelFactory::GetForBrowserContext(profile_.get());
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  tabs::MockTabInterface tab_;
};

TEST_F(DinoBookmarkIphControllerTest, SavesBookmarkToBookmarkBarWhenEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  ASSERT_FALSE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));

  EXPECT_TRUE(SaveDinoBookmarkFromPromo(profile()));
  EXPECT_TRUE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));
  const bookmarks::BookmarkNode* node =
      bookmark_model()->GetMostRecentlyAddedUserNodeForURL(GURL(kDinoUrl));
  ASSERT_TRUE(node);
  EXPECT_EQ(bookmark_model()->bookmark_bar_node(), node->parent());
}

TEST_F(DinoBookmarkIphControllerTest,
       SavesBookmarkToAccountBookmarkBarWhenAvailable) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  bookmark_model()->CreateAccountPermanentFolders();
  ASSERT_TRUE(bookmark_model()->account_bookmark_bar_node());
  ASSERT_FALSE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));

  EXPECT_TRUE(SaveDinoBookmarkFromPromo(profile()));
  EXPECT_TRUE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));
  const bookmarks::BookmarkNode* node =
      bookmark_model()->GetMostRecentlyAddedUserNodeForURL(GURL(kDinoUrl));
  ASSERT_TRUE(node);
  EXPECT_EQ(bookmark_model()->account_bookmark_bar_node(), node->parent());
  EXPECT_TRUE(bookmark_model()->bookmark_bar_node()->children().empty());
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotSaveWhenDinoDelightDisabled) {
  ASSERT_FALSE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));

  EXPECT_FALSE(SaveDinoBookmarkFromPromo(profile()));
  EXPECT_FALSE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotSaveWhenAlreadyBookmarked) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  bookmark_model()->AddURL(bookmark_model()->bookmark_bar_node(), 0,
                           u"Dino Game", GURL(kDinoUrl));

  EXPECT_FALSE(SaveDinoBookmarkFromPromo(profile()));
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotSaveWhenEditBookmarksDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  profile()->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                    false);

  EXPECT_FALSE(SaveDinoBookmarkFromPromo(profile()));
  EXPECT_FALSE(bookmark_model()->IsBookmarked(GURL(kDinoUrl)));
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotSaveForOffTheRecordProfile) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_FALSE(SaveDinoBookmarkFromPromo(otr_profile));
}

TEST_F(DinoBookmarkIphControllerTest, RecordsSaveStateWhenBookmarkSaved) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  const base::Time before_save = base::Time::Now();

  ASSERT_TRUE(SaveDinoBookmarkFromPromo(profile()));

  PrefService* pref_service = profile()->GetPrefs();
  EXPECT_TRUE(pref_service->GetBoolean(prefs::kDinoGameBookmarkedFromIph));
  EXPECT_GE(pref_service->GetTime(prefs::kDinoGameBookmarkSaveTimestamp),
            before_save);
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotRecordSaveStateWhenNotSaved) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  bookmark_model()->AddURL(bookmark_model()->bookmark_bar_node(), 0,
                           u"Dino Game", GURL(kDinoUrl));

  ASSERT_FALSE(SaveDinoBookmarkFromPromo(profile()));

  PrefService* pref_service = profile()->GetPrefs();
  EXPECT_FALSE(pref_service->GetBoolean(prefs::kDinoGameBookmarkedFromIph));
  EXPECT_TRUE(
      pref_service->GetTime(prefs::kDinoGameBookmarkSaveTimestamp).is_null());
}

TEST_F(DinoBookmarkIphControllerTest, KeepsFirstSaveTimeWhenSavedAgain) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  PrefService* pref_service = profile()->GetPrefs();
  const base::Time first_save = base::Time::Now() - base::Days(3);
  pref_service->SetTime(prefs::kDinoGameBookmarkSaveTimestamp, first_save);

  ASSERT_TRUE(SaveDinoBookmarkFromPromo(profile()));

  EXPECT_EQ(first_save,
            pref_service->GetTime(prefs::kDinoGameBookmarkSaveTimestamp));
}

TEST_F(DinoBookmarkIphControllerTest, CanShowOnEligibleOfflineErrorPage) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_TRUE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CanShowWhenDinoDelightDisabled) {
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_TRUE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowWhenPromotionsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      ::prefs::kPromotionsEnabled, false);
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowWhenTabIsHidden) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  NavigateToOfflineErrorPage(web_contents());
  web_contents()->WasHidden();

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowOnNonErrorPage) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL(kOfflineExampleUrl));

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowOnChromeDinoErrorPage) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  NavigateToOfflineErrorPage(web_contents(), GURL(kDinoUrl));

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowForOffTheRecordProfile) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  otr_contents->WasShown();
  NavigateToOfflineErrorPage(otr_contents.get());
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, GetContents())
      .WillByDefault(testing::Return(otr_contents.get()));

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(otr_tab));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowWhenEditBookmarksDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  profile()->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                    false);
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CanShowWhenMaxTimesShownReached) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  profile()->GetPrefs()->SetInteger(
      prefs::kDinoBookmarkPromptMaxTimesShownCounter,
      kDinoBookmarkPromptMaxTimesShown);
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_TRUE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest,
       CannotShowWhenAllowDinosaurEasterEggDisabled) {
  profile()->GetPrefs()->SetBoolean(::prefs::kAllowDinosaurEasterEgg, false);
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, CannotShowWhenAlreadyBookmarked) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  bookmark_model()->AddURL(bookmark_model()->bookmark_bar_node(), 0,
                           u"Dino Game", GURL(kDinoUrl));
  NavigateToOfflineErrorPage(web_contents());

  EXPECT_FALSE(CanShowDinoBookmarkPrompt(tab()));
}

TEST_F(DinoBookmarkIphControllerTest, RecordsEligibleWhenDinoDelightDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kDinoDelight);
  NavigateToOfflineErrorPage(web_contents());

  base::HistogramTester histogram_tester;
  MaybeTriggerDinoBookmarkPrompt(tab());

  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

TEST_F(DinoBookmarkIphControllerTest, RecordsEligibleWhenMaxTimesShownReached) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  profile()->GetPrefs()->SetInteger(
      prefs::kDinoBookmarkPromptMaxTimesShownCounter,
      kDinoBookmarkPromptMaxTimesShown);
  NavigateToOfflineErrorPage(web_contents());

  base::HistogramTester histogram_tester;
  MaybeTriggerDinoBookmarkPrompt(tab());

  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

TEST_F(DinoBookmarkIphControllerTest, DoesNotRecordEligibleWhenNotEligible) {
  base::test::ScopedFeatureList scoped_feature_list(kDinoDelight);
  bookmark_model()->AddURL(bookmark_model()->bookmark_bar_node(), 0,
                           u"Dino Game", GURL(kDinoUrl));
  NavigateToOfflineErrorPage(web_contents());

  base::HistogramTester histogram_tester;
  MaybeTriggerDinoBookmarkPrompt(tab());

  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

}  // namespace

}  // namespace dino
