// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/waap/waap_utils.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/task_manager/providers/web_contents/web_contents_tag.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/test_support/test_harness_helper.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#else
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider_key.h"
#include "ui/views/test/test_layout_provider.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace waap {
namespace {

#if BUILDFLAG(IS_ANDROID)
constexpr const char* kInitialWebUIHost = chrome::kChromeUITabStripNtbHost;
#else
constexpr const char* kInitialWebUIHost = chrome::kChromeUIWebUIToolbarHost;
#endif

const base::Feature& GetInitialWebUIPlatformFeature() {
#if BUILDFLAG(IS_ANDROID)
  return chrome::android::kAndroidNewTabButtonTabstripWebUI;
#else
  return features::kWebUIReloadButton;
#endif
}

void InitInitialWebUIFeatures(base::test::ScopedFeatureList& feature_list,
                              bool enabled) {
  const base::Feature& platform_feature = GetInitialWebUIPlatformFeature();
  if (enabled) {
    feature_list.InitWithFeatures({features::kInitialWebUI, platform_feature},
                                  {});
  } else {
    feature_list.InitWithFeatures({},
                                  {features::kInitialWebUI, platform_feature});
  }
}

using IsForInitialWebUITest = ChromeRenderViewHostTestHarness;

TEST_F(IsForInitialWebUITest, FeaturesDisabled) {
  base::test::ScopedFeatureList feature_list;
  InitInitialWebUIFeatures(feature_list, /*enabled=*/false);

  const GURL url(std::string(content::kChromeUIScheme) + "://" +
                 kInitialWebUIHost);
  EXPECT_FALSE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_FALSE(IsForInitialWebUI(profile(), *principal));
}

TEST_F(IsForInitialWebUITest, FeaturesEnabled) {
  base::test::ScopedFeatureList feature_list;
  InitInitialWebUIFeatures(feature_list, /*enabled=*/true);

  const GURL url(std::string(content::kChromeUIScheme) + "://" +
                 kInitialWebUIHost);
  EXPECT_TRUE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_TRUE(IsForInitialWebUI(profile(), *principal));
}

TEST_F(IsForInitialWebUITest, OnlyInitialWebUIEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kInitialWebUI},
                                {GetInitialWebUIPlatformFeature()});

  const GURL url(std::string(content::kChromeUIScheme) + "://" +
                 kInitialWebUIHost);
  EXPECT_FALSE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_FALSE(IsForInitialWebUI(profile(), *principal));
}

TEST_F(IsForInitialWebUITest, OnlyPlatformFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({GetInitialWebUIPlatformFeature()},
                                {features::kInitialWebUI});

  const GURL url(std::string(content::kChromeUIScheme) + "://" +
                 kInitialWebUIHost);
  EXPECT_FALSE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_FALSE(IsForInitialWebUI(profile(), *principal));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(IsForInitialWebUITest, AlignsWithIsWebUIToolbarEnabled) {
  const GURL url(std::string(content::kChromeUIScheme) + "://" +
                 kInitialWebUIHost);
  auto expect_is_initial_webui = [&](bool expected) {
    EXPECT_EQ(expected, IsForInitialWebUI(profile(), url));
    std::unique_ptr<content::SecurityPrincipal> principal =
        content::SecurityPrincipal::CreateForTesting(profile(), url);
    EXPECT_EQ(expected, IsForInitialWebUI(profile(), *principal));
  };

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIToolbar},
        {features::kWebUIReloadButton});
    expect_is_initial_webui(true);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUIHomeButton},
        {features::kWebUIToolbar, features::kWebUIReloadButton});
    expect_is_initial_webui(true);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kWebUIToolbar},
        {features::kInitialWebUI, features::kWebUIReloadButton});
    expect_is_initial_webui(false);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(IsForInitialWebUITest, NonChromeScheme) {
  base::test::ScopedFeatureList feature_list;
  InitInitialWebUIFeatures(feature_list, /*enabled=*/true);

  const GURL url(std::string("https") + "://" + kInitialWebUIHost);
  EXPECT_FALSE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_FALSE(IsForInitialWebUI(profile(), *principal));
}

TEST_F(IsForInitialWebUITest, NonInitialWebUIHost) {
  base::test::ScopedFeatureList feature_list;
  InitInitialWebUIFeatures(feature_list, /*enabled=*/true);

  const GURL url(std::string(content::kChromeUIScheme) + "://" + "wrong-host");
  EXPECT_FALSE(IsForInitialWebUI(profile(), url));
  std::unique_ptr<content::SecurityPrincipal> principal =
      content::SecurityPrincipal::CreateForTesting(profile(), url);
  EXPECT_FALSE(IsForInitialWebUI(profile(), *principal));
}

