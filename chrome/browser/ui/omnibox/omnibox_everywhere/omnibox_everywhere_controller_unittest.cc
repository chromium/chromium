// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_controller.h"

#include <set>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/background/omnibox_everywhere/omnibox_everywhere_background_mode_manager.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/browser/status_icons/status_icon.h"
#include "chrome/browser/status_icons/status_tray.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_icon.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/mock_navigation_handle.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "base/base_paths_win.h"
#include "base/strings/strcat.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_shortcut_win.h"
#endif

namespace {

class TestWebUIContentsWrapper : public WebUIContentsWrapper {
 public:
  explicit TestWebUIContentsWrapper(Profile* profile)
      : WebUIContentsWrapper(GURL(""), profile, 0, true, true, true, "Test") {}
  ~TestWebUIContentsWrapper() override = default;

  void ReloadWebContents() override {}

  base::WeakPtr<WebUIContentsWrapper> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestWebUIContentsWrapper> weak_ptr_factory_{this};
};

class FakeGlobalAcceleratorListener : public ui::GlobalAcceleratorListener {
 public:
  FakeGlobalAcceleratorListener() = default;
  ~FakeGlobalAcceleratorListener() override = default;

  // ui::GlobalAcceleratorListener:
  void StartListening() override {}
  void StopListening() override {}
  bool StartListeningForAccelerator(
      const ui::Accelerator& accelerator) override {
    registered_accelerators_.insert(accelerator);
    return true;
  }
  void StopListeningForAccelerator(
      const ui::Accelerator& accelerator) override {
    registered_accelerators_.erase(accelerator);
  }

  bool IsRegistered(const ui::Accelerator& accelerator) const {
    return registered_accelerators_.find(accelerator) !=
           registered_accelerators_.end();
  }

 private:
  std::set<ui::Accelerator> registered_accelerators_;
};

#if BUILDFLAG(IS_WIN)
class FakeProfileManagerWithSearchUtil : public FakeProfileManager {
 public:
  explicit FakeProfileManagerWithSearchUtil(const base::FilePath& user_data_dir)
      : FakeProfileManager(user_data_dir) {}

  std::unique_ptr<TestingProfile> BuildTestingProfile(
      const base::FilePath& path,
      Delegate* delegate,
      Profile::CreateMode create_mode) override {
    TestingProfile::Builder builder;
    builder.SetPath(path);
    builder.SetDelegate(delegate);
    builder.SetCreateMode(create_mode);
    builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          auto service = TemplateURLServiceFactory::BuildInstanceFor(context);
          auto* turl_service = static_cast<TemplateURLService*>(service.get());
          TemplateURLData template_url_data;
          template_url_data.SetShortName(u"Google");
          template_url_data.SetKeyword(u"google.com");
          template_url_data.SetURL(
              "https://www.google.com/search?q={searchTerms}");
          auto template_url = std::make_unique<TemplateURL>(template_url_data);
          TemplateURL* default_turl =
              turl_service->Add(std::move(template_url));
          turl_service->SetUserSelectedDefaultSearchProvider(default_turl);
          return service;
        }));
    return builder.Build();
  }
};
#endif

class FakeQueryService : public OmniboxEverywhereService {
 public:
  using OmniboxEverywhereService::OmniboxEverywhereService;

  // OmniboxEverywhereService:
  void OpenUrl(const GURL& url,
               ui::mojom::WindowOpenDisposition disposition,
               ui::PageTransition transition,
               const std::string& extra_headers,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback) override {
    opened_in_new_window_ = false;
    captured_callback_ = std::move(navigation_handle_callback);
  }

  void OpenUrlInNewWindow(const GURL& url,
                          ui::PageTransition transition,
                          const std::string& extra_headers,
                          base::OnceCallback<void(content::NavigationHandle&)>
                              navigation_handle_callback) override {
    opened_in_new_window_ = true;
    captured_callback_ = std::move(navigation_handle_callback);
  }

  bool opened_in_new_window() const { return opened_in_new_window_; }

  void ResetNavigationCallback() { captured_callback_.Reset(); }

  void StartNavigation() {
    ASSERT_TRUE(captured_callback_);
    content::MockNavigationHandle handle;
    std::move(captured_callback_).Run(handle);
  }

 private:
  bool opened_in_new_window_ = false;
  base::OnceCallback<void(content::NavigationHandle&)> captured_callback_;
};

}  // namespace

class OmniboxEverywhereControllerTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    set_native_widget_type(NativeWidgetType::kDesktop);
#if BUILDFLAG(IS_WIN)
    ASSERT_TRUE(temp_start_menu_dir_.CreateUniqueTempDir());
    start_menu_override_.emplace(base::DIR_START_MENU,
                                 temp_start_menu_dir_.GetPath());
    taskbar_pins_override_.emplace(base::DIR_TASKBAR_PINS);
    implicit_app_shortcuts_override_.emplace(base::DIR_IMPLICIT_APP_SHORTCUTS);
#endif
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);
    TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
        omnibox_everywhere::prefs::kHotkeyEnabled, true);
    template_url_service_test_util_ =
        std::make_unique<TemplateURLServiceFactoryTestUtil>(profile_.get());
    template_url_service_test_util_->VerifyLoad();
    SetDefaultSearchProvider(true);
  }

  void TearDown() override {
    template_url_service_test_util_.reset();
    profile_.reset();
    if (TestingBrowserProcess::GetGlobal()->GetFeatures()) {
      TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    }
    ChromeViewsTestBase::TearDown();
  }

  void SetDefaultSearchProvider(bool is_google) {
    TemplateURLData template_url_data;
    if (is_google) {
      template_url_data.SetShortName(u"Google");
      template_url_data.SetKeyword(u"google.com");
      template_url_data.SetURL("https://www.google.com/search?q={searchTerms}");
    } else {
      template_url_data.SetShortName(u"Other");
      template_url_data.SetKeyword(u"other.com");
      template_url_data.SetURL("https://www.other.com/search?q={searchTerms}");
    }
    auto template_url = std::make_unique<TemplateURL>(template_url_data);
    auto* template_url_ptr =
        template_url_service_test_util_->model()->Add(std::move(template_url));
    template_url_service_test_util_->model()
        ->SetUserSelectedDefaultSearchProvider(template_url_ptr);
  }

 protected:
  base::test::ScopedFeatureList feature_list_{omnibox::kOmniboxEverywhere};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<TemplateURLServiceFactoryTestUtil>
      template_url_service_test_util_;
