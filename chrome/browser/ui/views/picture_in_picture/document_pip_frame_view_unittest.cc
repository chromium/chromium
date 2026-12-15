// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/picture_in_picture/document_pip_frame_view.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/picture_in_picture/auto_pip_setting_overlay_view.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/location_bar/content_setting_image_view.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/page_info/page_info_bubble_view_base.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_host.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_widget_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/prefs/pref_service.h"
#include "components/security_state/core/security_state.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/picture_in_picture_window_options/picture_in_picture_window_options.mojom.h"
#include "ui/base/hit_test.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/views/window/non_client_view.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/public/cpp/window_properties.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/base/window_state_type.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/user_manager.h"
#include "google_apis/gaia/gaia_id.h"
#include "ui/aura/window.h"
#include "ui/events/test/event_generator.h"  // nogncheck
#endif

#if BUILDFLAG(IS_LINUX)
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/chrome_linux_ui_getter.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_helper.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_aura_linux.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/scrim_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_contents_view.h"
#include "chrome/browser/ui/views/picture_in_picture/document_pip_frame_view_linux.h"
#include "chrome/browser/ui/views/theme_profile_key.h"  // nogncheck
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/shadow_value.h"
#include "ui/linux/fake_linux_ui.h"
#include "ui/linux/linux_ui.h"
#include "ui/linux/linux_ui_getter.h"
#include "ui/linux/window_frame_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/view_utils.h"
#include "ui/views/window/frame_view_utils_linux.h"
#endif

namespace {

#if BUILDFLAG(IS_CHROMEOS)
constexpr char kTestUserEmail[] = "user@example.com";
#endif

blink::mojom::PictureInPictureWindowOptions MakePipOptions(
    bool disallow_return_to_opener) {
  blink::mojom::PictureInPictureWindowOptions opts;
  opts.width = 400;
  opts.height = 300;
  opts.disallow_return_to_opener = disallow_return_to_opener;
  opts.prefer_initial_window_placement = false;
  return opts;
}

gfx::Rect MakeDefaultInitialBounds() {
  return gfx::Rect(20, 30, 400, 300);
}

}  // namespace

class DocumentPipFrameViewTest : public ChromeViewsTestBase {
 public:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    test_views_delegate()->set_use_desktop_native_widgets(true);

#if BUILDFLAG(IS_CHROMEOS)
    ASSERT_TRUE(user_manager::UserManager::IsInitialized());
    auto* fake_user_manager = static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());

    const GaiaId kTestUserGaiaId("1111111111");
    auto account_id =
        AccountId::FromUserEmailGaiaId(kTestUserEmail, kTestUserGaiaId);
    fake_user_manager->AddUserWithAffiliationAndTypeAndProfile(
        account_id, /*is_affiliated=*/true, user_manager::UserType::kRegular,
        &profile_);
    fake_user_manager->LoginUser(account_id);
#endif  // BUILDFLAG(IS_CHROMEOS)

    opener_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    ASSERT_TRUE(opener_web_contents_);

    opener_host_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* web_view = opener_host_widget_->SetContentsView(
        std::make_unique<views::WebView>(&profile_));
    web_view->SetWebContents(opener_web_contents_.get());
    opener_host_widget_->Show();
  }

  void TearDown() override {
    opener_web_contents_.reset();
    opener_host_widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  content::WebContents* opener() { return opener_web_contents_.get(); }

  // Creates a DocumentPipHost and opens a PiP widget with the given option.
  // Returns the frame view from the widget.
  DocumentPipFrameView* CreatePipAndGetFrameView(
      bool disallow_return_to_opener) {
    DocumentPipHost::CreateForWebContents(opener());
    auto* host = DocumentPipHost::FromWebContents(opener());
    auto child =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    // Seed the PictureInPictureWindowManager's opener display, which production
    // sets via CalculateInitialPictureInPictureWindowBounds() before the host
    // is created (see
    // PictureInPictureWindowManager::EnterDocumentPictureInPicture).
    // DocumentPipFrameView::UpdateWindowBoundsForRequestedInnerSize(), run
    // during CreateAndShowPipWindow() below, CHECK()s that it is set.
    PictureInPictureWindowManager::GetInstance()
        ->CalculateInitialPictureInPictureWindowBounds(
            MakePipOptions(disallow_return_to_opener),
            display::Screen::Get()->GetPrimaryDisplay());
    host->CreateAndShowPipWindow(
        std::move(child), MakePipOptions(disallow_return_to_opener),
        MakeDefaultInitialBounds(), DocumentPipShowMode::kActivate);

    views::Widget* widget = host->GetWidget();
    EXPECT_TRUE(widget);
    auto* frame_view = widget->non_client_view()->frame_view();
    EXPECT_TRUE(frame_view);
    return static_cast<DocumentPipFrameView*>(frame_view);
  }

  views::ImageButton* GetBackToTabButton(DocumentPipFrameView* frame_view) {
    return frame_view->back_to_tab_button_;
  }

  views::ImageButton* GetCloseButton(DocumentPipFrameView* frame_view) {
    return frame_view->close_image_button_;
  }

  IconLabelBubbleView* GetOriginChip(DocumentPipFrameView* frame_view) {
    return frame_view->origin_chip_;
  }

  views::Label* GetWindowTitle(DocumentPipFrameView* frame_view) {
    return frame_view->window_title_;
  }

  int GetTopAreaHeight(DocumentPipFrameView* frame_view) {
    return frame_view->GetTopAreaHeight();
  }

  bool GetRenderActive(DocumentPipFrameView* frame_view) {
    return frame_view->animation_controller_->is_top_bar_active();
  }

  views::FlexLayoutView* GetButtonContainer(DocumentPipFrameView* frame_view) {
    return frame_view->button_container_view_;
  }

  const std::vector<raw_ptr<ContentSettingImageView>>& GetContentSettingViews(
      DocumentPipFrameView* frame_view) {
    return frame_view->content_setting_views_;
  }

  // Whether the "fade all buttons together" animation (used when no content-
  // setting icon is visible) is currently running.
  bool AllButtonsAnimationRunning(DocumentPipFrameView* frame_view) {
    return frame_view->animation_controller_->show_all_buttons_animation_
               .is_animating() ||
           frame_view->animation_controller_->hide_all_buttons_animation_
               .is_animating();
  }

  // Whether the per-button fade animations (used when a content-setting icon is
  // visible, so the camera can slide into the freed space) are running.
  bool PerButtonAnimationsRunning(DocumentPipFrameView* frame_view) {
    return frame_view->animation_controller_->show_back_to_tab_button_animation_
               .is_animating() ||
           frame_view->animation_controller_->hide_back_to_tab_button_animation_
               .is_animating() ||
           frame_view->animation_controller_->show_close_button_animation_
               .is_animating() ||
           frame_view->animation_controller_->hide_close_button_animation_
               .is_animating();
  }

  bool ShowPageInfo(DocumentPipFrameView* frame_view) {
    return frame_view->ShowPageInfo();
  }

  void OnMouseEnteredOrExitedWindow(DocumentPipFrameView* frame_view,
                                    bool entered) {
    frame_view->OnMouseEnteredOrExitedWindow(entered);
  }

  // Drives every running top-bar animation on `frame_view` straight to its end
  // via gfx::AnimationTestApi, so the button opacities and foreground color
  // settle deterministically without a live compositor. Reaches the private
  // animation members on the frame view's PipTopBarAnimationController through
  // the test's friendship with both classes.
  void StepTopBarAnimationsToEnd(DocumentPipFrameView* frame_view) {
    std::vector<gfx::Animation*> animations = {
        &frame_view->animation_controller_->top_bar_color_animation_,
        &frame_view->animation_controller_
             ->move_camera_button_to_left_animation_,
        &frame_view->animation_controller_
             ->move_camera_button_to_right_animation_,
        &frame_view->animation_controller_->show_all_buttons_animation_,
        &frame_view->animation_controller_->hide_all_buttons_animation_,
    };
    if (frame_view->back_to_tab_button_) {
      animations.push_back(&frame_view->animation_controller_
                                ->show_back_to_tab_button_animation_);
      animations.push_back(&frame_view->animation_controller_
                                ->hide_back_to_tab_button_animation_);
      animations.push_back(
          &frame_view->animation_controller_->show_close_button_animation_);
      animations.push_back(
          &frame_view->animation_controller_->hide_close_button_animation_);
    }
    const base::TimeTicks now = base::TimeTicks::Now();
    for (gfx::Animation* animation : animations) {
      if (!animation->is_animating()) {
        continue;
      }
      gfx::AnimationTestApi api(animation);
      api.SetStartTime(now);
      // Step well past the total 250ms animation duration to guarantee every
      // part of the multi-part button animations completes.
      api.Step(now + base::Milliseconds(500));
    }
  }

  // Overrides the computed malicious-content status, so the chip is
  // computed at DANGEROUS level.
  void SeedFakeSecurityState(
      security_state::MaliciousContentStatus malicious_content_status) {
    scoped_malicious_content_status_.emplace(malicious_content_status);
  }

  AutoPipSettingOverlayView* GetAutoPipOverlay(
      DocumentPipFrameView* frame_view) {
    return frame_view->auto_pip_setting_overlay_;
  }

  bool IsOverlayViewVisible(DocumentPipFrameView* frame_view) {
    return frame_view->IsOverlayViewVisible();
  }

  void UpdateOriginAndSecurity(DocumentPipFrameView* frame_view) {
    frame_view->UpdateOriginAndSecurity();
  }

  // Injects a real auto-PiP overlay onto the frame view the same way the
  // production ctor would (AddChildView + raw_ptr). The unit-test harness
  // creates the host directly (bypassing
  // EnterStandaloneDocumentPictureInPicture), so
  // PictureInPictureWindowManager::GetOverlayView() returns null; this lets the
  // overlay-dependent behaviors (layout, visibility coupling) be exercised
  // without the full auto-PiP embargo path, which is covered by browser tests.
  AutoPipSettingOverlayView* InjectAutoPipOverlay(
      DocumentPipFrameView* frame_view) {
    auto overlay = std::make_unique<AutoPipSettingOverlayView>(
        base::DoNothing(), GURL("https://example.com/"),
        frame_view->top_bar_container_view_, views::BubbleBorder::TOP_CENTER);
    frame_view->auto_pip_setting_overlay_ =
        frame_view->AddChildView(std::move(overlay));
    return frame_view->auto_pip_setting_overlay_;
  }

 protected:
#if BUILDFLAG(IS_LINUX)
  DocumentPipFrameViewLinux* CreateClassicLinuxFrame(
      bool supports_client_frame_shadow) {
    ThemeServiceFactory::GetForProfile(&profile_)->UseDefaultTheme();
    CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
    auto* host = DocumentPipHost::FromWebContents(opener());
    auto frame_view = std::make_unique<DocumentPipFrameViewLinux>(
        host, supports_client_frame_shadow);
    auto* frame = frame_view.get();
    host->GetWidget()->non_client_view()->SetFrameView(std::move(frame_view));
    frame->SetBoundsRect(gfx::Rect(620, 454));
    return frame;
  }
#endif

  content::RenderViewHostTestEnabler test_render_host_factories_;
  TestingProfile profile_;
  std::unique_ptr<views::Widget> opener_host_widget_;
  std::optional<chrome_security_state::ScopedMaliciousContentStatusForTesting>
      scoped_malicious_content_status_;
  std::unique_ptr<content::WebContents> opener_web_contents_;
};

