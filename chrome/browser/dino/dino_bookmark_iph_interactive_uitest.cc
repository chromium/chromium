// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/dino/dino_bookmark_iph_controller.h"
#include "chrome/browser/dino/dino_features.h"
#include "chrome/browser/dino/dino_metrics.h"
#include "chrome/browser/dino/dino_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bubble_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/user_education/views/help_bubble_view.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace dino {

namespace {

constexpr char kOfflineTestUrl[] = "https://dino-offline-test.example/";

class DinoBookmarkIphInteractiveUiTest : public InteractiveFeaturePromoTest {
 public:
  explicit DinoBookmarkIphInteractiveUiTest(bool enable_dino_delight = true)
      : InteractiveFeaturePromoTest(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHDelightDinoBookmarkFeature})) {
    if (enable_dino_delight) {
      scoped_feature_list_.InitAndEnableFeature(kDinoDelight);
    } else {
      scoped_feature_list_.InitAndDisableFeature(kDinoDelight);
    }
  }
  ~DinoBookmarkIphInteractiveUiTest() override = default;

  void SetUpOnMainThread() override {
    InteractiveFeaturePromoTest::SetUpOnMainThread();
    bookmarks::BookmarkModel* bookmark_model = GetBookmarkModel();
    ASSERT_TRUE(bookmark_model);
    bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

    url_loader_interceptor_ = std::make_unique<content::URLLoaderInterceptor>(
        base::BindLambdaForTesting(
            [](content::URLLoaderInterceptor::RequestParams* params) {
              if (params->url_request.url == GURL(kOfflineTestUrl)) {
                params->client->OnComplete(network::URLLoaderCompletionStatus(
                    net::ERR_INTERNET_DISCONNECTED));
                return true;
              }
              return false;
            }));
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    InteractiveFeaturePromoTest::TearDownOnMainThread();
  }

 protected:
  bookmarks::BookmarkModel* GetBookmarkModel() {
    return BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  }

  void NavigateToOfflineErrorPageAndTriggerGameOver(
      BrowserWindowInterface* target_browser = nullptr) {
    BrowserWindowInterface* const active_browser =
        target_browser ? target_browser : browser();
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(active_browser, GURL(kOfflineTestUrl)));
    content::WebContents* web_contents =
        active_browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(web_contents);
    ASSERT_TRUE(content::ExecJs(
        web_contents, "window.errorPageController.onEasterEggGameOver();"));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
};