#if BUILDFLAG(IS_WIN)
  base::ScopedTempDir temp_start_menu_dir_;
  std::optional<base::ScopedPathOverride> start_menu_override_;
  std::optional<base::ScopedPathOverride> taskbar_pins_override_;
  std::optional<base::ScopedPathOverride> implicit_app_shortcuts_override_;
#endif
};

using OmniboxEverywhereGlobalFeaturesTest = ChromeViewsTestBase;

TEST_F(OmniboxEverywhereGlobalFeaturesTest,
       EnabledFeatureInstantiatesController) {
  base::test::ScopedFeatureList feature_list{omnibox::kOmniboxEverywhere};
  TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
      /*profile_manager=*/false);

  GlobalFeatures* features = TestingBrowserProcess::GetGlobal()->GetFeatures();
  ASSERT_TRUE(features);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  EXPECT_TRUE(features->omnibox_everywhere_controller());
#else
  EXPECT_FALSE(features->omnibox_everywhere_controller());
#endif

  TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
}

// Tests that invoking in ephemeral mode toggles between visible and hidden.
TEST_F(OmniboxEverywhereControllerTest, OnInvokeEphemeralModeToggling) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kNtpPromoCompleted));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest,
       OnInvokeNtpPromoShowsWidgetWithoutMarkingUsed) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kNtpPromoCompleted));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kNtpPromo,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kNtpPromoCompleted));

  // Invoking again from the NTP promo keeps the widget visible instead of
  // toggling it closed.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kNtpPromo,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
}

// Tests that invoking while Chrome's default screen picker is open cancels the
// screenshare flow, dismisses the picker, and restores the widget.
TEST_F(OmniboxEverywhereControllerTest,
       OnInvokeCancelsScreenshareCaptureFlowEphemeralMode) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  base::HistogramTester histogram_tester;
  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  ASSERT_TRUE(controller.IsVisible());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  // Opening the picker hides the widget for the duration of the capture flow.
  controller.ui_manager()->OnScreensharePickerOpened();
  ASSERT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(controller.IsVisible());

  // Invoking (e.g. via hotkey) while the default picker is up cancels
  // screenshare, records the metric, and restores the widget.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(controller.IsVisible());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 2);

  // Now that the widget is visible again, invoking again dismisses/hides it.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest,
       OnInvokeCancelsScreenshareCaptureFlowPersistentMode) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  base::HistogramTester histogram_tester;
  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  ASSERT_TRUE(controller.IsVisible());
  ASSERT_TRUE(controller.ui_manager()->IsActive());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  // Opening the picker hides the widget for the duration of the capture flow.
  controller.ui_manager()->OnScreensharePickerOpened();
  ASSERT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(controller.IsVisible());

  // Invoking via status tray icon cancels screenshare, records metric, and
  // restores the widget.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_TRUE(controller.ui_manager()->IsActive());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kStatusTrayIcon, 1);
}

TEST_F(OmniboxEverywhereControllerTest,
       OnInvokeCancelsChromeDefaultPickerAndSwitchesProfile) {
  TestingProfile profile2;
  TemplateURLServiceFactoryTestUtil util2(&profile2);
  util2.VerifyLoad();
  TemplateURLData data;
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  util2.model()->SetUserSelectedDefaultSearchProvider(
      util2.model()->Add(std::make_unique<TemplateURL>(data)));

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  ASSERT_TRUE(controller.IsVisible());
  EXPECT_EQ(profile_.get(), controller.target_profile());

  // Opening the picker hides the widget for the duration of the capture flow.
  controller.ui_manager()->OnScreensharePickerOpened();
  ASSERT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(controller.IsVisible());

  // Invoking with profile2 cancels the picker and switches to profile2.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      &profile2, GetContext());
  EXPECT_FALSE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_EQ(&profile2, controller.target_profile());
  EXPECT_EQ(&profile2, controller.ui_manager()->profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       OnInvokeIgnoredDuringRegionSelectOverlay) {
  using RegionCaptureSource =
      omnibox_everywhere::OmniboxEverywhereUIManager::RegionCaptureSource;

  base::HistogramTester histogram_tester;
  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  ASSERT_TRUE(controller.IsVisible());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  controller.ui_manager()->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());
  ASSERT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());

  // Invoking while region selection overlay is active must be ignored.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(future.IsReady());
  // No additional invocation metric recorded.
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  controller.ui_manager()->Shutdown();
  EXPECT_TRUE(future.IsReady());
}

// Tests that invoking in persistent mode toggles between floating active and
// normal demoted.
#if BUILDFLAG(IS_WIN)
#define MAYBE_OnInvokePersistentModeToggling OnInvokePersistentModeToggling
#else
#define MAYBE_OnInvokePersistentModeToggling \
  DISABLED_OnInvokePersistentModeToggling
#endif
TEST_F(OmniboxEverywhereControllerTest, MAYBE_OnInvokePersistentModeToggling) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());

  // Initial toggle: Shows widget and activates.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  views::Widget* widget = controller.ui_manager()->widget();
  ASSERT_TRUE(widget);
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(controller.ui_manager()->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Second toggle while active: Demotes widget and deactivates,
  // keeping IsVisible() == true.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_FALSE(controller.ui_manager()->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Third toggle while demoted/inactive: Re-activates widget.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(controller.ui_manager()->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);
}

// Tests that calling Hide() directly on the controller deactivates the widget
// while keeping it visible in persistent mode.
#if BUILDFLAG(IS_WIN)
#define MAYBE_HidePersistentMode HidePersistentMode
#else
#define MAYBE_HidePersistentMode DISABLED_HidePersistentMode
#endif
TEST_F(OmniboxEverywhereControllerTest, MAYBE_HidePersistentMode) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  views::Widget* widget = controller.ui_manager()->widget();
  ASSERT_TRUE(widget);
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(controller.ui_manager()->IsActive());

  controller.Hide();
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_FALSE(controller.ui_manager()->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);
}

