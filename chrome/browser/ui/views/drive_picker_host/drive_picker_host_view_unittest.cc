// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/drive_picker_host/drive_picker_host_view.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/prefs/prefs_tab_helper.h"
#include "chrome/browser/ui/webui/drive_picker_host/drive_picker_host_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/web_modal/test_web_contents_modal_dialog_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/compositor/layer.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "ui/display/test/test_screen.h"
#endif

namespace {

class MockDrivePickerHostUI : public DrivePickerHostUI {
 public:
  explicit MockDrivePickerHostUI(content::WebUI* web_ui)
      : DrivePickerHostUI(web_ui) {}
  MOCK_METHOD(void,
              TriggerDrivePickerHost,
              (std::unique_ptr<drive_picker_host::DrivePickerHostRequest>),
              (override));
};

class MockDrivePickerHostUIConfig : public DrivePickerHostUIConfig {
 public:
  MockDrivePickerHostUIConfig() = default;

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    return true;
  }

  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override {
    return std::make_unique<MockDrivePickerHostUI>(web_ui);
  }
};

}  // namespace

class DrivePickerHostViewTest : public ChromeViewsTestBase {
 public:
  DrivePickerHostViewTest() = default;
  ~DrivePickerHostViewTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override {
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  TestingProfile* profile() { return profile_.get(); }
  MockBrowserWindowInterface* browser_window_interface() {
    return &mock_browser_window_interface_;
  }

 private:
#if BUILDFLAG(IS_MAC)
  // `ChromeViewsTestBase` uses the host's real display on macOS instead of an
  // 800x600 test screen; register a deterministic 800x600 `TestScreen` before
  // `ChromeViewsTestBase::SetUp()` so work-area clamping tests do not depend on
  // the bot's display resolution.
  display::test::TestScreen test_screen_{/*create_display=*/true,
                                         /*register_screen=*/true};
#endif
  std::unique_ptr<TestingProfile> profile_;
  MockBrowserWindowInterface mock_browser_window_interface_;

  // Needed because DrivePickerHostView creates a views::WebView and
  // TriggerDrivePickerHostUi test uses NavigationSimulator to "load" the
  // WebUI URL. This requires creating a RenderViewHost and a RenderFrameHost.
  // Without the test enabler, the code attempts to "launch" a real process and
  // hits a DCHECK or SEGV in ChildProcessLauncherHelper because the environment
  // isn't set up for it.
  content::RenderViewHostTestEnabler rvh_test_enabler_;
};

TEST_F(DrivePickerHostViewTest, Initialization) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi);

  EXPECT_EQ(view->children().size(), 1u);
  EXPECT_FALSE(view->GetBackground());
}

// Regression test for crbug.com/535616749: the hosted WebContents must get
// Chrome's renderer preferences. Otherwise Blink uses its built-in default
// focus ring color, which draws an orange line around the picker while it
// loads.
TEST_F(DrivePickerHostViewTest, AppliesChromeRendererPreferences) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi);

  content::WebContents* contents = view->GetWebContents();
  ASSERT_TRUE(contents);
  EXPECT_TRUE(PrefsTabHelper::FromWebContents(contents));
  EXPECT_NE(contents->GetMutableRendererPrefs()->focus_ring_color,
            blink::RendererPreferences().focus_ring_color);
}

TEST_F(DrivePickerHostViewTest, TriggerDrivePickerHostUi) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(omnibox::kComposeboxDriveContextMenuOption);

  content::ScopedWebUIConfigRegistration registration(
      std::make_unique<MockDrivePickerHostUIConfig>());

  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi);

  content::WebContents* contents =
      views::AsViewClass<views::WebView>(view->view_tracker_.view())
          ->GetWebContents();

  auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(chrome::kChromeUIDrivePickerHostURL), contents);
  simulator->Commit();

  auto* mock_controller =
      contents->GetWebUI()->GetController()->GetAs<MockDrivePickerHostUI>();
  ASSERT_TRUE(mock_controller);
  EXPECT_CALL(*mock_controller, TriggerDrivePickerHost(testing::_));
  auto request = std::make_unique<drive_picker_host::DrivePickerHostRequest>(
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi,
      mojo::PendingRemote<
          drive_picker_host::mojom::DrivePickerResultHandler>());
  view->TriggerDrivePickerHostUi(std::move(request));

  // Clean up the view to avoid dangling references.
  view.reset();
}