// Back-to-tab button is present when disallow_return_to_opener is false.
TEST_F(DocumentPipFrameViewTest, BackToTabButtonPresent_WhenAllowed) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetBackToTabButton(frame_view));
}

// Back-to-tab button is absent when disallow_return_to_opener is true.
TEST_F(DocumentPipFrameViewTest, BackToTabButtonAbsent_WhenDisallowed) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/true);

  EXPECT_FALSE(GetBackToTabButton(frame_view));
}

// Close button is always present regardless of disallow_return_to_opener.
TEST_F(DocumentPipFrameViewTest, CloseButtonAlwaysPresent) {
  auto* frame_view_allowed =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  EXPECT_TRUE(GetCloseButton(frame_view_allowed));

  // Reset to create a second host.
  opener_web_contents_.reset();
  opener_web_contents_ =
      content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
  auto* web_view =
      static_cast<views::WebView*>(opener_host_widget_->GetContentsView());
  web_view->SetWebContents(opener_web_contents_.get());

  auto* frame_view_disallowed =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/true);
  EXPECT_TRUE(GetCloseButton(frame_view_disallowed));
}

// Window title exists.
TEST_F(DocumentPipFrameViewTest, WindowTitleExists) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetWindowTitle(frame_view));
}

// NonClientHitTest returns HTCLIENT for the close button bounds.
TEST_F(DocumentPipFrameViewTest, HitTestCloseButton_ReturnsClient) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  // Force layout so buttons have valid bounds.
  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  views::ImageButton* close_btn = GetCloseButton(frame_view);
  ASSERT_TRUE(close_btn);
  ASSERT_FALSE(close_btn->bounds().IsEmpty());

  // Convert the center of the close button to frame-view coordinates.
  gfx::Point center = close_btn->bounds().CenterPoint();
  views::View::ConvertPointToTarget(close_btn->parent(), frame_view, &center);

  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(center));
}

// NonClientHitTest returns HTCLIENT for the back-to-tab button bounds.
TEST_F(DocumentPipFrameViewTest, HitTestBackToTabButton_ReturnsClient) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  views::ImageButton* back_btn = GetBackToTabButton(frame_view);
  ASSERT_TRUE(back_btn);
  ASSERT_FALSE(back_btn->bounds().IsEmpty());

  gfx::Point center = back_btn->bounds().CenterPoint();
  views::View::ConvertPointToTarget(back_btn->parent(), frame_view, &center);

  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(center));
}

// NonClientHitTest returns HTCAPTION for the top bar area outside of buttons.
TEST_F(DocumentPipFrameViewTest, HitTestTopBar_ReturnsCaption) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  // Use the button container's left edge as the right boundary of the spacer
  // (not the close button, which is further right inside the container).
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  gfx::Point chip_right_pt(chip->GetMirroredBounds().right(),
                           chip->GetMirroredBounds().CenterPoint().y());
  views::View::ConvertPointToTarget(chip->parent(), frame_view, &chip_right_pt);

  views::FlexLayoutView* btn_container = GetButtonContainer(frame_view);
  ASSERT_TRUE(btn_container);
  gfx::Point container_left_pt(
      btn_container->GetMirroredBounds().x(),
      btn_container->GetMirroredBounds().CenterPoint().y());
  views::View::ConvertPointToTarget(btn_container->parent(), frame_view,
                                    &container_left_pt);

  // Pick the midpoint of the gap between the chip and the button container,
  // vertically centered in the 34px top bar.
  int spacer_x = (chip_right_pt.x() + container_left_pt.x()) / 2;
  ASSERT_GT(spacer_x, chip_right_pt.x());
  ASSERT_LT(spacer_x, container_left_pt.x());
  gfx::Point top_bar_point(spacer_x, GetTopAreaHeight(frame_view) - 17);

  EXPECT_EQ(HTCAPTION, frame_view->NonClientHitTest(top_bar_point));
}

// GetMinimumSize returns a positive size.
TEST_F(DocumentPipFrameViewTest, GetMinimumSize_IsPositive) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  gfx::Size min_size = frame_view->GetMinimumSize();
  EXPECT_GT(min_size.width(), 0);
  EXPECT_GT(min_size.height(), 0);
}