// Tests that calling Hide() directly on the controller closes the widget
// in ephemeral mode.
TEST_F(OmniboxEverywhereControllerTest, HideEphemeralMode) {
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
  views::Widget* widget = controller.ui_manager()->widget();
  ASSERT_TRUE(widget);
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(controller.ui_manager()->IsActive());

  controller.Hide();
  EXPECT_FALSE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest, NonGoogleDseAllowsOnInvoke) {
  SetDefaultSearchProvider(false);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_EQ(profile_.get(), controller.target_profile());
  EXPECT_TRUE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest, IneligibleProfileBlocksOnInvoke) {
  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  TestingProfile::Builder ineligible_builder;
  ineligible_builder.AddTestingFactory(
      OmniboxEverywhereServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> ineligible_profile =
      ineligible_builder.Build();

  for (Profile* profile : {static_cast<Profile*>(nullptr), otr_profile,
                           static_cast<Profile*>(ineligible_profile.get())}) {
    controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                        profile, GetContext());
    EXPECT_FALSE(controller.IsVisible());
    EXPECT_EQ(nullptr, controller.target_profile());

    controller.OnInvoke(omnibox_everywhere::InvocationSource::kProfilePicker,
                        profile, GetContext());
    EXPECT_FALSE(controller.IsVisible());
    EXPECT_EQ(nullptr, controller.target_profile());
  }
}

TEST_F(OmniboxEverywhereControllerTest, NoHotkeyByDefaultOnStartup) {
  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);
  EXPECT_FALSE(fake_listener.IsRegistered(hotkey));
}

TEST_F(OmniboxEverywhereControllerTest, HotkeyPrefDisablesHotkey) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Alt+Space");

  // Initialize with pref enabled by default.
  EXPECT_TRUE(
      local_state->GetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled));

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);

  // Controller should register the hotkey on initialization if pref is enabled.
  EXPECT_TRUE(fake_listener.IsRegistered(hotkey));

  // Disabling the pref unregisters the hotkey.
  local_state->SetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled, false);
  EXPECT_FALSE(fake_listener.IsRegistered(hotkey));

  // Re-enabling the pref registers the hotkey.
  local_state->SetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled, true);
  EXPECT_TRUE(fake_listener.IsRegistered(hotkey));
}

TEST_F(OmniboxEverywhereControllerTest, ControllerInitWithDisabledHotkeyPref) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Alt+Space");
  local_state->SetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled, false);

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);

  // Controller should NOT register the hotkey on initialization if pref is
  // disabled.
  EXPECT_FALSE(fake_listener.IsRegistered(hotkey));
}

TEST_F(OmniboxEverywhereControllerTest,
       ResolvesOffTheRecordProfileToOriginalProfile) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);

  // SetTargetProfile with an off-the-record profile resolves to its original
  // profile.
  controller.SetTargetProfile(otr_profile);
  EXPECT_EQ(profile_.get(), controller.target_profile());

  // Activating an off-the-record browser window also resolves to its original
  // profile.
  MockBrowserWindowInterface otr_bwi;
  EXPECT_CALL(otr_bwi, GetProfile())
      .WillRepeatedly(testing::Return(otr_profile));

  controller.OnBrowserActivated(&otr_bwi);
  EXPECT_EQ(profile_.get(), controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest, TargetProfilePersistedToPref) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Setting target profile should update prefs::kLastTargetProfileDir.
  controller.SetTargetProfile(profile_.get());
  EXPECT_EQ(local_state->GetFilePath(
                omnibox_everywhere::prefs::kLastTargetProfileDir),
            profile_->GetPath());
}

TEST_F(OmniboxEverywhereControllerTest, RestoresTargetProfileOnStartup) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           profile_->GetPath());

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Simulating OnProfileAdded with matching profile path should restore it as
  // target_profile().
  controller.OnProfileAdded(profile_.get());
  EXPECT_EQ(profile_.get(), controller.target_profile());
  EXPECT_EQ(local_state->GetFilePath(
                omnibox_everywhere::prefs::kLastTargetProfileDir),
            profile_->GetPath());
}

TEST_F(OmniboxEverywhereControllerTest,
       RestoresMatchingPersistedProfileWhenMultipleProfilesAdded) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  TestingProfile profile1;

  // Persist profile_'s path as the target profile.
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           profile_->GetPath());

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Adding profile1 (non-matching) should NOT set it as target profile.
  controller.OnProfileAdded(&profile1);
  EXPECT_NE(&profile1, controller.target_profile());
  EXPECT_EQ(nullptr, controller.target_profile());

  // Adding profile_ (matching eligible profile) should restore it as target
  // profile.
  controller.OnProfileAdded(profile_.get());
  EXPECT_EQ(profile_.get(), controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       IgnoresOffTheRecordProfileOnProfileAdded) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);

  // OnProfileAdded ignores off-the-record profile.
  controller.OnProfileAdded(otr_profile);
  EXPECT_EQ(nullptr, controller.target_profile());
  EXPECT_TRUE(
      local_state->GetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir)
          .empty());

  // Normal regular profile is accepted when added.
  controller.OnProfileAdded(profile_.get());
  EXPECT_EQ(profile_.get(), controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       IneligibleProfileInSetTargetProfileIsNoOp) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Initially set an eligible target profile.
  controller.SetTargetProfile(profile_.get());
  EXPECT_EQ(profile_.get(), controller.target_profile());

  // Passing an ineligible profile (e.g. missing service) is a NO-OP.
  TestingProfile::Builder ineligible_builder;
  ineligible_builder.AddTestingFactory(
      OmniboxEverywhereServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> ineligible_profile =
      ineligible_builder.Build();
  controller.SetTargetProfile(ineligible_profile.get());
  EXPECT_EQ(profile_.get(), controller.target_profile());

  // Explicitly passing nullptr clears target profile to nullptr.
  controller.SetTargetProfile(nullptr);
  EXPECT_EQ(nullptr, controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       TargetProfileUpdatesOnBrowserActivation) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  TestingProfile profile2;
  TemplateURLServiceFactoryTestUtil util2(&profile2);
  util2.VerifyLoad();
  TemplateURLData data;
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  util2.model()->SetUserSelectedDefaultSearchProvider(
      util2.model()->Add(std::make_unique<TemplateURL>(data)));

  MockBrowserWindowInterface bwi1;
  EXPECT_CALL(bwi1, GetProfile())
      .WillRepeatedly(testing::Return(profile_.get()));

  MockBrowserWindowInterface bwi2;
  EXPECT_CALL(bwi2, GetProfile()).WillRepeatedly(testing::Return(&profile2));

  // Activating bwi1 sets target profile to profile_.
  controller.OnBrowserActivated(&bwi1);
  EXPECT_EQ(profile_.get(), controller.target_profile());

  // Activating bwi2 updates target profile to profile2.
  controller.OnBrowserActivated(&bwi2);
  EXPECT_EQ(&profile2, controller.target_profile());

  // Re-activating bwi1 updates target profile back to profile_.
  controller.OnBrowserActivated(&bwi1);
  EXPECT_EQ(profile_.get(), controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest, ControllerUpdatesCustomHotkey) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Alt+Space");

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator initial_hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);
  EXPECT_TRUE(fake_listener.IsRegistered(initial_hotkey));

  ui::Accelerator new_hotkey(ui::VKEY_SPACE,
                             ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN);
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Ctrl+Shift+Space");

  EXPECT_FALSE(fake_listener.IsRegistered(initial_hotkey));
  EXPECT_TRUE(fake_listener.IsRegistered(new_hotkey));
}
TEST_F(OmniboxEverywhereControllerTest,
       ControllerUpdatesCustomHotkeyWhileSuspended) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Alt+Space");

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator initial_hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);
  EXPECT_TRUE(fake_listener.IsRegistered(initial_hotkey));

  // Simulate WebUI <cr-shortcut-input> setting shortcut suspension during key
  // capture so key combinations aren't intercepted globally while typing.
  fake_listener.SetShortcutHandlingSuspended(true);
  EXPECT_FALSE(fake_listener.IsRegistered(initial_hotkey));

  ui::Accelerator new_hotkey(ui::VKEY_SPACE,
                             ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN);
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Ctrl+Shift+Space");

  // While suspended, the platform listener should not be actively listening for
  // any hotkeys so keyboard events are not intercepted.
  EXPECT_TRUE(fake_listener.IsShortcutHandlingSuspended());
  EXPECT_FALSE(fake_listener.IsRegistered(initial_hotkey));
  EXPECT_FALSE(fake_listener.IsRegistered(new_hotkey));

  // When key capture finishes and suspension ends, the new hotkey should be
  // actively registered with the platform listener and the old one should not.
  fake_listener.SetShortcutHandlingSuspended(false);
  EXPECT_FALSE(fake_listener.IsRegistered(initial_hotkey));
  EXPECT_TRUE(fake_listener.IsRegistered(new_hotkey));
}

