// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_widget.h"

#include <cmath>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window_theme_observer/browser_window_theme_observer.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/chrome_views_delegate.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/invalidate_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_recipe.h"
#include "ui/compositor/canvas_painter.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/views_delegate.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/system_web_apps/test_support/test_system_web_app_installation.h"
#endif

namespace {

constexpr SkColor kToolbarImageColor = SK_ColorGREEN;

class ColorProviderChangeCounter : public content::WebContentsObserver {
 public:
  explicit ColorProviderChangeCounter(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}
  void OnColorProviderChanged() override { ++count_; }
  int count() const { return count_; }

 private:
  int count_ = 0;
};

class MockCustomThemeSupplier : public CustomThemeSupplier {
 public:
  MockCustomThemeSupplier() : CustomThemeSupplier(ThemeType::kExtension) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(16, 16);
    bitmap.eraseColor(kToolbarImageColor);
    toolbar_image_ = gfx::Image::CreateFrom1xBitmap(bitmap);
  }
  std::string_view extension_id() const override { return "mock_extension_id"; }
  bool HasCustomImage(int id) const override { return id == IDR_THEME_TOOLBAR; }
  gfx::Image GetImageNamed(int id) const override {
    return id == IDR_THEME_TOOLBAR ? toolbar_image_ : gfx::Image();
  }

 protected:
  ~MockCustomThemeSupplier() override = default;

 private:
  gfx::Image toolbar_image_;
};

ui::mojom::BrowserColorVariant GetColorVariant(
    std::optional<ui::ColorProviderKey::SchemeVariant> scheme_variant) {
  using BCV = ui::mojom::BrowserColorVariant;
  if (!scheme_variant.has_value()) {
    return BCV::kSystem;
  }

  using SV = ui::ColorProviderKey::SchemeVariant;
  static constexpr auto kColorMap =
      base::MakeFixedFlatMap<SV, BCV>({{SV::kTonalSpot, BCV::kTonalSpot},
                                       {SV::kNeutral, BCV::kNeutral},
                                       {SV::kVibrant, BCV::kVibrant},
                                       {SV::kExpressive, BCV::kExpressive}});
  return kColorMap.at(scheme_variant.value());
}

// Paints `browser`'s window at a fractional scale (~1.3x) that puts the
// toolbar's bottom edge at fractional pixel 0.625, and returns the colors of
// the toolbar's last two pixel rows at its horizontal center.
std::pair<SkColor, SkColor> PaintToolbarBottomRowsAtFractionalScale(
    BrowserWindowInterface* browser) {
  browser->GetProfile()->GetPrefs()->SetBoolean(
      bookmarks::prefs::kShowBookmarkBar, false);
  CHECK(ui_test_utils::NavigateToURL(browser, GURL("about:blank")));
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser);
  views::test::RunScheduledLayout(browser_view);
  CHECK(browser_view->toolbar()->GetVisible());

  views::View* const root_view = browser_view->GetWidget()->GetRootView();
  const gfx::Rect toolbar_in_root = views::View::ConvertRectToTarget(
      browser_view->toolbar(), root_view,
      browser_view->toolbar()->GetLocalBounds());
  const float target_bottom_px =
      std::floor(toolbar_in_root.bottom() * 1.3f) + 0.625f;
  const float scale = target_bottom_px / toolbar_in_root.bottom();
  const int boundary_px = base::ClampRound(target_bottom_px);

  SkBitmap bitmap;
  {
    ui::CanvasPainter painter(&bitmap, root_view->size(), scale,
                              SK_ColorTRANSPARENT, /*is_pixel_canvas=*/false);
    browser_view->GetWidget()->OnNativeWidgetPaint(painter.context());
  }

  const int sample_x =
      base::ClampRound(toolbar_in_root.CenterPoint().x() * scale);
  CHECK_GT(boundary_px, 1);
  CHECK_LT(boundary_px, bitmap.height());
  CHECK_LT(sample_x, bitmap.width());
  return {bitmap.getColor(sample_x, boundary_px - 2),
          bitmap.getColor(sample_x, boundary_px - 1)};
}

}  // namespace

class BrowserWidgetBoundsChecker : public ChromeViewsDelegate {
 public:
  BrowserWidgetBoundsChecker() = default;

  void OnBeforeWidgetInit(
      views::Widget::InitParams* params,
      views::internal::NativeWidgetDelegate* delegate) override {
    ChromeViewsDelegate::OnBeforeWidgetInit(params, delegate);
    if (params->name == "BrowserWidget") {
      EXPECT_FALSE(params->bounds.IsEmpty());
    }
  }
};

