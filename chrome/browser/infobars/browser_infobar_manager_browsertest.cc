// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/infobars/browser_infobar_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_browser_main.h"
#include "chrome/browser/chrome_browser_main_extra_parts.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tab_strip_tracker.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/infobars/confirm_infobar.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/views/infobars/infobar_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_features.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/test/base/profile_destruction_waiter.h"
#include "components/policy/core/common/configuration_policy_provider.h"
#include "components/policy/core/common/policy_pref_names.h"
#endif

namespace infobars {

namespace {

InfoBarSpec BuildGlobalSpecSkippingIncognito() {
  return InfoBarSpec::Builder(InfoBarDelegate::TEST_INFOBAR)
      .SetMessageText(u"Test Message")
      .SetScope(InfoBarScope::kGlobal)
      .SetBrowserFilter(
          base::BindRepeating([](BrowserWindowInterface* browser) {
            return !browser->GetProfile()->IsOffTheRecord();
          }))
      .Build();
}

size_t InfoBarCountIn(BrowserWindowInterface* browser) {
  return ContentInfoBarManager::FromWebContents(
             browser->GetTabStripModel()->GetActiveWebContents())
      ->infobars()
      .size();
}

class ViewBoundsAndVisibilityObserver : public views::ViewObserver {
 public:
  explicit ViewBoundsAndVisibilityObserver(views::View* view) {
    observation_.Observe(view);
  }

  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override {
    if (observed_view == observation_.GetSource() && !visible) {
      became_hidden_ = true;
    }
  }

  void OnViewBoundsChanged(views::View* observed_view) override {
    bounds_heights_.push_back(observed_view->bounds().height());
  }

  void OnViewPreferredSizeChanged(views::View* observed_view) override {
    preferred_heights_.push_back(observed_view->GetPreferredSize().height());
  }

  void OnViewIsDeleting(views::View* observed_view) override {
    observation_.Reset();
  }

  bool became_hidden() const { return became_hidden_; }
  const std::vector<int>& bounds_heights() const { return bounds_heights_; }
  const std::vector<int>& preferred_heights() const {
    return preferred_heights_;
  }

  void Reset() {
    became_hidden_ = false;
    bounds_heights_.clear();
    preferred_heights_.clear();
  }

 private:
  bool became_hidden_ = false;
  std::vector<int> bounds_heights_;
  std::vector<int> preferred_heights_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

// Normal browser test bodies run after PostBrowserStart(), and --test-type
// skips most startup infobars. Exercise registration and display from the
// startup hooks themselves so moving specs back to PostBrowserStart() fails.
class StartupInfoBarTestExtraParts : public ChromeBrowserMainExtraParts,
                                     public TabStripModelObserver {
 public:
  void PreBrowserStart() override {
    auto* manager = BrowserInfoBarManager::From(g_browser_process);
    ASSERT_TRUE(manager);
    for (auto id : {
             InfoBarDelegate::AUTOMATION_INFOBAR_DELEGATE,
             InfoBarDelegate::BAD_FLAGS_INFOBAR_DELEGATE,
             InfoBarDelegate::GOOGLE_API_KEYS_INFOBAR_DELEGATE,
             InfoBarDelegate::OBSOLETE_SYSTEM_INFOBAR_DELEGATE,
             InfoBarDelegate::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE,
             InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
             InfoBarDelegate::SESSION_RESTORE_INFOBAR_DELEGATE,
#endif
#if BUILDFLAG(IS_WIN)
             InfoBarDelegate::STARTUP_LAUNCH_INFOBAR_DELEGATE,
#endif
#if BUILDFLAG(CHROME_FOR_TESTING)
             InfoBarDelegate::CHROME_FOR_TESTING_INFOBAR_DELEGATE,
#endif
         }) {
      EXPECT_TRUE(manager->IsRegistered(id)) << id;
    }
    tracker_.emplace(this, nullptr);
    tracker_->Init();
  }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    auto* tab = tab_strip_model->GetActiveTab();
    if (display_attempted_ || !tab) {
      return;
    }
    display_attempted_ = true;
    EXPECT_FALSE(post_browser_start_);
    auto* manager = BrowserInfoBarManager::From(g_browser_process);
    ASSERT_TRUE(manager);
    for (auto id : {
             InfoBarDelegate::GOOGLE_API_KEYS_INFOBAR_DELEGATE,
             InfoBarDelegate::OBSOLETE_SYSTEM_INFOBAR_DELEGATE,
             InfoBarDelegate::OSCRYPTASYNC_AVAILABILITY_INFOBAR_DELEGATE,
         }) {
      auto* infobar = manager->Show(tab, id);
      ASSERT_TRUE(infobar) << id;
      EXPECT_EQ(id, infobar->delegate()->GetIdentifier());
      manager->Hide(infobar);
    }
    ASSERT_TRUE(manager->ShowGlobally(
        InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR));
    manager->Hide(InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR);
  }

  void PostBrowserStart() override {
    post_browser_start_ = true;
    EXPECT_TRUE(display_attempted_);
    tracker_.reset();
  }

 private:
  bool display_attempted_ = false;
  bool post_browser_start_ = false;
  std::optional<BrowserTabStripTracker> tracker_;
};

#if !BUILDFLAG(IS_CHROMEOS)
class CancelPendingPolicyInfoBarTestExtraParts
    : public ChromeBrowserMainExtraParts {
 public:
  explicit CancelPendingPolicyInfoBarTestExtraParts(base::OnceClosure on_revert)
      : on_revert_(std::move(on_revert)) {}

  void PostProfileInit(Profile* profile, bool is_initial_profile) override {
    if (!is_initial_profile) {
      return;
    }
    if (!g_browser_process->browser_policy_connector()
             ->local_test_policy_provider()) {
      return;
    }
    ASSERT_TRUE(GlobalBrowserCollection::GetInstance()->IsEmpty());
    ASSERT_TRUE(profile);
    auto* connector = profile->GetProfilePolicyConnector();
    auto* manager = BrowserInfoBarManager::From(g_browser_process);
    ASSERT_TRUE(manager);
    constexpr auto id = InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR;

    // Request a warning while there are no eligible active tabs.
    connector->UseLocalTestPolicyProvider();
    ASSERT_TRUE(connector->IsUsingLocalTestPolicyProvider());
    EXPECT_FALSE(manager->IsActiveGlobally(id));

    // Model another profile reverting the shared provider without cancelling
    // this profile's pending helper. Real cross-profile revert/reapply is
    // covered separately.
    g_browser_process->browser_policy_connector()
        ->local_test_policy_provider()
        ->set_active(false);
    EXPECT_FALSE(connector->IsUsingLocalTestPolicyProvider());
    std::move(on_revert_).Run();
  }

 private:
  base::OnceClosure on_revert_;
};
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

class BrowserInfoBarManagerBrowserTest : public InProcessBrowserTest {
 public:
  BrowserInfoBarManagerBrowserTest() {
    feature_list_.InitAndEnableFeature(kCentralizedInfoBarFramework);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    if (!BrowserInfoBarManager::From(g_browser_process)) {
      owned_manager_ =
          std::make_unique<BrowserInfoBarManager>(g_browser_process);
    }
  }

  void TearDownOnMainThread() override {
    owned_manager_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  BrowserInfoBarManager* manager() {
    return BrowserInfoBarManager::From(g_browser_process);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<BrowserInfoBarManager> owned_manager_;
};

class BrowserInfoBarStartupBrowserTest : public InProcessBrowserTest {
 protected:
  BrowserInfoBarStartupBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kCentralizedInfoBarFramework, {{kEnableAll.name, "true"}});
  }