TEST_F(OmniboxEverywhereControllerTest, ControllerLoadsCustomHotkeyOnStartup) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Ctrl+Shift+Space");

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator alt_space(ui::VKEY_SPACE, ui::EF_ALT_DOWN);
  ui::Accelerator custom_hotkey(ui::VKEY_SPACE,
                                ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN);

  EXPECT_FALSE(fake_listener.IsRegistered(alt_space));
  EXPECT_TRUE(fake_listener.IsRegistered(custom_hotkey));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_OnInvokeCommandLineShowsUI OnInvokeCommandLineShowsUI
#else
#define MAYBE_OnInvokeCommandLineShowsUI DISABLED_OnInvokeCommandLineShowsUI
#endif
TEST_F(OmniboxEverywhereControllerTest, MAYBE_OnInvokeCommandLineShowsUI) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kNtpPromoCompleted));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kCommandLine,
                      profile_.get(), GetContext());
  EXPECT_EQ(profile_.get(), controller.target_profile());
  EXPECT_TRUE(controller.IsVisible());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(
      omnibox_everywhere::prefs::kNtpPromoCompleted));

  // Repeated kCommandLine invocation should keep the widget open (not
  // toggle-closed).
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kCommandLine,
                      profile_.get(), GetContext());
  EXPECT_TRUE(controller.IsVisible());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_InvokeForStartupWithLoadedProfile \
  InvokeForStartupWithLoadedProfile
#else
#define MAYBE_InvokeForStartupWithLoadedProfile \
  DISABLED_InvokeForStartupWithLoadedProfile
#endif
TEST_F(OmniboxEverywhereControllerTest,
       MAYBE_InvokeForStartupWithLoadedProfile) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Launching from command line with an eligible profile succeeds and shows UI.
  EXPECT_TRUE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine, profile_.get(),
      GetContext()));
  EXPECT_EQ(profile_.get(), controller.target_profile());
  EXPECT_TRUE(controller.IsVisible());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_InvokeForStartupIneligibleFails InvokeForStartupIneligibleFails
#else
#define MAYBE_InvokeForStartupIneligibleFails \
  DISABLED_InvokeForStartupIneligibleFails
#endif
TEST_F(OmniboxEverywhereControllerTest, MAYBE_InvokeForStartupIneligibleFails) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Launching with null profile fails and does not show UI.
  EXPECT_FALSE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine, nullptr,
      GetContext()));
  EXPECT_FALSE(controller.IsVisible());

  // Launching with off-the-record profile fails.
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);
  EXPECT_FALSE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine, otr_profile,
      GetContext()));
  EXPECT_FALSE(controller.IsVisible());

  // Launching with a profile missing OmniboxEverywhereService fails.
  TestingProfile::Builder ineligible_builder;
  ineligible_builder.AddTestingFactory(
      OmniboxEverywhereServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> ineligible_profile =
      ineligible_builder.Build();
  EXPECT_FALSE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine,
      ineligible_profile.get(), GetContext()));
  EXPECT_FALSE(controller.IsVisible());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_InvokeForStartupIgnoresInvalidPersistedPath \
  InvokeForStartupIgnoresInvalidPersistedPath
#else
#define MAYBE_InvokeForStartupIgnoresInvalidPersistedPath \
  DISABLED_InvokeForStartupIgnoresInvalidPersistedPath
#endif
TEST_F(OmniboxEverywhereControllerTest,
       MAYBE_InvokeForStartupIgnoresInvalidPersistedPath) {
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  // Set an invalid persisted profile path that does not exist in storage.
  local_state->SetFilePath(
      omnibox_everywhere::prefs::kLastTargetProfileDir,
      base::FilePath(FILE_PATH_LITERAL("non_existent_profile_path")));

  // InvokeForStartup should ignore invalid persisted path and fallback to
  // the provided eligible fallback_profile.
  EXPECT_TRUE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine, profile_.get(),
      GetContext()));
  EXPECT_EQ(profile_.get(), controller.target_profile());
  EXPECT_TRUE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest, PinToTaskbar) {
  base::HistogramTester histogram_tester;
  omnibox_everywhere::OmniboxEverywhereController controller;
  base::test::TestFuture<bool> future;
  controller.OfferPinToTaskbar(future.GetCallback());
#if BUILDFLAG(IS_WIN)
  // The pin result depends on the OS, so only the Start Menu shortcut that
  // pinning requires and the attempt on the Omnibox Everywhere channel are
  // verified.
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(base::PathExists(temp_start_menu_dir_.GetPath().Append(
      base::StrCat({omnibox_everywhere::GetDisplayName(), L".lnk"}))));
  histogram_tester.ExpectTotalCount(
      "Windows.TaskbarPinResult.OmniboxEverywhere", 1);
#else
  EXPECT_FALSE(future.Get());
#endif
}