class BrowserWidgetTest : public InProcessBrowserTest {
 public:
  BrowserWidgetTest()
      : InProcessBrowserTest(std::make_unique<BrowserWidgetBoundsChecker>()) {}

 private:
  web_app::OsIntegrationTestOverrideBlockingRegistration faked_os_integration_;
};

// Verifies that the tools are loaded with initial bounds.
IN_PROC_BROWSER_TEST_F(BrowserWidgetTest, DevToolsHasBoundsOnOpen) {
  // Open undocked tools.
  DevToolsWindow* devtools_ =
      DevToolsWindowTesting::OpenDevToolsWindowSync(browser(), false);
  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_);
}

// Verifies that the web app is loaded with initial bounds.
IN_PROC_BROWSER_TEST_F(BrowserWidgetTest, WebAppsHasBoundsOnOpen) {
  auto web_app_info = web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
      GURL("https://example.org/"));
  webapps::AppId app_id = web_app::test::InstallWebApp(browser()->GetProfile(),
                                                       std::move(web_app_info));

  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
  ASSERT_EQ(app_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  app_browser->GetWindow()->Close();
}

class MockThemeObserver : public views::WidgetObserver {
 public:
  explicit MockThemeObserver(views::Widget* widget) {
    widget_observation_.Observe(widget);
  }
  MOCK_METHOD(void, OnWidgetThemeChanged, (views::Widget*));

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
};

// Verifies that theme change notifications are propagated to child widgets for
// browser theme changes.
IN_PROC_BROWSER_TEST_F(BrowserWidgetTest, ChildWidgetsReceiveThemeUpdates) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // Create a child popup Widget for the BrowserWidget.
  const auto child_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.shadow_elevation = 1;
  params.shadow_type = views::Widget::InitParams::ShadowType::kDrop;
  params.bounds = {0, 0, 200, 200};
  params.parent = browser_view->GetWidget()->GetNativeView();
  params.child = true;
  // TODO(https://crbug.com/329271186): Theme updates do not propagate to bubble
  // in a separate platform widget.
#if BUILDFLAG(IS_OZONE)
  params.use_accelerated_widget_override = false;
#endif
  child_widget->Init(std::move(params));

  // Add a bubble widget and set up the theme change observer.
  MockThemeObserver widget_child_observer(child_widget.get());

  // Propagate a browser theme change notification to the root BrowserWidget
  // widget and ensure the child widget is forwarded the theme change
  // notification.
  base::RunLoop run_loop;
  EXPECT_CALL(widget_child_observer, OnWidgetThemeChanged(testing::_))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  static_cast<BrowserWidget*>(browser_view->GetWidget())
      ->UserChangedTheme(BrowserThemeChangeType::kBrowserTheme);
  run_loop.Run();
}

// Regression test for crbug.com/40070763. Ensures that browser theme change
// notifications are always propagated correctly by the BrowserWidget with a
// default frame type.
IN_PROC_BROWSER_TEST_F(BrowserWidgetTest,
                       ReceivesBrowserThemeUpdatesForDefaultFrames) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  BrowserWidget* browser_widget =
      static_cast<BrowserWidget*>(browser_view->GetWidget());

  // Enure the BrowserWidget is set to the default (non-system) frame.
  browser_widget->set_frame_type(views::Widget::FrameType::kDefault);

  // Propagate a browser theme change notification to the root BrowserWidget
  // widget and ensure ThemeChanged() is called.
  MockThemeObserver widget_observer(browser_widget);
  EXPECT_CALL(widget_observer, OnWidgetThemeChanged(testing::_)).Times(1);
  browser_widget->UserChangedTheme(BrowserThemeChangeType::kBrowserTheme);
}

class BrowserWidgetColorProviderTest : public BrowserWidgetTest {
 public:
  BrowserWidgetColorProviderTest() = default;

  // BrowserWidgetTest:
  void SetUpOnMainThread() override {
    BrowserWidgetTest::SetUpOnMainThread();

    // Set the default browser pref to follow system color mode.
    profile()->GetPrefs()->SetInteger(
        prefs::kBrowserColorScheme,
        std::to_underlying(ThemeService::BrowserColorScheme::kSystem));
  }

 protected:
  ui::ColorProviderKey GetColorProviderKey(
      const BrowserWindowInterface* browser) {
    return GetBrowserWidget(browser)->GetColorProviderKeyForTesting();
  }

  // Sets the `kBrowserColorScheme` pref for the `profile`.
  void SetBrowserColorScheme(Profile* profile,
                             ThemeService::BrowserColorScheme color_scheme) {
    GetThemeService(profile)->SetBrowserColorScheme(color_scheme);
  }