  void CreatedBrowserMainParts(content::BrowserMainParts* parts) override {
    InProcessBrowserTest::CreatedBrowserMainParts(parts);
    static_cast<ChromeBrowserMainParts*>(parts)->AddParts(
        std::make_unique<StartupInfoBarTestExtraParts>());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserInfoBarStartupBrowserTest,
                       RegisteredAndShownBeforePostBrowserStart) {
  // Assertions run before PostBrowserStart(), not in this test body.
}

#if !BUILDFLAG(IS_CHROMEOS)
class BrowserInfoBarLocalPolicyStartupBrowserTest
    : public InProcessBrowserTest {
 protected:
  BrowserInfoBarLocalPolicyStartupBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kCentralizedInfoBarFramework,
          {{kMigratedLocalTestPolicies.name, "true"}}},
         {features::kDestroyProfileOnBrowserClose, {}}},
        {});
  }

  bool CanApplyLocalTestPolicies() const {
    return g_browser_process->browser_policy_connector()
               ->local_test_policy_provider() != nullptr;
  }

  bool HasLocalTestPolicyWarning(BrowserWindowInterface* window) const {
    return std::ranges::contains(
        ContentInfoBarManager::FromWebContents(
            window->GetTabStripModel()->GetActiveWebContents())
            ->infobars(),
        InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR,
        &InfoBar::GetIdentifier);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserInfoBarLocalPolicyStartupBrowserTest,
                       PRE_LocalPolicyInfoBarSurvivesProfileCreation) {
  if (!CanApplyLocalTestPolicies()) {
    GTEST_SKIP()
        << "Local test policies are unavailable on this build channel.";
  }
  g_browser_process->local_state()->SetString(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup,
      R"([{"level":0,"scope":0,"source":0,
           "name":"ShowHomeButton","value":true}])");
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarLocalPolicyStartupBrowserTest,
                       LocalPolicyInfoBarSurvivesProfileCreation) {
  if (!CanApplyLocalTestPolicies()) {
    GTEST_SKIP()
        << "Local test policies are unavailable on this build channel.";
  }
  constexpr auto id = InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR;
  auto* connector = browser()->GetProfile()->GetProfilePolicyConnector();
  ASSERT_TRUE(connector->IsUsingLocalTestPolicyProvider());
  ASSERT_TRUE(HasLocalTestPolicyWarning(browser()));
  auto* manager = BrowserInfoBarManager::From(g_browser_process);
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->IsActiveGlobally(id));

  // A second profile sees an already-active global session. Its helper must
  // neither keep retrying on every tab insertion nor own the global warning.
  auto* profile_manager = g_browser_process->profile_manager();
  Profile& other_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  ASSERT_TRUE(other_profile.GetProfilePolicyConnector()
                  ->IsUsingLocalTestPolicyProvider());
  BrowserWindowInterface* other_browser = CreateBrowser(&other_profile);
  EXPECT_TRUE(HasLocalTestPolicyWarning(other_browser));

  // Programmatic hiding makes redundant retry observers observable: neither
  // the successful startup helper nor the already-active helper may re-show it.
  manager->Hide(id);
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  chrome::AddTabAt(other_browser, GURL("about:blank"), -1, /*foreground=*/true);
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
  EXPECT_FALSE(HasLocalTestPolicyWarning(other_browser));
  EXPECT_TRUE(manager->ShowGlobally(id));

  // Reverting in one profile and reapplying in another must consult shared
  // state rather than a stale per-profile activation flag.
  other_profile.GetProfilePolicyConnector()->RevertUseLocalTestPolicyProvider();
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  connector->UseLocalTestPolicyProvider();
  EXPECT_TRUE(manager->IsActiveGlobally(id));
  other_profile.GetProfilePolicyConnector()->UseLocalTestPolicyProvider();

  // Actually destroy the other profile, not just its browser window.
  ProfileDestructionWaiter destruction_waiter(&other_profile);
  CloseBrowserSynchronously(other_browser);
  destruction_waiter.Wait();
  EXPECT_TRUE(connector->IsUsingLocalTestPolicyProvider());
  EXPECT_TRUE(manager->IsActiveGlobally(id));
  EXPECT_TRUE(HasLocalTestPolicyWarning(browser()));

  connector->RevertUseLocalTestPolicyProvider();
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarLocalPolicyStartupBrowserTest,
                       RevertFromProfileThatNeverRequestedWarning) {
  if (!CanApplyLocalTestPolicies()) {
    GTEST_SKIP()
        << "Local test policies are unavailable on this build channel.";
  }
  constexpr auto id = InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR;
  auto* connector = browser()->GetProfile()->GetProfilePolicyConnector();
  ASSERT_FALSE(connector->IsUsingLocalTestPolicyProvider());
  auto* manager = BrowserInfoBarManager::From(g_browser_process);
  ASSERT_TRUE(manager);
  ASSERT_FALSE(manager->IsActiveGlobally(id));

  // Create both profiles before activation so the second helper never requests
  // a warning or sets its per-profile activation flag.
  auto* profile_manager = g_browser_process->profile_manager();
  Profile& other_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  auto* other_connector = other_profile.GetProfilePolicyConnector();
  ASSERT_FALSE(other_connector->IsUsingLocalTestPolicyProvider());
  BrowserWindowInterface* other_browser = CreateBrowser(&other_profile);
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
  EXPECT_FALSE(HasLocalTestPolicyWarning(other_browser));

  connector->UseLocalTestPolicyProvider();
  ASSERT_TRUE(connector->IsUsingLocalTestPolicyProvider());
  ASSERT_TRUE(manager->IsActiveGlobally(id));
  EXPECT_TRUE(HasLocalTestPolicyWarning(browser()));
  EXPECT_TRUE(HasLocalTestPolicyWarning(other_browser));

  // Reverting through the helper that never activated must still hide the
  // browser-global warning in both windows.
  other_connector->RevertUseLocalTestPolicyProvider();
  EXPECT_FALSE(connector->IsUsingLocalTestPolicyProvider());
  EXPECT_FALSE(other_connector->IsUsingLocalTestPolicyProvider());
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
  EXPECT_FALSE(HasLocalTestPolicyWarning(other_browser));
}

class BrowserInfoBarLocalPolicyPendingRetryBrowserTest
    : public BrowserInfoBarLocalPolicyStartupBrowserTest {
 protected:
  void CreatedBrowserMainParts(content::BrowserMainParts* parts) override {
    InProcessBrowserTest::CreatedBrowserMainParts(parts);
    static_cast<ChromeBrowserMainParts*>(parts)->AddParts(
        std::make_unique<CancelPendingPolicyInfoBarTestExtraParts>(
            base::BindOnce(
                [](BrowserInfoBarLocalPolicyPendingRetryBrowserTest* test) {
                  test->reverted_before_browser_start_ = true;
                },
                base::Unretained(this))));
  }

  bool reverted_before_browser_start_ = false;
};