TEST_F(IsForInitialWebUITest, QueriesRegisteredWebUIConfig) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kInitialWebUI);

  class TestWebUIConfig
      : public content::DefaultWebUIConfig<content::WebUIController> {
   public:
    TestWebUIConfig(std::string_view scheme,
                    std::string_view host,
                    bool enabled = true)
        : DefaultWebUIConfig(scheme, host), enabled_(enabled) {}

    bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
      return enabled_;
    }

   private:
    const bool enabled_;
  };

  class TestInitialWebUIConfig : public TestWebUIConfig {
   public:
    using TestWebUIConfig::TestWebUIConfig;

    bool SupportsInProcessResourceLoadingV2() const override { return true; }
    bool IsInitialWebUI() const override { return true; }
  };

  content::ScopedWebUIConfigRegistration chrome_registration(
      std::make_unique<TestInitialWebUIConfig>(content::kChromeUIScheme,
                                               "foo"));
  content::ScopedWebUIConfigRegistration default_registration(
      std::make_unique<TestWebUIConfig>(content::kChromeUIScheme,
                                        "default-webui"));
  content::ScopedWebUIConfigRegistration disabled_registration(
      std::make_unique<TestInitialWebUIConfig>(content::kChromeUIScheme,
                                               "disabled-initial",
                                               /*enabled=*/false));
  content::ScopedWebUIConfigRegistration untrusted_registration(
      std::make_unique<TestInitialWebUIConfig>(
          content::kChromeUIUntrustedScheme, "bar"));

  EXPECT_TRUE(IsForInitialWebUI(profile(), GURL("chrome://foo/")));
  EXPECT_TRUE(
      IsForInitialWebUI(profile(), GURL("chrome://foo/path.html?query")));
  std::unique_ptr<content::SecurityPrincipal> foo_principal =
      content::SecurityPrincipal::CreateForTesting(profile(),
                                                   GURL("chrome://foo/"));
  EXPECT_TRUE(IsForInitialWebUI(profile(), *foo_principal));

  // WebUIConfig is not an initial WebUI by default.
  EXPECT_FALSE(IsForInitialWebUI(profile(), GURL("chrome://default-webui/")));

  // Disabled configs return false even if `IsInitialWebUI()` returns true.
  EXPECT_FALSE(
      IsForInitialWebUI(profile(), GURL("chrome://disabled-initial/")));

  // Only trusted `chrome://` WebUIs can be initial WebUIs.
  EXPECT_FALSE(IsForInitialWebUI(profile(), GURL("chrome-untrusted://bar/")));
  std::unique_ptr<content::SecurityPrincipal> bar_principal =
      content::SecurityPrincipal::CreateForTesting(
          profile(), GURL("chrome-untrusted://bar/"));
  EXPECT_FALSE(IsForInitialWebUI(profile(), *bar_principal));

  // Disabling `kInitialWebUI` acts as a kill switch even when a config's
  // `IsInitialWebUI()` returns true.
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(features::kInitialWebUI);
  EXPECT_FALSE(IsForInitialWebUI(profile(), GURL("chrome://foo/")));
}

class PrewarmHelperTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    pm_harness_.SetUp();
    ChromeRenderViewHostTestHarness::SetUp();
  }

  void TearDown() override {
    DeleteContents();
    pm_harness_.TearDown();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 private:
  performance_manager::PerformanceManagerTestHarnessHelper pm_harness_;
};

TEST_F(PrewarmHelperTest, ConfigureWebUIContents) {
  PrewarmHelper::ConfigureWebUIContents(web_contents(), profile(),
                                        IDS_TASK_MANAGER_WEBUI_TOOLBAR);
  NavigateAndCommit(GURL(url::kAboutBlankURL));

  EXPECT_NE(nullptr, PrefsTabHelper::FromWebContents(web_contents()));
  EXPECT_NE(nullptr,
            task_manager::WebContentsTag::FromWebContents(web_contents()));
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(SK_ColorTRANSPARENT,
            web_contents()->GetRenderWidgetHostView()->GetBackgroundColor());
#endif  // !BUILDFLAG(IS_ANDROID)

  base::WeakPtr<performance_manager::PageNode> page_node =
      performance_manager::PerformanceManager::GetPrimaryPageNodeForWebContents(
          web_contents());
  ASSERT_TRUE(page_node);
  EXPECT_EQ(performance_manager::PageType::kNonTabWebUI, page_node->GetType());
}