  // Sets the `kUserColor` pref for the `profile`.
  void SetUserColor(Profile* profile, std::optional<SkColor> user_color) {
    GetThemeService(profile)->SetUserColor(user_color);
  }

  void SwapThemeSupplier(Profile* profile,
                         scoped_refptr<CustomThemeSupplier> theme_supplier) {
    GetThemeService(profile)->SwapThemeSupplier(theme_supplier);
  }

  // Sets the `kGrayscaleThemeEnabled` pref for the `profile`.
  void SetIsGrayscale(Profile* profile, bool is_grayscale) {
    GetThemeService(profile)->SetIsGrayscale(is_grayscale);
  }

  // Sets the `kBrowserFollowsSystemThemeColors` pref for `profile`.
  void SetFollowDevice(Profile* profile, bool follow_device) {
    GetThemeService(profile)->UseDeviceTheme(follow_device);
  }

  // Sets the `kBrowserColorVariant` pref for the `profile`.
  void SetBrowserColorVariant(Profile* profile,
                              ui::mojom::BrowserColorVariant color_variant) {
    GetThemeService(profile)->SetBrowserColorVariant(color_variant);
  }

  BrowserWidget* GetBrowserWidget(const BrowserWindowInterface* browser) {
    return static_cast<BrowserWidget*>(
        BrowserView::GetBrowserViewForBrowser(browser)->GetWidget());
  }

  Profile* profile() { return browser()->GetProfile(); }
  ui::MockOsSettingsProvider& os_settings_provider() {
    return os_settings_provider_;
  }

  ThemeService* GetThemeService(Profile* profile) {
    return ThemeServiceFactory::GetForProfile(profile);
  }

 private:
  ui::MockOsSettingsProvider os_settings_provider_;
};

// Verifies the BrowserWidget honors the BrowserColorScheme pref.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       TracksBrowserColorScheme) {
  SetFollowDevice(profile(), false);

  // Assert the browser follows the system color scheme.
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight,
            GetColorProviderKey(browser()).color_mode);

  os_settings_provider().SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            GetColorProviderKey(browser()).color_mode);

  // Set the BrowserColorScheme pref. The BrowserWidget should ignore the system
  // color scheme.
  os_settings_provider().SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  SetBrowserColorScheme(profile(), ThemeService::BrowserColorScheme::kDark);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            GetColorProviderKey(browser()).color_mode);

  os_settings_provider().SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  SetBrowserColorScheme(profile(), ThemeService::BrowserColorScheme::kLight);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight,
            GetColorProviderKey(browser()).color_mode);
}

// Verifies incognito browsers will always use the dark ColorMode.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       IncognitoAlwaysDarkMode) {
  // Create an incognito browser.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser(profile());

  // The incognito browser should reflect the dark color mode irrespective of
  // the current BrowserColorScheme.
  SetBrowserColorScheme(incognito_browser->GetProfile(),
                        ThemeService::BrowserColorScheme::kLight);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            GetColorProviderKey(incognito_browser).color_mode);

  SetBrowserColorScheme(incognito_browser->GetProfile(),
                        ThemeService::BrowserColorScheme::kDark);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            GetColorProviderKey(incognito_browser).color_mode);
}

// Verifies the BrowserWidget's user_color tracks the autogenerated theme color.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UserColorTracksAutogeneratedThemeColor) {
#if BUILDFLAG(IS_CHROMEOS)
  // Follow Device will override autogenerated theme if allowed (so set it to
  // false). It is true by default on ChromeOS.
  SetFollowDevice(profile(), false);
#endif

  // The Browser should initially have its user_color unset, tracking the user
  // color of its NativeTheme.
  EXPECT_FALSE(GetColorProviderKey(browser()).user_color.has_value());
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kBaseline,
            GetColorProviderKey(browser()).user_color_source);

  // Install an autogenerated theme and verify that the browser's user_color has
  // been updated to reflect.
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  constexpr SkColor kAutogeneratedColor1 = SkColorSetRGB(100, 100, 100);
  theme_service->BuildAutogeneratedThemeFromColor(kAutogeneratedColor1);
  EXPECT_EQ(kAutogeneratedColor1, theme_service->GetAutogeneratedThemeColor());
  EXPECT_EQ(kAutogeneratedColor1, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);

  // Install a new autogenerated theme and verify that the user_color has been
  // updated to reflect.
  constexpr SkColor kAutogeneratedColor2 = SkColorSetRGB(200, 200, 200);
  theme_service->BuildAutogeneratedThemeFromColor(kAutogeneratedColor2);
  EXPECT_EQ(kAutogeneratedColor2, theme_service->GetAutogeneratedThemeColor());
  EXPECT_EQ(kAutogeneratedColor2, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);
}

