// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_view.h"

#include <memory>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/icu_test_util.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/widget/glic_loading_placeholder_view.h"
#include "chrome/browser/glic/widget/glic_widget.h"
#include "chrome/browser/glic/widget/inactive_view_controller.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/glic/glic_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_switches.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/test/draw_waiter_for_test.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/gesture_event_details.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {

class GlicViewTest : public ChromeViewsTestBase {
 public:
  GlicViewTest() = default;
  ~GlicViewTest() override = default;

  TestingProfile* profile() { return &profile_; }

 private:
  TestingProfile profile_;
};

class GlicViewPixelTest : public GlicViewTest {
 public:
  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kEnablePixelOutputInTests);
    GlicViewTest::SetUp();
  }

 private:
  base::test::ScopedCommandLine scoped_command_line_;
};

TEST_F(GlicViewTest, CanDragEnter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDragAndDropFileUpload,
                                 features::kGlicWebDragAndDropFileUpload},
                                {});

  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  content::DropData drop_data;
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Empty DropData should be rejected.
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));

  // DropData with files should be accepted.
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  EXPECT_TRUE(glic_view->CanDragEnter(nullptr, drop_data, ops));

  // DropData with file_contents (e.g., web image drag) should be accepted.
  drop_data.filenames.clear();
  drop_data.file_contents = {1, 2, 3, 4};
  EXPECT_TRUE(glic_view->CanDragEnter(nullptr, drop_data, ops));

  // DropData with URL alone (e.g., hyperlink without image bytes) should be
  // rejected.
  drop_data.file_contents.clear();
  drop_data.url_infos.emplace_back(GURL("https://example.com"),
                                   std::u16string());
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));

  // DropData with text should be rejected.
  drop_data.url_infos.clear();
  drop_data.text = u"test text";
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));

  // DropData with html should be rejected.
  drop_data.text.reset();
  drop_data.html = u"<b>test html</b>";
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicViewTest, CanDragEnter_WebDragDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kGlicDragAndDropFileUpload},
      /*disabled_features=*/{features::kGlicWebDragAndDropFileUpload});

  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  content::DropData drop_data;
  drop_data.file_contents = {1, 2, 3, 4};
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Should be rejected because kGlicWebDragAndDropFileUpload is disabled.
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicViewTest, CanDragEnter_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicDragAndDropFileUpload);

  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Should be rejected because the feature is disabled.
  EXPECT_FALSE(glic_view->CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicViewTest, UpdatesBackgroundColorOnThemeChange) {
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::TYPE_POPUP);
  params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
  widget->Init(std::move(params));

  auto* glic_view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr));

  // Trigger OnThemeChanged manually to simulate the view being notified.
  glic_view->OnThemeChanged();

  // Verify that a background has been set on the view.
  EXPECT_NE(glic_view->GetBackground(), nullptr);
}

class TestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  TestWebContentsDelegate() = default;
  ~TestWebContentsDelegate() override = default;
};

TEST_F(GlicViewTest, SetWebContents_ClearsOldDelegate) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  auto* wc_ptr = web_contents.get();

  EXPECT_EQ(wc_ptr->GetDelegate(), nullptr);

  glic_view->SetWebContents(wc_ptr);
  EXPECT_EQ(wc_ptr->GetDelegate(), glic_view.get());

  glic_view->SetWebContents(nullptr);
  EXPECT_EQ(wc_ptr->GetDelegate(), nullptr);
}

TEST_F(GlicViewTest, SetWebContents_DoesNotClearIfOverwritten) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  auto* wc_ptr = web_contents.get();

  glic_view->SetWebContents(wc_ptr);
  EXPECT_EQ(wc_ptr->GetDelegate(), glic_view.get());

  TestWebContentsDelegate other_delegate;
  wc_ptr->SetDelegate(&other_delegate);
  EXPECT_EQ(wc_ptr->GetDelegate(), &other_delegate);

  glic_view->SetWebContents(nullptr);
  EXPECT_EQ(wc_ptr->GetDelegate(), &other_delegate);
}

class TestEmbedderDelegate
    : public pwc::PrivilegedWebContents::EmbedderDelegate {
 public:
  TestEmbedderDelegate() = default;
  ~TestEmbedderDelegate() override = default;
};

class GlicViewPwcTest : public ChromeViewsTestBase {
 public:
  GlicViewPwcTest() {
    feature_list_.InitAndEnableFeature(features::kGlicDragAndDropFileUpload);
  }
  ~GlicViewPwcTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    SetFreCompleted(true);
    glic_view_ =
        std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);
    pwc_ = CreatePwc();
    glic_view_->SetWebContents(pwc_->web_contents());
  }

  void SetFreCompleted(bool completed) {
    profile()->GetPrefs()->SetInteger(
        prefs::kGlicCompletedFre,
        static_cast<int>(completed ? prefs::FreStatus::kCompleted
                                   : prefs::FreStatus::kNotStarted));
  }

  void TearDown() override {
    glic_view_.reset();
    pwc_.reset();
    ChromeViewsTestBase::TearDown();
  }

  std::unique_ptr<pwc::PrivilegedWebContents> CreatePwc() {
    auto policy_delegate = std::make_unique<pwc::FixedPwcPolicyDelegate>(
        std::vector<url::Origin>{test_origin()},
        std::vector<url::Origin>{test_origin()});
    return pwc::PrivilegedWebContents::Create(
        pwc::PrivilegedComponent::kGlic, profile(), std::move(policy_delegate));
  }

  TestingProfile* profile() { return &profile_; }
  url::Origin test_origin() const {
    return url::Origin::Create(GURL("https://pwc-test.example.com"));
  }
  GlicView* glic_view() { return glic_view_.get(); }
  pwc::PrivilegedWebContents* pwc() { return pwc_.get(); }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<pwc::PrivilegedWebContents> pwc_;
  std::unique_ptr<GlicView> glic_view_;
};

TEST_F(GlicViewPwcTest, SetWebContents_ClearsOldDelegate) {
  auto fresh_pwc = CreatePwc();
  EXPECT_EQ(fresh_pwc->embedder_delegate(), nullptr);

  auto view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);
  view->SetWebContents(fresh_pwc->web_contents());
  EXPECT_EQ(fresh_pwc->embedder_delegate(), view.get());

  view->SetWebContents(nullptr);
  EXPECT_EQ(fresh_pwc->embedder_delegate(), nullptr);
}

TEST_F(GlicViewPwcTest, SetWebContents_DoesNotClearIfOverwritten) {
  TestEmbedderDelegate other_delegate;
  EXPECT_EQ(pwc()->embedder_delegate(), glic_view());

  pwc()->SetEmbedderDelegate(&other_delegate);
  EXPECT_EQ(pwc()->embedder_delegate(), &other_delegate);

  glic_view()->SetWebContents(nullptr);
  EXPECT_EQ(pwc()->embedder_delegate(), &other_delegate);

  pwc()->SetEmbedderDelegate(nullptr);
}

TEST_F(GlicViewPwcTest, RestoresProfileColorProviderSourceOnDetachAndDestroy) {
  ui::MockOsSettingsProvider os_settings;
  os_settings.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(theme_service);
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  auto fresh_pwc = CreatePwc();
  content::WebContents* guest = fresh_pwc->web_contents();
  SetProfileColorProviderSource(profile(), guest);
  ASSERT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kLight);

  auto make_widget = [&](ui::ColorProviderKey::ColorMode color_mode) {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget->SetColorModeOverride(color_mode);
    GlicView* view = widget->SetContentsView(
        std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr));
    return std::make_pair(std::move(widget), view);
  };

  // 1. Detaching via SetWebContents(nullptr) restores the profile source so
  // destroying the widget does not fall back to OS Dark.
  {
    auto [widget, view] = make_widget(ui::ColorProviderKey::ColorMode::kDark);
    view->SetWebContents(guest);
    ASSERT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kDark);
    view->SetWebContents(nullptr);
    EXPECT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kLight);
    widget.reset();
    EXPECT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kLight);
  }

  // 2. Destroying GlicView directly while it still hosts the guest restores
  // the profile source before the widget is torn down.
  {
    auto [widget, view] = make_widget(ui::ColorProviderKey::ColorMode::kDark);
    view->SetWebContents(guest);
    ASSERT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kDark);
    widget.reset();
    EXPECT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kLight);
  }

  // 3. When another delegate has already taken over, detaching or destroying
  // the old GlicView does not overwrite the current ColorProviderSource.
  {
    auto [widget_a, view_a] =
        make_widget(ui::ColorProviderKey::ColorMode::kLight);
    auto other_widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    other_widget->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kDark);

    view_a->SetWebContents(guest);
    // Simulate another view taking over delegate and ColorProviderSource
    // ownership without attaching a second NativeViewHost to the same
    // WebContents simultaneously (which hits WebContentsViewMac's single-host
    // DCHECK on detach).
    TestEmbedderDelegate other_delegate;
    fresh_pwc->SetEmbedderDelegate(&other_delegate);
    guest->SetColorProviderSource(other_widget.get());
    ASSERT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kDark);

    view_a->SetWebContents(nullptr);
    widget_a.reset();
    EXPECT_EQ(guest->GetColorMode(), ui::ColorProviderKey::ColorMode::kDark);

    fresh_pwc->SetEmbedderDelegate(nullptr);
  }
}