// With the shared renderer, the initial WebUI is created in
// TopChromeWebUIProfile and bound to the profile of its window.
TEST_F(PrewarmHelperTest, PrewarmWebUiContentsUsesTopChromeWebUIProfile) {
  base::test::ScopedFeatureList feature_list{
      features::kTopChromeWebUISharedRenderer};
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_profile;

  std::unique_ptr<content::WebContents> contents =
      PrewarmHelper::PrewarmWebUiContents(
          profile(),
          GURL(base::StrCat({content::kChromeUIScheme,
                             url::kStandardSchemeSeparator, kInitialWebUIHost,
                             "/"})),
          IDS_TASK_MANAGER_WEBUI_TOOLBAR, /*pre_navigate=*/false);

  EXPECT_EQ(webui::GetTopChromeWebUIProfile(), contents->GetBrowserContext());
  EXPECT_EQ(profile(), webui::GetUserProfile(contents.get()));
  EXPECT_TRUE(PrefsTabHelper::FromWebContents(contents.get()));
}

// Tests that a navigation to the initial WebUI URL is an initial WebUI
// navigation only in a WebContents that `CreateWebUIContents()` created for
// that URL.
TEST_F(PrewarmHelperTest, CreateWebUIContentsForInitialWebUI) {
#if !BUILDFLAG(IS_ANDROID)
  // The WebUI toolbar reads layout constants when its WebUI is created.
  views::test::TestLayoutProvider layout_provider;
#endif  // !BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list;
  InitInitialWebUIFeatures(feature_list, /*enabled=*/true);
  const GURL initial_webui_url(std::string(content::kChromeUIScheme) + "://" +
                               kInitialWebUIHost);
  {
    std::unique_ptr<content::WebContents> contents =
        PrewarmHelper::CreateWebUIContents(*profile(), initial_webui_url);
    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateBrowserInitiated(initial_webui_url,
                                                             contents.get());
    navigation->Start();
    EXPECT_TRUE(navigation->GetNavigationHandle()->IsInitialWebUINavigation());
  }
  {
    // A WebContents created for another Top Chrome WebUI.
    std::unique_ptr<content::WebContents> contents =
        PrewarmHelper::CreateWebUIContents(*profile(),
                                           GURL("chrome://other.top-chrome/"));
    std::unique_ptr<content::NavigationSimulator> navigation =
        content::NavigationSimulator::CreateBrowserInitiated(initial_webui_url,
                                                             contents.get());
    navigation->Start();
    EXPECT_FALSE(navigation->GetNavigationHandle()->IsInitialWebUINavigation());
  }
}

#if !BUILDFLAG(IS_ANDROID)
class ColorProviderChangeCounter : public content::WebContentsObserver {
 public:
  explicit ColorProviderChangeCounter(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void OnColorProviderChanged() override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

TEST_F(PrewarmHelperTest,
       BindUserProfileRecomputesWebPreferencesAndSkipsMatchingColorSource) {
  base::test::ScopedFeatureList feature_list{
      features::kTopChromeWebUISharedRenderer};
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_profile;
  profile()->GetPrefs()->SetBoolean(prefs::kWebKitDomPasteEnabled, true);

  // Seeded from `profile()`: binding `profile()` skips switching the color
  // provider source while still recomputing WebPreferences once, and runs the
  // seed callback before navigation.
  bool seed_called = false;
  std::unique_ptr<content::WebContents> matching =
      PrewarmHelper::PrewarmUnboundWebUIContents(
          *profile(), [&](content::WebContents& contents) {
            EXPECT_FALSE(webui::GetUserProfile(&contents));
            EXPECT_TRUE(contents.GetController().IsInitialNavigation());
            seed_called = true;
          });
  ASSERT_TRUE(matching);
  EXPECT_TRUE(seed_called);
  EXPECT_FALSE(matching->GetOrCreateWebPreferences().dom_paste_enabled);
  ColorProviderChangeCounter matching_counter(matching.get());
  EXPECT_FALSE(PrewarmHelper::BindUserProfile(*matching, *profile()));
  EXPECT_EQ(0, matching_counter.count());
  EXPECT_EQ(profile(), webui::GetUserProfile(matching.get()));
  EXPECT_TRUE(PrefsTabHelper::FromWebContents(matching.get()));
  EXPECT_TRUE(matching->GetOrCreateWebPreferences().dom_paste_enabled);

  // When the bound profile's color provider key differs from the seed,
  // `BindUserProfile` updates the color provider source and returns true.
  std::unique_ptr<content::WebContents> differing =
      PrewarmHelper::PrewarmUnboundWebUIContents(*profile(),
                                                 [](content::WebContents&) {});
  ASSERT_TRUE(differing);
  const ui::ColorProviderKey seeded_key =
      PrewarmHelper::GetColorProviderKey(profile());
  ThemeServiceFactory::GetForProfile(profile())->SetBrowserColorScheme(
      seeded_key.color_mode == ui::ColorProviderKey::ColorMode::kDark
          ? ThemeService::BrowserColorScheme::kLight
          : ThemeService::BrowserColorScheme::kDark);
  ColorProviderChangeCounter differing_counter(differing.get());
  EXPECT_TRUE(PrewarmHelper::BindUserProfile(*differing, *profile()));
  EXPECT_EQ(1, differing_counter.count());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace waap