// Verifies BrowserWidget tracks the profile kUserColor pref correctly.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UserColorProfilePrefTrackedCorrectly) {
  // The Browser should initially have its user_color unset.
  SetFollowDevice(profile(), false);
  EXPECT_FALSE(GetColorProviderKey(browser()).user_color.has_value());
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kBaseline,
            GetColorProviderKey(browser()).user_color_source);

  // Set the kUserColor pref. This should be reflected in the generated colors.
  constexpr SkColor kUserColor = SkColorSetRGB(100, 100, 100);
  SetUserColor(profile(), kUserColor);
  EXPECT_EQ(kUserColor, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);

  // Install an autogenerated theme and verify that the browser's user_color now
  // tracks this instead of the kUserColor pref.
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  constexpr SkColor kAutogeneratedColor = SkColorSetRGB(150, 150, 150);
  theme_service->BuildAutogeneratedThemeFromColor(kAutogeneratedColor);
  EXPECT_EQ(kAutogeneratedColor, theme_service->GetAutogeneratedThemeColor());
  EXPECT_EQ(kAutogeneratedColor, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);

  // Set kUserColor pref again and verify that the browser's user_color tracks
  // kUserColor pref again.
  SetUserColor(profile(), kUserColor);
  EXPECT_EQ(SK_ColorTRANSPARENT, theme_service->GetAutogeneratedThemeColor());
  EXPECT_EQ(kUserColor, theme_service->GetUserColor());
  EXPECT_EQ(kUserColor, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);
}

// Verifies incognito browsers will ignore any user color provided by the OS and
// source colors from the grayscale palette.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       IncognitoAlwaysIgnoresUserColor) {
  // Create an incognito browser.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser(profile());
  views::Widget* incognito_browser_frame = GetBrowserWidget(incognito_browser);

  // Set the user color in both the OS and the profile pref.
  os_settings_provider().SetAccentColor(SK_ColorBLUE);
  SetUserColor(incognito_browser->GetProfile(), SK_ColorGREEN);
  incognito_browser_frame->ThemeChanged();

  // The incognito browser should always set the user_color_source to grayscale.
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(incognito_browser).user_color_source);
}

// Verifies the BrowserWidget's user_color tracks the is_grayscale theme pref.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       BrowserWidgetTracksIsGrayscale) {
  SetFollowDevice(profile(), false);
  const auto initial_source = GetColorProviderKey(browser()).user_color_source;
  EXPECT_NE(ui::ColorProviderKey::UserColorSource::kGrayscale, initial_source);

  // Set the is_grayscale pref to true. The browser should honor this pref.
  SetIsGrayscale(profile(), true);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(browser()).user_color_source);

  // Set the is_grayscale pref to false. The browser should revert to ignoring
  // the grayscale setting.
  SetIsGrayscale(profile(), false);
  EXPECT_EQ(initial_source, GetColorProviderKey(browser()).user_color_source);
}

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       GrayscaleIgnoresUserColor) {
  SetFollowDevice(profile(), false);

  // Set OS user color to an obviously different color.
  os_settings_provider().SetAccentColor(SK_ColorMAGENTA);

  SetIsGrayscale(profile(), true);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(browser()).user_color_source);
}

// Verifies incognito browsers always force the grayscale palette.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       IncognitoIsAlwaysGrayscale) {
  // Create an incognito browser.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser(profile());

  // Set the is_grayscale pref to false. The incognito browser should force the
  // is_grayscale setting to true.
  SetIsGrayscale(incognito_browser->GetProfile(), false);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(incognito_browser).user_color_source);

  // Set the is_grayscale pref to true. The incognito browser should continue to
  // force the is_grayscale setting to true.
  SetIsGrayscale(incognito_browser->GetProfile(), true);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(incognito_browser).user_color_source);
}

// Verifies the BrowserWidget's ColorProviderKey tracks the kBrowserColorVariant
// pref.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       BrowserWidgetTracksBrowserColorVariant) {
  SetFollowDevice(profile(), false);
  using enum ui::mojom::BrowserColorVariant;

  // The browser should honor the scheme variant pref.
  for (const auto color_variant :
       {kSystem, kTonalSpot, kNeutral, kVibrant, kExpressive}) {
    SetBrowserColorVariant(profile(), color_variant);
    EXPECT_EQ(color_variant,
              GetColorVariant(GetColorProviderKey(browser()).scheme_variant));
  }
}