// GetMaximumSize is at least as large as GetMinimumSize.
TEST_F(DocumentPipFrameViewTest, GetMaximumSize_AtLeastMinimum) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->Show();

  gfx::Size min_size = frame_view->GetMinimumSize();
  gfx::Size max_size = frame_view->GetMaximumSize();
  EXPECT_GE(max_size.width(), min_size.width());
  EXPECT_GE(max_size.height(), min_size.height());
}

TEST_F(DocumentPipFrameViewTest, ChildDialogObserverResizesAndRestores) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  views::Widget* pip_widget = frame_view->GetWidget();
  ASSERT_TRUE(pip_widget);
  pip_widget->SetBounds(gfx::Rect(20, 30, 120, 80));
  const gfx::Rect original_bounds = pip_widget->GetWindowBoundsInScreen();

  auto child_contents = std::make_unique<views::View>();
  child_contents->SetPreferredSize(
      gfx::Size(original_bounds.width() + 50, original_bounds.height() + 50));
  auto child_delegate = std::make_unique<views::DialogDelegate>();
  child_delegate->SetModalType(ui::mojom::ModalType::kWindow);
  child_delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  child_delegate->SetContentsView(std::move(child_contents));
  std::unique_ptr<views::Widget> child_dialog(
      views::DialogDelegate::CreateDialogWidget(child_delegate.get(),
                                                gfx::NativeWindow(),
                                                pip_widget->GetNativeView()));

  child_dialog->Show();
  auto* host = DocumentPipHost::FromWebContents(opener());
  EXPECT_FALSE(host->IsChildResizePendingForTesting());

  EXPECT_TRUE(
      child_dialog->GetContentsView()->GetCanProcessEventsWithinSubtree());
  const gfx::Rect grown_bounds = pip_widget->GetWindowBoundsInScreen();
  EXPECT_GE(grown_bounds.width(), original_bounds.width());
  EXPECT_GE(grown_bounds.height(), original_bounds.height());
  EXPECT_NE(grown_bounds.size(), original_bounds.size());

  child_dialog->CloseNow();
  EXPECT_EQ(original_bounds.size(),
            pip_widget->GetWindowBoundsInScreen().size());
}

// CloseReason UMA defaults to kOther when no reason is set.
TEST_F(DocumentPipFrameViewTest, CloseReasonHistogram_DefaultsToOther) {
  base::HistogramTester histogram_tester;
  CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  // Closing without setting a reason records kOther.
  auto* host = DocumentPipHost::FromWebContents(opener());
  host->CloseContents(host->GetChildWebContents());

  histogram_tester.ExpectUniqueSample(
      "Media.DocumentPictureInPicture.CloseReason",
      DocumentPipFrameView::CloseReason::kOther, 1);
}

// CloseReason UMA records kCloseButton when set via set_close_reason().
TEST_F(DocumentPipFrameViewTest, CloseReasonHistogram_RecordsCloseButton) {
  base::HistogramTester histogram_tester;
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  frame_view->set_close_reason(DocumentPipFrameView::CloseReason::kCloseButton);
  auto* host = DocumentPipHost::FromWebContents(opener());
  host->CloseContents(host->GetChildWebContents());

  histogram_tester.ExpectUniqueSample(
      "Media.DocumentPictureInPicture.CloseReason",
      DocumentPipFrameView::CloseReason::kCloseButton, 1);
}

// CloseReason UMA records kBackToTabButton when set.
TEST_F(DocumentPipFrameViewTest, CloseReasonHistogram_RecordsBackToTabButton) {
  base::HistogramTester histogram_tester;
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  frame_view->set_close_reason(
      DocumentPipFrameView::CloseReason::kBackToTabButton);
  auto* host = DocumentPipHost::FromWebContents(opener());
  host->CloseContents(host->GetChildWebContents());

  histogram_tester.ExpectUniqueSample(
      "Media.DocumentPictureInPicture.CloseReason",
      DocumentPipFrameView::CloseReason::kBackToTabButton, 1);
}

// The origin chip and window title are present.
TEST_F(DocumentPipFrameViewTest, OriginChipPresent) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetOriginChip(frame_view));
  EXPECT_TRUE(GetWindowTitle(frame_view));
}

// The window title shows only the opener host, matching the browser-backed
// Document PiP frame.
TEST_F(DocumentPipFrameViewTest, WindowTitleShowsFormattedHost) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/some/path?query=1#fragment"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"example.com"),
            GetWindowTitle(frame_view)->GetText());
}

// When a browser-initiated navigation is pending in the opener, the PiP window
// title must show the opener's last committed URL rather than the pending URL
// (crbug.com/577272290).
TEST_F(DocumentPipFrameViewTest,
       WindowTitleUsesLastCommittedUrlWhenNavigationPending) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/page"));
  opener()->GetController().LoadURL(
      GURL("https://pending.example.org/"), content::Referrer(),
      ui::PAGE_TRANSITION_TYPED, /*extra_headers=*/std::string());
  ASSERT_TRUE(opener()->GetController().GetPendingEntry());
  ASSERT_EQ(GURL("https://pending.example.org/"), opener()->GetVisibleURL());

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"example.com"),
            GetWindowTitle(frame_view)->GetText());
}

// When opened from chrome://newtab (or an extension New Tab Page override whose
// virtual URL is chrome://newtab), the PiP window title displays the URL rather
// than hiding it like the omnibox does (crbug.com/577264504).
TEST_F(DocumentPipFrameViewTest, WindowTitleDisplaysNewTabPageUrl) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("chrome://newtab"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"chrome://newtab"),
            GetWindowTitle(frame_view)->GetText());
}

// The PiP window title always trims the URL after the hostname, even when the
// omnibox "Always show full URLs" preference is enabled.
TEST_F(DocumentPipFrameViewTest, WindowTitleIgnoresPreventUrlElisionsPref) {
  profile_.GetPrefs()->SetBoolean(omnibox::kPreventUrlElisionsInOmnibox, true);
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/some/path?query=1#fragment"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"example.com"),
            GetWindowTitle(frame_view)->GetText());
}

// HTTPS URLs head-elide so a long origin cannot be pushed out of view.
TEST_F(DocumentPipFrameViewTest, WindowTitleElidesHeadForHttps) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/some/path"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(gfx::ELIDE_HEAD, GetWindowTitle(frame_view)->GetElideBehavior());
}

// File URLs tail-elide (the file name/query is the spoofable part) and the chip
// shows the "File" security text, matching the browser-backed frame.
TEST_F(DocumentPipFrameViewTest, FileUrlTailElidesAndChipSaysFile) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("file:///home/user/movie.html"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(gfx::ELIDE_TAIL, GetWindowTitle(frame_view)->GetElideBehavior());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_OMNIBOX_FILE),
            GetOriginChip(frame_view)->GetText());
}

// Non-standard URLs with precursor origins (such as blob: URLs) display the
// precursor origin's host without any path, query, or fragment
// (crbug.com/581893387).
TEST_F(DocumentPipFrameViewTest, BlobUrlShowsPrecursorHostAndIgnoresFragment) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("blob:https://www.example.com/"
           "00000000-0000-0000-0000-000000000000#"
           "________________________________________accounts.google.com"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"example.com"),
            GetWindowTitle(frame_view)->GetText());
  EXPECT_EQ(gfx::ELIDE_HEAD, GetWindowTitle(frame_view)->GetElideBehavior());
}

// Non-HTTP/HTTPS URLs without precursor origins (such as standalone about:blank
// with a fragment) strip the fragment and tail-elide so that trailing text
// cannot spoof the origin (crbug.com/581893387).
TEST_F(DocumentPipFrameViewTest, AboutBlankStripsFragmentAndTailElides) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("about:blank#________________________________________example.com"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(std::u16string(u"about:blank"),
            GetWindowTitle(frame_view)->GetText());
  EXPECT_EQ(gfx::ELIDE_TAIL, GetWindowTitle(frame_view)->GetElideBehavior());
}