TEST_F(DrivePickerHostViewTest, SetsCornerRadiusOnAddedToWidget) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = GetContext();
  widget->Init(std::move(params));

  DrivePickerHostView* view_ptr = view.get();
  widget->SetContentsView(std::move(view));

  views::WebView* web_view =
      views::AsViewClass<views::WebView>(view_ptr->view_tracker_.view());
  ASSERT_TRUE(web_view);

  // Verify that the corner radii were set to 0 (rectangular) on the WebView
  // holder.
  EXPECT_TRUE(web_view->holder()->GetNativeViewCornerRadii().IsEmpty());

  // Verify that the corner radii were set to 0 on the view's layer.
  gfx::RoundedCornersF view_radii = view_ptr->layer()->rounded_corner_radii();
  EXPECT_TRUE(view_radii.IsEmpty());
  EXPECT_EQ(view_ptr->GetPreferredSize(),
            DrivePickerHostView::kPickerDialogSize);
}

TEST_F(DrivePickerHostViewTest, SetsGlicCornerRadiusAndSizeWhenIsGlic) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi,
      DrivePickerHostView::Style::kGlic);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = GetContext();
  widget->Init(std::move(params));

  DrivePickerHostView* view_ptr = view.get();
  widget->SetContentsView(std::move(view));

  views::WebView* web_view =
      views::AsViewClass<views::WebView>(view_ptr->view_tracker_.view());
  ASSERT_TRUE(web_view);

#if BUILDFLAG(IS_MAC)
  const gfx::RoundedCornersF expected_radii(0);
#else
  const gfx::RoundedCornersF expected_radii(
      DrivePickerHostView::kGlicCornerRadius);
#endif
  EXPECT_EQ(web_view->holder()->GetNativeViewCornerRadii(), expected_radii);
  EXPECT_EQ(view_ptr->layer()->rounded_corner_radii(), expected_radii);
  EXPECT_EQ(view_ptr->GetPreferredSize(),
            DrivePickerHostView::kGlicPickerDialogSize);
}

TEST_F(DrivePickerHostViewTest, EscapeAcceleratorClosesWidget) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kPickerUi);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = GetContext();
  widget->Init(std::move(params));
  views::View* view_ptr = widget->SetContentsView(std::move(view));
  widget->Show();

  EXPECT_FALSE(widget->IsClosed());

  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);
  view_ptr->AcceleratorPressed(escape_accelerator);

  EXPECT_TRUE(widget->IsClosed());
}

TEST_F(DrivePickerHostViewTest, OnTransitionToConsentRestoresConsentSize) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);
  const gfx::Size consent_preferred_size = view->GetPreferredSize();

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.context = GetContext();
  widget->Init(std::move(params));
  DrivePickerHostView* view_ptr = widget->SetContentsView(std::move(view));
  widget->CenterWindow(consent_preferred_size);
  const gfx::Size consent_widget_size =
      widget->GetClientAreaBoundsInScreen().size();

  view_ptr->OnTransitionToError();
  const gfx::Size error_widget_size =
      widget->GetClientAreaBoundsInScreen().size();
  EXPECT_EQ(view_ptr->GetPreferredSize(), error_widget_size);
  EXPECT_NE(consent_preferred_size, view_ptr->GetPreferredSize());
  EXPECT_NE(consent_widget_size, error_widget_size);

  // Retrying ConsentKit from the error screen resizes the dialog back to the
  // consent size.
  view_ptr->OnTransitionToConsent();
  EXPECT_EQ(consent_preferred_size, view_ptr->GetPreferredSize());
  EXPECT_EQ(consent_widget_size, widget->GetClientAreaBoundsInScreen().size());

  // Once the picker is showing, a stray OnTransitionToConsent() must not
  // shrink the dialog back to the consent size.
  view_ptr->OnTransitionToPicker();
  const gfx::Size picker_widget_size =
      widget->GetClientAreaBoundsInScreen().size();
  EXPECT_NE(consent_widget_size, picker_widget_size);
  view_ptr->OnTransitionToConsent();
  EXPECT_EQ(picker_widget_size, widget->GetClientAreaBoundsInScreen().size());
}