TEST_F(GlicViewTest, CheckMediaAccessPermission_RoutesToDispatcher) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  glic_view->SetWebContents(web_contents.get());

  EXPECT_FALSE(web_contents->GetDelegate()->CheckMediaAccessPermission(
      web_contents->GetPrimaryMainFrame(),
      url::Origin::Create(GURL("https://example.com")),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
}

TEST_F(GlicViewPwcTest, CheckMediaAccessPermission_ForwardsFromPwc) {
  EXPECT_FALSE(pwc()->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      pwc()->web_contents()->GetPrimaryMainFrame(), test_origin(),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
}

content::MediaResponseCallback BindResultToFuture(
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult>& future) {
  return base::BindOnce(
      [](base::OnceCallback<void(blink::mojom::MediaStreamRequestResult)> cb,
         const blink::mojom::StreamDevicesSet& stream_devices_set,
         blink::mojom::MediaStreamRequestResult result,
         std::unique_ptr<content::MediaStreamUI> ui) {
        std::move(cb).Run(result);
      },
      future.GetCallback());
}

TEST_F(GlicViewTest, RequestMediaAccessPermission_RoutesToDispatcher) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(800, 600), nullptr);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  glic_view->SetWebContents(web_contents.get());

  content::MediaStreamRequest request(
      /*render_process_id=*/web_contents->GetPrimaryMainFrame()
          ->GetProcess()
          ->GetDeprecatedID(),
      /*render_frame_id=*/web_contents->GetPrimaryMainFrame()->GetRoutingID(),
      /*page_request_id=*/0,
      /*security_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*user_gesture=*/false,
      /*request_type=*/blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      /*audio_type=*/blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      /*video_type=*/blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);

  base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
  web_contents->GetDelegate()->RequestMediaAccessPermission(
      web_contents.get(), request, BindResultToFuture(future));
  // On ChromeOS, the test profile does not belong to the active user.
  EXPECT_EQ(
      future.Get(),
      BUILDFLAG(IS_CHROMEOS)
          ? blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM
          : blink::mojom::MediaStreamRequestResult::INVALID_SECURITY_ORIGIN);
}

TEST_F(GlicViewPwcTest, RequestMediaAccessPermission_ForwardsFromPwc) {
  content::MediaStreamRequest request(
      /*render_process_id=*/pwc()
          ->web_contents()
          ->GetPrimaryMainFrame()
          ->GetProcess()
          ->GetDeprecatedID(),
      /*render_frame_id=*/
      pwc()->web_contents()->GetPrimaryMainFrame()->GetRoutingID(),
      /*page_request_id=*/0,
      /*security_origin=*/test_origin(),
      /*user_gesture=*/false,
      /*request_type=*/blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      /*audio_type=*/blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      /*video_type=*/blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);

  base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
  pwc()->web_contents()->GetDelegate()->RequestMediaAccessPermission(
      pwc()->web_contents(), request, BindResultToFuture(future));
  // On ChromeOS, the test profile does not belong to the active user.
  EXPECT_EQ(
      future.Get(),
      BUILDFLAG(IS_CHROMEOS)
          ? blink::mojom::MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM
          : blink::mojom::MediaStreamRequestResult::INVALID_SECURITY_ORIGIN);
}

class TestFileSelectListener : public content::FileSelectListener {
 public:
  TestFileSelectListener() = default;

  bool file_selected() const { return file_selected_; }
  bool canceled() const { return canceled_; }

  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    file_selected_ = true;
  }

  void FileSelectionCanceled() override { canceled_ = true; }

 protected:
  ~TestFileSelectListener() override = default;

 private:
  bool file_selected_ = false;
  bool canceled_ = false;
};

class TestGlicViewForFileChooser : public GlicView {
 public:
  using GlicView::GlicView;

  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    last_rfh_ = render_frame_host;
    file_chooser_called_ = true;
    if (listener) {
      listener->FileSelectionCanceled();
    }
  }

  raw_ptr<content::RenderFrameHost> last_rfh_ = nullptr;
  bool file_chooser_called_ = false;
};

TEST_F(GlicViewPwcTest, RunFileChooser_ForwardsFromPwc) {
  auto test_view = std::make_unique<TestGlicViewForFileChooser>(
      profile(), gfx::Size(800, 600), nullptr);

  test_view->SetWebContents(pwc()->web_contents());
  ASSERT_EQ(pwc()->embedder_delegate(), test_view.get());

  content::RenderFrameHost* rfh = pwc()->web_contents()->GetPrimaryMainFrame();
  auto listener = base::MakeRefCounted<TestFileSelectListener>();
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;

  pwc()->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
  EXPECT_TRUE(test_view->file_chooser_called_);
  EXPECT_EQ(test_view->last_rfh_, rfh);
  EXPECT_TRUE(listener->canceled());
}

TEST_F(GlicViewPwcTest, CanDragEnter_ForwardsFromPwc) {
  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Forwards through PWC delegate to GlicView::CanDragEnter.
  EXPECT_TRUE(pwc()->web_contents()->GetDelegate()->CanDragEnter(
      pwc()->web_contents(), drop_data, ops));

  // Empty drop data returns false from GlicView::CanDragEnter.
  content::DropData empty_drop_data;
  EXPECT_FALSE(pwc()->web_contents()->GetDelegate()->CanDragEnter(
      pwc()->web_contents(), empty_drop_data, ops));
}

TEST_F(GlicViewPwcTest, CanDragEnter_RejectedBeforeFreCompleted) {
  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  SetFreCompleted(false);
  EXPECT_FALSE(
      glic_view()->CanDragEnter(pwc()->web_contents(), drop_data, ops));

  SetFreCompleted(true);
  EXPECT_TRUE(glic_view()->CanDragEnter(pwc()->web_contents(), drop_data, ops));
}

TEST_F(GlicViewPwcTest, DraggableRegionsChanged_ForwardsFromPwc) {
  std::vector<blink::mojom::DraggableRegionPtr> regions;
  auto region = blink::mojom::DraggableRegion::New();
  region->bounds = gfx::Rect(0, 0, 800, 50);
  region->draggable = true;
  regions.push_back(std::move(region));

  EXPECT_FALSE(glic_view()->IsPointWithinDraggableRegion(gfx::Point(10, 10)));

  // Forwards through PWC delegate to GlicView::DraggableRegionsChanged.
  pwc()->web_contents()->GetDelegate()->DraggableRegionsChanged(
      regions, pwc()->web_contents());

  EXPECT_TRUE(glic_view()->IsPointWithinDraggableRegion(gfx::Point(10, 10)));
  EXPECT_FALSE(glic_view()->IsPointWithinDraggableRegion(gfx::Point(10, 100)));
}

class TestGlicViewForWindowCreation : public GlicView {
 public:
  using GlicView::GlicView;

  bool HandleWindowCreation(content::RenderFrameHost* opener,
                            const GURL& target_url,
                            ui::mojom::WindowOpenDisposition disposition,
                            const blink::mojom::WindowFeatures& features,
                            bool user_gesture,
                            const url::Origin& initiator_origin) override {
    last_opener_ = opener;
    last_url_ = target_url;
    last_disposition_ = disposition;
    last_user_gesture_ = user_gesture;
    last_initiator_origin_ = initiator_origin;
    window_creation_called_ = true;
    return true;
  }

  raw_ptr<content::RenderFrameHost> last_opener_ = nullptr;
  GURL last_url_;
  ui::mojom::WindowOpenDisposition last_disposition_ =
      ui::mojom::WindowOpenDisposition::kUnknown;
  bool last_user_gesture_ = false;
  url::Origin last_initiator_origin_;
  bool window_creation_called_ = false;
};

TEST_F(GlicViewPwcTest, HandleWindowCreation_ForwardsFromPwc) {
  auto test_view = std::make_unique<TestGlicViewForWindowCreation>(
      profile(), gfx::Size(800, 600), nullptr);

  test_view->SetWebContents(pwc()->web_contents());
  ASSERT_EQ(pwc()->embedder_delegate(), test_view.get());

  content::RenderFrameHost* rfh = pwc()->web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  GURL target_url("https://example.com");
  const url::Origin initiator_origin =
      url::Origin::Create(GURL("https://initiator.example"));
  blink::mojom::WindowFeatures features;

  EXPECT_TRUE(pwc()->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_TRUE(test_view->window_creation_called_);
  EXPECT_EQ(test_view->last_opener_, rfh);
  EXPECT_EQ(test_view->last_url_, target_url);
  EXPECT_EQ(test_view->last_disposition_,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_TRUE(test_view->last_user_gesture_);
  EXPECT_EQ(test_view->last_initiator_origin_, initiator_origin);
  EXPECT_FALSE(rfh->HasTransientUserActivation());
}

TEST_F(GlicViewPwcTest, SetWebContents_InformsSize) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 700));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(500, 700), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  ASSERT_FALSE(view->GetContentsBounds().size().IsEmpty());
  view->SetWebContents(wc);
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view->GetContentsBounds().size());
}

TEST_F(GlicViewPwcTest, RenderFrameCreated_InformsSize) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 700));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(500, 700), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  content::RenderFrameHostTester::For(wc->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();

  ASSERT_FALSE(view->GetContentsBounds().size().IsEmpty());
  view->SetWebContents(wc);
  // Reset the size to simulate a newly created frame before sizing.
  wc->GetRenderWidgetHostView()->SetSize(gfx::Size(100, 100));
  ASSERT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(100, 100));

  view->RenderFrameCreated(wc->GetPrimaryMainFrame());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view->GetContentsBounds().size());
}

TEST_F(GlicViewPwcTest, RenderFrameHostChanged_InformsSize) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 500, 700));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(500, 700), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  ASSERT_FALSE(view->GetContentsBounds().size().IsEmpty());
  view->SetWebContents(wc);
  // Reset the size to simulate a newly created frame before sizing.
  wc->GetRenderWidgetHostView()->SetSize(gfx::Size(100, 100));
  ASSERT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(100, 100));

  view->RenderFrameHostChanged(nullptr, wc->GetPrimaryMainFrame());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view->GetContentsBounds().size());
}

TEST_F(GlicViewPwcTest, OnBoundsChanged_InformsSize) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 200, 300));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(200, 300), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  view->SetWebContents(wc);
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view->GetContentsBounds().size());
  EXPECT_EQ(view->GetContentsBounds().size(), gfx::Size(200, 300));

  widget->SetBounds(gfx::Rect(0, 0, 300, 400));
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view->GetContentsBounds().size());
  EXPECT_EQ(view->GetContentsBounds().size(), gfx::Size(300, 400));
}

TEST_F(GlicViewPwcTest, EmptyInitialSize_InformsSizeAfterLayout) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 200, 300));

  auto view = std::make_unique<GlicView>(profile(), gfx::Size(), nullptr);

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  view->SetWebContents(wc);

  auto* view_ptr = widget->SetContentsView(std::move(view));
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            view_ptr->GetContentsBounds().size());
  EXPECT_EQ(view_ptr->GetContentsBounds().size(), gfx::Size(200, 300));
}