// Verifies the BrowserWidget's ColorProviderKey tracks the user color on
// ChromeOS and the color from `ThemeService` on platforms where the toggle is
// not available.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest, UseDeviceIgnoresTheme) {
  static constexpr SkColor kNativeThemeColor = SK_ColorMAGENTA;
  static constexpr SkColor kThemeServiceColor = SK_ColorGREEN;

  // Set OS user color to an obviously different color.
  os_settings_provider().SetAccentColor(kNativeThemeColor);

  // Set the color in `ThemeService`.
  SetUserColor(profile(), kThemeServiceColor);
  // Prefer color from NativeTheme.
  SetFollowDevice(profile(), true);

  // Platforms that do not support the follow device pref instead use the user
  // color.
  EXPECT_EQ((BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)) ? kNativeThemeColor
                                                          : kThemeServiceColor,
            GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
// Verifies the BrowserWidget's ColorProviderKey tracks device even if
// AutogeneratedTheme is used.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UseDeviceIgnoresAutogeneratedTheme) {
  static constexpr SkColor kNativeThemeColor = SK_ColorMAGENTA;

  os_settings_provider().SetAccentColor(kNativeThemeColor);

  // Set `ThemeService` to use an autogenerated theme.
  auto* theme_service = GetThemeService(profile());
  constexpr SkColor kAutogeneratedColor1 = SkColorSetRGB(100, 100, 100);
  theme_service->BuildAutogeneratedThemeFromColor(kAutogeneratedColor1);
  ASSERT_EQ(kAutogeneratedColor1, theme_service->GetAutogeneratedThemeColor());
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);

  // Prefer color from NativeTheme.
  SetFollowDevice(profile(), true);

  // Device theme is preferred over autogenerated if device theme is true.
  EXPECT_EQ(kNativeThemeColor, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);
}