IN_PROC_BROWSER_TEST_F(BrowserInfoBarLocalPolicyPendingRetryBrowserTest,
                       ProviderDeactivationBeforeFirstTabCancelsRetry) {
  if (!CanApplyLocalTestPolicies()) {
    GTEST_SKIP()
        << "Local test policies are unavailable on this build channel.";
  }
  ASSERT_TRUE(reverted_before_browser_start_);
  auto* manager = BrowserInfoBarManager::From(g_browser_process);
  ASSERT_TRUE(manager);
  constexpr auto id = InfoBarDelegate::LOCAL_TEST_POLICIES_APPLIED_INFOBAR;
  EXPECT_FALSE(browser()
                   ->GetProfile()
                   ->GetProfilePolicyConnector()
                   ->IsUsingLocalTestPolicyProvider());
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  EXPECT_FALSE(manager->IsActiveGlobally(id));
  EXPECT_FALSE(HasLocalTestPolicyWarning(browser()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       RegisterAndShowCurrentTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kTab)
                  .Build();

  manager()->Register(std::move(spec));

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(0u, infobar_manager->infobars().size());

  manager()->Show(tab, identifier);

  // Now one infobar should be present.
  EXPECT_EQ(1u, infobar_manager->infobars().size());
  if (infobar_manager->infobars().size() > 0) {
    EXPECT_EQ(identifier,
              infobar_manager->infobars()[0]->delegate()->GetIdentifier());
  }
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       RegisterShowAndHideCurrentTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kTab)
                  .Build();

  manager()->Register(std::move(spec));

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  manager()->Show(tab, identifier);
  EXPECT_EQ(1u, infobar_manager->infobars().size());

  manager()->Hide(tab->GetContents(), identifier);
  EXPECT_EQ(0u, infobar_manager->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       HideByIdentifierReachesEveryTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  tabs::TabInterface* background_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(manager()->Show(background_tab, identifier));
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  tabs::TabInterface* active_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(background_tab, active_tab);
  ASSERT_TRUE(manager()->Show(active_tab, identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  tabs::TabInterface* other_window_tab =
      browser2->GetTabStripModel()->GetActiveTab();
  ASSERT_TRUE(manager()->Show(other_window_tab, identifier));

  auto count = [](tabs::TabInterface* tab) {
    return ContentInfoBarManager::FromWebContents(tab->GetContents())
        ->infobars()
        .size();
  };

  ASSERT_EQ(1u, count(background_tab));
  ASSERT_EQ(1u, count(active_tab));
  ASSERT_EQ(1u, count(other_window_tab));

  manager()->Hide(identifier,
                  base::BindLambdaForTesting([&](BrowserWindowInterface* b) {
                    return b == browser2;
                  }));
  EXPECT_EQ(1u, count(background_tab));
  EXPECT_EQ(1u, count(active_tab));
  EXPECT_EQ(0u, count(other_window_tab));

  manager()->Hide(identifier);
  EXPECT_EQ(0u, count(background_tab));
  EXPECT_EQ(0u, count(active_tab));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, ButtonConfiguration) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  bool ok_called = false;
  auto spec =
      InfoBarSpec::Builder(identifier)
          .SetMessageText(u"Test Message")
          .SetScope(InfoBarScope::kTab)
          .AddOkButton(u"Custom OK",
                       base::BindLambdaForTesting(
                           [&](content::WebContents*) { ok_called = true; }))
          // Intentionally omitting the cancel button.
          .Build();

  manager()->Register(std::move(spec));

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  manager()->Show(tab, identifier);
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // Since we only added an OK button, the Cancel button should not be present.
  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_OK, delegate->GetButtons());
  EXPECT_EQ(u"Custom OK",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK));

  // Simulating an accept action.
  EXPECT_TRUE(delegate->Accept());
  EXPECT_TRUE(ok_called);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       RegisterAndShowGlobal) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kGlobal)
                  .Build();

  manager()->Register(std::move(spec));

  // 1. Show on current browser.
  content::WebContents* web_contents1 =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* infobar_manager1 =
      ContentInfoBarManager::FromWebContents(web_contents1);
  ASSERT_EQ(0u, infobar_manager1->infobars().size());

  manager()->ShowGlobally(identifier);
  EXPECT_EQ(1u, infobar_manager1->infobars().size());

  // 2. Open a new browser window.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  content::WebContents* web_contents2 =
      browser2->GetTabStripModel()->GetActiveWebContents();
  auto* infobar_manager2 =
      ContentInfoBarManager::FromWebContents(web_contents2);

  // It should automatically have the infobar.
  EXPECT_EQ(1u, infobar_manager2->infobars().size());
  if (infobar_manager2->infobars().size() > 0) {
    EXPECT_EQ(identifier,
              infobar_manager2->infobars()[0]->delegate()->GetIdentifier());
  }
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalFollowsActiveTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kGlobal)
                  .Build();

  manager()->Register(std::move(spec));

  // Show the infobar.
  manager()->ShowGlobally(identifier);

  content::WebContents* web_contents1 =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* infobar_manager1 =
      ContentInfoBarManager::FromWebContents(web_contents1);
  EXPECT_EQ(1u, infobar_manager1->infobars().size());

  // Open a new tab (this will make it active).
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  content::WebContents* web_contents2 =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(web_contents1, web_contents2);

  auto* infobar_manager2 =
      ContentInfoBarManager::FromWebContents(web_contents2);

  // The new active tab should have the infobar.
  EXPECT_EQ(1u, infobar_manager2->infobars().size());

  // The old active tab should NOT have the infobar anymore.
  EXPECT_EQ(0u, infobar_manager1->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalDismissalCascade) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kGlobal)
                  .Build();

  manager()->Register(std::move(spec));

  manager()->ShowGlobally(identifier);

  // Open a second browser.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());

  content::WebContents* web_contents1 =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* infobar_manager1 =
      ContentInfoBarManager::FromWebContents(web_contents1);

  content::WebContents* web_contents2 =
      browser2->GetTabStripModel()->GetActiveWebContents();
  auto* infobar_manager2 =
      ContentInfoBarManager::FromWebContents(web_contents2);

  auto has_test_infobar = [](ContentInfoBarManager* manager) {
    for (const auto& ib : manager->infobars()) {
      if (ib->delegate()->GetIdentifier() == InfoBarDelegate::TEST_INFOBAR) {
        return true;
      }
    }
    return false;
  };

  ASSERT_TRUE(has_test_infobar(infobar_manager1));
  ASSERT_TRUE(has_test_infobar(infobar_manager2));

  // Find the test infobar on browser2 to remove it.
  infobars::InfoBar* test_ib2 = nullptr;
  for (const auto& ib : infobar_manager2->infobars()) {
    if (ib->delegate()->GetIdentifier() == InfoBarDelegate::TEST_INFOBAR) {
      test_ib2 = ib.get();
      break;
    }
  }
  ASSERT_TRUE(test_ib2);

  // Manually dismiss the infobar on browser2.
  infobar_manager2->RemoveInfoBar(test_ib2);

  // It should be removed from browser1 as well (global cascade).
  EXPECT_FALSE(has_test_infobar(infobar_manager1));
  EXPECT_FALSE(has_test_infobar(infobar_manager2));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowGloballyRollsBackWhenNothingShown) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetBrowserFilter(base::BindRepeating(
                              [](BrowserWindowInterface*) { return false; }))
                          .Build());
  // Every browser is rejected, so nothing shows and nothing stays armed:
  // a browser opened afterwards must not receive the infobar.
  EXPECT_FALSE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  EXPECT_EQ(0u, InfoBarCountIn(browser2));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalShowParamsApplyToEveryInstance) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Spec Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());
  InfoBarShowParams params;
  params.message_text = u"Per-show Message";
  params.result_callback = base::BindLambdaForTesting(
      [&](content::WebContents*, InfoBarResult result) {
        results.push_back(result);
      });
  ASSERT_TRUE(manager()->ShowGlobally(identifier, std::move(params)));
  auto message_in = [](BrowserWindowInterface* browser) {
    return ContentInfoBarManager::FromWebContents(
               browser->GetTabStripModel()->GetActiveWebContents())
        ->infobars()[0]
        ->delegate()
        ->AsConfirmInfoBarDelegate()
        ->GetMessageText();
  };
  EXPECT_EQ(u"Per-show Message", message_in(browser()));
  // A browser created while the infobar is up inherits the same overrides.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser2));
  EXPECT_EQ(u"Per-show Message", message_in(browser2));
  // Dismissing one instance cascades and reports exactly once, through the
  // per-show callback.
  infobars::InfoBar* infobar2 =
      ContentInfoBarManager::FromWebContents(
          browser2->GetTabStripModel()->GetActiveWebContents())
          ->infobars()[0];
  infobar2->delegate()->InfoBarDismissed();
  infobar2->RemoveSelf();
  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kDismissed, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalNoDismissalOnWindowDestruction) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kGlobal)
                  .Build();

  manager()->Register(std::move(spec));

  manager()->ShowGlobally(identifier);

  // Open a second browser.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());

  content::WebContents* web_contents1 =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* infobar_manager1 =
      ContentInfoBarManager::FromWebContents(web_contents1);

  content::WebContents* web_contents2 =
      browser2->GetTabStripModel()->GetActiveWebContents();
  auto* infobar_manager2 =
      ContentInfoBarManager::FromWebContents(web_contents2);

  auto has_test_infobar = [](ContentInfoBarManager* manager) {
    for (const auto& ib : manager->infobars()) {
      if (ib->delegate()->GetIdentifier() == InfoBarDelegate::TEST_INFOBAR) {
        return true;
      }
    }
    return false;
  };

  ASSERT_TRUE(has_test_infobar(infobar_manager1));
  ASSERT_TRUE(has_test_infobar(infobar_manager2));

  // Close browser2. This should destroy its window and its infobar manager,
  // triggering OnInfoBarRemoved due to tab destruction.
  CloseBrowserSynchronously(browser2);

  // The infobar should STILL be present on browser1 (no cascade).
  EXPECT_TRUE(has_test_infobar(infobar_manager1));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowGloballyRespectsBrowserFilter) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  manager()->Register(BuildGlobalSpecSkippingIncognito());

  manager()->ShowGlobally(InfoBarDelegate::TEST_INFOBAR);

  EXPECT_EQ(1u, InfoBarCountIn(browser()));
  EXPECT_EQ(0u, InfoBarCountIn(incognito_browser));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalPropagationRespectsBrowserFilter) {
  manager()->Register(BuildGlobalSpecSkippingIncognito());

  manager()->ShowGlobally(InfoBarDelegate::TEST_INFOBAR);
  EXPECT_EQ(1u, InfoBarCountIn(browser()));

  EXPECT_EQ(0u, InfoBarCountIn(CreateIncognitoBrowser()));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, FullscreenHiding) {
  // 1. Register a spec with should_hide_in_fullscreen = true.
  auto spec_hide = InfoBarSpec::Builder(InfoBarDelegate::TEST_INFOBAR)
                       .SetMessageText(u"Hide in fullscreen")
                       .SetShouldHideInFullscreen(true)
                       .Build();
  manager()->Register(std::move(spec_hide));

  // 2. Register a spec with should_hide_in_fullscreen = false.
  // Use a different identifier that the production registry never registers.
  const auto show_id = InfoBarDelegate::POPUP_BLOCKED_INFOBAR_DELEGATE_MOBILE;
  auto spec_show = InfoBarSpec::Builder(show_id)
                       .SetMessageText(u"Show in fullscreen")
                       // should_hide_in_fullscreen defaults to false
                       .Build();
  manager()->Register(std::move(spec_show));

  // 3. Show them.
  tabs::TabInterface* tab1 = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(tab1, InfoBarDelegate::TEST_INFOBAR);
  manager()->Show(tab1, show_id);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* infobar_manager = ContentInfoBarManager::FromWebContents(web_contents);
  ASSERT_EQ(2u, infobar_manager->infobars().size());

  infobars::InfoBar* ib_hide = nullptr;
  infobars::InfoBar* ib_show = nullptr;
  for (infobars::InfoBar* ib : infobar_manager->infobars()) {
    if (ib->delegate()->GetIdentifier() == InfoBarDelegate::TEST_INFOBAR) {
      ib_hide = ib;
    } else if (ib->delegate()->GetIdentifier() == show_id) {
      ib_show = ib;
    }
  }
  ASSERT_TRUE(ib_hide);
  ASSERT_TRUE(ib_show);

  // 4. Verify their ShouldHideInFullscreen() implementation.
  EXPECT_TRUE(ib_hide->delegate()->ShouldHideInFullscreen());
  EXPECT_FALSE(ib_show->delegate()->ShouldHideInFullscreen());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       TemplateSubstitutionsAndInlineLink) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* web_contents = tab->GetContents();
  content::WebContents* substitution_contents = nullptr;
  content::WebContents* link_contents = nullptr;
  size_t clicked_index = 0u;

  auto spec =
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1 to continue")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([&](content::WebContents* contents) {
                substitution_contents = contents;
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"the settings page",
                                           /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(base::BindLambdaForTesting(
              [&](content::WebContents* contents, size_t index,
                  ui::mojom::WindowOpenDisposition) {
                link_contents = contents;
                clicked_index = index;
                return false;
              }))
          .SetScope(InfoBarScope::kTab)
          .Build();

  manager()->Register(std::move(spec));
  manager()->Show(tab, identifier);

  auto* infobar_manager = ContentInfoBarManager::FromWebContents(web_contents);
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // The template and its substitutions should be exposed to the view layer,
  // with the substitutions computed against the WebContents shown in.
  EXPECT_EQ(u"Open $1 to continue", delegate->GetMessageTextTemplate());
  ASSERT_EQ(1u, delegate->GetMessageSubstitutions().size());
  EXPECT_EQ(u"the settings page", delegate->GetMessageSubstitutions()[0].text);
  EXPECT_TRUE(delegate->GetMessageSubstitutions()[0].is_link);
  EXPECT_EQ(web_contents, substitution_contents);

  // GetMessageText() composes the final string for a11y and dupe-checks.
  EXPECT_EQ(u"Open the settings page to continue", delegate->GetMessageText());

  // Clicking the inline link routes to the spec's callback.
  EXPECT_FALSE(delegate->InlineSubstitutionLinkClicked(
      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  EXPECT_EQ(web_contents, link_contents);
  EXPECT_EQ(0u, clicked_index);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, DarkModeIcon) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  static constexpr gfx::VectorIcon kLightIcon(nullptr, 0u, "light");
  static constexpr gfx::VectorIcon kDarkIcon(nullptr, 0u, "dark");
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetIcon(kLightIcon)
                  .SetDarkModeIcon(kDarkIcon)
                  .SetScope(InfoBarScope::kTab)
                  .Build();

  manager()->Register(std::move(spec));
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(tab, identifier);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate = infobar_manager->infobars()[0]->delegate();

  delegate->set_dark_mode(false);
  EXPECT_EQ(&kLightIcon, &delegate->GetVectorIcon());

  delegate->set_dark_mode(true);
  EXPECT_EQ(&kDarkIcon, &delegate->GetVectorIcon());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ResultCallbackReportsUserInteraction) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  auto spec =
      InfoBarSpec::Builder(identifier)
          .SetMessageText(u"Test Message")
          .SetScope(InfoBarScope::kTab)
          .AddOkButton(u"OK",
                       base::BindLambdaForTesting([](content::WebContents*) {}))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .Build();
  manager()->Register(std::move(spec));

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(tab, identifier);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // Accepting reports kAccepted. The delegate owes nothing after that, so a
  // further interaction on it reports nothing.
  delegate->Accept();
  delegate->InfoBarDismissed();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);

  // A second infobar reports its own dismissal.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  tabs::TabInterface* second_tab = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(second_tab, identifier);
  auto* second_infobar_manager =
      ContentInfoBarManager::FromWebContents(second_tab->GetContents());
  ASSERT_EQ(1u, second_infobar_manager->infobars().size());
  auto* second_delegate = second_infobar_manager->infobars()[0]
                              ->delegate()
                              ->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(second_delegate);

  second_delegate->InfoBarDismissed();
  ASSERT_EQ(2u, results.size());
  EXPECT_EQ(InfoBarResult::kDismissed, results[1]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       LinkClickIsNotReportedAsIgnored) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Go to $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"example.com", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([](content::WebContents*, size_t,
                                            ui::mojom::WindowOpenDisposition) {
                return true;  // Close the infobar.
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kTab)
          .Build());

  // Show on a background tab so removal destroys the delegate synchronously.
  tabs::TabInterface* background_tab =
      browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* background_contents = background_tab->GetContents();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  manager()->Show(background_tab, identifier);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(background_contents);
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  infobars::InfoBar* infobar = infobar_manager->infobars()[0];
  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // The click asks to close; the removal must report kLinkClicked as the
  // terminal result, not kIgnored.
  EXPECT_TRUE(delegate->InlineSubstitutionLinkClicked(
      0u, ui::mojom::WindowOpenDisposition::kNewForegroundTab));
  infobar_manager->RemoveInfoBar(infobar);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  // Second instance: a link click that leaves the infobar open, followed by
  // closing the tab, must also report exactly one kLinkClicked (not
  // kIgnored).
  // Use an identifier the production registry never registers.
  const auto second_identifier =
      InfoBarDelegate::POPUP_BLOCKED_INFOBAR_DELEGATE_MOBILE;
  manager()->Register(
      InfoBarSpec::Builder(second_identifier)
          .SetMessageTextTemplate(u"Go to $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"example.com", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([](content::WebContents*, size_t,
                                            ui::mojom::WindowOpenDisposition) {
                return false;  // Keep the infobar open.
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kTab)
          .Build());

  manager()->Show(background_tab, second_identifier);
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  EXPECT_FALSE(delegate->InlineSubstitutionLinkClicked(
      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  EXPECT_EQ(1u, infobar_manager->infobars().size());
  browser()->tab_strip_model()->CloseWebContentsAt(0,
                                                   TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(2u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[1]);

  histogram_tester.ExpectTotalCount("InfoBar.Centralized.Ignored", 0);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ResultCallbackReportsIgnoredOnTabClose) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kTab)
                  .SetResultCallback(base::BindLambdaForTesting(
                      [&](content::WebContents*, InfoBarResult result) {
                        results.push_back(result);
                      }))
                  .Build();
  manager()->Register(std::move(spec));

  // Show the infobar on a background tab (which never animates it in), then
  // close that tab without any user interaction.
  tabs::TabInterface* background_tab =
      browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* background_contents = background_tab->GetContents();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_NE(background_contents,
            browser()->tab_strip_model()->GetActiveWebContents());

  manager()->Show(background_tab, identifier);
  ASSERT_EQ(1u, ContentInfoBarManager::FromWebContents(background_contents)
                    ->infobars()
                    .size());

  browser()->tab_strip_model()->CloseWebContentsAt(0,
                                                   TabCloseTypes::CLOSE_NONE);

  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kIgnored, results[0]);
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Ignored", identifier,
                                      1);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalWindowCloseReportsOnlyForTheLastInstance) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  manager()->ShowGlobally(identifier);
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  // Closing one window leaves the infobar up in the other, so the logical
  // infobar has no outcome yet.
  CloseBrowserSynchronously(browser2);
  EXPECT_EQ(1u, InfoBarCountIn(browser()));
  EXPECT_TRUE(results.empty());

  // Dismissing the last instance reports once for the whole infobar.
  ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->infobars()[0]
      ->delegate()
      ->InfoBarDismissed();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kDismissed, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalTabCloseReportsOnlyForTheLastInstance) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  manager()->ShowGlobally(identifier);
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  // Open a second tab in browser2 so it has two tabs, making the new tab
  // active.
  chrome::AddTabAt(browser2, GURL("about:blank"), -1, true);
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  // Closing the active tab in browser2 destroys its WebContents.
  // This must not report an outcome or dismiss the infobar globally.
  browser2->GetTabStripModel()->CloseWebContentsAt(1,
                                                   TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(1u, InfoBarCountIn(browser()));
  EXPECT_EQ(1u, InfoBarCountIn(browser2));
  EXPECT_TRUE(results.empty());

  // Dismissing the last instance in browser() reports once for the infobar.
  ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents())
      ->infobars()[0]
      ->delegate()
      ->InfoBarDismissed();
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kDismissed, results[0]);
}