// A secure HTTPS page shows no security chip text (the lock icon alone conveys
// the secure state), mirroring the omnibox.
TEST_F(DocumentPipFrameViewTest, HttpsSecureUrlHasEmptyChipText) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetOriginChip(frame_view)->GetText().empty());
  EXPECT_EQ(GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING),
            GetOriginChip(frame_view)->GetInsets());
}

// A plain HTTP page reports the WARNING security level, so the chip shows the
// "Not secure" verbose text.
TEST_F(DocumentPipFrameViewTest, HttpWarningUrlChipSaysNotSecure) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("http://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_NOT_SECURE_VERBOSE_STATE),
            GetOriginChip(frame_view)->GetText());
  gfx::Insets expected = GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING);
  expected.set_right(
      expected.right() +
      GetLayoutConstant(
          LayoutConstant::kLocationBarPageInfoIconLabelExtraTrailingPadding));
  EXPECT_EQ(expected, GetOriginChip(frame_view)->GetInsets());
}

// A DANGEROUS page that fails the malware check shows the "Dangerous" verbose
// text on the chip.
TEST_F(DocumentPipFrameViewTest, DangerousMalwareUrlChipSaysDangerous) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://malware.test/"));
  SeedFakeSecurityState(security_state::MALICIOUS_CONTENT_STATUS_MALWARE);

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_DANGEROUS_VERBOSE_STATE),
            GetOriginChip(frame_view)->GetText());
  gfx::Insets expected = GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING);
  expected.set_left(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousLeadingPadding));
  expected.set_right(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousTrailingPadding));
  EXPECT_EQ(expected, GetOriginChip(frame_view)->GetInsets());
}

// A DANGEROUS page on the billing interstitial list carries its own UI, so the
// chip stays empty.
TEST_F(DocumentPipFrameViewTest, DangerousBillingUrlHasEmptyChipText) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://billing.test/"));
  SeedFakeSecurityState(security_state::MALICIOUS_CONTENT_STATUS_BILLING);

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetOriginChip(frame_view)->GetText().empty());
}

// A DANGEROUS page blocked by enterprise policy carries its own UI, so the chip
// stays empty.
TEST_F(DocumentPipFrameViewTest, DangerousManagedPolicyUrlHasEmptyChipText) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://policy.test/"));
  SeedFakeSecurityState(
      security_state::MALICIOUS_CONTENT_STATUS_MANAGED_POLICY_BLOCK);

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetOriginChip(frame_view)->GetText().empty());
}

// The origin chip label uses the security-chip color, like the browser-backed
// frame's LocationIconView, and does not follow the top-bar inactive fade.
TEST_F(DocumentPipFrameViewTest, OriginChipLabelUsesSecurityChipColor) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("file:///home/user/movie.html"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  const SkColor secure_color =
      chip->GetColorProvider()->GetColor(kColorOmniboxSecurityChipSecure);
  EXPECT_EQ(secure_color, chip->GetCurrentTextColor());

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/false);
  StepTopBarAnimationsToEnd(frame_view);
  ASSERT_FALSE(GetRenderActive(frame_view));
  EXPECT_EQ(secure_color, chip->GetCurrentTextColor());
}

// A "Dangerous" chip uses the security-chip text color, like LocationIconView.
TEST_F(DocumentPipFrameViewTest, DangerousChipLabelUsesSecurityChipTextColor) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://malware.test/"));
  SeedFakeSecurityState(security_state::MALICIOUS_CONTENT_STATUS_MALWARE);

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_EQ(l10n_util::GetStringUTF16(IDS_DANGEROUS_VERBOSE_STATE),
            chip->GetText());
  EXPECT_EQ(chip->GetColorProvider()->GetColor(kColorOmniboxSecurityChipText),
            chip->GetCurrentTextColor());
}

// The origin chip uses LocationIconView's page-info padding, with the extra
// trailing padding while a label is shown.
TEST_F(DocumentPipFrameViewTest, OriginChipBorderMatchesLocationIcon) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("file:///home/user/movie.html"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_FALSE(chip->GetText().empty());

  gfx::Insets expected = GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING);
  expected.set_right(
      expected.right() +
      GetLayoutConstant(
          LayoutConstant::kLocationBarPageInfoIconLabelExtraTrailingPadding));
  EXPECT_EQ(expected, chip->GetInsets());
}

// Without a label, the origin chip uses the plain page-info padding.
TEST_F(DocumentPipFrameViewTest, OriginChipBorderWithoutLabel) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_TRUE(chip->GetText().empty());

  EXPECT_EQ(GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING),
            chip->GetInsets());
}

// A "Dangerous" chip uses LocationIconView's dangerous-state padding.
TEST_F(DocumentPipFrameViewTest, DangerousOriginChipBorderMatchesLocationIcon) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://malware.test/"));
  SeedFakeSecurityState(security_state::MALICIOUS_CONTENT_STATUS_MALWARE);

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_FALSE(chip->GetText().empty());

  gfx::Insets expected = GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING);
  expected.set_left(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousLeadingPadding));
  expected.set_right(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousTrailingPadding));
  EXPECT_EQ(expected, chip->GetInsets());
}

// When the security level changes to DANGEROUS, the chip text slides in and
// stays visible after the animation, like LocationIconView.
TEST_F(DocumentPipFrameViewTest, AnimatedChipLabelStaysVisible) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://malware.test/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_TRUE(chip->GetText().empty());

  SeedFakeSecurityState(security_state::MALICIOUS_CONTENT_STATUS_MALWARE);
  UpdateOriginAndSecurity(frame_view);
  ASSERT_EQ(l10n_util::GetStringUTF16(IDS_DANGEROUS_VERBOSE_STATE),
            chip->GetText());
  ASSERT_TRUE(chip->is_animating_label());

  gfx::AnimationTestApi api(&chip->slide_animation_for_testing());
  const base::TimeTicks now = base::TimeTicks::Now();
  api.SetStartTime(now);
  api.Step(now + base::Seconds(1));

  EXPECT_FALSE(chip->is_animating_label());
  EXPECT_TRUE(chip->ShouldShowLabel());
  gfx::Insets expected = GetLayoutInsets(LOCATION_BAR_PAGE_INFO_ICON_PADDING);
  expected.set_left(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousLeadingPadding));
  expected.set_right(GetLayoutConstant(
      LayoutConstant::kLocationBarPageInfoIconDangerousTrailingPadding));
  EXPECT_EQ(expected, chip->GetInsets());
}

// The recompute after Widget::Init() grows the outer window by the non-client
// area (top bar + frame insets) so the requested inner web-contents size is
// preserved, rather than leaving the window one top-bar height too short.
TEST_F(DocumentPipFrameViewTest, OuterBoundsAccountForTopBar) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  views::Widget* widget = frame_view->GetWidget();
  ASSERT_TRUE(widget);

  // MakePipOptions() requests a 400x300 inner (web-contents) area.
  const gfx::Size outer = widget->GetWindowBoundsInScreen().size();
  EXPECT_GE(outer.width(), 400);
  EXPECT_GE(outer.height(), 300 + GetTopAreaHeight(frame_view));
}

// The security icon is populated from the opener's security state when the
// frame view is constructed.
TEST_F(DocumentPipFrameViewTest, OriginChipHasSecurityImage) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  EXPECT_FALSE(chip->GetImageContainerView()->GetPreferredSize().IsEmpty());
}

// NonClientHitTest returns HTCLIENT for the origin chip bounds (opens Page
// Info on click).
TEST_F(DocumentPipFrameViewTest, HitTestOriginChip_ReturnsClient) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  IconLabelBubbleView* chip = GetOriginChip(frame_view);
  ASSERT_TRUE(chip);
  ASSERT_FALSE(chip->bounds().IsEmpty());

  gfx::Point center = chip->bounds().CenterPoint();
  views::View::ConvertPointToTarget(chip->parent(), frame_view, &center);

  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(center));
}