TEST_F(GlicViewPwcTest,
       AutoResize_ClampsForwardsDeduplicatesAndSuppressesSetSize) {
  std::vector<gfx::Size> resized_sizes;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  ASSERT_TRUE(wc);
  ASSERT_TRUE(wc->GetRenderWidgetHostView());

  view->SetWebContents(wc);
  ASSERT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 300));

  view->SetAutoResizeCallback(base::BindRepeating(
      [](std::vector<gfx::Size>* sizes, const gfx::Size& new_size) {
        sizes->push_back(new_size);
      },
      &resized_sizes));

  view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
  EXPECT_TRUE(view->auto_resize_enabled());

  // On Aura, resizing the hosting Widget updates the NativeViewHost container
  // bounds (`GetVisibleViewportSize()`), whereas on macOS NativeViewHostMac
  // does not synchronously update `TestRenderWidgetHostView` bounds in unit
  // tests (leaving `GetVisibleViewportSize()` at `400x300`, directly
  // reflecting that `GlicView::UpdateWebContentsSize` suppressed
  // `rwhv->SetSize()`). Explicit `rwhv->SetSize()` overrides are also
  // suppressed on frame lifecycle hooks and on unattached `GlicView` bounds
  // changes while auto-resize is active.
  widget->SetBounds(gfx::Rect(0, 0, 400, 360));
  widget->LayoutRootViewIfNecessary();
#if defined(USE_AURA)
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 360));
#else
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 300));
#endif
  wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  view->RenderFrameHostChanged(nullptr, wc->GetPrimaryMainFrame());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(120, 120));
  content::RenderFrameHostTester::For(wc->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  view->RenderFrameCreated(wc->GetPrimaryMainFrame());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(120, 120));

  auto unattached_pwc = CreatePwc();
  content::WebContents* unattached_wc = unattached_pwc->web_contents();
  auto unattached_view =
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr);
  unattached_view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
  unattached_view->SetWebContents(unattached_wc);
  unattached_wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  unattached_view->SetSize(gfx::Size(400, 340));
  EXPECT_EQ(unattached_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(120, 120));

  // Normal resize within bounds forwards and deduplicates repeated sizes.
  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(400, 260));
  ASSERT_EQ(resized_sizes.size(), 1u);
  EXPECT_EQ(resized_sizes.back(), gfx::Size(400, 260));

  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(400, 260));
  EXPECT_EQ(resized_sizes.size(), 1u);

  // Re-applying identical auto-resize bounds preserves last_auto_resize_size_
  // so duplicate notifications stay suppressed.
  view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(400, 260));
  EXPECT_EQ(resized_sizes.size(), 1u);

  // Clamps sizes below min_size and above max_size.
  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(200, 50));
  ASSERT_EQ(resized_sizes.size(), 2u);
  EXPECT_EQ(resized_sizes.back(), gfx::Size(400, 100));

  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(600, 900));
  ASSERT_EQ(resized_sizes.size(), 3u);
  EXPECT_EQ(resized_sizes.back(), gfx::Size(400, 480));
}

TEST_F(GlicViewPwcTest,
       AutoResize_DisableRestoresExplicitSizingAndIgnoresCallbacks) {
  int callback_count = 0;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 350));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 350), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto fresh_pwc = CreatePwc();
  content::WebContents* wc = fresh_pwc->web_contents();
  view->SetWebContents(wc);

  view->SetAutoResizeCallback(base::BindRepeating(
      [](int* count, const gfx::Size&) { ++(*count); }, &callback_count));

  view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
  wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));

  view->DisableAutoResize();
  EXPECT_FALSE(view->auto_resize_enabled());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 350));

  wc->GetDelegate()->ResizeDueToAutoResize(wc, gfx::Size(400, 280));
  EXPECT_EQ(callback_count, 0);

  widget->SetBounds(gfx::Rect(0, 0, 400, 420));
  widget->LayoutRootViewIfNecessary();
  wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  view->RenderFrameHostChanged(nullptr, wc->GetPrimaryMainFrame());
  EXPECT_EQ(wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 420));
}

TEST_F(GlicViewPwcTest,
       AutoResize_NonPwcOverlayWebContentsStillReceivesSetSize) {
  int resize_count = 0;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr));
  widget->LayoutRootViewIfNecessary();

  view->SetAutoResizeCallback(base::BindRepeating(
      [](int* count, const gfx::Size&) { ++(*count); }, &resize_count));
  view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));

  // Attach a non-PWC WebContents (simulating chrome://glic/overlay during
  // DisplayState::kShowingOverlay). It must receive normal SetSize() updates.
  auto overlay_wc = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  ASSERT_EQ(pwc::PrivilegedWebContents::FromWebContents(overlay_wc.get()),
            nullptr);
  view->SetWebContents(overlay_wc.get());
  EXPECT_TRUE(view->auto_resize_enabled());
  EXPECT_EQ(overlay_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 300));

  widget->SetBounds(gfx::Rect(0, 0, 400, 420));
  widget->LayoutRootViewIfNecessary();
  overlay_wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  view->RenderFrameHostChanged(nullptr, overlay_wc->GetPrimaryMainFrame());
  EXPECT_EQ(overlay_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(400, 420));

  view->ResizeDueToAutoResize(overlay_wc.get(), gfx::Size(400, 250));
  EXPECT_EQ(resize_count, 0);

  // Swapping in the PWC guest activates auto-resize on the guest.
  auto fresh_pwc = CreatePwc();
  content::WebContents* guest_wc = fresh_pwc->web_contents();
  view->SetWebContents(guest_wc);
  guest_wc->GetDelegate()->ResizeDueToAutoResize(guest_wc, gfx::Size(400, 250));
  EXPECT_EQ(resize_count, 1);
}

TEST_F(GlicViewPwcTest,
       AutoResize_SetWebContentsNullptrAndDestructorDisableOnPwcRwhv) {
  // 1. Detaching via SetWebContents(nullptr) disables auto-resize on the PWC's
  // RWHV (syncing its viewport size) while keeping view->auto_resize_enabled().
  {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget->SetBounds(gfx::Rect(0, 0, 400, 350));
    auto* view = widget->SetContentsView(
        std::make_unique<GlicView>(profile(), gfx::Size(400, 350), nullptr));
    widget->LayoutRootViewIfNecessary();

    auto pwc1 = CreatePwc();
    content::WebContents* wc1 = pwc1->web_contents();
    view->SetWebContents(wc1);
    view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));

    widget->SetBounds(gfx::Rect(0, 0, 400, 380));
    widget->LayoutRootViewIfNecessary();
    wc1->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
    ASSERT_EQ(wc1->GetRenderWidgetHostView()->GetVisibleViewportSize(),
              gfx::Size(120, 120));

    view->SetWebContents(nullptr);
    EXPECT_TRUE(view->auto_resize_enabled());
    EXPECT_EQ(pwc1->embedder_delegate(), nullptr);
    EXPECT_EQ(wc1->GetRenderWidgetHostView()->GetVisibleViewportSize(),
              gfx::Size(400, 380));
  }

  // 2. Destroying GlicView while a PWC is still attached (e.g.
  // GlicFloatingUi::Close resetting glic_widget_) disables auto-resize on the
  // PWC's RWHV before clearing the embedder delegate.
  {
    auto pwc2 = CreatePwc();
    content::WebContents* wc2 = pwc2->web_contents();
    {
      auto widget =
          CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
      widget->SetBounds(gfx::Rect(0, 0, 400, 360));
      auto* view = widget->SetContentsView(
          std::make_unique<GlicView>(profile(), gfx::Size(400, 360), nullptr));
      widget->LayoutRootViewIfNecessary();

      view->SetWebContents(wc2);
      view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
      wc2->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
    }
    EXPECT_EQ(pwc2->embedder_delegate(), nullptr);
    EXPECT_EQ(wc2->GetRenderWidgetHostView()->GetVisibleViewportSize(),
              gfx::Size(400, 360));
  }
}

TEST_F(GlicViewPwcTest,
       AutoResize_ClampsInvalidBoundsGuardsInputAndResetsDedup) {
  std::vector<gfx::Size> resized_sizes;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr));
  widget->LayoutRootViewIfNecessary();

  auto pwc1 = CreatePwc();
  content::WebContents* wc1 = pwc1->web_contents();
  auto pwc2 = CreatePwc();
  content::WebContents* wc2 = pwc2->web_contents();
  view->SetWebContents(wc1);

  // Zero min dimensions clamp to 1 and inverted max_size clamps up to min_size.
  view->EnableAutoResize(gfx::Size(0, 0), gfx::Size(0, 0));

  // Notification before a callback is installed must not latch dedup state.
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(50, 50));

  view->SetAutoResizeCallback(base::BindRepeating(
      [](std::vector<gfx::Size>* sizes, const gfx::Size& new_size) {
        sizes->push_back(new_size);
      },
      &resized_sizes));

  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(50, 50));
  ASSERT_EQ(resized_sizes.size(), 1u);
  EXPECT_EQ(resized_sizes.back(), gfx::Size(1, 1));

  // Empty sizes and mismatched WebContents sources are ignored.
  view->EnableAutoResize(gfx::Size(200, 100), gfx::Size(150, 80));
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(0, 200));
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(400, 0));
  view->ResizeDueToAutoResize(wc2, gfx::Size(200, 100));
  EXPECT_EQ(resized_sizes.size(), 1u);

  // Inverted max_size (150x80 < 200x100) clamps to min_size (200x100).
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(300, 300));
  ASSERT_EQ(resized_sizes.size(), 2u);
  EXPECT_EQ(resized_sizes.back(), gfx::Size(200, 100));

  // Re-setting the same WebContents preserves dedup.
  view->SetWebContents(wc1);
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(300, 300));
  EXPECT_EQ(resized_sizes.size(), 2u);

  // Changing bounds, re-enabling after disable, and swapping PWCs each reset
  // dedup so a repeated size is re-emitted.
  view->EnableAutoResize(gfx::Size(200, 100), gfx::Size(400, 480));
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(200, 100));
  ASSERT_EQ(resized_sizes.size(), 3u);

  view->DisableAutoResize();
  view->EnableAutoResize(gfx::Size(200, 100), gfx::Size(400, 480));
  wc1->GetDelegate()->ResizeDueToAutoResize(wc1, gfx::Size(200, 100));
  ASSERT_EQ(resized_sizes.size(), 4u);

  view->SetWebContents(wc2);
  wc2->GetDelegate()->ResizeDueToAutoResize(wc2, gfx::Size(200, 100));
  ASSERT_EQ(resized_sizes.size(), 5u);
}