// Regression test for crbug.com/571614059 (MSan use-after-dtor).
IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalInstanceRemovedDuringTabDestruction) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());
  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  // Skips fast shutdown, so the infobar is removed in ~InfoBarManager().
  ui_test_utils::BrowserDestroyedObserver browser2_destroyed(browser2);
  browser2->GetTabStripModel()->DetachAndDeleteWebContentsAt(0);
  browser2_destroyed.Wait();

  EXPECT_EQ(1u, InfoBarCountIn(browser()));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       AcceptCanKeepTheInfoBarShowing) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  int accepts = 0;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageText(u"Test Message")
          .SetScope(InfoBarScope::kTab)
          .SetCloseOnAccept(false)
          .AddOkButton(u"Go", base::BindLambdaForTesting(
                                  [&](content::WebContents*) { ++accepts; }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .Build());
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(tab, identifier);
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  // Accepting runs the action and reports, but tells the view to keep the
  // infobar up.
  EXPECT_FALSE(delegate->Accept());
  EXPECT_EQ(1u, infobar_manager->infobars().size());
  EXPECT_EQ(1, accepts);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);
  // Accepting again re-runs the action without a second result.
  EXPECT_FALSE(delegate->Accept());
  EXPECT_EQ(2, accepts);
  EXPECT_EQ(1u, results.size());
  // The infobar outlived the interaction, so take it down before the test's
  // callbacks go out of scope.
  manager()->Hide(tab->GetContents(), identifier);
  EXPECT_EQ(1u, results.size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, IsRegistered) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  EXPECT_FALSE(manager()->IsRegistered(identifier));

  manager()->Register(
      InfoBarSpec::Builder(identifier).SetMessageText(u"Test Message").Build());
  EXPECT_TRUE(manager()->IsRegistered(identifier));
  // Use an identifier the production registry never registers.
  EXPECT_FALSE(manager()->IsRegistered(
      InfoBarDelegate::POPUP_BLOCKED_INFOBAR_DELEGATE_MOBILE));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowReturnsWhetherInfoBarWasAdded) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  // Not registered yet.
  EXPECT_FALSE(manager()->Show(tab, identifier));

  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  infobars::InfoBar* infobar = manager()->Show(tab, identifier);
  ASSERT_TRUE(infobar);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  EXPECT_EQ(infobar, infobar_manager->infobars()[0]);

  // An equal infobar is already showing, so the second call is a no-op.
  EXPECT_FALSE(manager()->Show(tab, identifier));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       NeverShownInfoBarReportsNoResult) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  ASSERT_TRUE(manager()->Show(tab, identifier));

  // The duplicate is rejected by AddInfoBar and its delegate destroyed
  // immediately; that must not be reported as an ignored infobar.
  ASSERT_FALSE(manager()->Show(tab, identifier));
  EXPECT_TRUE(results.empty());
  histogram_tester.ExpectTotalCount("InfoBar.Centralized.Ignored", 0);

  manager()->Hide(tab->GetContents(), identifier);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       HideForWebContentsRemovesFromBackgroundTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  // Show on a background tab. The old Hide(identifier) overload could not
  // reach infobars on background tabs.
  tabs::TabInterface* background_tab =
      browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* background_contents = background_tab->GetContents();
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  manager()->Show(background_tab, identifier);
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(background_contents);
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  manager()->Hide(background_contents, identifier);
  EXPECT_EQ(0u, infobar_manager->infobars().size());

  // A programmatic hide is not a terminal outcome, so nothing is reported.
  EXPECT_TRUE(results.empty());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowParamsOverrideContent) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Spec template with $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"spec substitution",
                                           /*is_link=*/false,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetLinkText(u"Spec link")
          .SetLinkNavigationUrl(GURL("https://example.com/"))
          .SetScope(InfoBarScope::kTab)
          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  content::WebContents* web_contents = tab->GetContents();
  auto* infobar_manager = ContentInfoBarManager::FromWebContents(web_contents);

  // 1. Substitutions and link text provided per-show win over the spec's.
  InfoBarShowParams params;
  std::vector<MessageSubstitution> substitutions;
  substitutions.emplace_back(u"instance substitution", /*is_link=*/false,
                             /*accessible_name=*/std::nullopt);
  params.substitutions = std::move(substitutions);
  params.link_text = u"Instance link";

  ASSERT_TRUE(manager()->Show(tab, identifier, std::move(params)));
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  ASSERT_EQ(1u, delegate->GetMessageSubstitutions().size());
  EXPECT_EQ(u"instance substitution",
            delegate->GetMessageSubstitutions()[0].text);
  EXPECT_EQ(u"Spec template with instance substitution",
            delegate->GetMessageText());
  EXPECT_EQ(u"Instance link", delegate->GetLinkText());

  manager()->Hide(web_contents, identifier);

  // 2. A per-show message text replaces the template entirely.
  InfoBarShowParams text_params;
  text_params.message_text = u"Instance message";

  ASSERT_TRUE(manager()->Show(tab, identifier, std::move(text_params)));
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  EXPECT_EQ(u"Instance message", delegate->GetMessageText());
  EXPECT_TRUE(delegate->GetMessageTextTemplate().empty());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowParamsOverrideCallbacks) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  bool spec_ok_called = false;
  std::vector<InfoBarResult> spec_results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .AddOkButton(u"OK", base::BindLambdaForTesting(
                                                  [&](content::WebContents*) {
                                                    spec_ok_called = true;
                                                  }))
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                spec_results.push_back(result);
                              }))
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  bool instance_ok_called = false;
  std::vector<InfoBarResult> instance_results;
  InfoBarShowParams params;
  params.ok_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { instance_ok_called = true; });
  params.result_callback = base::BindLambdaForTesting(
      [&](content::WebContents*, InfoBarResult result) {
        instance_results.push_back(result);
      });

  ASSERT_TRUE(manager()->Show(tab, identifier, std::move(params)));

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  delegate->Accept();
  EXPECT_TRUE(instance_ok_called);
  EXPECT_FALSE(spec_ok_called);

  ASSERT_EQ(1u, instance_results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, instance_results[0]);
  EXPECT_TRUE(spec_results.empty());
}