// Verify that that grayscale is ignored if UseDeviceTheme is true.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UseDeviceThemeIgnoresGrayscale) {
  static constexpr SkColor kNativeThemeColor = SK_ColorMAGENTA;

  // Set OS user color to an obviously different color.
  os_settings_provider().SetAccentColor(kNativeThemeColor);

  SetIsGrayscale(profile(), true);
  // Prefer color from NativeTheme.
  SetFollowDevice(profile(), true);

  EXPECT_EQ(kNativeThemeColor, GetColorProviderKey(browser()).user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            GetColorProviderKey(browser()).user_color_source);
}
#endif

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       BaselineThemeIgnoresNativeThemeColor) {
  // Set OS user color to an obviously different color.
  os_settings_provider().SetAccentColor(SK_ColorMAGENTA);

  // Set the color in `ThemeService` to nullopt to indicate the Baseline theme.
  SetUserColor(profile(), std::nullopt);
  // Prevent follow pref from overriding theme.
  SetFollowDevice(profile(), false);

  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kBaseline,
            GetColorProviderKey(browser()).user_color_source);
}

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UserColorOverrideStripsCustomTheme) {
  // Install an autogenerated theme so custom_theme is set.
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  constexpr SkColor kAutogeneratedColor = SkColorSetRGB(100, 100, 100);
  theme_service->BuildAutogeneratedThemeFromColor(kAutogeneratedColor);

  auto key = GetColorProviderKey(browser());
  EXPECT_NE(nullptr, key.custom_theme);

  // Set user_color_override on the BrowserWidget.
  constexpr SkColor kOverrideColor = SkColorSetRGB(50, 50, 50);
  GetBrowserWidget(browser())->SetUserColorOverride(kOverrideColor);

  key = GetColorProviderKey(browser());
  EXPECT_EQ(nullptr, key.custom_theme);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            key.user_color_source);
  EXPECT_EQ(kOverrideColor, key.user_color);

  // Clear the override and verify custom_theme is restored.
  GetBrowserWidget(browser())->SetUserColorOverride(std::nullopt);
  key = GetColorProviderKey(browser());
  EXPECT_NE(nullptr, key.custom_theme);
}

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       FocusModeThemeProviderSuppressesCustomImage) {
  SwapThemeSupplier(profile(), base::MakeRefCounted<MockCustomThemeSupplier>());

  EXPECT_TRUE(GetBrowserWidget(browser())->GetThemeProvider()->HasCustomImage(
      IDR_THEME_TOOLBAR));

  GetBrowserWidget(browser())->SetUserColorOverride(SK_ColorBLUE);
  EXPECT_FALSE(GetBrowserWidget(browser())->GetThemeProvider()->HasCustomImage(
      IDR_THEME_TOOLBAR));

  GetBrowserWidget(browser())->SetUserColorOverride(std::nullopt);
  EXPECT_TRUE(GetBrowserWidget(browser())->GetThemeProvider()->HasCustomImage(
      IDR_THEME_TOOLBAR));
}

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       UserColorOverrideDoesNotAffectWebContents) {
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  views::WebView* contents_web_view =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView();
  const SkColor initial_primary =
      contents->GetColorProvider().GetColor(ui::kColorSysPrimary);
  const SkColor initial_ntp_bg =
      contents->GetColorProvider().GetColor(kColorNewTabPageBackground);
  const SkColor4f initial_layer_bg =
      contents_web_view->layer()->AsSolidColor()->GetTargetColor();
  EXPECT_EQ(SkColor4f::FromColor(contents->GetColorProvider().GetColor(
                kColorWebContentsBackground)),
            initial_layer_bg);
  ColorProviderChangeCounter counter(contents);

  auto wait_for_widget_theme_change = [&](auto&& trigger) {
    base::RunLoop run_loop;
    MockThemeObserver observer(GetBrowserWidget(browser()));
    EXPECT_CALL(observer, OnWidgetThemeChanged(GetBrowserWidget(browser())))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    std::forward<decltype(trigger)>(trigger)();
    run_loop.Run();
  };

  // Applying, changing, and clearing user_color_override on a cold-started
  // window overrides BrowserWidget chrome without notifying or altering tab
  // WebContents' ColorProvider. Wait for each Widget theme change so async
  // ScheduleThemeChanged() notifications are exercised.
  wait_for_widget_theme_change(
      [&] { GetBrowserWidget(browser())->SetUserColorOverride(SK_ColorBLUE); });
  EXPECT_EQ(SK_ColorBLUE, GetColorProviderKey(browser()).user_color);
  EXPECT_NE(GetBrowserWidget(browser())->GetColorProvider()->GetColor(
                ui::kColorSysPrimary),
            contents->GetColorProvider().GetColor(ui::kColorSysPrimary));
  EXPECT_EQ(0, counter.count());
  EXPECT_EQ(initial_primary,
            contents->GetColorProvider().GetColor(ui::kColorSysPrimary));
  EXPECT_EQ(initial_layer_bg,
            contents_web_view->layer()->AsSolidColor()->GetTargetColor());

  wait_for_widget_theme_change(
      [&] { GetBrowserWidget(browser())->SetUserColorOverride(SK_ColorRED); });
  EXPECT_EQ(0, counter.count());
  EXPECT_EQ(initial_primary,
            contents->GetColorProvider().GetColor(ui::kColorSysPrimary));
  EXPECT_EQ(initial_layer_bg,
            contents_web_view->layer()->AsSolidColor()->GetTargetColor());

  wait_for_widget_theme_change(
      [&] { GetBrowserWidget(browser())->SetUserColorOverride(std::nullopt); });
  EXPECT_EQ(0, counter.count());
  EXPECT_EQ(initial_primary,
            contents->GetColorProvider().GetColor(ui::kColorSysPrimary));
  EXPECT_EQ(initial_layer_bg,
            contents_web_view->layer()->AsSolidColor()->GetTargetColor());

  // Re-apply user_color_override and verify that NativeTheme updates,
  // ColorModeOverride changes, and profile theme changes still propagate to
  // WebContents while user_color_override is active.
  wait_for_widget_theme_change(
      [&] { GetBrowserWidget(browser())->SetUserColorOverride(SK_ColorBLUE); });
  EXPECT_EQ(0, counter.count());

  int count_before = counter.count();
  GetBrowserWidget(browser())->GetNativeTheme()->NotifyOnNativeThemeUpdated();
  EXPECT_GT(counter.count(), count_before);

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
  SetFollowDevice(profile(), true);
  os_settings_provider().SetAccentColor(SK_ColorGREEN);
  const SkColor green_primary =
      contents->GetColorProvider().GetColor(ui::kColorSysPrimary);
  count_before = counter.count();
  os_settings_provider().SetAccentColor(SK_ColorMAGENTA);
  EXPECT_GT(counter.count(), count_before);
  EXPECT_NE(green_primary,
            contents->GetColorProvider().GetColor(ui::kColorSysPrimary));
  SetFollowDevice(profile(), false);
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)

  count_before = counter.count();
  wait_for_widget_theme_change([&] {
    GetBrowserWidget(browser())->SetColorModeOverride(
        ui::ColorProviderKey::ColorMode::kDark);
  });
  EXPECT_GT(counter.count(), count_before);
  wait_for_widget_theme_change(
      [&] { GetBrowserWidget(browser())->SetColorModeOverride(std::nullopt); });

  // Replacing an inactive tab's WebContents while `user_color_override` is
  // active does not run ContentsWebView::SetWebContents(), so
  // ColorProviderBrowserHelper's kReplaced branch must bind it to
  // WebContentsColorProviderSource (neither BrowserWidget nor default).
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  auto inactive_tab = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  content::WebContents* inactive_contents = inactive_tab.get();
  tab_strip_model->AppendWebContents(std::move(inactive_tab),
                                     /*foreground=*/false);
  ASSERT_EQ(contents, tab_strip_model->GetActiveWebContents());

  auto replacement_tab = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  content::WebContents* replaced_contents = replacement_tab.get();
  tab_strip_model->DiscardWebContents(inactive_contents,
                                      std::move(replacement_tab));
  ASSERT_EQ(contents, tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(initial_primary, replaced_contents->GetColorProvider().GetColor(
                                 ui::kColorSysPrimary));
  EXPECT_NE(
      GetBrowserWidget(browser())->GetColorProvider()->GetColor(
          ui::kColorSysPrimary),
      replaced_contents->GetColorProvider().GetColor(ui::kColorSysPrimary));

  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  count_before = counter.count();
  theme_service->BuildAutogeneratedThemeFromColor(SkColorSetRGB(10, 200, 30));
  EXPECT_GT(counter.count(), count_before);
  const SkColor autogen_ntp_bg =
      contents->GetColorProvider().GetColor(kColorNewTabPageBackground);
  EXPECT_NE(initial_ntp_bg, autogen_ntp_bg);
  EXPECT_EQ(autogen_ntp_bg, replaced_contents->GetColorProvider().GetColor(
                                kColorNewTabPageBackground));
  const SkColor4f expected_layer_bg = SkColor4f::FromColor(
      contents->GetColorProvider().GetColor(kColorWebContentsBackground));
  EXPECT_NE(initial_layer_bg, expected_layer_bg);
  EXPECT_EQ(expected_layer_bg,
            contents_web_view->layer()->AsSolidColor()->GetTargetColor());
}