// WebContentsViewMac maintains a single `views_host_` and requires detaching
// the old WebView before attaching a new one.
#if !BUILDFLAG(IS_MAC)
TEST_F(
    GlicViewPwcTest,
    AutoResize_NonAutoResizingTakeoverBeforeOldDetachDisablesRwhvAutoResize) {
  int floating_resize_count = 0;
  auto floating_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  floating_widget->SetBounds(gfx::Rect(0, 0, 400, 300));
  auto* floating_view = floating_widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr));
  floating_widget->LayoutRootViewIfNecessary();

  floating_view->SetAutoResizeCallback(
      base::BindRepeating([](int* count, const gfx::Size&) { ++(*count); },
                          &floating_resize_count));

  auto fresh_pwc = CreatePwc();
  content::WebContents* pwc_wc = fresh_pwc->web_contents();
  floating_view->SetWebContents(pwc_wc);
  floating_view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));
  pwc_wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  ASSERT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(120, 120));

  // A non-auto-resizing GlicView (e.g. side panel) takes over the PWC before
  // the old floating GlicView detaches. It must disable auto-resize on the
  // RWHV and adopt the new view's bounds.
  auto side_panel_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  side_panel_widget->SetBounds(gfx::Rect(0, 0, 360, 500));
  auto* side_panel_view = side_panel_widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(360, 500), nullptr));
  side_panel_widget->LayoutRootViewIfNecessary();

  side_panel_view->SetWebContents(pwc_wc);
  EXPECT_FALSE(side_panel_view->auto_resize_enabled());
  EXPECT_EQ(fresh_pwc->embedder_delegate(), side_panel_view);
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(360, 500));

  // Detaching the old floating view afterwards must neither clear the new
  // view's embedder delegate nor overwrite its viewport size.
  floating_view->SetWebContents(nullptr);
  EXPECT_EQ(fresh_pwc->embedder_delegate(), side_panel_view);
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(360, 500));

  pwc_wc->GetDelegate()->ResizeDueToAutoResize(pwc_wc, gfx::Size(400, 260));
  EXPECT_EQ(floating_resize_count, 0);

  // Subsequent widget resizes on the new view continue updating the RWHV.
  side_panel_widget->SetBounds(gfx::Rect(0, 0, 380, 520));
  side_panel_widget->LayoutRootViewIfNecessary();
  pwc_wc->GetRenderWidgetHostView()->SetSize(gfx::Size(120, 120));
  side_panel_view->RenderFrameHostChanged(nullptr,
                                          pwc_wc->GetPrimaryMainFrame());
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(380, 520));
}

TEST_F(GlicViewPwcTest,
       AutoResize_StaleViewDoesNotReenableOrOverwriteAfterTakeoverAndDetach) {
  auto floating_view =
      std::make_unique<GlicView>(profile(), gfx::Size(400, 300), nullptr);

  auto fresh_pwc = CreatePwc();
  content::WebContents* pwc_wc = fresh_pwc->web_contents();
  floating_view->SetWebContents(pwc_wc);
  floating_view->EnableAutoResize(gfx::Size(400, 100), gfx::Size(400, 480));

  auto side_panel_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  side_panel_widget->SetBounds(gfx::Rect(0, 0, 360, 500));
  auto* side_panel_view = side_panel_widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(360, 500), nullptr));
  side_panel_widget->LayoutRootViewIfNecessary();

  // Side panel takes over the PWC while floating_view still observes it.
  side_panel_view->SetWebContents(pwc_wc);
  ASSERT_EQ(fresh_pwc->embedder_delegate(), side_panel_view);
  ASSERT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(360, 500));

  // Stale floating_view lifecycle/bounds updates must not take over or alter
  // the new view's RWHV size.
  floating_view->EnableAutoResize(gfx::Size(400, 120), gfx::Size(400, 520));
  floating_view->RenderFrameHostChanged(nullptr, pwc_wc->GetPrimaryMainFrame());
  content::RenderFrameHostTester::For(pwc_wc->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  floating_view->RenderFrameCreated(pwc_wc->GetPrimaryMainFrame());
  EXPECT_EQ(fresh_pwc->embedder_delegate(), side_panel_view);
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(360, 500));

  // Even after the side panel detaches (leaving embedder_delegate() null),
  // disabling auto-resize or detaching on the stale floating_view must not
  // overwrite the RWHV size with floating_view's old bounds.
  side_panel_view->SetWebContents(nullptr);
  ASSERT_EQ(fresh_pwc->embedder_delegate(), nullptr);
  pwc_wc->GetRenderWidgetHostView()->SetSize(gfx::Size(380, 520));
  ASSERT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(380, 520));

  floating_view->DisableAutoResize();
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(380, 520));

  floating_view->SetWebContents(nullptr);
  EXPECT_EQ(pwc_wc->GetRenderWidgetHostView()->GetVisibleViewportSize(),
            gfx::Size(380, 520));
}
#endif  // !BUILDFLAG(IS_MAC)

TEST_F(GlicViewTest, NativeLoadingPlaceholderFeaturePrecedence) {
  EXPECT_FALSE(features::IsGlicNativeLoadingPlaceholderEnabled());

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kGlicNativeLoadingPlaceholder);
    EXPECT_TRUE(features::IsGlicNativeLoadingPlaceholderEnabled());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicNativeLoadingPlaceholder, features::kGlicNoWebUiLoader},
        {});
    EXPECT_FALSE(features::IsGlicNativeLoadingPlaceholderEnabled());
  }
}

TEST_F(GlicViewTest, LoadingPlaceholder_SidePanelLayoutAndCloseCallback) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 700));

  int close_count = 0;
  auto* placeholder =
      widget->SetContentsView(std::make_unique<GlicLoadingPlaceholderView>(
          GlicLoadingPlaceholderView::Mode::kSidePanel,
          base::BindRepeating([](int* count) { ++(*count); }, &close_count),
          base::DoNothing()));
  widget->LayoutRootViewIfNecessary();

  EXPECT_EQ(placeholder->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kSidePanel);
  ASSERT_EQ(placeholder->block_count_for_testing(), 4u);
  for (size_t i = 0; i < placeholder->block_count_for_testing(); ++i) {
    views::View* block = placeholder->block_for_testing(i);
    ASSERT_NE(block, nullptr);
    EXPECT_FALSE(block->bounds().IsEmpty());
  }
  EXPECT_EQ(placeholder->block_for_testing(0)->bounds().size(),
            gfx::Size(78, 17));
  EXPECT_EQ(placeholder->block_for_testing(1)->bounds().size(),
            gfx::Size(78, 17));
  EXPECT_EQ(placeholder->block_for_testing(2)->bounds().size(),
            gfx::Size(380, 244));
  EXPECT_EQ(placeholder->block_for_testing(3)->bounds().size(),
            gfx::Size(380, 112));

  // Side panel placeholder is never draggable.
  EXPECT_FALSE(placeholder->IsPointWithinDraggableHeader(gfx::Point(20, 20)));

  // On a short side panel, p3 shrinks gracefully so p4 stays fully visible.
  widget->SetBounds(gfx::Rect(0, 0, 400, 260));
  widget->LayoutRootViewIfNecessary();
  EXPECT_LT(placeholder->block_for_testing(2)->bounds().height(), 244);
  EXPECT_EQ(placeholder->block_for_testing(3)->bounds().height(), 112);

  // Clicking the close button invokes the close callback.
  ASSERT_NE(placeholder->close_button_for_testing(), nullptr);
  views::test::ButtonTestApi(placeholder->close_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_EQ(close_count, 1);
}

TEST_F(GlicViewTest, LoadingPlaceholder_FloatingLayoutAndDraggableRegion) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 300));

  int close_count = 0;
  auto* placeholder =
      widget->SetContentsView(std::make_unique<GlicLoadingPlaceholderView>(
          GlicLoadingPlaceholderView::Mode::kFloating,
          base::BindRepeating([](int* count) { ++(*count); }, &close_count),
          base::DoNothing()));
  widget->LayoutRootViewIfNecessary();

  EXPECT_EQ(placeholder->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kFloating);
  ASSERT_EQ(placeholder->block_count_for_testing(), 3u);
  EXPECT_EQ(placeholder->block_for_testing(1)->bounds().size(),
            gfx::Size(80, 32));
  EXPECT_EQ(placeholder->block_for_testing(2)->bounds().size(),
            gfx::Size(32, 32));

  // Header left area is draggable; close button and body row are not.
  EXPECT_TRUE(placeholder->IsPointWithinDraggableHeader(gfx::Point(25, 20)));
  views::ImageButton* close_button = placeholder->close_button_for_testing();
  ASSERT_NE(close_button, nullptr);
  gfx::Point close_center = close_button->bounds().CenterPoint();
  views::View::ConvertPointToTarget(close_button->parent(), placeholder,
                                    &close_center);
  EXPECT_FALSE(placeholder->IsPointWithinDraggableHeader(close_center));

  gfx::Point second_row_point =
      placeholder->block_for_testing(1)->bounds().CenterPoint();
  views::View::ConvertPointToTarget(placeholder->block_for_testing(1)->parent(),
                                    placeholder, &second_row_point);
  EXPECT_FALSE(placeholder->IsPointWithinDraggableHeader(second_row_point));

  // Hiding disables header dragging.
  placeholder->SetVisible(false);
  EXPECT_FALSE(placeholder->IsPointWithinDraggableHeader(gfx::Point(25, 20)));

  views::test::ButtonTestApi(close_button).NotifyDefaultMouseClick();
  EXPECT_EQ(close_count, 1);
}