// NonClientHitTest returns HTCAPTION for the window title bounds (draggable,
// matching browser-backed PiP behavior where the window title is draggable).
TEST_F(DocumentPipFrameViewTest, HitTestWindowTitle_ReturnsCaption) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  views::Label* window_title = GetWindowTitle(frame_view);
  ASSERT_TRUE(window_title);
  ASSERT_FALSE(window_title->bounds().IsEmpty());

  gfx::Point center = window_title->bounds().CenterPoint();
  views::View::ConvertPointToTarget(window_title->parent(), frame_view,
                                    &center);

  EXPECT_EQ(HTCAPTION, frame_view->NonClientHitTest(center));
}

// The frame renders the active state by default.
TEST_F(DocumentPipFrameViewTest, RenderActiveByDefault) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_TRUE(GetRenderActive(frame_view));
}

// Widget activation changes toggle the rendered active state.
TEST_F(DocumentPipFrameViewTest, WidgetActivationTogglesRenderState) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_FALSE(GetRenderActive(frame_view));

  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/true);
  EXPECT_TRUE(GetRenderActive(frame_view));
}

// The frame stays rendered active when the widget deactivates while the mouse
// is still inside the PiP window.
TEST_F(DocumentPipFrameViewTest, MouseInsideKeepsRenderActive) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/true);
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_TRUE(GetRenderActive(frame_view));

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/false);
  EXPECT_FALSE(GetRenderActive(frame_view));
}

class DocumentPipFrameViewActivationTest : public DocumentPipFrameViewTest {
 private:
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  // Emulate activation before SetUp creates any widgets; this unit test must
  // not depend on the desktop compositor granting activation.
  views::test::MockActivationController mock_activation_controller_;
#endif
};

TEST_F(DocumentPipFrameViewActivationTest,
       MouseExitDeactivatesTopBarWhileWidgetActive) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* widget = frame_view->GetWidget();
  widget->Activate();
  ASSERT_TRUE(widget->IsActive());

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/true);
  EXPECT_TRUE(GetRenderActive(frame_view));

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/false);
  EXPECT_TRUE(widget->IsActive());
  EXPECT_FALSE(GetRenderActive(frame_view));

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/true);
  EXPECT_TRUE(GetRenderActive(frame_view));
}

TEST_F(DocumentPipFrameViewTest, MouseExitKeepsTopBarActiveWithOverlay) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* overlay = InjectAutoPipOverlay(frame_view);
  ASSERT_TRUE(IsOverlayViewVisible(frame_view));

  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/false);
  EXPECT_TRUE(GetRenderActive(frame_view));

  overlay->SetVisible(false);
  OnMouseEnteredOrExitedWindow(frame_view, /*entered=*/false);
  EXPECT_FALSE(GetRenderActive(frame_view));
}

// Clicking the origin chip opens a Page Info bubble anchored to the PiP window.
TEST_F(DocumentPipFrameViewTest, ShowPageInfoOpensBubble) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->Show();

  ASSERT_FALSE(PageInfoBubbleViewBase::IsShowing(opener()));
  EXPECT_TRUE(ShowPageInfo(frame_view));

  views::BubbleDialogDelegateView* bubble =
      PageInfoBubbleViewBase::GetPageInfoBubbleForTesting(opener());
  ASSERT_TRUE(bubble);
  EXPECT_EQ(GetOriginChip(frame_view), bubble->GetAnchorView());

  bubble->GetWidget()->CloseNow();
}

// The camera/microphone content-setting icon is created and parented under the
// button container, to the left of the window-control buttons.
TEST_F(DocumentPipFrameViewTest, ContentSettingViewsPresent) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  const auto& content_setting_views = GetContentSettingViews(frame_view);
  ASSERT_EQ(1u, content_setting_views.size());
  EXPECT_EQ(GetButtonContainer(frame_view), content_setting_views[0]->parent());
}

// UpdateContentSettingsIcons() refreshes without crashing and leaves the media
// icon hidden when there is no active capture.
//
// TODO(crbug.com/515252142): The icon currently stays hidden because standalone
// PiP cannot yet grant media permissions (DocumentPipHost::
// RequestMediaAccessPermission returns PERMISSION_DENIED, so there is never an
// active capture). This GetVisible() expectation is temporary; once the
// standalone permission dialog is wired up, the icon should become
// visible while capture is active and this test should be updated accordingly.
TEST_F(DocumentPipFrameViewTest, UpdateContentSettingsIconsHidesIdleIcon) {
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  frame_view->UpdateContentSettingsIcons();

  const auto& content_setting_views = GetContentSettingViews(frame_view);
  ASSERT_EQ(1u, content_setting_views.size());
  EXPECT_FALSE(content_setting_views[0]->GetVisible());
}

// The content-setting icon's delegate reads from the opener WebContents and
// surfaces no Browser-backed bubble-model delegate (standalone PiP).
TEST_F(DocumentPipFrameViewTest, ContentSettingDelegateUsesOpener) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_EQ(opener(), frame_view->GetContentSettingWebContents());
  EXPECT_EQ(nullptr, frame_view->GetContentSettingBubbleModelDelegate());
  EXPECT_FALSE(frame_view->ShouldHideContentSettingImage());
}

// Deactivating the window fades the window-control buttons out (opacity 0)
// while keeping them laid out (their fixed-size wrappers reserve the space),
// and reactivating fades them back in. Mirrors
// PictureInPictureBrowserFrameView, which animates opacity rather than toggling
// visibility.
TEST_F(DocumentPipFrameViewTest, InactiveFadesOutWindowControlButtons) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  views::ImageButton* close_btn = GetCloseButton(frame_view);
  views::ImageButton* back_btn = GetBackToTabButton(frame_view);
  ASSERT_TRUE(close_btn);
  ASSERT_TRUE(back_btn);
  // The buttons paint to layers so their opacity can be animated.
  ASSERT_TRUE(close_btn->layer());
  ASSERT_TRUE(back_btn->layer());

  // Deactivating fades the buttons to opacity 0; they stay laid out/visible.
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(0.0f, close_btn->layer()->opacity());
  EXPECT_EQ(0.0f, back_btn->layer()->opacity());
  EXPECT_TRUE(close_btn->GetVisible());
  EXPECT_TRUE(back_btn->GetVisible());

  // Reactivating fades them back in to opacity 1.
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/true);
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(1.0f, close_btn->layer()->opacity());
  EXPECT_EQ(1.0f, back_btn->layer()->opacity());
}

// The top-bar foreground color fades between the active and inactive colors as
// the window activation state changes. Once an animation settles, the
// steady-state color surfaced to the origin chip matches the active/inactive
// state.
TEST_F(DocumentPipFrameViewTest, TopBarForegroundColorTracksActiveState) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* widget = frame_view->GetWidget();
  const auto* color_provider = widget->GetColorProvider();
  const SkColor active = color_provider->GetColor(kColorPipWindowForeground);
  const SkColor inactive =
      color_provider->GetColor(kColorPipWindowForegroundInactive);
  ASSERT_NE(active, inactive);

  // Active by default.
  EXPECT_EQ(active, frame_view->GetIconLabelBubbleSurroundingForegroundColor());

  // Deactivating settles on the inactive foreground.
  frame_view->OnWidgetActivationChanged(widget, /*active=*/false);
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(inactive,
            frame_view->GetIconLabelBubbleSurroundingForegroundColor());

  // Reactivating settles back on the active foreground.
  frame_view->OnWidgetActivationChanged(widget, /*active=*/true);
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(active, frame_view->GetIconLabelBubbleSurroundingForegroundColor());
}