TEST_F(OmniboxEverywhereControllerTest,
       DisabledOmniboxEverywhereBlocksHotkeyRegistration) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetString(omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
                         "Alt+Space");

  FakeGlobalAcceleratorListener fake_listener;
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }),
      &fake_listener);

  ui::Accelerator hotkey(ui::VKEY_SPACE, ui::EF_ALT_DOWN);
  EXPECT_TRUE(fake_listener.IsRegistered(hotkey));

  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          false);
  EXPECT_FALSE(fake_listener.IsRegistered(hotkey));

  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          true);
  EXPECT_TRUE(fake_listener.IsRegistered(hotkey));
}

TEST_F(OmniboxEverywhereControllerTest,
       DisabledOmniboxEverywhereBlocksInvocation) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          false);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  EXPECT_FALSE(controller.InvokeForStartup(
      omnibox_everywhere::InvocationSource::kCommandLine, profile_.get(),
      GetContext()));
  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.IsVisible());

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kProfilePicker,
                      profile_.get());
  EXPECT_FALSE(controller.IsVisible());
}

TEST_F(OmniboxEverywhereControllerTest,
       DisablingOmniboxEverywhereClosesOpenWidget) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();

  for (bool ephemeral : {true, false}) {
    SCOPED_TRACE(testing::Message() << "ephemeral=" << ephemeral);
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, ephemeral);
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);

    omnibox_everywhere::OmniboxEverywhereController controller(
        base::BindRepeating(
            [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
              return std::make_unique<TestWebUIContentsWrapper>(profile);
            }));

    controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                        profile_.get(), GetContext());
    ASSERT_TRUE(controller.IsVisible());

    // Disabling destroys the widget and its WebContents.
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, false);
    EXPECT_FALSE(controller.IsEnabled());
    EXPECT_FALSE(controller.IsVisible());
    EXPECT_FALSE(controller.ui_manager()->widget());
    EXPECT_FALSE(controller.ui_manager()->web_contents());
    EXPECT_FALSE(controller.ui_manager()->profile());

    // Re-enabling updates IsEnabled() without spontaneously reopening the UI.
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);
    EXPECT_TRUE(controller.IsEnabled());
    EXPECT_FALSE(controller.IsVisible());

    // The next invocation creates a new widget.
    controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                        profile_.get(), GetContext());
    EXPECT_TRUE(controller.IsVisible());
    EXPECT_EQ(profile_.get(), controller.ui_manager()->profile());
  }
}

// Tests that a screen picker that closes after Omnibox Everywhere is disabled
// does not reopen the widget.
TEST_F(OmniboxEverywhereControllerTest,
       ScreensharePickerClosedAfterDisablingDoesNotReopenWidget) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  ASSERT_TRUE(controller.IsVisible());
  controller.ui_manager()->OnScreensharePickerOpened();
  ASSERT_TRUE(controller.ui_manager()->IsScreenshareCaptureInProgress());

  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          false);
  EXPECT_FALSE(controller.ui_manager()->IsScreenshareCaptureInProgress());

  controller.ui_manager()->OnScreensharePickerClosed();
  EXPECT_FALSE(controller.IsVisible());
  EXPECT_FALSE(controller.ui_manager()->widget());
}

// Tests that enforcing Omnibox Everywhere on by policy clears user-set `false`
// background mode and launch on startup prefs, both when the controller is
// created and when the policy changes, so the first invocation can turn them
// on.
TEST_F(OmniboxEverywhereControllerTest,
       EnforcedByPolicyClearsUserDisabledBackgroundPrefs) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  const PrefService::Preference* bg_mode_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode);
  const PrefService::Preference* launch_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup);
  ASSERT_TRUE(bg_mode_pref);
  ASSERT_TRUE(launch_pref);

  for (bool enforce_before_creation : {true, false}) {
    SCOPED_TRACE(testing::Message()
                 << "enforce_before_creation=" << enforce_before_creation);
    // Turning Search from desktop off in chrome://settings writes `false` to
    // all three prefs.
    local_state->RemoveManagedPref(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, false);
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, false);
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup, false);

    if (enforce_before_creation) {
      local_state->SetManagedPref(
          omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
          base::Value(true));
    }
    omnibox_everywhere::OmniboxEverywhereController controller(
        base::BindRepeating(
            [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
              return std::make_unique<TestWebUIContentsWrapper>(profile);
            }));
    if (!enforce_before_creation) {
      EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
      EXPECT_FALSE(launch_pref->IsDefaultValue());
      local_state->SetManagedPref(
          omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
          base::Value(true));
    }

    ASSERT_TRUE(controller.IsEnabled());
    EXPECT_TRUE(bg_mode_pref->IsDefaultValue());
    EXPECT_TRUE(launch_pref->IsDefaultValue());

    controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                        profile_.get(), GetContext());
    EXPECT_TRUE(local_state->GetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode));
    EXPECT_TRUE(local_state->GetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup));
    controller.Hide();
  }
  local_state->RemoveManagedPref(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
}

// Tests that user-set `false` background mode and launch on startup prefs are
// kept when Omnibox Everywhere is enabled by the user or recommended by
// policy, or when policy enforces it off.
TEST_F(OmniboxEverywhereControllerTest,
       KeepsUserDisabledBackgroundPrefsUnlessEnforcedOn) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, false);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup, false);
  const PrefService::Preference* bg_mode_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode);
  const PrefService::Preference* launch_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup);
  ASSERT_TRUE(bg_mode_pref);
  ASSERT_TRUE(launch_pref);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));
  ASSERT_TRUE(controller.IsEnabled());
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(launch_pref->IsDefaultValue());

  local_state->SetRecommendedPref(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, base::Value(true));
  ASSERT_TRUE(controller.IsEnabled());
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(launch_pref->IsDefaultValue());

  local_state->SetManagedPref(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, base::Value(false));
  ASSERT_FALSE(controller.IsEnabled());
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(launch_pref->IsDefaultValue());

  local_state->RemoveManagedPref(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
  local_state->RemoveRecommendedPref(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
}

TEST_F(OmniboxEverywhereControllerTest, DisabledHotkeyBlocksHotkeyInvocation) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          true);
  local_state->SetBoolean(omnibox_everywhere::prefs::kHotkeyEnabled, false);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  EXPECT_FALSE(controller.IsVisible());
}