TEST_F(DrivePickerHostViewTest, ConsentDialogClampsHeightToWorkAreaAndParent) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);

  // Test screen is 800x600, shorter than `kConsentDialogSize.height()` (780),
  // so preferred height is clamped below the work area height while width stays
  // at `kConsentDialogSize.width()`.
  const gfx::Size unclamped = DrivePickerHostView::kConsentDialogSize;
  ASSERT_LT(display::Screen::Get()->GetPrimaryDisplay().work_area().height(),
            unclamped.height());
  const gfx::Size work_area_clamped = view->GetPreferredSize();
  EXPECT_EQ(work_area_clamped.width(), unclamped.width());
  EXPECT_LT(work_area_clamped.height(), unclamped.height());

  // When parented to a shorter browser window's modal dialog host, height
  // clamps further to fit inside the browser window.
  auto browser_parent =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  browser_parent->SetBounds(gfx::Rect(0, 0, 700, 400));
  browser_parent->Show();

  web_modal::TestWebContentsModalDialogHost dialog_host(
      browser_parent->GetNativeView());
  dialog_host.set_max_dialog_size(gfx::Size(700, 320));
  ON_CALL(*browser_window_interface(), GetWebContentsModalDialogHostForWindow())
      .WillByDefault(testing::Return(&dialog_host));

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.parent = browser_parent->GetNativeView();
  widget->Init(std::move(params));
  DrivePickerHostView* view_ptr = widget->SetContentsView(std::move(view));

  const gfx::Size browser_clamped = view_ptr->GetPreferredSize();
  EXPECT_EQ(browser_clamped.width(), unclamped.width());
  EXPECT_LT(browser_clamped.height(), 400);

  // When parented to a smaller standalone anchor widget (e.g., Omnibox
  // Everywhere popup) rather than the browser modal dialog host, height must
  // not clamp to the small anchor widget.
  auto small_anchor =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  small_anchor->SetBounds(gfx::Rect(0, 0, 600, 120));
  small_anchor->Show();

  auto anchored_view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);
  auto anchored_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams anchored_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  anchored_params.parent = small_anchor->GetNativeView();
  anchored_widget->Init(std::move(anchored_params));
  DrivePickerHostView* anchored_view_ptr =
      anchored_widget->SetContentsView(std::move(anchored_view));

  EXPECT_EQ(anchored_view_ptr->GetPreferredSize(), work_area_clamped);
}

TEST_F(DrivePickerHostViewTest, OpenURLFromTab_ForwardsToBrowserWindow) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);

  const GURL test_url("https://policies.google.com/terms");
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          test_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK);

  EXPECT_CALL(
      *browser_window_interface(),
      OpenURL(testing::Field(&content::OpenURLParams::disposition,
                             ui::mojom::WindowOpenDisposition::kNewWindow),
              testing::_));

  view->OpenURLFromTab(view->GetWebContents(), params, base::NullCallback());
}

TEST_F(DrivePickerHostViewTest, OpenURLFromTab_RejectsPrivilegedSchemes) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);

  // Privileged schemes like chrome:// and file:// should be blocked.
  for (const std::string& url_str :
       {"chrome://settings", "file:///etc/passwd"}) {
    const GURL privileged_url(url_str);
    content::OpenURLParams params =
        content::OpenURLParams::CreateBrowserInitiated(
            privileged_url, ui::mojom::WindowOpenDisposition::kCurrentTab,
            ui::PAGE_TRANSITION_LINK);

    EXPECT_CALL(*browser_window_interface(), OpenURL(testing::_, testing::_))
        .Times(0);

    content::WebContents* result = view->OpenURLFromTab(
        view->GetWebContents(), params, base::NullCallback());
    EXPECT_EQ(result, nullptr);

    // Clear expectations for the next iteration of the loop.
    testing::Mock::VerifyAndClearExpectations(browser_window_interface());
  }
}

TEST_F(DrivePickerHostViewTest, AddNewContents_RejectsPrivilegedSchemes) {
  auto view = std::make_unique<DrivePickerHostView>(
      profile(), browser_window_interface(),
      drive_picker_host::DrivePickerHostRequest::RequestType::kConsentDialog);

  // Privileged schemes like chrome:// and file:// should be blocked.
  for (const std::string& url_str :
       {"chrome://settings", "file:///etc/passwd"}) {
    const GURL privileged_url(url_str);
    bool was_blocked = false;
    content::WebContents* result = view->AddNewContents(
        view->GetWebContents(), nullptr, privileged_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked);

    EXPECT_EQ(result, nullptr);
    EXPECT_TRUE(was_blocked);
  }
}