TEST_F(GlicViewTest, LoadingPlaceholder_PulseAnimationStaggerAndReset) {
  auto render_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 700));
  auto* placeholder =
      widget->SetContentsView(std::make_unique<GlicLoadingPlaceholderView>(
          GlicLoadingPlaceholderView::Mode::kSidePanel, base::DoNothing(),
          base::DoNothing()));
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  EXPECT_TRUE(placeholder->is_animating_for_testing());

  // At 200ms: p1 (0ms delay) and p2 (100ms delay) have started dimming, while
  // p3 (300ms delay) and p4 (500ms delay) are still at full 1.0 opacity.
  placeholder->ApplyAnimationElapsedForTesting(base::Milliseconds(200));
  EXPECT_LT(placeholder->block_for_testing(0)->layer()->opacity(), 1.0f);
  EXPECT_LT(placeholder->block_for_testing(1)->layer()->opacity(), 1.0f);
  EXPECT_GT(placeholder->block_for_testing(1)->layer()->opacity(),
            placeholder->block_for_testing(0)->layer()->opacity());
  EXPECT_FLOAT_EQ(placeholder->block_for_testing(2)->layer()->opacity(), 1.0f);
  EXPECT_FLOAT_EQ(placeholder->block_for_testing(3)->layer()->opacity(), 1.0f);

  // At 990ms (66% of 1500ms), p1 reaches the 0.6 trough while p4 has started.
  placeholder->ApplyAnimationElapsedForTesting(base::Milliseconds(990));
  EXPECT_NEAR(placeholder->block_for_testing(0)->layer()->opacity(), 0.6f,
              0.01f);
  EXPECT_LT(placeholder->block_for_testing(3)->layer()->opacity(), 1.0f);
  EXPECT_GE(placeholder->block_for_testing(3)->layer()->opacity(), 0.6f);

  // Hiding stops the animation and resets all block opacities to 1.0.
  placeholder->SetVisible(false);
  EXPECT_FALSE(placeholder->is_animating_for_testing());
  for (size_t i = 0; i < placeholder->block_count_for_testing(); ++i) {
    EXPECT_FLOAT_EQ(placeholder->block_for_testing(i)->layer()->opacity(),
                    1.0f);
  }
}

TEST_F(GlicViewTest, SetShowingLoadingPlaceholder_TogglesHolderAndForwards) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 500));
  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr));
  widget->LayoutRootViewIfNecessary();

  int close_count = 0;
  view->ConfigureLoadingPlaceholder(
      GlicLoadingPlaceholderView::Mode::kFloating,
      base::BindRepeating([](int* count) { ++(*count); }, &close_count),
      base::DoNothing());
  view->SetBackgroundRoundedCorners(gfx::RoundedCornersF(16.0f));

  EXPECT_FALSE(view->IsShowingLoadingPlaceholder());
  EXPECT_EQ(view->loading_placeholder_view_for_testing(), nullptr);
  EXPECT_TRUE(view->holder()->GetVisible());

  view->SetShowingLoadingPlaceholder(true);
  widget->LayoutRootViewIfNecessary();
  EXPECT_TRUE(view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(view->holder()->GetVisible());
  auto* placeholder = view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  EXPECT_TRUE(placeholder->GetVisible());
  EXPECT_EQ(placeholder->bounds(), view->GetContentsBounds());
  ASSERT_NE(placeholder->GetBackground(), nullptr);
  EXPECT_EQ(placeholder->GetBackground()->GetRoundedCornerRadii(),
            gfx::RoundedCornersF(16.0f));

  // Attaching WebContents while loading placeholder is active keeps holder()
  // hidden so the native WebContents view cannot occlude the placeholder.
  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  view->SetWebContents(web_contents.get());
  EXPECT_FALSE(view->holder()->GetVisible());

  // Floating draggable header forwards through
  // GlicView::IsPointWithinDraggableRegion.
  EXPECT_TRUE(view->IsPointWithinDraggableRegion(gfx::Point(25, 20)));
  EXPECT_FALSE(view->IsPointWithinDraggableRegion(gfx::Point(25, 100)));

  // Configuring borders/insets on `GlicView` sizes the placeholder to
  // `GetContentsBounds()` and translates draggable header coordinates. Keep
  // widget height <= 552dip so ChromeOS Ash's 800x600 display work area (minus
  // the 48dip shelf) does not clamp the widget height.
  view->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(4, 6, 8, 10)));
  widget->SetBounds(gfx::Rect(0, 0, 420, 500));
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(placeholder->bounds(), view->GetContentsBounds());
  EXPECT_EQ(placeholder->bounds(), gfx::Rect(6, 4, 404, 488));
  EXPECT_FALSE(view->IsPointWithinDraggableRegion(gfx::Point(25, 2)));
  EXPECT_TRUE(view->IsPointWithinDraggableRegion(gfx::Point(31, 24)));
  view->SetBorder(nullptr);
  widget->SetBounds(gfx::Rect(0, 0, 400, 500));
  widget->LayoutRootViewIfNecessary();

  // Theme changes resolve kColorGlicBackground and kColorGlicPlaceholderElem
  // cleanly in both light and dark modes.
  widget->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kLight);
  view->OnThemeChanged();
  const SkColor light_bg =
      placeholder->GetColorProvider()->GetColor(kColorGlicBackground);
  const SkColor light_elem =
      placeholder->GetColorProvider()->GetColor(kColorGlicPlaceholderElem);
  EXPECT_EQ(placeholder->GetBackground()->color().ResolveToSkColor(
                placeholder->GetColorProvider()),
            light_bg);
  EXPECT_EQ(placeholder->block_for_testing(0)
                ->GetBackground()
                ->color()
                .ResolveToSkColor(placeholder->GetColorProvider()),
            light_elem);

  widget->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kDark);
  view->OnThemeChanged();
  const SkColor dark_bg =
      placeholder->GetColorProvider()->GetColor(kColorGlicBackground);
  const SkColor dark_elem =
      placeholder->GetColorProvider()->GetColor(kColorGlicPlaceholderElem);
  EXPECT_NE(light_bg, dark_bg);
  EXPECT_NE(light_elem, dark_elem);
  EXPECT_EQ(placeholder->GetBackground()->color().ResolveToSkColor(
                placeholder->GetColorProvider()),
            dark_bg);
  EXPECT_EQ(placeholder->block_for_testing(0)
                ->GetBackground()
                ->color()
                .ResolveToSkColor(placeholder->GetColorProvider()),
            dark_elem);

  views::test::ButtonTestApi(placeholder->close_button_for_testing())
      .NotifyDefaultMouseClick();
  EXPECT_EQ(close_count, 1);

  // Dismissing the loading placeholder restores holder() visibility.
  view->SetShowingLoadingPlaceholder(false);
  EXPECT_FALSE(view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(placeholder->GetVisible());
  EXPECT_TRUE(view->holder()->GetVisible());

  view->SetWebContents(nullptr);
}

TEST_F(GlicViewPixelTest,
       SetShowingLoadingPlaceholder_ConfiguredHiddenBeforeWidgetAttach) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  // Mirrors GlicFloatingUi::CreateAndSetupWidget when detaching an already-
  // loaded panel: GlicView is constructed with non-empty initial_size,
  // ConfigureLoadingPlaceholder + SetShowingLoadingPlaceholder(false) run
  // before GlicView is attached to GlicWidget, and SetShowingLoadingPlaceholder
  // is toggled to true later on reload without a widget resize.
  auto detached_view =
      std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr);
  GlicView* view = detached_view.get();
  view->ConfigureLoadingPlaceholder(GlicLoadingPlaceholderView::Mode::kFloating,
                                    base::DoNothing(), base::DoNothing());
  view->SetShowingLoadingPlaceholder(false);
  EXPECT_EQ(view->loading_placeholder_view_for_testing(), nullptr);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  view->SetWebContents(web_contents.get());

  auto delegate =
      GlicWidget::CreateWidgetDelegate(std::move(detached_view), false);
  auto widget = GlicWidget::Create(delegate.get(), profile(),
                                   gfx::Rect(10, 10, 400, 500), GetContext());
  widget->Show();
  view->UpdateBackgroundColor();
  widget->SetColorModeOverride(ui::ColorProviderKey::ColorMode::kLight);
  // Also simulate SetDragResizeEnabled(true) called by PanelWillOpenComplete.
  delegate->SetCanResize(true);
  view->UpdateBackgroundColor();

  // Simulate guest reload transitioning into native loading without resizing.
  view->SetShowingLoadingPlaceholder(true);
  view->SetWebContents(nullptr);

  auto* placeholder = view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  ASSERT_NE(view->layer(), nullptr);
  ASSERT_NE(placeholder->layer(), nullptr);
  EXPECT_TRUE(placeholder->GetVisible());
  EXPECT_TRUE(placeholder->IsDrawn());
  EXPECT_TRUE(placeholder->layer()->visible());
  EXPECT_TRUE(placeholder->layer()->IsVisible());
  EXPECT_TRUE(placeholder->layer()->clip_rect().IsEmpty());
  EXPECT_EQ(placeholder->layer()->parent(), view->layer());
  EXPECT_EQ(placeholder->bounds(), view->GetContentsBounds());
  EXPECT_EQ(placeholder->layer()->bounds(), view->GetContentsBounds());

  ASSERT_EQ(placeholder->block_count_for_testing(), 3u);
  for (size_t i = 0; i < placeholder->block_count_for_testing(); ++i) {
    views::View* block = placeholder->block_for_testing(i);
    ASSERT_NE(block, nullptr) << "block " << i;
    ASSERT_NE(block->layer(), nullptr) << "block " << i;
    EXPECT_FALSE(block->bounds().IsEmpty()) << "block " << i;
    EXPECT_FALSE(block->layer()->bounds().IsEmpty()) << "block " << i;
    EXPECT_EQ(block->layer()->parent(), placeholder->layer()) << "block " << i;
    EXPECT_TRUE(block->layer()->visible()) << "block " << i;
    EXPECT_TRUE(block->layer()->IsVisible()) << "block " << i;
  }

  views::ImageButton* close_button = placeholder->close_button_for_testing();
  ASSERT_NE(close_button, nullptr);
  ASSERT_NE(close_button->layer(), nullptr);
  EXPECT_FALSE(close_button->bounds().IsEmpty());
  EXPECT_FALSE(close_button->layer()->bounds().IsEmpty());
  EXPECT_EQ(close_button->layer()->parent(), placeholder->layer());
  EXPECT_TRUE(close_button->layer()->visible());
  EXPECT_TRUE(close_button->layer()->IsVisible());

  ui::Compositor* compositor = widget->GetCompositor();
  ASSERT_NE(compositor, nullptr);
  base::test::TestFuture<std::unique_ptr<viz::CopyOutputResult>> copy_future;
  auto copy_request = std::make_unique<viz::CopyOutputRequest>(
      viz::CopyOutputRequest::ResultFormat::RGBA,
      viz::CopyOutputRequest::ResultDestination::kSystemMemory,
      copy_future.GetCallback());
  copy_request->set_result_task_runner(
      base::SequencedTaskRunner::GetCurrentDefault());
  view->layer()->RequestCopyOfOutput(std::move(copy_request));
  for (int i = 0; i < 2; ++i) {
    compositor->ScheduleFullRedraw();
    ui::DrawWaiterForTest::WaitForCompositingStarted(compositor);
  }

  std::unique_ptr<viz::CopyOutputResult> copy_result = copy_future.Take();
  ASSERT_NE(copy_result, nullptr);
  ASSERT_FALSE(copy_result->IsEmpty());
  auto scoped_bitmap = copy_result->ScopedAccessSkBitmap();
  SkBitmap bmp = scoped_bitmap.GetOutScopedBitmap();
  ASSERT_FALSE(bmp.drawsNothing());

  const SkColor bg_color =
      placeholder->GetColorProvider()->GetColor(kColorGlicBackground);
  const SkColor elem_color =
      placeholder->GetColorProvider()->GetColor(kColorGlicPlaceholderElem);
  gfx::Point p1_pt = placeholder->block_for_testing(0)->bounds().CenterPoint();
  views::View::ConvertPointToTarget(placeholder->block_for_testing(0)->parent(),
                                    view, &p1_pt);
  gfx::Point p2_pt = placeholder->block_for_testing(1)->bounds().CenterPoint();
  views::View::ConvertPointToTarget(placeholder->block_for_testing(1)->parent(),
                                    view, &p2_pt);
  const float scale_x = static_cast<float>(bmp.width()) / view->width();
  const float scale_y = static_cast<float>(bmp.height()) / view->height();
  auto sample_view_dip = [&](gfx::Point pt_in_view) {
    return bmp.getColor(base::ClampRound(pt_in_view.x() * scale_x),
                        base::ClampRound(pt_in_view.y() * scale_y));
  };
  EXPECT_EQ(sample_view_dip(gfx::Point(200, 300)), bg_color);
  EXPECT_EQ(sample_view_dip(p1_pt), elem_color);
  EXPECT_EQ(sample_view_dip(p2_pt), elem_color);
}