// A same-identifier infobar the global machinery isn't tracking must not
// take the armed global infobar down with it when it goes away.
IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalSurvivesRemovalOfUntrackedInstance) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());
  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  auto* tracked_infobar_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tracked_infobar_manager->infobars().size());

  // A scope override puts an untracked instance on a background tab, which
  // leaves the tracked instance on the active tab where it is.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  InfoBarShowParams params;
  params.scope = InfoBarScope::kTab;
  infobars::InfoBar* untracked =
      manager()->Show(browser()->tab_strip_model()->GetTabAtIndex(1),
                      identifier, std::move(params));
  ASSERT_TRUE(untracked);
  untracked->RemoveSelf();

  EXPECT_EQ(1u, tracked_infobar_manager->infobars().size());
  // Still armed, so the context outlived the untracked instance too.
  EXPECT_FALSE(manager()->ShowGlobally(identifier));
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowParamsScopeOverrideShowsGlobalSpecOnOneTab) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  InfoBarShowParams params;
  params.scope = InfoBarScope::kTab;

  infobars::InfoBar* infobar =
      manager()->Show(tab, identifier, std::move(params));
  ASSERT_TRUE(infobar);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  EXPECT_EQ(1u, infobar_manager->infobars().size());

  // The instance is not tracked globally: new browsers do not receive it.
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  EXPECT_EQ(0u, ContentInfoBarManager::FromWebContents(
                    browser2->GetTabStripModel()->GetActiveWebContents())
                    ->infobars()
                    .size());

  // The WebContents-targeted Hide() removes the override instance even
  // though the spec is registered globally.
  manager()->Hide(tab->GetContents(), identifier);
  EXPECT_EQ(0u, infobar_manager->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ScopeOverrideRemovalOnObservedManagerDoesNotCascade) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  // Arm the global context; its tracked instance sits on the active tab and
  // the manager observes that tab's ContentInfoBarManager.
  manager()->ShowGlobally(identifier);

  tabs::TabInterface* tab1 = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager1 =
      ContentInfoBarManager::FromWebContents(tab1->GetContents());
  ASSERT_EQ(1u, infobar_manager1->infobars().size());

  // Switch tabs: the tracked instance moves; tab1's manager stays observed.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_EQ(0u, infobar_manager1->infobars().size());
  auto* infobar_manager2 = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, infobar_manager2->infobars().size());

  // Show an override instance on the (observed) background tab and remove it.
  InfoBarShowParams params;
  params.scope = InfoBarScope::kTab;
  infobars::InfoBar* infobar =
      manager()->Show(tab1, identifier, std::move(params));
  ASSERT_TRUE(infobar);
  infobar->RemoveSelf();

  // The removal must not cascade into the armed global context: the active
  // tab keeps its tracked instance.
  EXPECT_EQ(0u, infobar_manager1->infobars().size());
  EXPECT_EQ(1u, infobar_manager2->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ScopeOverrideDedupesAgainstGlobalInstance) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  manager()->ShowGlobally(identifier);

  // The active tab already shows the global instance, so a tab-scoped show of
  // the same spec is rejected as a duplicate and returns no handle.
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  InfoBarShowParams params;
  params.scope = InfoBarScope::kTab;
  EXPECT_FALSE(manager()->Show(tab, identifier, std::move(params)));
  EXPECT_EQ(1u, ContentInfoBarManager::FromWebContents(tab->GetContents())
                    ->infobars()
                    .size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, CentralizedMetrics) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  auto spec =
      InfoBarSpec::Builder(identifier)
          .SetMessageText(u"Test Message")
          .SetScope(InfoBarScope::kTab)
          .SetLinkNavigationUrl(GURL("about:blank"))
          .AddOkButton(u"OK",
                       base::BindLambdaForTesting([](content::WebContents*) {}))
          .AddCancelButton(u"Cancel", base::BindLambdaForTesting(
                                          [](content::WebContents*) {}))
          .SetDismissAction(
              base::BindLambdaForTesting([](content::WebContents*) {}))
          .Build();

  manager()->Register(std::move(spec));

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  // 1. Show the infobar and check "Show" metric.
  manager()->Show(tab, identifier);
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Show", identifier,
                                      1);

  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // 2. Accept and check "Accept" metric.
  delegate->Accept();
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Accept", identifier,
                                      1);

  // 3. Cancel and check "Cancel" metric.
  delegate->Cancel();
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Cancel", identifier,
                                      1);

  // 4. Dismiss and check "Dismiss" metric.
  delegate->InfoBarDismissed();
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Dismiss", identifier,
                                      1);

  // 5. LinkClicked and check "LinkClicked" metric.
  delegate->LinkClicked(ui::mojom::WindowOpenDisposition::kCurrentTab);
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.LinkClicked",
                                      identifier, 1);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, TabMovement) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  bool ok_clicked = false;
  auto spec = InfoBarSpec::Builder(identifier)
                  .SetMessageText(u"Test Message")
                  .SetScope(InfoBarScope::kTab)
                  .AddOkButton(u"OK", base::BindLambdaForTesting(
                                          [&](content::WebContents* contents) {
                                            EXPECT_TRUE(contents);
                                            ok_clicked = true;
                                          }))
                  .Build();

  manager()->Register(std::move(spec));

  // 1. Show the infobar on the active tab of the first browser.
  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  manager()->Show(tab, identifier);

  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  // 2. Create a second browser window.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);

  // 3. Move the tab containing the infobar to the second browser.
  std::unique_ptr<tabs::TabModel> tab_model =
      browser()->tab_strip_model()->DetachTabAtForInsertion(0);
  second_browser->GetTabStripModel()->AppendTab(std::move(tab_model), true);

  // The infobar manager should still have the infobar on the moved tab.
  auto* new_infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());
  ASSERT_EQ(1u, new_infobar_manager->infobars().size());

  auto* delegate = new_infobar_manager->infobars()[0]
                       ->delegate()
                       ->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // 4. Interact with the infobar (Accept) and verify it doesn't crash
  // and the callback runs with the correct WebContents.
  EXPECT_TRUE(delegate->Accept());
  EXPECT_TRUE(ok_clicked);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       ShowParamsButtonOverridesAndExtraButton) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kTab)
                          .SetCloseOnCancel(false)
                          .SetCloseOnExtraButton(false)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();

  bool cancel_called = false;
  bool extra_called = false;
  InfoBarShowParams params;
  params.ok_button.label = u"Stop";
  params.cancel_button.label = u"Share this tab instead";
  params.cancel_button.enabled = false;
  params.cancel_button.tooltip = u"Disabled tooltip";
  params.cancel_button.style = ui::ButtonStyle::kTonal;
  params.cancel_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { cancel_called = true; });
  params.extra_button.label = u"Captured Surface Control";
  params.extra_button.enabled = true;
  params.extra_button.tooltip = u"Extra tooltip";
  params.extra_button.use_text_color_for_icon = false;
  params.extra_button.style = ui::ButtonStyle::kDefault;
  params.extra_button_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) { extra_called = true; });

  infobars::InfoBar* infobar =
      manager()->Show(tab, identifier, std::move(params));
  ASSERT_TRUE(infobar);

  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_OK |
                ConfirmInfoBarDelegate::BUTTON_CANCEL |
                ConfirmInfoBarDelegate::BUTTON_EXTRA,
            delegate->GetButtons());
  EXPECT_EQ(u"Stop",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_EQ(u"Share this tab instead",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_FALSE(
      delegate->GetButtonEnabled(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(u"Disabled tooltip",
            delegate->GetButtonTooltip(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(ui::ButtonStyle::kTonal,
            delegate->GetButtonStyle(ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_TRUE(delegate->ShouldUseTextColorForButtonIcon(
      ConfirmInfoBarDelegate::BUTTON_CANCEL));
  EXPECT_EQ(u"Captured Surface Control",
            delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_EXTRA));
  EXPECT_TRUE(delegate->GetButtonEnabled(ConfirmInfoBarDelegate::BUTTON_EXTRA));
  EXPECT_EQ(u"Extra tooltip",
            delegate->GetButtonTooltip(ConfirmInfoBarDelegate::BUTTON_EXTRA));
  EXPECT_EQ(ui::ButtonStyle::kDefault,
            delegate->GetButtonStyle(ConfirmInfoBarDelegate::BUTTON_EXTRA));
  EXPECT_FALSE(delegate->ShouldUseTextColorForButtonIcon(
      ConfirmInfoBarDelegate::BUTTON_EXTRA));

  EXPECT_FALSE(delegate->ExtraButtonPressed());
  EXPECT_TRUE(extra_called);
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Extra", identifier,
                                      1);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kExtraButtonPressed, results[0]);

  EXPECT_FALSE(delegate->Cancel());
  EXPECT_TRUE(cancel_called);
  histogram_tester.ExpectUniqueSample("InfoBar.Centralized.Cancel", identifier,
                                      1);
  EXPECT_EQ(1u, results.size());

  manager()->Hide(tab->GetContents(), identifier);
  histogram_tester.ExpectTotalCount("InfoBar.Centralized.Ignored", 0);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       AllowDuplicatesAndReplace) {
  base::HistogramTester histogram_tester;
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Default Message")
                          .SetScope(InfoBarScope::kTab)
                          .SetAllowDuplicates(true)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  // Both instances share the same message text, so without
  // SetAllowDuplicates(true) the second Show() would be deduplicated.
  infobars::InfoBar* infobar1 = manager()->Show(tab, identifier);
  ASSERT_TRUE(infobar1);

  infobars::InfoBar* infobar2 = manager()->Show(tab, identifier);
  ASSERT_TRUE(infobar2);
  EXPECT_NE(infobar1, infobar2);
  ASSERT_EQ(2u, infobar_manager->infobars().size());

  InfoBarShowParams replace_params;
  replace_params.message_text = u"Session 1 Updated";
  infobars::InfoBar* replaced_infobar =
      manager()->Replace(infobar1, identifier, std::move(replace_params));
  ASSERT_TRUE(replaced_infobar);
  ASSERT_EQ(2u, infobar_manager->infobars().size());
  EXPECT_EQ(replaced_infobar, infobar_manager->infobars()[0]);
  EXPECT_EQ(infobar2, infobar_manager->infobars()[1]);
  EXPECT_EQ(u"Session 1 Updated", replaced_infobar->delegate()
                                      ->AsConfirmInfoBarDelegate()
                                      ->GetMessageText());

  EXPECT_TRUE(results.empty());
  histogram_tester.ExpectTotalCount("InfoBar.Centralized.Ignored", 0);

  manager()->Hide(replaced_infobar);
  EXPECT_EQ(1u, infobar_manager->infobars().size());
  manager()->Hide(infobar2);
  EXPECT_EQ(0u, infobar_manager->infobars().size());
  EXPECT_TRUE(results.empty());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       DuplicatesRejectedWithoutAllowDuplicates) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Default Message")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  infobars::InfoBar* infobar1 = manager()->Show(tab, identifier);
  ASSERT_TRUE(infobar1);

  // Same identifier and message text, so ConfirmInfoBarDelegate's
  // EqualsDelegate() treats it as a duplicate and the add is rejected.
  EXPECT_FALSE(manager()->Show(tab, identifier));
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  EXPECT_EQ(infobar1, infobar_manager->infobars()[0]);

  manager()->Hide(infobar1);
  EXPECT_EQ(0u, infobar_manager->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest, CustomViewCallback) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Fallback Message")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  views::View* created_view = nullptr;
  InfoBarShowParams params;
  params.custom_view_callback = base::BindLambdaForTesting(
      [&](content::WebContents*) -> std::unique_ptr<views::View> {
        auto view = std::make_unique<views::View>();
        created_view = view.get();
        return view;
      });

  infobars::InfoBar* infobar =
      manager()->Show(tab, identifier, std::move(params));
  ASSERT_TRUE(infobar);
  ASSERT_NE(nullptr, created_view);

  auto* confirm_infobar = static_cast<ConfirmInfoBar*>(infobar);
  EXPECT_EQ(created_view, confirm_infobar->message_view_for_testing());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       HideCalledDuringDismissalDefersRemovalUntilViewReturns) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetShouldAnimate(false)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                                manager()->Hide(identifier);
                              }))
                          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser()));
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  auto* infobar_manager1 = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  infobars::InfoBar* infobar1 = infobar_manager1->infobars()[0];

  // Simulate InfoBarView::CloseButtonPressed() with animations disabled.
  infobar1->delegate()->InfoBarDismissed();
  EXPECT_EQ(0u, InfoBarCountIn(browser2));
  ASSERT_TRUE(infobar1->owner());
  infobar1->RemoveSelf();

  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kDismissed, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalAcceptOpeningForegroundTabClosesGlobally) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageText(u"Test Message")
          .SetScope(InfoBarScope::kGlobal)
          .AddOkButton(
              u"OK", base::BindLambdaForTesting([&](content::WebContents*) {
                chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser()));
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  auto* infobar_manager1 = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  infobars::InfoBar* infobar1 = infobar_manager1->infobars()[0];
  auto* delegate1 = infobar1->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate1);

  if (delegate1->Accept()) {
    infobar1->RemoveSelf();
  }

  EXPECT_EQ(0u, infobar_manager1->infobars().size());
  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  EXPECT_EQ(0u, InfoBarCountIn(browser2));
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalLinkClickOpeningForegroundTabPreservesResult) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetLinkText(u"Learn more")
                          .SetLinkNavigationUrl(GURL("about:blank"))
                          .SetScope(InfoBarScope::kGlobal)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tab0_manager->infobars().size());
  infobars::InfoBar* tab0_infobar = tab0_manager->infobars()[0];

  if (tab0_infobar->delegate()->LinkClicked(
          ui::mojom::WindowOpenDisposition::kNewForegroundTab)) {
    tab0_infobar->RemoveSelf();
  }

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  EXPECT_EQ(1u, InfoBarCountIn(browser()));
  EXPECT_TRUE(results.empty());

  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalInlineLinkOpeningForegroundTabAndClosingCascades) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"settings", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([&](content::WebContents*, size_t,
                                             ui::mojom::WindowOpenDisposition) {
                chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
                return true;
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kGlobal)
          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tab0_manager->infobars().size());
  infobars::InfoBar* tab0_infobar = tab0_manager->infobars()[0];
  auto* tab0_delegate = tab0_infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(tab0_delegate);

  if (tab0_delegate->InlineSubstitutionLinkClicked(
          0u, ui::mojom::WindowOpenDisposition::kNewForegroundTab)) {
    tab0_infobar->RemoveSelf();
  }

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  EXPECT_EQ(0u, InfoBarCountIn(browser2));
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       InlineLinkClosingReportsEagerly) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"settings", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(base::BindLambdaForTesting(
              [](content::WebContents*, size_t,
                 ui::mojom::WindowOpenDisposition) { return true; }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kTab)
          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  infobars::InfoBar* infobar = manager()->Show(tab, identifier);
  ASSERT_TRUE(infobar);
  auto* delegate = infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  EXPECT_TRUE(delegate->InlineSubstitutionLinkClicked(
      0u, ui::mojom::WindowOpenDisposition::kCurrentTab));
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  infobar->RemoveSelf();
  browser()->tab_strip_model()->CloseAllTabs();
  EXPECT_EQ(1u, results.size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       InlineLinkCallingHideAndReturningTrueSuppressesResult) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"settings", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([&](content::WebContents*, size_t,
                                             ui::mojom::WindowOpenDisposition) {
                chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
                manager()->Hide(identifier);
                return true;
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kGlobal)
          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tab0_manager->infobars().size());
  infobars::InfoBar* tab0_infobar = tab0_manager->infobars()[0];
  auto* tab0_delegate = tab0_infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(tab0_delegate);

  if (tab0_delegate->InlineSubstitutionLinkClicked(
          0u, ui::mojom::WindowOpenDisposition::kNewForegroundTab)) {
    tab0_infobar->RemoveSelf();
  }

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  EXPECT_TRUE(results.empty());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalLinkClickPreservedWhenAnotherWindowSwitchesTabs) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetLinkText(u"Learn more")
                          .SetLinkNavigationUrl(GURL("about:blank"))
                          .SetScope(InfoBarScope::kGlobal)
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(1u, InfoBarCountIn(browser()));
  ASSERT_EQ(1u, InfoBarCountIn(browser2));

  auto* window1_tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  infobars::InfoBar* window1_infobar = window1_tab0_manager->infobars()[0];
  if (window1_infobar->delegate()->LinkClicked(
          ui::mojom::WindowOpenDisposition::kNewForegroundTab)) {
    window1_infobar->RemoveSelf();
  }

  chrome::AddTabAt(browser2, GURL("about:blank"), -1, true);
  ASSERT_EQ(1u, InfoBarCountIn(browser2));
  EXPECT_TRUE(results.empty());

  CloseBrowserSynchronously(browser());
  EXPECT_TRUE(results.empty());

  CloseBrowserSynchronously(browser2);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalInlineLinkRoundTripTabSwitchKeepsInfoBarShowing) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"settings", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([&](content::WebContents*, size_t,
                                             ui::mojom::WindowOpenDisposition) {
                chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
                browser()->tab_strip_model()->ActivateTabAt(0);
                return false;
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
              }))
          .SetScope(InfoBarScope::kGlobal)
          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tab0_manager->infobars().size());
  infobars::InfoBar* tab0_infobar = tab0_manager->infobars()[0];
  auto* tab0_delegate = tab0_infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(tab0_delegate);

  if (tab0_delegate->InlineSubstitutionLinkClicked(
          0u, ui::mojom::WindowOpenDisposition::kCurrentTab)) {
    tab0_infobar->RemoveSelf();
  }

  EXPECT_EQ(0, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(1u, tab0_manager->infobars().size());
  EXPECT_EQ(1u, InfoBarCountIn(browser()));
  EXPECT_TRUE(results.empty());

  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);
}

