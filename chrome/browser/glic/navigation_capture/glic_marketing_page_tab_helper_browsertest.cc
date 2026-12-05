// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/navigation_capture/glic_marketing_page_tab_helper.h"

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"

namespace glic {

class GlicMarketingPageTabHelperBrowserTest : public GlicBrowserTest {
 public:
  GlicMarketingPageTabHelperBrowserTest() {
    marketing_server_.AddDefaultHandlers(GetChromeTestDataDir());
  }
  void SetUp() override {
    ASSERT_TRUE(marketing_server_.InitializeAndListen());
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicMarketingAutoOpen,
        {{features::kGlicMarketingAutoOpenAllowlistedUrlsParam,
          marketing_server_.GetURL("/title1.html").spec()}});
    InitAdditionalFeatures();
    GlicBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    marketing_server_.StartAcceptingConnections();
    GlicBrowserTest::SetUpOnMainThread();
  }

 protected:
  net::test_server::EmbeddedTestServer marketing_server_;

  virtual void InitAdditionalFeatures() {}

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicMarketingPageTabHelperBrowserTest,
                       HandlesNavigation) {
  GURL allowed_url = marketing_server_.GetURL("/title1.html?utm_source=test");

  EXPECT_TRUE(CreateAndActivateTab(allowed_url));

  // Wait for the instance to be bound/invoked.
  GlicInstanceImpl* instance = GetInstanceImpl();
  EXPECT_TRUE(instance);
  EXPECT_TRUE(WaitForGlicClient(instance).has_value());

  // Checking that Glic UI became visible!
  EXPECT_TRUE(WaitForWebUiState(mojom::WebUiState::kReady).has_value());
}

IN_PROC_BROWSER_TEST_F(GlicMarketingPageTabHelperBrowserTest,
                       DoesNotHandleNavigationForNonMatchingUrls) {
  GURL not_allowed_url = marketing_server_.GetURL("/title2.html");
  PrefService* prefs = GetProfile()->GetPrefs();
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));

  EXPECT_TRUE(CreateAndActivateTab(not_allowed_url));

  EXPECT_FALSE(GetInstanceImpl());

  // Ensure pref was not incremented
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));
}

IN_PROC_BROWSER_TEST_F(GlicMarketingPageTabHelperBrowserTest,
                       EnforcesMaxCountLimits) {
  GURL allowed_url = marketing_server_.GetURL("/title1.html?utm_source=test");
  PrefService* prefs = GetProfile()->GetPrefs();
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));

  // Navigate once to trigger it
  EXPECT_TRUE(CreateAndActivateTab(allowed_url));

  // Wait for the instance to be bound/invoked.
  GlicInstanceImpl* instance = GetInstanceImpl();
  EXPECT_TRUE(instance);
  EXPECT_TRUE(WaitForGlicClient(instance).has_value());
  EXPECT_TRUE(WaitForWebUiState(mojom::WebUiState::kReady).has_value());

  // Check pref was updated
  EXPECT_EQ(1, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));

  // Close the Glic UI to prepare for next run, preventing the 1s blank-instance
  // cleanup timer from deleting `instance` if opening the next tab is slow.
  CloseAllEmbeddersAndPreventDeletion(instance);

  // Navigate again. By default max_impressions=1, so it should not trigger
  // again.
  EXPECT_TRUE(CreateAndActivateTab(allowed_url));

  // Pref count should remain at 1
  EXPECT_EQ(1, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));

  // The helper should not invoke the client a second time.
  EXPECT_EQ(instance, GetInstanceImpl());
}

class GlicMarketingPageTabHelperGeminiEnterpriseBrowserTest
    : public GlicMarketingPageTabHelperBrowserTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

// Gemini Enterprise doesn't support auto-opening Glic on marketing pages, even
// when `kGlicMarketingAutoOpen` is enabled and the URL is allowlisted.
IN_PROC_BROWSER_TEST_F(GlicMarketingPageTabHelperGeminiEnterpriseBrowserTest,
                       DoesNotHandleNavigation) {
  GURL allowed_url = marketing_server_.GetURL("/title1.html?utm_source=test");
  PrefService* prefs = GetProfile()->GetPrefs();

  EXPECT_TRUE(CreateAndActivateTab(allowed_url));

  EXPECT_FALSE(GetInstanceImpl());
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));
}