TEST_F(
    GlicViewTest,
    FloatingLoadingPlaceholderInitialFocusAvoidsCloseButtonFocusRingAndRestoresFocus) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  for (const bool force_accessible_only_close_button : {false, true}) {
    for (const bool keyboard_accessible : {false, true}) {
      SCOPED_TRACE(testing::Message()
                   << "force_accessible_only_close_button="
                   << force_accessible_only_close_button
                   << " keyboard_accessible=" << keyboard_accessible);
      auto detached_view =
          std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr);
      GlicView* view = detached_view.get();
      view->ConfigureLoadingPlaceholder(
          GlicLoadingPlaceholderView::Mode::kFloating, base::DoNothing(),
          base::DoNothing());
      view->SetShowingLoadingPlaceholder(true);

      auto delegate =
          GlicWidget::CreateWidgetDelegate(std::move(detached_view), false);
      auto widget = GlicWidget::Create(
          delegate.get(), profile(), gfx::Rect(10, 10, 400, 500), GetContext());
      widget->Show();
      widget->Activate();

      views::FocusManager* focus_manager = widget->GetFocusManager();
      ASSERT_NE(focus_manager, nullptr);
      focus_manager->SetKeyboardAccessible(keyboard_accessible);

      auto* placeholder = view->loading_placeholder_view_for_testing();
      ASSERT_NE(placeholder, nullptr);
      views::ImageButton* close_button =
          placeholder->close_button_for_testing();
      ASSERT_NE(close_button, nullptr);
      if (force_accessible_only_close_button) {
        close_button->SetFocusBehavior(
            views::View::FocusBehavior::ACCESSIBLE_ONLY);
      }
      auto* focus_ring = views::FocusRing::Get(close_button);
      ASSERT_NE(focus_ring, nullptr);

      // Initial activation (Widget::SetInitialFocus -> GlicView::RequestFocus)
      // focuses the placeholder surface rather than auto-focusing the Close
      // button, avoiding a spurious circular focus ring on open.
      view->RequestFocus();
      EXPECT_EQ(focus_manager->GetFocusedView(), placeholder);
      EXPECT_FALSE(focus_ring->ShouldPaintForTesting());

      // Keyboard Tab traversal reaches the Close button and paints its focus
      // ring whenever the button participates in Tab focus (always on
      // non-macOS, and on macOS ACCESSIBLE_ONLY when keyboard_accessible is
      // enabled).
      focus_manager->AdvanceFocus(/*reverse=*/false);
      const bool close_button_is_tab_focusable =
          close_button->IsFocusable() ||
          (keyboard_accessible &&
           close_button->GetViewAccessibility().IsAccessibilityFocusable());
      if (close_button_is_tab_focusable) {
        EXPECT_EQ(focus_manager->GetFocusedView(), close_button);
        EXPECT_TRUE(focus_ring->ShouldPaintForTesting());
      } else {
        EXPECT_EQ(focus_manager->GetFocusedView(), placeholder);
        EXPECT_FALSE(focus_ring->ShouldPaintForTesting());
      }

      // Swapping from native loading to a ready WebContents hands focus off to
      // GlicView cleanly instead of dropping focus when the placeholder hides.
      auto web_contents = content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
      view->SetWebContents(web_contents.get());
      view->SetShowingLoadingPlaceholder(false);
      EXPECT_TRUE(view->GetViewAccessibility().IsAccessibilityFocusable());
      EXPECT_EQ(focus_manager->GetFocusedView(), view);

      // Mid-session reload transitions back into native loading and detaches
      // the active WebContents, handing focus back to the placeholder surface
      // without painting a spurious focus ring on the Close button.
      view->SetShowingLoadingPlaceholder(true);
      view->SetWebContents(nullptr);
      EXPECT_FALSE(view->GetViewAccessibility().IsAccessibilityFocusable());
      EXPECT_EQ(focus_manager->GetFocusedView(), placeholder);
      EXPECT_FALSE(focus_ring->ShouldPaintForTesting());
    }
  }
}

TEST_F(GlicViewTest,
       LoadingPlaceholder_RtlMirroringAndDraggableHeaderExcludesCloseButton) {
  base::test::ScopedRestoreICUDefaultLocale scoped_rtl("he");
  ASSERT_TRUE(base::i18n::IsRTL());

  // 1. Side Panel RTL layout mirrors p1 to the physical right and Close button
  // to the physical left.
  {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget->SetBounds(gfx::Rect(0, 0, 400, 700));
    auto* placeholder =
        widget->SetContentsView(std::make_unique<GlicLoadingPlaceholderView>(
            GlicLoadingPlaceholderView::Mode::kSidePanel, base::DoNothing(),
            base::DoNothing()));
    widget->LayoutRootViewIfNecessary();

    views::ImageButton* close_button = placeholder->close_button_for_testing();
    ASSERT_NE(close_button, nullptr);
    EXPECT_EQ(close_button->GetMirroredBounds(), gfx::Rect(20, 12, 24, 24));
    EXPECT_EQ(placeholder->block_for_testing(0)->GetMirroredBounds().right(),
              400 - 12);
    EXPECT_LT(close_button->GetBoundsInScreen().right(),
              placeholder->block_for_testing(1)->GetBoundsInScreen().x());
  }

  // 2. Floating RTL layout mirrors Close button to physical (20, 12, 24x24)
  // and excludes that physical region from HTCAPTION dragging while allowing
  // dragging on the physical right side of the header.
  {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget->SetBounds(gfx::Rect(0, 0, 400, 300));
    int close_count = 0;
    auto* placeholder =
        widget->SetContentsView(std::make_unique<GlicLoadingPlaceholderView>(
            GlicLoadingPlaceholderView::Mode::kFloating,
            base::BindRepeating([](int* count) { ++(*count); }, &close_count),
            base::DoNothing()));
    widget->LayoutRootViewIfNecessary();

    views::ImageButton* close_button = placeholder->close_button_for_testing();
    ASSERT_NE(close_button, nullptr);
    EXPECT_EQ(close_button->GetMirroredBounds(), gfx::Rect(20, 12, 24, 24));

    const gfx::Point physical_close_center = views::View::ConvertPointToTarget(
        close_button, placeholder,
        close_button->GetLocalBounds().CenterPoint());
    EXPECT_EQ(physical_close_center, gfx::Point(32, 24));
    EXPECT_FALSE(
        placeholder->IsPointWithinDraggableHeader(physical_close_center));
    EXPECT_TRUE(placeholder->IsPointWithinDraggableHeader(gfx::Point(368, 24)));
  }
}

TEST_F(GlicViewTest,
       LoadingPlaceholder_FocusBehaviorHierarchyAndStoredFocusHandoff) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  auto detached_view =
      std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr);
  GlicView* view = detached_view.get();
  view->ConfigureLoadingPlaceholder(
      GlicLoadingPlaceholderView::Mode::kSidePanel, base::DoNothing(),
      base::DoNothing());
  view->SetShowingLoadingPlaceholder(true);

  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  view->SetWebContents(web_contents.get());

  auto delegate =
      GlicWidget::CreateWidgetDelegate(std::move(detached_view), false);
  auto widget = GlicWidget::Create(delegate.get(), profile(),
                                   gfx::Rect(10, 10, 400, 500), GetContext());
  widget->Show();
  widget->Activate();

  // Even when a WebContents is attached, GlicView itself is
  // unfocusable while covered by the native loading placeholder so keyboard Tab
  // traversal does not visit the hidden WebContents.
  EXPECT_EQ(view->GetFocusBehavior(), views::View::FocusBehavior::NEVER);
  EXPECT_FALSE(view->GetViewAccessibility().IsAccessibilityFocusable());

  view->RequestFocus();
  views::FocusManager* focus_manager = widget->GetFocusManager();
  ASSERT_NE(focus_manager, nullptr);
  EXPECT_FALSE(view->HasFocus());
  EXPECT_TRUE(view->HasFocusInHierarchy());

  // Reconfiguring the placeholder mode while focused preserves focus inside the
  // replacement placeholder without painting a focus ring on the Close button.
  view->ConfigureLoadingPlaceholder(GlicLoadingPlaceholderView::Mode::kFloating,
                                    base::DoNothing(), base::DoNothing());
  auto* placeholder = view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  EXPECT_EQ(focus_manager->GetFocusedView(), placeholder);
  EXPECT_TRUE(view->HasFocusInHierarchy());
  EXPECT_FALSE(views::FocusRing::Get(placeholder->close_button_for_testing())
                   ->ShouldPaintForTesting());

  // Simulate window deactivation storing focus on the placeholder; hiding the
  // placeholder transfers stored focus to GlicView and restores FocusBehavior.
  focus_manager->StoreFocusedView(/*clear_native_focus=*/true);
  ASSERT_EQ(focus_manager->GetFocusedView(), nullptr);
  ASSERT_EQ(focus_manager->GetStoredFocusView(), placeholder);

  view->SetShowingLoadingPlaceholder(false);
  EXPECT_NE(view->GetFocusBehavior(), views::View::FocusBehavior::NEVER);
  EXPECT_TRUE(view->GetViewAccessibility().IsAccessibilityFocusable());
  EXPECT_EQ(focus_manager->GetStoredFocusView(), view);

  view->SetWebContents(nullptr);
}