class BrowserWidgetColorProviderWithoutThemeOptimizationTest
    : public BrowserWidgetColorProviderTest {
 public:
  BrowserWidgetColorProviderWithoutThemeOptimizationTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kThemeChangeOptimization);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderWithoutThemeOptimizationTest,
                       NativeThemeUpdatePropagatesToWebContents) {
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ColorProviderChangeCounter counter(contents);

  GetBrowserWidget(browser())->GetNativeTheme()->NotifyOnNativeThemeUpdated();
  EXPECT_GT(counter.count(), 0);
}

// Regression test for https://crbug.com/503507695: the toolbar's straight
// bottom edge must snap to the same pixel boundary as adjacent views rather
// than leaving a semi-transparent anti-aliased pixel row.
IN_PROC_BROWSER_TEST_F(BrowserWidgetTest,
                       ToolbarBottomEdgeOpaqueAtFractionalScale) {
  if (features::IsGlassFrameEnabled()) {
    GTEST_SKIP() << "The glass frame view paints to its own layer, so "
                    "OnNativeWidgetPaint() does not paint the toolbar.";
  }
  const auto [interior, bottom_row] =
      PaintToolbarBottomRowsAtFractionalScale(browser());
  EXPECT_EQ(SK_AlphaOPAQUE, SkColorGetA(interior));
  EXPECT_EQ(interior, bottom_row);
}

// Regression test for https://crbug.com/590497358: at fractional scale
// factors, a theme's toolbar image must cover the whole toolbar, including
// its bottom pixel row.
IN_PROC_BROWSER_TEST_F(BrowserWidgetColorProviderTest,
                       ToolbarThemeImageFillsToolbarAtFractionalScale) {
  if (features::IsGlassFrameEnabled()) {
    GTEST_SKIP() << "The glass frame view paints to its own layer, so "
                    "OnNativeWidgetPaint() does not paint the toolbar.";
  }
  SwapThemeSupplier(profile(), base::MakeRefCounted<MockCustomThemeSupplier>());
  const auto [interior, bottom_row] =
      PaintToolbarBottomRowsAtFractionalScale(browser());
  EXPECT_EQ(kToolbarImageColor, interior);
  EXPECT_EQ(kToolbarImageColor, bottom_row);
}