IN_PROC_BROWSER_TEST_F(
    BrowserInfoBarManagerBrowserTest,
    GlobalInlineLinkClosingReportsOnceWhenResultCallbackSwitchesTabs) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(
      InfoBarSpec::Builder(identifier)
          .SetMessageTextTemplate(u"Open $1")
          .SetSubstitutionsCallback(
              base::BindLambdaForTesting([](content::WebContents*) {
                std::vector<MessageSubstitution> substitutions;
                substitutions.emplace_back(u"settings", /*is_link=*/true,
                                           /*accessible_name=*/std::nullopt);
                return substitutions;
              }))
          .SetInlineLinkCallback(
              base::BindLambdaForTesting([&](content::WebContents*, size_t,
                                             ui::mojom::WindowOpenDisposition) {
                chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
                return true;
              }))
          .SetResultCallback(base::BindLambdaForTesting(
              [&](content::WebContents*, InfoBarResult result) {
                results.push_back(result);
                if (results.size() == 1u) {
                  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
                }
              }))
          .SetScope(InfoBarScope::kGlobal)
          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  auto* tab0_manager = ContentInfoBarManager::FromWebContents(
      browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_EQ(1u, tab0_manager->infobars().size());
  infobars::InfoBar* tab0_infobar = tab0_manager->infobars()[0];
  auto* tab0_delegate = tab0_infobar->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(tab0_delegate);

  if (tab0_delegate->InlineSubstitutionLinkClicked(
          0u, ui::mojom::WindowOpenDisposition::kNewForegroundTab)) {
    tab0_infobar->RemoveSelf();
  }
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kLinkClicked, results[0]);

  EXPECT_EQ(0u, tab0_manager->infobars().size());
  EXPECT_EQ(0u, InfoBarCountIn(browser()));
  browser()->tab_strip_model()->CloseAllTabs();
  EXPECT_EQ(1u, results.size());
}