// When the placeholder hides before the guest WebContents attaches, focus is
// handed to the contents on attach, but only if the Glic widget is still
// active. Otherwise focusing would pull focus back from the window the user
// switched to.
TEST_F(GlicViewTest,
       LoadingPlaceholder_DeferredFocusRestoreOnlyWhenWidgetActive) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  for (const bool glic_still_active : {true, false}) {
    SCOPED_TRACE(testing::Message()
                 << "glic_still_active=" << glic_still_active);
    auto detached_view =
        std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr);
    GlicView* view = detached_view.get();
    view->ConfigureLoadingPlaceholder(
        GlicLoadingPlaceholderView::Mode::kFloating, base::DoNothing(),
        base::DoNothing());
    view->SetShowingLoadingPlaceholder(true);

    auto delegate =
        GlicWidget::CreateWidgetDelegate(std::move(detached_view), false);
    auto widget = GlicWidget::Create(delegate.get(), profile(),
                                     gfx::Rect(10, 10, 400, 500), GetContext());
    widget->Show();
    widget->Activate();
    views::FocusManager* focus_manager = widget->GetFocusManager();
    ASSERT_NE(focus_manager, nullptr);

    view->RequestFocus();
    ASSERT_EQ(focus_manager->GetFocusedView(),
              view->loading_placeholder_view_for_testing());

    // Loading ends while the placeholder has focus, but the guest WebContents
    // isn't attached yet, so the focus handoff is deferred.
    view->SetShowingLoadingPlaceholder(false);

    // The user switches to another window before the contents attach.
    std::unique_ptr<views::Widget> other_widget;
    if (!glic_still_active) {
      other_widget =
          CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
      other_widget->Show();
      other_widget->Activate();
      ASSERT_FALSE(widget->IsActive());
    }

    auto web_contents = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    view->SetWebContents(web_contents.get());

    if (glic_still_active) {
      EXPECT_TRUE(view->HasFocus());
    } else {
      // Glic doesn't take focus back; it focuses the contents when the user
      // returns to it.
      EXPECT_FALSE(view->HasFocus());
      EXPECT_FALSE(widget->IsActive());
      EXPECT_TRUE(other_widget->IsActive());
      EXPECT_EQ(focus_manager->GetStoredFocusView(), view);
    }

    view->SetWebContents(nullptr);
  }
}

namespace {

// Records the FocusManager's focus change reason for each focus change.
class FocusChangeReasonRecorder : public views::FocusChangeListener {
 public:
  explicit FocusChangeReasonRecorder(views::FocusManager* focus_manager)
      : focus_manager_(focus_manager) {
    focus_manager_->AddFocusChangeListener(this);
  }
  ~FocusChangeReasonRecorder() override {
    focus_manager_->RemoveFocusChangeListener(this);
  }

  void OnWillChangeFocus(views::View* focused_before,
                         views::View* focused_now) override {
    reasons_.push_back(focus_manager_->focus_change_reason());
  }

  const std::vector<views::FocusManager::FocusChangeReason>& reasons() const {
    return reasons_;
  }

 private:
  raw_ptr<views::FocusManager> focus_manager_;
  std::vector<views::FocusManager::FocusChangeReason> reasons_;
};

}  // namespace

// Hiding a focused placeholder must hand focus to the contents directly rather
// than by tab traversal, which would ask the page for its initial focus. If the
// page has nothing focusable, the renderer then replies with TakeFocus, which
// can re-activate Glic after the user has switched away.
TEST_F(GlicViewTest, LoadingPlaceholder_HideWithFocusDoesNotTraverseFocus) {
  content::RenderViewHostTestEnabler rvh_test_enabler;

  auto detached_view =
      std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr);
  GlicView* view = detached_view.get();
  view->ConfigureLoadingPlaceholder(GlicLoadingPlaceholderView::Mode::kFloating,
                                    base::DoNothing(), base::DoNothing());
  view->SetShowingLoadingPlaceholder(true);
  auto web_contents = content::WebContents::Create(
      content::WebContents::CreateParams(profile()));
  view->SetWebContents(web_contents.get());

  auto delegate =
      GlicWidget::CreateWidgetDelegate(std::move(detached_view), false);
  auto widget = GlicWidget::Create(delegate.get(), profile(),
                                   gfx::Rect(10, 10, 400, 500), GetContext());
  widget->Show();
  widget->Activate();
  views::FocusManager* focus_manager = widget->GetFocusManager();
  ASSERT_NE(focus_manager, nullptr);

  view->RequestFocus();
  ASSERT_EQ(focus_manager->GetFocusedView(),
            view->loading_placeholder_view_for_testing());

  FocusChangeReasonRecorder recorder(focus_manager);
  view->SetShowingLoadingPlaceholder(false);

  EXPECT_EQ(focus_manager->GetFocusedView(), view);
  EXPECT_THAT(recorder.reasons(),
              testing::Not(testing::Contains(
                  views::FocusManager::FocusChangeReason::kFocusTraversal)));

  view->SetWebContents(nullptr);
}

namespace {

gfx::Image CreateTestScreenshot(int width, int height) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(SK_ColorBLUE);
  bitmap.setImmutable();
  return gfx::Image::CreateFrom1xBitmap(bitmap);
}

}  // namespace

TEST_F(
    GlicViewTest,
    InactiveViewController_HiddenCaptureSkipsAnimationAndDefersResizeUntilShown) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 380, 500));
  widget->Show();

  InactiveViewController controller;
  views::View* root_view = widget->SetContentsView(controller.CreateView());
  widget->LayoutRootViewIfNecessary();
  root_view->SetVisible(false);

  ASSERT_GE(root_view->children().size(), 2u);
  auto* image_view =
      views::AsViewClass<views::ImageView>(root_view->children()[0]);
  views::View* scrim_view = root_view->children()[1];
  ASSERT_NE(image_view, nullptr);
  ASSERT_NE(scrim_view, nullptr);
  ASSERT_FALSE(image_view->IsDrawn());
  ASSERT_EQ(image_view->size(), gfx::Size(380, 500));

  controller.OnScreenshotCaptured(CreateTestScreenshot(760, 1000));

  // When not drawn, OnScreenshotCaptured must not start the 2s SlideAnimation,
  // must immediately set the scrim to its final opacity, and must defer image
  // resizing.
  const float final_opacity = scrim_view->layer()->opacity();
  EXPECT_GT(final_opacity, 0.0f);
  EXPECT_LT(final_opacity, 1.0f);
  EXPECT_TRUE(image_view->GetImageModel().IsEmpty());
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FLOAT_EQ(scrim_view->layer()->opacity(), final_opacity);

  // Making the view visible triggers OnViewVisibilityChanged and populates the
  // resized image.
  root_view->SetVisible(true);
  ASSERT_TRUE(image_view->IsDrawn());
  EXPECT_FALSE(image_view->GetImageModel().IsEmpty());
  EXPECT_EQ(image_view->GetImage().size(), gfx::Size(380, 500));
}

TEST_F(
    GlicViewTest,
    InactiveViewController_UnparentedCapturePopulatesWhenAddedToVisibleWidget) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  InactiveViewController controller;
  std::unique_ptr<views::View> owned_view = controller.CreateView();
  views::View* root_view = owned_view.get();

  ASSERT_GE(root_view->children().size(), 2u);
  auto* image_view =
      views::AsViewClass<views::ImageView>(root_view->children()[0]);
  views::View* scrim_view = root_view->children()[1];
  ASSERT_NE(image_view, nullptr);
  ASSERT_NE(scrim_view, nullptr);
  ASSERT_FALSE(image_view->IsDrawn());

  // Simulate screenshot arriving while the side panel container is cached and
  // detached from the widget during a tab switch.
  controller.OnScreenshotCaptured(CreateTestScreenshot(760, 1000));
  const float final_opacity = scrim_view->layer()->opacity();
  EXPECT_GT(final_opacity, 0.0f);
  EXPECT_LT(final_opacity, 1.0f);
  EXPECT_TRUE(image_view->GetImageModel().IsEmpty());
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FLOAT_EQ(scrim_view->layer()->opacity(), final_opacity);

  // Laying out while still detached from a widget should still defer resizing.
  root_view->SetBounds(0, 0, 380, 500);
  views::test::RunScheduledLayout(root_view);
  ASSERT_FALSE(image_view->IsDrawn());
  EXPECT_TRUE(image_view->GetImageModel().IsEmpty());

  // Attaching the already-sized view to a visible widget populates the image
  // via OnViewAddedToWidget.
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 380, 500));
  widget->Show();
  widget->SetContentsView(std::move(owned_view));
  ASSERT_TRUE(image_view->IsDrawn());
  EXPECT_FALSE(image_view->GetImageModel().IsEmpty());
  EXPECT_EQ(image_view->GetImage().size(), gfx::Size(380, 500));
}