// With no active media capture the content-setting icon is hidden, so the
// button container carries the symmetric "no camera" horizontal margin that
// keeps the window controls spaced consistently. Mirrors
// PictureInPictureBrowserFrameView::UpdateContentSettingsIcons.
TEST_F(DocumentPipFrameViewTest, ContentSettingsMarginWhenIconHidden) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  const auto& content_setting_views = GetContentSettingViews(frame_view);
  ASSERT_EQ(1u, content_setting_views.size());
  ASSERT_FALSE(content_setting_views[0]->GetVisible());

  const gfx::Insets* margins =
      GetButtonContainer(frame_view)->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(margins);
  EXPECT_EQ(gfx::Insets::VH(
                0, GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding)),
            *margins);
}

// When a content-setting (camera) icon is visible, the button container carries
// the asymmetric "with camera" margin, and activation changes drive the
// per-button fade animations (plus the camera slide) rather than the
// fade-all-buttons path used when no content-setting icon is shown. Mirrors
// PictureInPictureBrowserFrameView.
TEST_F(DocumentPipFrameViewTest,
       ContentSettingVisibleUsesPerButtonAnimationsAndMargin) {
  // Register PageSpecificContentSettings before navigating so it attaches to
  // the committed page, then seed active camera capture on the opener. This is
  // the only way to make the media content-setting icon visible in a unit test
  // (standalone PiP cannot grant media permissions itself yet).
  content_settings::PageSpecificContentSettings::CreateForWebContents(
      opener(),
      std::make_unique<PageSpecificContentSettingsDelegate>(opener()));
  // The delegate's UpdateLocationBar() records usage through this tracker, so
  // it must exist on the opener before any media-stream permission is set.
  permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(
      opener());
  content::WebContentsTester::For(opener())->NavigateAndCommit(
      GURL("https://www.example.com/"));

  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  content_settings::PageSpecificContentSettings* pscs =
      content_settings::PageSpecificContentSettings::GetForFrame(
          opener()->GetPrimaryMainFrame());
  ASSERT_TRUE(pscs);
  // Seed camera access that is also blocked at the site level. This test only
  // needs the icon to be visible so it can exercise the per-button animation +
  // margin path; it does not care whether the camera was allowed or blocked.
  //
  // Both flags are required, and they play different roles in
  // ContentSettingMediaImageModel::UpdateAndGetVisibility():
  //   - kCameraAccessed is the gate: the model only enters its camera display
  //     branch when IsCamAccessed() is true, so without it the icon stays
  //     hidden no matter what else is set.
  //   - kCameraBlocked is what makes visibility deterministic on macOS. There
  //     the system-level camera permission is kNotDetermined in unit tests,
  //     and an accessed-but-not-blocked camera is treated as a pending system
  //     prompt and hidden (IsCameraAccessPendingOnSystemLevelPrompt(), which
  //     fires only when the camera is *not* blocked at the site level). Adding
  //     kCameraBlocked sidesteps that macOS-only gate.
  pscs->OnMediaStreamPermissionSet(
      GURL("https://www.example.com/"),
      {content_settings::PageSpecificContentSettings::kCameraAccessed,
       content_settings::PageSpecificContentSettings::kCameraBlocked});

  // Refresh the icons now that camera capture is active; the icon becomes
  // visible and the button container adopts the "with camera" margin.
  frame_view->UpdateContentSettingsIcons();

  const auto& content_setting_views = GetContentSettingViews(frame_view);
  ASSERT_EQ(1u, content_setting_views.size());
  ASSERT_TRUE(content_setting_views[0]->GetVisible());

  const gfx::Insets* margins =
      GetButtonContainer(frame_view)->GetProperty(views::kMarginsKey);
  ASSERT_TRUE(margins);
  EXPECT_EQ(
      gfx::Insets::TLBR(
          0, 0, 0, GetLayoutConstant(LayoutConstant::kTabAfterTitlePadding)),
      *margins);

  views::ImageButton* close_btn = GetCloseButton(frame_view);
  views::ImageButton* back_btn = GetBackToTabButton(frame_view);
  ASSERT_TRUE(close_btn->layer());
  ASSERT_TRUE(back_btn->layer());

  // Deactivating drives the per-button hide animations (not the fade-all path),
  // because a content-setting icon is visible.
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_FALSE(AllButtonsAnimationRunning(frame_view));
  EXPECT_TRUE(PerButtonAnimationsRunning(frame_view));
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(0.0f, close_btn->layer()->opacity());
  EXPECT_EQ(0.0f, back_btn->layer()->opacity());
  // The camera icon slid right into the space vacated by the hidden buttons.
  EXPECT_GT(content_setting_views[0]->x(), 0);

  // Reactivating drives the per-button show animations and slides the camera
  // icon back to its resting position.
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/true);
  EXPECT_FALSE(AllButtonsAnimationRunning(frame_view));
  EXPECT_TRUE(PerButtonAnimationsRunning(frame_view));
  StepTopBarAnimationsToEnd(frame_view);
  EXPECT_EQ(1.0f, close_btn->layer()->opacity());
  EXPECT_EQ(1.0f, back_btn->layer()->opacity());
  EXPECT_EQ(0, content_setting_views[0]->x());
}

// must not report HTCLIENT over their (now hidden) bounds; the area falls
// through to the draggable caption instead.
TEST_F(DocumentPipFrameViewTest, HitTestCloseButton_InactiveReturnsCaption) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  views::ImageButton* close_btn = GetCloseButton(frame_view);
  ASSERT_TRUE(close_btn);
  ASSERT_FALSE(close_btn->bounds().IsEmpty());
  gfx::Point center = close_btn->bounds().CenterPoint();
  views::View::ConvertPointToTarget(close_btn->parent(), frame_view, &center);

  // Active: hits the close button.
  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(center));

  // Inactive: buttons hidden, so the same point is caption (draggable).
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_EQ(HTCAPTION, frame_view->NonClientHitTest(center));
}

// Without an AutoPictureInPictureTabHelper on the opener (the default harness),
// no auto-PiP overlay is created, so the accessor is null and the overlay is
// not reported visible.
TEST_F(DocumentPipFrameViewTest, AutoPipOverlayAbsent_WhenNoAutoPip) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);

  EXPECT_FALSE(GetAutoPipOverlay(frame_view));
  EXPECT_FALSE(IsOverlayViewVisible(frame_view));
}

// When present, the overlay is laid out over the contents area below the top
// bar (content_area - top_bar), matching PictureInPictureBrowserFrameView.
TEST_F(DocumentPipFrameViewTest, AutoPipOverlayLaidOutBelowTopBar) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  AutoPipSettingOverlayView* overlay = InjectAutoPipOverlay(frame_view);
  ASSERT_TRUE(overlay);

  auto* widget = frame_view->GetWidget();
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  widget->LayoutRootViewIfNecessary();

  EXPECT_EQ(frame_view->GetBoundsForClientView(), overlay->bounds());
}

#if BUILDFLAG(IS_LINUX)
namespace {

class TestWindowFrameProvider : public ui::WindowFrameProvider {
 public:
  explicit TestWindowFrameProvider(const gfx::RoundedCornersF& corner_radii)
      : corner_radii_(corner_radii) {}

  gfx::RoundedCornersF GetCornerRadiiDip() override { return corner_radii_; }
  bool IsTopFrameTranslucent() override { return false; }
  gfx::Insets GetFrameThicknessDip() override { return gfx::Insets(12); }
  int GetTopAreaMinHeightDip() override { return 24; }
  gfx::Insets GetTopAreaPaddingDip() override { return gfx::Insets(); }
  gfx::Insets GetTopAreaBorderDip() override { return gfx::Insets(); }
  void PaintWindowFrame(gfx::Canvas* canvas,
                        const gfx::Rect& rect,
                        int top_area_height,
                        bool focused,
                        const gfx::Insets& input_insets) override {}

 private:
  const gfx::RoundedCornersF corner_radii_;
};

class TestLinuxUiGetter : public ChromeLinuxUiGetter {
 public:
  ui::LinuxUiTheme* GetForWindow(aura::Window* window) override {
    return &linux_ui_;
  }
  ui::LinuxUiTheme* GetForProfile(const Profile* profile) override {
    return &linux_ui_;
  }