#if BUILDFLAG(IS_WIN)
TEST_F(OmniboxEverywhereControllerTest,
       LoadsPersistedTargetProfileOnBackgroundModeStartup) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(
      temp_dir.GetPath(),
      std::make_unique<FakeProfileManagerWithSearchUtil>(temp_dir.GetPath())));

  base::FilePath test_profile_path =
      temp_dir.GetPath().AppendASCII("AsyncTestProfile");
  ASSERT_TRUE(base::CreateDirectory(test_profile_path));

  // Add the profile to ProfileAttributesStorage without creating/loading it
  // yet.
  ProfileAttributesInitParams init_params;
  init_params.profile_path = test_profile_path;
  init_params.profile_name = u"AsyncTestProfile";
  testing_profile_manager.profile_attributes_storage()->AddProfile(
      std::move(init_params));

  // Verify that the profile is NOT loaded yet.
  ASSERT_EQ(nullptr,
            testing_profile_manager.profile_manager()->GetProfileByPath(
                test_profile_path));

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           test_profile_path);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, true);

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kNoStartupWindow);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // The profile was not pre-loaded; it loads asynchronously.
  EXPECT_EQ(nullptr, controller.target_profile());

  // Wait until the target profile has been asynchronously loaded and set.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return controller.target_profile() != nullptr; }));

  // Target profile should now be loaded and set from the persisted path.
  EXPECT_EQ(test_profile_path, controller.target_profile()->GetPath());
}

TEST_F(OmniboxEverywhereControllerTest,
       DisabledOmniboxEverywhereDoesNotLoadProfileOnBackgroundStartup) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(temp_dir.GetPath()));

  base::FilePath test_profile_path =
      temp_dir.GetPath().AppendASCII("AsyncTestProfile");
  ASSERT_TRUE(base::CreateDirectory(test_profile_path));

  ProfileAttributesInitParams init_params;
  init_params.profile_path = test_profile_path;
  init_params.profile_name = u"AsyncTestProfile";
  testing_profile_manager.profile_attributes_storage()->AddProfile(
      std::move(init_params));

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          false);
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           test_profile_path);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, true);

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kNoStartupWindow);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Wait until task environment is idle without loading any profile.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return controller.target_profile() == nullptr; }));

  // Controller should not have loaded the profile because Omnibox Everywhere
  // is disabled.
  EXPECT_EQ(nullptr, controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       BackgroundModePolicyDisabledDoesNotLoadProfileOnBackgroundStartup) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(temp_dir.GetPath()));

  base::FilePath test_profile_path =
      temp_dir.GetPath().AppendASCII("AsyncTestProfile");
  ASSERT_TRUE(base::CreateDirectory(test_profile_path));

  ProfileAttributesInitParams init_params;
  init_params.profile_path = test_profile_path;
  init_params.profile_name = u"AsyncTestProfile";
  testing_profile_manager.profile_attributes_storage()->AddProfile(
      std::move(init_params));

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           test_profile_path);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, true);
  local_state->SetManagedPref(::prefs::kBackgroundModeEnabled,
                              base::Value(false));

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kNoStartupWindow);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  task_environment()->RunUntilIdle();
  EXPECT_EQ(nullptr, controller.target_profile());
}

TEST_F(OmniboxEverywhereControllerTest,
       FallsBackToLastUsedProfileOnBackgroundStartup) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(temp_dir.GetPath()));

  // Create an eligible testing profile for the last-used profile.
  TestingProfile* last_used_profile =
      testing_profile_manager.CreateTestingProfile("LastUsedProfile");
  ASSERT_TRUE(last_used_profile);

  TemplateURLServiceFactoryTestUtil factory_util(last_used_profile);
  factory_util.VerifyLoad();
  TemplateURLData template_url_data;
  template_url_data.SetShortName(u"Google");
  template_url_data.SetKeyword(u"google.com");
  template_url_data.SetURL("https://www.google.com/search?q={searchTerms}");
  TemplateURL* default_turl = factory_util.model()->Add(
      std::make_unique<TemplateURL>(template_url_data));
  factory_util.model()->SetUserSelectedDefaultSearchProvider(default_turl);

  // Set persisted target profile to an invalid / non-existent directory.
  base::FilePath invalid_path =
      temp_dir.GetPath().AppendASCII("NonExistentProfile");

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetFilePath(prefs::kProfileLastUsed,
                           last_used_profile->GetBaseName());
  local_state->SetFilePath(omnibox_everywhere::prefs::kLastTargetProfileDir,
                           invalid_path);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, true);

  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kNoStartupWindow);

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // Wait until fallback to the last used profile finishes asynchronously.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return controller.target_profile() != nullptr; }));

  // Controller should have fallen back to loading the last used profile.
  EXPECT_EQ(last_used_profile, controller.target_profile());
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_InvocationSourceMetricRecorded InvocationSourceMetricRecorded
#else
#define MAYBE_InvocationSourceMetricRecorded \
  DISABLED_InvocationSourceMetricRecorded
#endif
TEST_F(OmniboxEverywhereControllerTest, MAYBE_InvocationSourceMetricRecorded) {
  base::HistogramTester histogram_tester;

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  // Toggle dismiss via hotkey should not record an invocation metric.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kGlobalHotkey,
                      profile_.get(), GetContext());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kGlobalHotkey, 1);

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kStatusTrayIcon, 1);
  controller.Hide();

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kProfilePicker,
                      profile_.get(), GetContext());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kProfilePicker, 1);
  controller.Hide();

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kCommandLine,
                      profile_.get(), GetContext());
  histogram_tester.ExpectBucketCount(
      "OmniboxEverywhere.InvocationSource",
      omnibox_everywhere::InvocationSource::kCommandLine, 1);

  histogram_tester.ExpectTotalCount("OmniboxEverywhere.InvocationSource", 4);
}