TEST_F(
    GlicViewTest,
    InactiveViewController_DrawnCaptureAnimatesAndUpdatesImmediatelyAndStopsWhenHidden) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 380, 500));
  widget->Show();

  InactiveViewController controller;
  views::View* root_view = widget->SetContentsView(controller.CreateView());
  widget->LayoutRootViewIfNecessary();

  ASSERT_GE(root_view->children().size(), 2u);
  auto* image_view =
      views::AsViewClass<views::ImageView>(root_view->children()[0]);
  views::View* scrim_view = root_view->children()[1];
  ASSERT_NE(image_view, nullptr);
  ASSERT_NE(scrim_view, nullptr);
  ASSERT_TRUE(image_view->IsDrawn());

  // When drawn, OnScreenshotCaptured starts the animation from 0.0 opacity and
  // updates the image immediately.
  controller.OnScreenshotCaptured(CreateTestScreenshot(760, 1000));
  EXPECT_FLOAT_EQ(scrim_view->layer()->opacity(), 0.0f);
  EXPECT_FALSE(image_view->GetImageModel().IsEmpty());
  EXPECT_EQ(image_view->GetImage().size(), gfx::Size(380, 500));

  const gfx::ImageSkia initial_image = image_view->GetImage();
  ASSERT_FALSE(initial_image.isNull());

  // Origin-only moves while drawn must not trigger a redundant resize.
  root_view->SetBounds(10, 20, 380, 500);
  EXPECT_TRUE(image_view->GetImage().BackedBySameObjectAs(initial_image));
  root_view->SetBounds(0, 0, 380, 500);
  image_view->SetBounds(10, 20, 380, 500);
  EXPECT_TRUE(image_view->GetImage().BackedBySameObjectAs(initial_image));
  image_view->SetBounds(0, 0, 380, 500);
  EXPECT_TRUE(image_view->GetImage().BackedBySameObjectAs(initial_image));

  task_environment()->FastForwardBy(base::Milliseconds(500));
  const float mid_opacity = scrim_view->layer()->opacity();
  EXPECT_GT(mid_opacity, 0.0f);
  EXPECT_LT(mid_opacity, 1.0f);

  // Hiding the view while animating stops the animation and snaps scrim opacity
  // to its final value.
  root_view->SetVisible(false);
  const float final_opacity = scrim_view->layer()->opacity();
  EXPECT_GT(final_opacity, mid_opacity);
  EXPECT_LT(final_opacity, 1.0f);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FLOAT_EQ(scrim_view->layer()->opacity(), final_opacity);

  // Changing bounds while hidden and reverting before showing must not trigger
  // a redundant resize when shown.
  ASSERT_FALSE(image_view->IsDrawn());
  root_view->SetBounds(0, 0, 300, 400);
  ASSERT_EQ(image_view->size(), gfx::Size(300, 400));
  root_view->SetBounds(0, 0, 380, 500);
  ASSERT_EQ(image_view->size(), gfx::Size(380, 500));
  root_view->SetVisible(true);
  ASSERT_TRUE(image_view->IsDrawn());
  EXPECT_EQ(image_view->GetImage().size(), gfx::Size(380, 500));
  EXPECT_TRUE(image_view->GetImage().BackedBySameObjectAs(initial_image));

  // Changing bounds while hidden without reverting resizes the image when
  // shown.
  root_view->SetVisible(false);
  ASSERT_FALSE(image_view->IsDrawn());
  root_view->SetBounds(0, 0, 300, 400);
  ASSERT_EQ(image_view->size(), gfx::Size(300, 400));
  root_view->SetVisible(true);
  ASSERT_TRUE(image_view->IsDrawn());
  EXPECT_EQ(image_view->GetImage().size(), gfx::Size(300, 400));
  EXPECT_FALSE(image_view->GetImage().BackedBySameObjectAs(initial_image));
}

TEST_F(GlicViewTest,
       LoadingPlaceholderInteractionCallbackFiltersInputAndIgnoresCloseButton) {
  int close_count = 0;
  int interaction_count = 0;
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 400, 500));

  auto* view = widget->SetContentsView(
      std::make_unique<GlicView>(profile(), gfx::Size(400, 500), nullptr));
  view->ConfigureLoadingPlaceholder(
      GlicLoadingPlaceholderView::Mode::kSidePanel,
      base::BindRepeating([](int* count) { ++(*count); }, &close_count),
      base::BindRepeating([](int* count) { ++(*count); }, &interaction_count));
  view->SetShowingLoadingPlaceholder(true);
  widget->Show();
  widget->Activate();
  widget->LayoutRootViewIfNecessary();

  auto* placeholder = view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  views::ImageButton* close_button = placeholder->close_button_for_testing();
  ASSERT_NE(close_button, nullptr);
  views::View* block = placeholder->block_for_testing(0);
  ASSERT_NE(block, nullptr);

  auto widget_center = [](const views::View* target) {
    gfx::Point point = target->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToWidget(target, &point);
    return point;
  };

  // Clicking or tapping the close button invokes close_callback without
  // triggering interaction_callback.
  const gfx::Point close_pt = widget_center(close_button);
  ui::MouseEvent close_press(ui::EventType::kMousePressed,
                             gfx::PointF(close_pt), gfx::PointF(close_pt),
                             base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  ui::MouseEvent close_release(ui::EventType::kMouseReleased,
                               gfx::PointF(close_pt), gfx::PointF(close_pt),
                               base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                               ui::EF_LEFT_MOUSE_BUTTON);
  widget->OnMouseEvent(&close_press);
  widget->OnMouseEvent(&close_release);
  EXPECT_EQ(close_count, 1);
  EXPECT_EQ(interaction_count, 0);

  ui::GestureEvent close_tap(
      close_pt.x(), close_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTap));
  ui::GestureEvent close_end(
      close_pt.x(), close_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureEnd));
  widget->OnGestureEvent(&close_tap);
  widget->OnGestureEvent(&close_end);
  EXPECT_EQ(close_count, 2);
  EXPECT_EQ(interaction_count, 0);

  // Clicking a placeholder skeleton block bubbles up to the placeholder view.
  const gfx::Point block_pt = widget_center(block);
  ui::MouseEvent block_press(ui::EventType::kMousePressed,
                             gfx::PointF(block_pt), gfx::PointF(block_pt),
                             base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  widget->OnMouseEvent(&block_press);
  EXPECT_EQ(interaction_count, 1);

  // Scrolling with the mouse wheel over the placeholder counts as interaction.
  ui::MouseWheelEvent wheel_event(gfx::Vector2d(0, -120), gfx::PointF(block_pt),
                                  gfx::PointF(block_pt), base::TimeTicks::Now(),
                                  ui::EF_NONE, ui::EF_NONE);
  widget->OnMouseEvent(&wheel_event);
  EXPECT_EQ(interaction_count, 2);

  // Touch tap and scroll begin count, whereas tap down / gesture end do not.
  ui::GestureEvent surface_tap_down(
      block_pt.x(), block_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  widget->OnGestureEvent(&surface_tap_down);
  EXPECT_EQ(interaction_count, 2);

  ui::GestureEvent surface_tap(
      block_pt.x(), block_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureTap));
  widget->OnGestureEvent(&surface_tap);
  EXPECT_EQ(interaction_count, 3);

  ui::GestureEvent surface_end(
      block_pt.x(), block_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureEnd));
  widget->OnGestureEvent(&surface_end);
  EXPECT_EQ(interaction_count, 3);

  ui::GestureEvent surface_scroll(
      block_pt.x(), block_pt.y(), ui::EF_NONE, base::TimeTicks::Now(),
      ui::GestureEventDetails(ui::EventType::kGestureScrollBegin, 0.f, 10.f));
  widget->OnGestureEvent(&surface_scroll);
  EXPECT_EQ(interaction_count, 4);

  auto send_key = [&](ui::KeyboardCode key_code, int flags) {
    placeholder->RequestFocus();
    ASSERT_EQ(widget->GetFocusManager()->GetFocusedView(), placeholder);
    ui::KeyEvent key_event(ui::EventType::kKeyPressed, key_code, flags,
                           base::TimeTicks::Now());
    widget->OnKeyEvent(&key_event);
  };

  // Bare modifiers, focus/dismissal keys, and non-paste shortcut chords are
  // ignored.
  send_key(ui::VKEY_CONTROL, ui::EF_CONTROL_DOWN);
  send_key(ui::VKEY_MENU, ui::EF_ALT_DOWN);
  send_key(ui::VKEY_SHIFT, ui::EF_SHIFT_DOWN);
  send_key(ui::VKEY_ESCAPE, ui::EF_NONE);
  send_key(ui::VKEY_TAB, ui::EF_NONE);
  send_key(ui::VKEY_F6, ui::EF_NONE);
  send_key(ui::VKEY_T, ui::EF_CONTROL_DOWN);
  send_key(ui::VKEY_T, ui::EF_COMMAND_DOWN);
#if !BUILDFLAG(IS_MAC)
  send_key(ui::VKEY_A, ui::EF_ALT_DOWN);
#endif
  EXPECT_EQ(interaction_count, 4);

  // Regular keys, macOS Option-composed keys, and platform paste shortcuts
  // count as direct interaction.
  send_key(ui::VKEY_A, ui::EF_NONE);
  EXPECT_EQ(interaction_count, 5);

  int expected_count = 5;
#if BUILDFLAG(IS_MAC)
  send_key(ui::VKEY_3, ui::EF_ALT_DOWN);
  EXPECT_EQ(interaction_count, ++expected_count);
#endif

#if BUILDFLAG(IS_MAC)
  constexpr int kPasteFlag = ui::EF_COMMAND_DOWN;
#else
  constexpr int kPasteFlag = ui::EF_CONTROL_DOWN;
#endif
  send_key(ui::VKEY_V, kPasteFlag);
  EXPECT_EQ(interaction_count, ++expected_count);

  send_key(ui::VKEY_V, kPasteFlag | ui::EF_SHIFT_DOWN);
  EXPECT_EQ(interaction_count, ++expected_count);

  send_key(ui::VKEY_PASTE, ui::EF_NONE);
  EXPECT_EQ(interaction_count, ++expected_count);
}

TEST_F(GlicViewTest, SizeChangedCallbackRunsWithoutWebContents) {
  auto glic_view =
      std::make_unique<GlicView>(profile(), gfx::Size(384, 675), nullptr);
  ASSERT_EQ(glic_view->web_contents(), nullptr);

  int callback_count = 0;
  glic_view->SetSizeChangedCallback(base::BindRepeating(
      [](int* count) { ++(*count); }, base::Unretained(&callback_count)));

  glic_view->SetSize(gfx::Size(420, 880));
  EXPECT_EQ(callback_count, 1);

  // Move-only bounds changes without a size change should not fire.
  glic_view->SetBoundsRect(gfx::Rect(gfx::Point(25, 40), gfx::Size(420, 880)));
  EXPECT_EQ(callback_count, 1);

  glic_view->SetSize(gfx::Size(450, 920));
  EXPECT_EQ(callback_count, 2);
}

}  // namespace glic