#if BUILDFLAG(IS_CHROMEOS)
class BrowserWidgetSystemWebAppColorProviderTest
    : public BrowserWidgetColorProviderTest {
 public:
  BrowserWidgetSystemWebAppColorProviderTest()
      : system_web_app_installation_(ash::TestSystemWebAppInstallation::
                                         SetUpStandaloneSingleWindowApp()) {}

 protected:
  BrowserWindowInterface* InstallAndLaunchSystemWebApp() {
    system_web_app_installation_->WaitForAppInstall();
    return web_app::LaunchWebAppBrowser(
        profile(), system_web_app_installation_->GetAppId());
  }

 private:
  std::unique_ptr<ash::TestSystemWebAppInstallation>
      system_web_app_installation_;
};

// Verifies that ChromeOS SystemWebApps always use the OS theme rather than
// profile-scoped ThemeService settings.
IN_PROC_BROWSER_TEST_F(BrowserWidgetSystemWebAppColorProviderTest,
                       SystemWebAppAlwaysUsesOsTheme) {
  BrowserWindowInterface* swa_browser = InstallAndLaunchSystemWebApp();
  ASSERT_NE(nullptr, swa_browser);

  static constexpr SkColor kNativeThemeColor = SK_ColorMAGENTA;
  os_settings_provider().SetAccentColor(kNativeThemeColor);
  os_settings_provider().SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  os_settings_provider().SetPreferredColorSource(
      ui::ColorProviderKey::UserColorSource::kAccent);

  // Configure ThemeService to use a non-device dark grayscale theme.
  SetFollowDevice(profile(), false);
  SetBrowserColorScheme(profile(), ThemeService::BrowserColorScheme::kDark);
  SetIsGrayscale(profile(), true);

  // Regular browser honors ThemeService settings.
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            GetColorProviderKey(browser()).color_mode);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kGrayscale,
            GetColorProviderKey(browser()).user_color_source);

  // SystemWebApp ignores ThemeService and uses the OS theme.
  const ui::ColorProviderKey swa_key = GetColorProviderKey(swa_browser);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight, swa_key.color_mode);
  EXPECT_EQ(kNativeThemeColor, swa_key.user_color);
  EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kAccent,
            swa_key.user_color_source);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class BrowserWidgetListenerObservationTest
    : public BrowserWidgetTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserWidgetListenerObservationTest() {
    feature_list_.InitWithFeatureState(
        features::kBrowserWindowListenerObservation, GetParam());
  }

  bool IsListenerObservationEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class CountingWidgetThemeObserver : public views::WidgetObserver {
 public:
  explicit CountingWidgetThemeObserver(views::Widget* widget) {
    observation_.Observe(widget);
  }
  ~CountingWidgetThemeObserver() override = default;

  void OnWidgetThemeChanged(views::Widget* widget) override { ++count_; }

  int count() const { return count_; }

 private:
  int count_ = 0;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

IN_PROC_BROWSER_TEST_P(BrowserWidgetListenerObservationTest,
                       NativeThemeUpdateDeliveredOnce) {
  BrowserWidget* browser_widget =
      BrowserView::GetBrowserViewForBrowser(browser())->browser_widget();
  ASSERT_TRUE(browser_widget);

  CountingWidgetThemeObserver widget_observer(browser_widget);

  int observer_native_theme_count = 0;
  auto* theme_observer = BrowserWindowThemeObserver::From(browser());
  ASSERT_TRUE(theme_observer);
  base::CallbackListSubscription subscription =
      theme_observer->RegisterThemeChangedCallback(
          base::BindLambdaForTesting([&](BrowserThemeChangeType type) {
            if (type == BrowserThemeChangeType::kNativeTheme) {
              ++observer_native_theme_count;
            }
          }));

  // Reset the cached ColorProviderKey so `Widget::ThemeChanged()` does not
  // short-circuit under `features::kThemeChangeOptimization`.
  browser_widget->ResetLastColorProviderKey();
  base::HistogramTester histogram_tester;
  browser_widget->GetNativeTheme()->NotifyOnNativeThemeUpdated();

  // Regardless of flag state, `BrowserWidget` must only process the native
  // theme update once (no duplicate notification when the listener bridge is
  // active).
  EXPECT_EQ(1, widget_observer.count());
  EXPECT_EQ(IsListenerObservationEnabled() ? 1 : 0,
            observer_native_theme_count);
  histogram_tester.ExpectTotalCount(
      "Browser.Window.ThemeChange.NativeTheme.Duration",
      base::TimeTicks::IsHighResolution() ? 1 : 0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserWidgetListenerObservationTest,
                         testing::Bool());