IN_PROC_BROWSER_TEST_F(GlicMarketingPageTabHelperBrowserTest,
                       DoesNotHandleNavigationWhenTabAlreadyHasInstance) {
  tabs::TabInterface* tab =
      CreateAndActivateTab(marketing_server_.GetURL("/title2.html"));
  ASSERT_TRUE(tab);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * initial_instance,
                       OpenGlicForActiveTab());

  PrefService* prefs = GetProfile()->GetPrefs();
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));

  GURL allowed_url = marketing_server_.GetURL("/title1.html?source=zss");
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), allowed_url));

  EXPECT_EQ(initial_instance, GetInstanceImpl());
  EXPECT_EQ(0, prefs->GetInteger(prefs::kGlicMarketingAutoOpenCount));
}

class GlicMarketingPageTabHelperDisableDaisyChainingBrowserTest
    : public GlicMarketingPageTabHelperBrowserTest {
 public:
  GlicMarketingPageTabHelperDisableDaisyChainingBrowserTest() = default;

 protected:
  void InitAdditionalFeatures() override {
    daisy_chain_feature_list_.InitWithFeatures(
        {features::kGlicDaisyChainNewTabs,
         features::kGlicDisableDaisyChainingFromPromotionPage},
        {});
  }

  void VerifyDaisyChainingSuppressedUntil(
      base::OnceCallback<void(GlicInstanceImpl*)> unlock_action) {
    GURL allowed_url = marketing_server_.GetURL("/title1.html?utm_source=test");
    tabs::TabInterface* promo_tab = CreateAndActivateTab(allowed_url);
    ASSERT_TRUE(promo_tab);

    GlicInstanceImpl* instance = GetInstanceImpl();
    ASSERT_TRUE(instance);
    ASSERT_OK(WaitForGlicClient(instance));
    ASSERT_OK(WaitForWebUiState(mojom::WebUiState::kReady));

    // Auto-opened panel must not follow to a new tab or link click before
    // `unlock_action`.
    tabs::TabInterface* suppressed_new_tab =
        CreateUserInitiatedTab(GURL("about:blank"));
    EXPECT_EQ(nullptr, GetInstanceForTab(suppressed_new_tab));

    GetTabListInterface()->ActivateTab(promo_tab->GetHandle());
    {
      GlicTestTabAddedWaiter waiter(GetProfile());
      SimulateLinkClick(promo_tab, /*ctrl_key=*/true, /*shift_key=*/false);
      tabs::TabInterface* suppressed_link_tab = waiter.Wait();
      EXPECT_EQ(nullptr, GetInstanceForTab(suppressed_link_tab));
    }

    // Performing `unlock_action` re-enables daisy chaining on subsequent tabs.
    GetTabListInterface()->ActivateTab(promo_tab->GetHandle());
    std::move(unlock_action).Run(instance);

    tabs::TabInterface* unlocked_new_tab =
        CreateUserInitiatedTab(GURL("about:blank"));
    EXPECT_NE(nullptr, GetInstanceForTab(unlocked_new_tab));
    EXPECT_OK(WaitForGlicOpen(unlocked_new_tab));

    GetTabListInterface()->ActivateTab(promo_tab->GetHandle());
    {
      GlicTestTabAddedWaiter waiter(GetProfile());
      SimulateLinkClick(promo_tab, /*ctrl_key=*/true, /*shift_key=*/false);
      tabs::TabInterface* unlocked_link_tab = waiter.Wait();
      EXPECT_EQ(instance, GetInstanceForTab(unlocked_link_tab));
    }
  }

 private:
  base::test::ScopedFeatureList daisy_chain_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicMarketingPageTabHelperDisableDaisyChainingBrowserTest,
    DoesNotDaisyChainUntilPromptSubmitted) {
  VerifyDaisyChainingSuppressedUntil(
      base::BindLambdaForTesting([this](GlicInstanceImpl* instance) {
        SimulateUserInputSubmitted(instance);
      }));
}

IN_PROC_BROWSER_TEST_F(
    GlicMarketingPageTabHelperDisableDaisyChainingBrowserTest,
    DoesNotDaisyChainUntilGuestUserInteraction) {
  VerifyDaisyChainingSuppressedUntil(
      base::BindLambdaForTesting([this](GlicInstanceImpl* instance) {
        SimulateGuestUserInteraction(instance);
      }));
}

}  // namespace glic