TEST_F(OmniboxEverywhereControllerTest, EnablesBackgroundModeOnFirstInvoke) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  ASSERT_TRUE(local_state);

  const PrefService::Preference* bg_mode_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode);
  const PrefService::Preference* launch_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup);
  ASSERT_TRUE(bg_mode_pref);
  ASSERT_TRUE(launch_pref);

  // Initially disabled by default.
  EXPECT_TRUE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode));
  EXPECT_TRUE(launch_pref->IsDefaultValue());
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup));

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  // First invocation enables background mode and launch on startup.
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_TRUE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode));
  EXPECT_FALSE(launch_pref->IsDefaultValue());
  EXPECT_TRUE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup));

  // If user subsequently disables background mode / launch on startup in
  // settings, subsequent invocations must not re-enable them.
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, false);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup, false);
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(launch_pref->IsDefaultValue());

  controller.Hide();
  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode));
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup));
}

TEST_F(OmniboxEverywhereControllerTest,
       DoesNotOverrideExplicitBackgroundModePrefOnInvoke) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  ASSERT_TRUE(local_state);

  // User explicitly disables background mode and launch on startup before ever
  // invoking Omnibox Everywhere.
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode, false);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup, false);
  const PrefService::Preference* bg_mode_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode);
  const PrefService::Preference* launch_pref = local_state->FindPreference(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup);
  ASSERT_TRUE(bg_mode_pref);
  ASSERT_TRUE(launch_pref);
  EXPECT_FALSE(bg_mode_pref->IsDefaultValue());
  EXPECT_FALSE(launch_pref->IsDefaultValue());

  omnibox_everywhere::OmniboxEverywhereController controller(
      base::BindRepeating(
          [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
            return std::make_unique<TestWebUIContentsWrapper>(profile);
          }));

  controller.OnInvoke(omnibox_everywhere::InvocationSource::kStatusTrayIcon,
                      profile_.get(), GetContext());
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode));
  EXPECT_FALSE(local_state->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup));
}

TEST_F(OmniboxEverywhereControllerTest,
       StatusIconUpdatesOnDefaultSearchEngineChange) {
  class FakeStatusIcon : public StatusIcon {
   public:
    void SetImage(const gfx::ImageSkia& image) override { ++set_image_count_; }
    void SetToolTip(const std::u16string& tool_tip) override {}
    void DisplayBalloon(
        const gfx::ImageSkia& icon,
        const std::u16string& title,
        const std::u16string& contents,
        const message_center::NotifierId& notifier_id) override {}
    void UpdatePlatformContextMenu(StatusIconMenuModel* menu) override {}

    int set_image_count() const { return set_image_count_; }

   private:
    int set_image_count_ = 0;
  };

  class FakeStatusTray : public StatusTray {
   public:
    std::unique_ptr<StatusIcon> CreatePlatformStatusIcon(
        StatusIconType type,
        const gfx::ImageSkia& image,
        const std::u16string& tool_tip) override {
      return std::make_unique<FakeStatusIcon>();
    }
  };

  TestingBrowserProcess::GetGlobal()->SetStatusTray(
      std::make_unique<FakeStatusTray>());
  {
    omnibox_everywhere::OmniboxEverywhereController controller;
    controller.SetTargetProfile(profile_.get());

    auto* status_icon = static_cast<FakeStatusIcon*>(
        controller.background_mode_manager()->status_icon_for_testing());
    ASSERT_NE(status_icon, nullptr);

    const int count_before = status_icon->set_image_count();
    SetDefaultSearchProvider(false);
    const int count_after_other = status_icon->set_image_count();
    EXPECT_GT(count_after_other, count_before);

    SetDefaultSearchProvider(true);
    EXPECT_GT(status_icon->set_image_count(), count_after_other);
  }
  TestingBrowserProcess::GetGlobal()->SetStatusTray(nullptr);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(OmniboxEverywhereGlobalFeaturesTest,
       SwitchToProfileInvokesAndFallsBackToPicker) {
#if BUILDFLAG(IS_WIN)
  base::ScopedTempDir temp_start_menu_dir;
  ASSERT_TRUE(temp_start_menu_dir.CreateUniqueTempDir());
  base::ScopedPathOverride start_menu_override(base::DIR_START_MENU,
                                               temp_start_menu_dir.GetPath());
  base::ScopedPathOverride taskbar_pins_override(base::DIR_TASKBAR_PINS);
  base::ScopedPathOverride implicit_app_shortcuts_override(
      base::DIR_IMPLICIT_APP_SHORTCUTS);
#endif
  base::test::ScopedFeatureList feature_list{omnibox::kOmniboxEverywhere};
  TestingProfileManager* profile_manager =
      TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
          /*profile_manager=*/true);
  ASSERT_TRUE(profile_manager);
  TestingBrowserProcess::GetGlobal()->GetTestingLocalState()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);

  TestingProfile* source_profile =
      profile_manager->CreateTestingProfile("source");
  TestingProfile* target_profile =
      profile_manager->CreateTestingProfile("target");
  {
    TemplateURLServiceFactoryTestUtil turl_util(target_profile);
    turl_util.VerifyLoad();
    TemplateURLData template_url_data;
    template_url_data.SetShortName(u"Google");
    template_url_data.SetKeyword(u"google.com");
    template_url_data.SetURL("https://www.google.com/search?q={searchTerms}");
    TemplateURL* default_turl = turl_util.model()->Add(
        std::make_unique<TemplateURL>(template_url_data));
    turl_util.model()->SetUserSelectedDefaultSearchProvider(default_turl);

    OmniboxEverywhereService* service =
        OmniboxEverywhereServiceFactory::GetForProfile(source_profile);
    ASSERT_TRUE(service);

    auto* controller = TestingBrowserProcess::GetGlobal()
                           ->GetFeatures()
                           ->omnibox_everywhere_controller();
    controller->ui_manager()->set_contents_wrapper_factory_for_testing(
        base::BindRepeating(
            [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
              return std::make_unique<TestWebUIContentsWrapper>(profile);
            }));

    std::unique_ptr<views::Widget> context_widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    base::HistogramTester histograms;
    service->SwitchToProfile(target_profile->GetPath(),
                             context_widget->GetNativeWindow());
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return histograms.GetBucketCount(
                 "OmniboxEverywhere.InvocationSource",
                 omnibox_everywhere::InvocationSource::kProfilePicker) == 1;
    }));
    EXPECT_EQ(target_profile, controller->ui_manager()->profile());

    // Missing profile paths should not invoke a second time, and
    // `OmniboxEverywhereService::SwitchToProfile()` should fall back to
    // `ShowProfilePicker()`.
    const base::FilePath missing_path =
        profile_manager->profiles_dir().AppendASCII("missing");
    EXPECT_FALSE(controller->InvokeForProfilePath(
        missing_path, omnibox_everywhere::InvocationSource::kProfilePicker));
    class TestSwitchService : public OmniboxEverywhereService {
     public:
      using OmniboxEverywhereService::OmniboxEverywhereService;
      void ShowProfilePicker() override { show_picker_called = true; }
      bool show_picker_called = false;
    };
    {
      TestSwitchService test_switch_service(source_profile);
      test_switch_service.SwitchToProfile(missing_path, gfx::NativeWindow());
      EXPECT_TRUE(test_switch_service.show_picker_called);

      // Ineligible (missing `OmniboxEverywhereService`) profile paths should
      // also fall back to `ShowProfilePicker()`.
      TestingProfile* ineligible_profile =
          profile_manager->CreateTestingProfile(
              "ineligible",
              TestingProfile::TestingFactories{TestingProfile::TestingFactory{
                  OmniboxEverywhereServiceFactory::GetInstance(),
                  BrowserContextKeyedServiceFactory::TestingFactory()}});

      test_switch_service.show_picker_called = false;
      test_switch_service.SwitchToProfile(ineligible_profile->GetPath(),
                                          gfx::NativeWindow());
      EXPECT_TRUE(test_switch_service.show_picker_called);

      // If an already-loaded target profile is destroyed before the posted
      // `LoadProfileAsync()` task runs, `SwitchToProfile()` should safely fall
      // back to `ShowProfilePicker()` rather than dereferencing a dangling
      // `Profile*`.
      TestingProfile* ephemeral_profile =
          profile_manager->CreateTestingProfile("ephemeral");
      TemplateURLServiceFactoryTestUtil ephemeral_turl_util(ephemeral_profile);
      ephemeral_turl_util.VerifyLoad();
      test_switch_service.show_picker_called = false;
      test_switch_service.SwitchToProfile(ephemeral_profile->GetPath(),
                                          gfx::NativeWindow());
      profile_manager->DeleteTestingProfile("ephemeral");
      base::RunLoop().RunUntilIdle();
      EXPECT_TRUE(test_switch_service.show_picker_called);

      test_switch_service.Shutdown();
    }
    histograms.ExpectUniqueSample(
        "OmniboxEverywhere.InvocationSource",
        omnibox_everywhere::InvocationSource::kProfilePicker, 1);

    controller->ui_manager()->Shutdown();
    base::RunLoop().RunUntilIdle();
  }
  TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