class DinoBookmarkIphDisabledInteractiveUiTest
    : public DinoBookmarkIphInteractiveUiTest {
 public:
  DinoBookmarkIphDisabledInteractiveUiTest()
      : DinoBookmarkIphInteractiveUiTest(/*enable_dino_delight=*/false) {}
  ~DinoBookmarkIphDisabledInteractiveUiTest() override = default;
};

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       ShowsToastIphAndBookmarksDinoOnStarClick) {
  ASSERT_FALSE(IdentityManagerFactory::GetForProfile(browser()->GetProfile())
                   ->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  bookmarks::BookmarkModel* bookmark_model = GetBookmarkModel();
  ASSERT_FALSE(bookmark_model->IsBookmarked(GURL(kDinoUrl)));

  base::HistogramTester histogram_tester;
  RunTestSequence(
      Do([this]() { NavigateToOfflineErrorPageAndTriggerGameOver(); }),
      WaitForPromo(feature_engagement::kIPHDelightDinoBookmarkFeature),
      PressButton(kBookmarkStarViewElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      WaitForShow(kBookmarkNameFieldId),
      CheckResult(
          [bookmark_model]() {
            return bookmark_model->IsBookmarked(GURL(kDinoUrl));
          },
          true));

  const bookmarks::BookmarkNode* node =
      bookmark_model->GetMostRecentlyAddedUserNodeForURL(GURL(kDinoUrl));
  ASSERT_TRUE(node);
  EXPECT_EQ(bookmark_model->bookmark_bar_node(), node->parent());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_DELIGHT_DINO_BOOKMARK_TITLE),
            node->GetTitle());
  EXPECT_EQ(1, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       ShowsToastIphAndBookmarksDinoForSignedInProfile) {
  signin::MakePrimaryAccountAvailable(
      IdentityManagerFactory::GetForProfile(browser()->GetProfile()),
      "test@example.com", signin::ConsentLevel::kSignin);
  ASSERT_TRUE(IdentityManagerFactory::GetForProfile(browser()->GetProfile())
                  ->HasPrimaryAccount(signin::ConsentLevel::kSignin));

  bookmarks::BookmarkModel* bookmark_model = GetBookmarkModel();
  bookmark_model->CreateAccountPermanentFolders();
  ASSERT_TRUE(bookmark_model->account_bookmark_bar_node());
  ASSERT_FALSE(bookmark_model->IsBookmarked(GURL(kDinoUrl)));

  base::HistogramTester histogram_tester;
  RunTestSequence(
      Do([this]() { NavigateToOfflineErrorPageAndTriggerGameOver(); }),
      WaitForPromo(feature_engagement::kIPHDelightDinoBookmarkFeature),
      PressButton(kBookmarkStarViewElementId),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting),
      WaitForShow(kBookmarkNameFieldId),
      CheckResult(
          [bookmark_model]() {
            return bookmark_model->IsBookmarked(GURL(kDinoUrl));
          },
          true));

  const bookmarks::BookmarkNode* node =
      bookmark_model->GetMostRecentlyAddedUserNodeForURL(GURL(kDinoUrl));
  ASSERT_TRUE(node);
  EXPECT_EQ(bookmark_model->account_bookmark_bar_node(), node->parent());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_DELIGHT_DINO_BOOKMARK_TITLE),
            node->GetTitle());
  EXPECT_EQ(1, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoInIncognito) {
  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_TRUE(incognito_browser->GetProfile()->IsOffTheRecord());

  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver(incognito_browser);
  content::RunAllTasksUntilIdle();

  auto* const user_education =
      BrowserUserEducationInterface::From(incognito_browser);
  ASSERT_TRUE(user_education);
  EXPECT_FALSE(user_education->IsFeaturePromoActive(
      feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, incognito_browser->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DismissingToastIphDoesNotBookmarkDino) {
  bookmarks::BookmarkModel* bookmark_model = GetBookmarkModel();
  ASSERT_FALSE(bookmark_model->IsBookmarked(GURL(kDinoUrl)));

  base::HistogramTester histogram_tester;
  RunTestSequence(
      Do([this]() { NavigateToOfflineErrorPageAndTriggerGameOver(); }),
      WaitForPromo(feature_engagement::kIPHDelightDinoBookmarkFeature),
      PressClosePromoButton(),
      WaitForHide(
          user_education::HelpBubbleView::kHelpBubbleElementIdForTesting));

  EXPECT_FALSE(bookmark_model->IsBookmarked(GURL(kDinoUrl)));
  EXPECT_EQ(1, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphDisabledInteractiveUiTest,
                       DoesNotShowPromoWhenDinoDelightDisabled) {
  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver();
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoWhenAlreadyBookmarked) {
  bookmarks::BookmarkModel* bookmark_model = GetBookmarkModel();
  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Dino Game",
                         GURL(kDinoUrl));
  ASSERT_TRUE(bookmark_model->IsBookmarked(GURL(kDinoUrl)));

  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver();
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoWhenPromotionsDisabledByPolicy) {
  g_browser_process->local_state()->SetBoolean(::prefs::kPromotionsEnabled,
                                               false);

  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver();
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoWhenEditBookmarksDisabled) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      bookmarks::prefs::kEditBookmarksEnabled, false);

  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver();
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoAfterMaxTimesShownReached) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kDinoBookmarkPromptMaxTimesShownCounter,
      kDinoBookmarkPromptMaxTimesShown);

  base::HistogramTester histogram_tester;
  NavigateToOfflineErrorPageAndTriggerGameOver();
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(kDinoBookmarkPromptMaxTimesShown,
            browser()->GetProfile()->GetPrefs()->GetInteger(
                prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

IN_PROC_BROWSER_TEST_F(DinoBookmarkIphInteractiveUiTest,
                       DoesNotShowPromoOnDirectChromeDinoNavigation) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(kDinoUrl)));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(content::ExecJs(
      web_contents, "window.errorPageController.onEasterEggGameOver();"));
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(
      BrowserUserEducationInterface::From(browser())->IsFeaturePromoActive(
          feature_engagement::kIPHDelightDinoBookmarkFeature));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInteger(
                   prefs::kDinoBookmarkPromptMaxTimesShownCounter));
  histogram_tester.ExpectTotalCount(kDinoBookmarkPromptEligibleHistogram, 0);
}

}  // namespace

}  // namespace dino