 private:
  class LinuxUiWithFrameProvider : public ui::FakeLinuxUi {
   public:
    ui::NativeTheme* GetNativeTheme() const override {
      return ui::NativeTheme::GetInstanceForNativeUi();
    }

    ui::WindowFrameProvider* GetWindowFrameProvider(ui::FrameType type,
                                                    bool solid_frame,
                                                    bool tiled,
                                                    bool maximized) override {
      return tiled ? &tiled_frame_provider_ : &frame_provider_;
    }

   private:
    TestWindowFrameProvider frame_provider_{gfx::RoundedCornersF(12)};
    TestWindowFrameProvider tiled_frame_provider_{gfx::RoundedCornersF()};
  };

  LinuxUiWithFrameProvider linux_ui_;
};

// Exposes the protected ThemeService API needed to switch the profile to the
// native Linux theme without a real GTK/QT UI.
class TestThemeServiceAuraLinux : public ThemeServiceAuraLinux {
 public:
  explicit TestThemeServiceAuraLinux(Profile* profile)
      : ThemeServiceAuraLinux(profile, GetThemeHelper()) {}

  void UseNativeTheme() {
    SetCustomDefaultTheme(base::MakeRefCounted<CustomThemeSupplier>(
        CustomThemeSupplier::ThemeType::kNativeX11));
  }

 private:
  static const ThemeHelper& GetThemeHelper() {
    static base::NoDestructor<ThemeHelper> helper;
    return *helper;
  }
};

}  // namespace

TEST_F(DocumentPipFrameViewTest, RefreshesFrameOnThemeChange) {
  TestLinuxUiGetter linux_ui_getter;
  auto* theme_service = static_cast<TestThemeServiceAuraLinux*>(
      ThemeServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<TestThemeServiceAuraLinux>(
                Profile::FromBrowserContext(context));
            service->Init();
            return service;
          })));
  theme_service->UseDefaultTheme();
  auto* frame = views::AsViewClass<DocumentPipFrameViewLinux>(
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false));
  base::ScopedClosureRunner close_pip(
      base::BindOnce(&DocumentPipHost::Close,
                     DocumentPipHost::FromWebContents(opener())->GetWeakPtr()));
  ASSERT_TRUE(frame);
  auto* widget = frame->GetWidget();
  const gfx::Insets classic_insets = frame->RestoredMirroredFrameBorderInsets();
  // The classic frame rounds its bottom corners only when the platform
  // supports a client-drawn shadow, and the scrim follows them.
  const float classic_bottom_radius =
      frame->GetRestoredClipRegion().radii(SkRRect::kLowerLeft_Corner).x();
  base::HistogramTester histogram_tester;

  auto* contents = views::AsViewClass<DocumentPipContentsView>(
      widget->widget_delegate()->GetContentsView());
  ASSERT_TRUE(contents);
  AutoPipSettingOverlayView* overlay = InjectAutoPipOverlay(frame);

  theme_service->UseNativeTheme();
  ASSERT_TRUE(theme_service->UsingSystemTheme());
  widget->ThemeChanged();
  ASSERT_EQ(frame, widget->non_client_view()->frame_view());
  EXPECT_EQ(gfx::Insets(12), frame->RestoredMirroredFrameBorderInsets());
  EXPECT_EQ(
      gfx::RoundedCornersF(0, 0, 12, 12),
      contents->dialog_scrim_for_testing()->layer()->rounded_corner_radii());
  EXPECT_EQ(gfx::RoundedCornersF(0, 0, 12, 12),
            overlay->layer()->rounded_corner_radii());
  EXPECT_TRUE(overlay->layer()->is_fast_rounded_corner());

  frame->SetTiled(true);
  EXPECT_EQ(SkVector::Make(0, 0),
            frame->GetRestoredClipRegion().radii(SkRRect::kUpperLeft_Corner));
  EXPECT_EQ(SkVector::Make(0, 0),
            frame->GetRestoredClipRegion().radii(SkRRect::kLowerLeft_Corner));
  EXPECT_TRUE(contents->dialog_scrim_for_testing()
                  ->layer()
                  ->rounded_corner_radii()
                  .IsEmpty());
  frame->SetTiled(false);
  EXPECT_EQ(SkVector::Make(12, 12),
            frame->GetRestoredClipRegion().radii(SkRRect::kUpperLeft_Corner));
  EXPECT_EQ(SkVector::Make(12, 12),
            frame->GetRestoredClipRegion().radii(SkRRect::kLowerLeft_Corner));
  EXPECT_EQ(SkVector::Make(12, 12),
            frame->GetRestoredClipRegion().radii(SkRRect::kLowerRight_Corner));
  EXPECT_EQ(
      gfx::RoundedCornersF(0, 0, 12, 12),
      contents->dialog_scrim_for_testing()->layer()->rounded_corner_radii());

  theme_service->UseDefaultTheme();
  widget->ThemeChanged();
  ASSERT_EQ(frame, widget->non_client_view()->frame_view());
  EXPECT_EQ(classic_insets, frame->RestoredMirroredFrameBorderInsets());
  EXPECT_EQ(SkVector::Make(classic_bottom_radius, classic_bottom_radius),
            frame->GetRestoredClipRegion().radii(SkRRect::kLowerLeft_Corner));
  EXPECT_EQ(
      gfx::RoundedCornersF(0, 0, classic_bottom_radius, classic_bottom_radius),
      contents->dialog_scrim_for_testing()->layer()->rounded_corner_radii());
  histogram_tester.ExpectTotalCount(
      "Media.DocumentPictureInPicture.CloseReason", 0);
}

TEST_F(DocumentPipFrameViewTest, LinuxWidgetUsesProfileTheme) {
  auto* frame = CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* widget = frame->GetWidget();
  EXPECT_EQ(&ThemeService::GetThemeProviderForProfile(&profile_),
            widget->GetThemeProvider());
  EXPECT_EQ(profile_.GetOriginalProfile(),
            GetThemeProfileForWindow(widget->GetNativeWindow()));
  auto* linux_ui_theme =
      ThemeServiceAuraLinux::GetLinuxUiThemeForProfile(&profile_);
  EXPECT_EQ(linux_ui_theme ? linux_ui_theme->GetNativeTheme()
                           : ui::NativeTheme::GetInstanceForNativeUi(),
            widget->GetNativeTheme());
  const auto key = widget->GetColorProviderKeyForTesting();
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark, key.color_mode);
  EXPECT_EQ(ui::ColorProviderKey::FrameType::kChromium, key.frame_type);
}

TEST_F(DocumentPipFrameViewTest, LinuxClassicFrameWithoutShadow) {
  auto* frame = CreateClassicLinuxFrame(/*supports_client_frame_shadow=*/false);

  EXPECT_EQ(gfx::Insets::TLBR(0, 4, 4, 4),
            frame->RestoredMirroredFrameBorderInsets());
  EXPECT_TRUE(frame->GetInputInsets().IsEmpty());
  EXPECT_EQ(gfx::Rect(4, 34, 612, 416), frame->GetBoundsForClientView());
  EXPECT_EQ(gfx::Rect(620, 454), frame->GetWindowBoundsForClientBounds(
                                     frame->GetBoundsForClientView()));
  const SkRRect clip = frame->GetRestoredClipRegion();
  EXPECT_EQ(SkRect::MakeWH(620, 454), clip.rect());
  const int radius = ChromeLayoutProvider::Get()->GetCornerRadiusMetric(
      views::Emphasis::kHigh);
  EXPECT_EQ(SkVector::Make(radius, radius),
            clip.radii(SkRRect::kUpperLeft_Corner));
  EXPECT_EQ(SkVector::Make(0, 0), clip.radii(SkRRect::kLowerLeft_Corner));
}