TEST_F(OmniboxEverywhereControllerTest, SearchEngineIconFollowsTargetProfile) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          false);

  omnibox_everywhere::OmniboxEverywhereController controller;
  controller.SetTargetProfile(profile_.get());
  EXPECT_EQ(controller.ui_manager()->search_engine_icon_for_testing(),
            omnibox_everywhere::SearchEngineIcon::kUnknown);

  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          true);
  EXPECT_EQ(controller.ui_manager()->search_engine_icon_for_testing(),
            BUILDFLAG(GOOGLE_CHROME_BRANDING)
                ? omnibox_everywhere::SearchEngineIcon::kGoogle
                : omnibox_everywhere::SearchEngineIcon::kGeneric);

  SetDefaultSearchProvider(false);
  EXPECT_EQ(controller.ui_manager()->search_engine_icon_for_testing(),
            omnibox_everywhere::SearchEngineIcon::kGeneric);

  SetDefaultSearchProvider(true);
  EXPECT_EQ(controller.ui_manager()->search_engine_icon_for_testing(),
            BUILDFLAG(GOOGLE_CHROME_BRANDING)
                ? omnibox_everywhere::SearchEngineIcon::kGoogle
                : omnibox_everywhere::SearchEngineIcon::kGeneric);
}

TEST_F(OmniboxEverywhereControllerTest, TaskbarPinControllerWiring) {
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  omnibox_everywhere::OmniboxEverywhereController controller;
  EXPECT_EQ(BUILDFLAG(IS_WIN), controller.taskbar_pin_controller() != nullptr);
  controller.OnQueryCompleted();
  EXPECT_EQ(BUILDFLAG(IS_WIN) ? 1 : 0,
            local_state->GetInteger(
                omnibox_everywhere::prefs::kTaskbarPinNudgeQueryCount));
}

TEST_F(OmniboxEverywhereGlobalFeaturesTest,
       OpenQueryUrlCountsQueryOnlyWhenNavigationStarts) {
  base::test::ScopedFeatureList feature_list{omnibox::kOmniboxEverywhere};
  TestingProfileManager* profile_manager =
      TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
          /*profile_manager=*/true);
  ASSERT_TRUE(profile_manager);
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetBoolean(omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
                          true);
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  TestingProfile* profile = profile_manager->CreateTestingProfile("query");
  {
    FakeQueryService service(profile);
    const GURL query_url("https://www.google.com/search?q=test");

    // Dropped navigation callbacks must not count.
    service.OpenQueryUrl(query_url,
                         ui::mojom::WindowOpenDisposition::kCurrentTab,
                         ui::PAGE_TRANSITION_GENERATED, /*extra_headers=*/"");
    EXPECT_FALSE(service.opened_in_new_window());
    service.ResetNavigationCallback();
    EXPECT_EQ(0, local_state->GetInteger(
                     omnibox_everywhere::prefs::kTaskbarPinNudgeQueryCount));

    // Started navigations notify both the caller and the controller.
    bool caller_notified = false;
    service.OpenQueryUrl(
        query_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui::PAGE_TRANSITION_GENERATED, /*extra_headers=*/"",
        base::BindOnce([](bool* notified,
                          content::NavigationHandle&) { *notified = true; },
                       &caller_notified),
        /*force_new_window=*/true);
    EXPECT_TRUE(service.opened_in_new_window());
    service.StartNavigation();
    EXPECT_TRUE(caller_notified);
    EXPECT_EQ(BUILDFLAG(IS_WIN) ? 1 : 0,
              local_state->GetInteger(
                  omnibox_everywhere::prefs::kTaskbarPinNudgeQueryCount));

    service.Shutdown();
  }
  TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
}