IN_PROC_BROWSER_TEST_F(
    BrowserInfoBarManagerBrowserTest,
    GlobalNonClosingAcceptNotOverwrittenByOtherWindowLinkClick) {
  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  std::vector<InfoBarResult> results;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Test Message")
                          .SetLinkText(u"Learn more")
                          .SetLinkNavigationUrl(GURL("about:blank"))
                          .SetScope(InfoBarScope::kGlobal)
                          .SetCloseOnAccept(false)
                          .AddOkButton(u"OK", base::BindLambdaForTesting(
                                                  [](content::WebContents*) {}))
                          .SetResultCallback(base::BindLambdaForTesting(
                              [&](content::WebContents*, InfoBarResult result) {
                                results.push_back(result);
                              }))
                          .Build());

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());

  infobars::InfoBar* window1_infobar =
      ContentInfoBarManager::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents())
          ->infobars()[0];
  EXPECT_FALSE(window1_infobar->delegate()->LinkClicked(
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab));

  infobars::InfoBar* window2_infobar =
      ContentInfoBarManager::FromWebContents(
          browser2->GetTabStripModel()->GetActiveWebContents())
          ->infobars()[0];
  EXPECT_FALSE(
      window2_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);

  EXPECT_FALSE(
      window1_infobar->delegate()->AsConfirmInfoBarDelegate()->Accept());
  EXPECT_EQ(1u, results.size());
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);

  CloseBrowserSynchronously(browser());
  CloseBrowserSynchronously(browser2);
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(InfoBarResult::kAccepted, results[0]);
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       PromotionalSpecsRespectPromotionsEnabledPref) {
  // Use identifiers the production registry never registers.
  const auto promo_tab_id = InfoBarDelegate::TEST_INFOBAR;
  const auto promo_global_id =
      InfoBarDelegate::POPUP_BLOCKED_INFOBAR_DELEGATE_MOBILE;
  const auto non_promo_id =
      InfoBarDelegate::SAVE_PASSWORD_INFOBAR_DELEGATE_MOBILE;

  manager()->Register(InfoBarSpec::Builder(promo_tab_id)
                          .SetMessageText(u"Promo Tab")
                          .SetScope(InfoBarScope::kTab)
                          .SetIsPromotional(true)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(promo_global_id)
                          .SetMessageText(u"Promo Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetIsPromotional(true)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(non_promo_id)
                          .SetMessageText(u"Non-Promo")
                          .SetScope(InfoBarScope::kTab)
                          .Build());

  tabs::TabInterface* tab = browser()->tab_strip_model()->GetActiveTab();
  auto* infobar_manager =
      ContentInfoBarManager::FromWebContents(tab->GetContents());

  g_browser_process->local_state()->SetBoolean(prefs::kPromotionsEnabled,
                                               false);

  EXPECT_FALSE(manager()->Show(tab, promo_tab_id));
  EXPECT_FALSE(manager()->ShowGlobally(promo_global_id));
  EXPECT_EQ(0u, infobar_manager->infobars().size());

  infobars::InfoBar* non_promo = manager()->Show(tab, non_promo_id);
  ASSERT_TRUE(non_promo);
  EXPECT_EQ(1u, infobar_manager->infobars().size());
  EXPECT_FALSE(manager()->Replace(non_promo, promo_tab_id));
  EXPECT_EQ(1u, infobar_manager->infobars().size());

  g_browser_process->local_state()->SetBoolean(prefs::kPromotionsEnabled, true);

  EXPECT_TRUE(manager()->Replace(non_promo, promo_tab_id));
  EXPECT_TRUE(manager()->ShowGlobally(promo_global_id));
  EXPECT_EQ(2u, infobar_manager->infobars().size());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       GlobalInfoBarDoesNotAnimateOrReflowAcrossTabSwitches) {
  const auto render_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  const auto identifier = InfoBarDelegate::TEST_INFOBAR;
  manager()->Register(InfoBarSpec::Builder(identifier)
                          .SetMessageText(u"Global Message")
                          .SetScope(InfoBarScope::kGlobal)
                          .SetExpireOnNavigation(false)
                          .Build());

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  ASSERT_EQ(0, browser()->GetTabStripModel()->active_index());

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_NE(nullptr, browser_view);
  InfoBarContainerView* infobar_container = browser_view->infobar_container();
  ContentsWebView* contents_view =
      browser_view->contents_web_view_for_testing();
  ASSERT_NE(nullptr, infobar_container);
  ASSERT_NE(nullptr, contents_view);

  const int contents_height_without_infobar = contents_view->bounds().height();

  ASSERT_TRUE(manager()->ShowGlobally(identifier));
  infobars::InfoBar* initial_infobar =
      ContentInfoBarManager::FromWebContents(
          browser()->GetTabStripModel()->GetActiveWebContents())
          ->infobars()[0];
  EXPECT_TRUE(initial_infobar->animation_for_testing()->is_animating());

  initial_infobar->animation_for_testing()->End();
  ASSERT_FALSE(initial_infobar->animation_for_testing()->is_animating());

  const int steady_infobar_height = initial_infobar->target_height();
  ASSERT_GT(steady_infobar_height, 0);
  ASSERT_TRUE(infobar_container->GetVisible());
  ASSERT_EQ(steady_infobar_height, infobar_container->bounds().height());

  const int steady_contents_height = contents_view->bounds().height();
  EXPECT_LT(steady_contents_height, contents_height_without_infobar);

  ViewBoundsAndVisibilityObserver container_observer(infobar_container);
  ViewBoundsAndVisibilityObserver contents_observer(contents_view);

  auto verify_tab_switch_stability = [&]() {
    EXPECT_FALSE(container_observer.became_hidden());
    EXPECT_THAT(container_observer.bounds_heights(),
                testing::Each(steady_infobar_height));
    EXPECT_THAT(container_observer.preferred_heights(),
                testing::Each(steady_infobar_height));
    EXPECT_TRUE(infobar_container->GetVisible());
    EXPECT_EQ(steady_infobar_height, infobar_container->bounds().height());

    auto* active_manager = ContentInfoBarManager::FromWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ASSERT_EQ(1u, active_manager->infobars().size());
    infobars::InfoBar* active_infobar = active_manager->infobars()[0];
    EXPECT_FALSE(active_infobar->animation_for_testing()->is_animating());
    EXPECT_EQ(steady_infobar_height, active_infobar->computed_height());

    EXPECT_THAT(contents_observer.bounds_heights(),
                testing::Each(steady_contents_height));
    EXPECT_EQ(steady_contents_height, contents_view->bounds().height());

    container_observer.Reset();
    contents_observer.Reset();
  };

  browser()->GetTabStripModel()->ActivateTabAt(1);
  verify_tab_switch_stability();

  browser()->GetTabStripModel()->ActivateTabAt(0);
  verify_tab_switch_stability();

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->active_index());
  verify_tab_switch_stability();

  browser()->GetTabStripModel()->CloseWebContentsAt(2,
                                                    TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(0, browser()->GetTabStripModel()->active_index());
  auto* active_manager = ContentInfoBarManager::FromWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ASSERT_EQ(1u, active_manager->infobars().size());
  EXPECT_FALSE(
      active_manager->infobars()[0]->animation_for_testing()->is_animating());
  EXPECT_EQ(steady_infobar_height,
            active_manager->infobars()[0]->computed_height());
  EXPECT_EQ(steady_infobar_height, infobar_container->bounds().height());
  EXPECT_EQ(steady_contents_height, contents_view->bounds().height());
}

IN_PROC_BROWSER_TEST_F(BrowserInfoBarManagerBrowserTest,
                       MultipleGlobalInfoBarsPreserveShowOrderAcrossTabSwitch) {
  constexpr auto lower_id = InfoBarDelegate::TEST_INFOBAR;
  constexpr auto higher_id =
      InfoBarDelegate::POPUP_BLOCKED_INFOBAR_DELEGATE_MOBILE;
  static_assert(higher_id > lower_id);

  manager()->Register(InfoBarSpec::Builder(higher_id)
                          .SetMessageText(u"First Shown Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());
  manager()->Register(InfoBarSpec::Builder(lower_id)
                          .SetMessageText(u"Second Shown Global")
                          .SetScope(InfoBarScope::kGlobal)
                          .Build());

  chrome::AddTabAt(browser(), GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_EQ(0, browser()->GetTabStripModel()->active_index());

  // Higher ID shown first occupies the single visible kDefault slot.
  ASSERT_TRUE(manager()->ShowGlobally(higher_id));
  ASSERT_TRUE(manager()->ShowGlobally(lower_id));

  auto expect_visible_first = [](BrowserWindowInterface* target_browser,
                                 InfoBarDelegate::InfoBarIdentifier expected) {
    auto* active_manager = ContentInfoBarManager::FromWebContents(
        target_browser->GetTabStripModel()->GetActiveWebContents());
    ASSERT_EQ(2u, active_manager->infobars().size());
    EXPECT_EQ(expected, active_manager->infobars()[0]->GetIdentifier());

    InfoBarContainerView* container =
        BrowserView::GetBrowserViewForBrowser(target_browser)
            ->infobar_container();
    // Children are visible InfoBarViews followed by the trailing shadow view.
    ASSERT_EQ(2u, container->children().size());
    EXPECT_EQ(expected, static_cast<InfoBarView*>(container->children().front())
                            ->GetIdentifier());
  };

  expect_visible_first(browser(), higher_id);

  browser()->GetTabStripModel()->ActivateTabAt(1);
  expect_visible_first(browser(), higher_id);

  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  expect_visible_first(browser2, higher_id);
}

}  // namespace infobars