TEST_F(DocumentPipFrameViewTest, LinuxClassicFrameWithShadow) {
  auto* frame = CreateClassicLinuxFrame(/*supports_client_frame_shadow=*/true);

  const auto shadows = gfx::ShadowValue::MakeMdShadowValues(
      ChromeLayoutProvider::Get()->GetShadowElevationMetric(
          views::Emphasis::kMaximum));
  const gfx::Insets border = views::GetRestoredFrameBorderInsetsLinux(
      /*showing_shadow=*/true, /*tiled=*/false, gfx::Insets(4), shadows,
      gfx::Insets(10));
  EXPECT_EQ(border, frame->RestoredMirroredFrameBorderInsets());
  EXPECT_EQ(border, frame->GetInputInsets());
  const gfx::Rect client = frame->GetBoundsForClientView();
  EXPECT_EQ(border.left(), client.x());
  EXPECT_EQ(border.top() + 34, client.y());
  EXPECT_EQ(gfx::Rect(620, 454), frame->GetWindowBoundsForClientBounds(client));

  gfx::RectF expected_clip(frame->GetLocalBounds());
  expected_clip.Inset(gfx::InsetsF(border));
  const SkRRect clip = frame->GetRestoredClipRegion();
  EXPECT_EQ(expected_clip, gfx::SkRectToRectF(clip.rect()));
  // With a client-drawn shadow, all four corners are rounded.
  const int radius = ChromeLayoutProvider::Get()->GetCornerRadiusMetric(
      views::Emphasis::kHigh);
  EXPECT_EQ(SkVector::Make(radius, radius),
            clip.radii(SkRRect::kUpperLeft_Corner));
  EXPECT_EQ(SkVector::Make(radius, radius),
            clip.radii(SkRRect::kUpperRight_Corner));
  EXPECT_EQ(SkVector::Make(radius, radius),
            clip.radii(SkRRect::kLowerLeft_Corner));
  EXPECT_EQ(SkVector::Make(radius, radius),
            clip.radii(SkRRect::kLowerRight_Corner));
}
#endif

// IsOverlayViewVisible() reflects the overlay's own visibility.
TEST_F(DocumentPipFrameViewTest, IsOverlayViewVisible_TracksOverlayVisibility) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  AutoPipSettingOverlayView* overlay = InjectAutoPipOverlay(frame_view);
  ASSERT_TRUE(overlay);

  // A freshly added child view is visible by default.
  EXPECT_TRUE(IsOverlayViewVisible(frame_view));

  overlay->SetVisible(false);
  EXPECT_FALSE(IsOverlayViewVisible(frame_view));
}

// A visible auto-PiP overlay keeps the top bar rendered active even when the
// widget deactivates, so the Allow/Block prompt stays legible (matching
// PictureInPictureBrowserFrameView, which folds IsOverlayViewVisible() into the
// render-active computation). Hiding the overlay lets deactivation take effect.
TEST_F(DocumentPipFrameViewTest, AutoPipOverlayVisibleKeepsTopBarActive) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  AutoPipSettingOverlayView* overlay = InjectAutoPipOverlay(frame_view);
  ASSERT_TRUE(overlay);
  ASSERT_TRUE(IsOverlayViewVisible(frame_view));

  // Deactivating while the overlay is visible must not drop the active render
  // state (without the overlay this would go inactive, per
  // WidgetActivationTogglesRenderState).
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_TRUE(GetRenderActive(frame_view));

  // Once the overlay is hidden, the same deactivation drops the active state.
  overlay->SetVisible(false);
  frame_view->OnWidgetActivationChanged(frame_view->GetWidget(),
                                        /*active=*/false);
  EXPECT_FALSE(GetRenderActive(frame_view));
}

// OnWidgetDestroying nulls the overlay raw_ptr during teardown (the overlay is
// owned by the view tree, which is torn down after this hook), so no dangling
// pointer survives into ~DocumentPipFrameView.
TEST_F(DocumentPipFrameViewTest, OnWidgetDestroyingClearsAutoPipOverlay) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  ASSERT_TRUE(InjectAutoPipOverlay(frame_view));
  ASSERT_TRUE(GetAutoPipOverlay(frame_view));

  frame_view->OnWidgetDestroying(frame_view->GetWidget());

  EXPECT_FALSE(GetAutoPipOverlay(frame_view));
  EXPECT_FALSE(IsOverlayViewVisible(frame_view));
}

#if BUILDFLAG(IS_CHROMEOS)
class DocumentPipFrameViewAutoLayoutToggleTest
    : public DocumentPipFrameViewTest,
      public testing::WithParamInterface<bool> {
 public:
  DocumentPipFrameViewAutoLayoutToggleTest() {
    scoped_feature_list_.InitWithFeatureState(
        ash::features::kPipAutoLayoutToggle, GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// The Document PiP window enters the ash PiP state and has the pin button only
// when the feature is enabled.
TEST_P(DocumentPipFrameViewAutoLayoutToggleTest, EntersAshPipAndHasPinButton) {
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  aura::Window* window = frame_view->GetWidget()->GetNativeWindow();
  const bool enabled = GetParam();

  EXPECT_EQ(enabled, window->GetProperty(chromeos::kWindowStateTypeKey) ==
                         chromeos::WindowStateType::kPip);
  EXPECT_EQ(enabled, !!frame_view->GetPinButtonForTesting());
  const ash::PipParams* pip_params = window->GetProperty(ash::kPipParamsKey);
  if (enabled) {
    ASSERT_NE(nullptr, pip_params);
    // The auto layout is off (i.e. pinned) by default for Document PiP.
    EXPECT_EQ((ash::PipParams{.auto_layout = false,
                              .activatable = true,
                              .double_tap_to_resize = false}),
              *pip_params);
  } else {
    EXPECT_EQ(nullptr, pip_params);
  }
}

// The pin button toggles the auto layout mode of the window.
TEST_P(DocumentPipFrameViewAutoLayoutToggleTest, PinButtonTogglesAutoLayout) {
  if (!GetParam()) {
    GTEST_SKIP() << "The pin button only exists when the feature is enabled.";
  }
  auto* frame_view =
      CreatePipAndGetFrameView(/*disallow_return_to_opener=*/false);
  auto* widget = frame_view->GetWidget();
  widget->SetBounds({400, 300});
  widget->LayoutRootViewIfNecessary();
  aura::Window* window = widget->GetNativeWindow();

  views::ToggleImageButton* pin_button = frame_view->GetPinButtonForTesting();
  ASSERT_TRUE(pin_button);
  ASSERT_FALSE(pin_button->bounds().IsEmpty());

  // The pin button takes the input.
  gfx::Point center = pin_button->bounds().CenterPoint();
  views::View::ConvertPointToTarget(pin_button->parent(), frame_view, &center);
  EXPECT_EQ(HTCLIENT, frame_view->NonClientHitTest(center));

  ASSERT_NE(nullptr, window->GetProperty(ash::kPipParamsKey));
  EXPECT_FALSE(window->GetProperty(ash::kPipParamsKey)->auto_layout);
  EXPECT_TRUE(pin_button->GetToggled());

  ui::test::EventGenerator event_generator(window->GetRootWindow());
  event_generator.MoveMouseTo(pin_button->GetBoundsInScreen().CenterPoint());
  event_generator.ClickLeftButton();
  EXPECT_EQ((ash::PipParams{.auto_layout = true,
                            .activatable = true,
                            .double_tap_to_resize = false}),
            *window->GetProperty(ash::kPipParamsKey));
  EXPECT_FALSE(pin_button->GetToggled());

  event_generator.ClickLeftButton();
  EXPECT_EQ((ash::PipParams{.auto_layout = false,
                            .activatable = true,
                            .double_tap_to_resize = false}),
            *window->GetProperty(ash::kPipParamsKey));
  EXPECT_TRUE(pin_button->GetToggled());
}

INSTANTIATE_TEST_SUITE_P(All,
                         DocumentPipFrameViewAutoLayoutToggleTest,
                         testing::Bool());
#endif  // BUILDFLAG(IS_CHROMEOS)
