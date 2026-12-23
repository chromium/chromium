// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/pwc/privileged_web_contents.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/pwc/pwc_content_settings_policy.h"
#include "chrome/browser/pwc/pwc_permission_delegate.h"
#include "chrome/browser/pwc/test_support/test_pwc_permission_delegate.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/permission_util.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace pwc {
namespace {

std::unique_ptr<FixedPwcPolicyDelegate> MakeTestDelegate() {
  return std::make_unique<FixedPwcPolicyDelegate>(
      std::vector<url::Origin>{
          url::Origin::Create(GURL("https://pwc-test.example.com")),
          url::Origin::Create(GURL("https://navigation-only.example.com"))},
      std::vector<url::Origin>{
          url::Origin::Create(GURL("https://pwc-test.example.com"))});
}

using PrivilegedWebContentsTest = ChromeRenderViewHostTestHarness;

TEST_F(PrivilegedWebContentsTest, CreateOwnsAWebContents) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  ASSERT_TRUE(pwc);
  ASSERT_TRUE(pwc->web_contents());
  EXPECT_EQ(pwc->web_contents()->GetBrowserContext(), profile());
  EXPECT_EQ(pwc->component(), PrivilegedComponent::kTestComponent);
  EXPECT_EQ(pwc->policy().component(), PrivilegedComponent::kTestComponent);
  EXPECT_EQ(pwc->web_contents()->GetDelegate(), pwc.get());
}

TEST_F(PrivilegedWebContentsTest, UsesDefaultStoragePartition) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  content::RenderProcessHost* process =
      pwc->web_contents()->GetPrimaryMainFrame()->GetProcess();
  EXPECT_EQ(process->GetStoragePartition(),
            profile()->GetDefaultStoragePartition());
}

TEST_F(PrivilegedWebContentsTest, FromWebContentsRoundTrips) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  EXPECT_EQ(PrivilegedWebContents::FromWebContents(pwc->web_contents()),
            pwc.get());
}

TEST_F(PrivilegedWebContentsTest, FromWebContentsIsNullForOrdinaryContents) {
  // The harness's own WebContents is not owned by a PrivilegedWebContents.
  EXPECT_EQ(PrivilegedWebContents::FromWebContents(web_contents()), nullptr);
  EXPECT_EQ(PrivilegedWebContents::FromWebContents(nullptr), nullptr);
}

TEST_F(PrivilegedWebContentsTest, CreatesVisibleByDefault) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  EXPECT_EQ(pwc->web_contents()->GetVisibility(), content::Visibility::VISIBLE);
}

TEST_F(PrivilegedWebContentsTest, CreatesHiddenWhenInitiallyHidden) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate(),
      {.initially_hidden = true});
  EXPECT_EQ(pwc->web_contents()->GetVisibility(), content::Visibility::HIDDEN);
}

TEST_F(PrivilegedWebContentsTest, DisablesPrerendering) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  content::WebContents* web_contents = pwc->web_contents();
  // A privileged WebContents never supports prerendering: a prerendered page is
  // activated into the primary main frame without running navigation throttles,
  // which would let an off-allowlist page bypass PwcNavigationThrottle.
  EXPECT_EQ(
      content::PreloadingEligibility::kPreloadingUnsupportedByWebContents,
      web_contents->GetDelegate()->IsPrerender2Supported(
          *web_contents, content::PreloadingTriggerType::kSpeculationRule));
}

TEST_F(PrivilegedWebContentsTest, DestructionIsClean) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  pwc.reset();
  // No crash, and unrelated WebContents are unaffected.
  EXPECT_EQ(PrivilegedWebContents::FromWebContents(web_contents()), nullptr);
}

// Only agents can move into a tab.
TEST_F(PrivilegedWebContentsTest, ReleaseToTabRequiresAgent) {
  base::test::ScopedFeatureList feature_list(features::kAgentsPwcPanes);
  EXPECT_CHECK_DEATH(
      PrivilegedWebContents::ReleaseToTab(PrivilegedWebContents::Create(
          PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate())));
}

TEST_F(PrivilegedWebContentsTest, ReleaseToTabRequiresFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgentsPwcPanes);
  EXPECT_CHECK_DEATH(
      PrivilegedWebContents::ReleaseToTab(PrivilegedWebContents::Create(
          PrivilegedComponent::kAgent, profile(), MakeTestDelegate(),
          {.isolation_key = "agent"})));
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

class TestEmbedderDelegate : public PrivilegedWebContents::EmbedderDelegate {
 public:
  bool HandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override {
    last_keyboard_source_ = source;
    last_event_type_ = event.GetType();
    keyboard_event_count_++;
    return handle_keyboard_return_value_;
  }

  void ContentsZoomChange(bool zoom_in) override {
    last_zoom_in_ = zoom_in;
    zoom_change_count_++;
  }

  void DidChangeCloseSignalInterceptStatus() override {
    close_signal_intercept_status_change_count_++;
  }

  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override {
    last_media_request_source_ = web_contents;
    last_media_request_ = request;
    media_request_count_++;
    if (should_drop_media_callback_) {
      return;
    }
    std::move(callback).Run(blink::mojom::StreamDevicesSet(),
                            media_request_result_,
                            /*ui=*/nullptr);
  }

  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override {
    last_media_check_rfh_ = render_frame_host;
    last_media_check_origin_ = security_origin;
    last_media_check_type_ = type;
    media_check_count_++;
    return check_media_access_return_value_;
  }

  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    last_file_chooser_rfh_ = render_frame_host;
    last_file_chooser_mode_ = params.mode;
    file_chooser_count_++;
    if (should_drop_file_chooser_listener_) {
      return;
    }
    if (should_select_file_) {
      listener->FileSelected({}, base::FilePath(), params.mode);
    } else {
      listener->FileSelectionCanceled();
    }
  }

  content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
      content::WebContents* source,
      const input::NativeWebKeyboardEvent& event) override {
    last_pre_keyboard_source_ = source;
    last_pre_event_type_ = event.GetType();
    pre_keyboard_event_count_++;
    return pre_handle_keyboard_return_value_;
  }

  bool CanDragEnter(content::WebContents* source,
                    const content::DropData& data,
                    blink::DragOperationsMask operations_allowed) override {
    last_drag_source_ = source;
    last_drag_operations_allowed_ = operations_allowed;
    drag_enter_count_++;
    return can_drag_enter_return_value_;
  }

  void DraggableRegionsChanged(
      const std::vector<blink::mojom::DraggableRegionPtr>& regions,
      content::WebContents* contents) override {
    draggable_regions_count_++;
    last_draggable_regions_contents_ = contents;
    last_draggable_regions_size_ = regions.size();
  }

  void ResizeDueToAutoResize(content::WebContents* source,
                             const gfx::Size& new_size) override {
    auto_resize_count_++;
    last_auto_resize_source_ = source;
    last_auto_resize_size_ = new_size;
  }

  bool HandleWindowCreation(content::RenderFrameHost* opener,
                            const GURL& target_url,
                            ui::mojom::WindowOpenDisposition disposition,
                            const blink::mojom::WindowFeatures& features,
                            bool user_gesture,
                            const url::Origin& initiator_origin) override {
    last_window_creation_opener_ = opener;
    last_window_creation_url_ = target_url;
    last_window_creation_disposition_ = disposition;
    last_window_creation_user_gesture_ = user_gesture;
    last_window_creation_initiator_origin_ = initiator_origin;
    window_creation_count_++;
    return handle_window_creation_return_value_;
  }

  raw_ptr<content::WebContents> last_keyboard_source_ = nullptr;
  std::optional<blink::WebInputEvent::Type> last_event_type_;
  int keyboard_event_count_ = 0;
  bool handle_keyboard_return_value_ = true;
  std::optional<bool> last_zoom_in_;
  int zoom_change_count_ = 0;
  int close_signal_intercept_status_change_count_ = 0;

  raw_ptr<content::WebContents> last_media_request_source_ = nullptr;
  std::optional<content::MediaStreamRequest> last_media_request_;
  int media_request_count_ = 0;
  bool should_drop_media_callback_ = false;
  blink::mojom::MediaStreamRequestResult media_request_result_ =
      blink::mojom::MediaStreamRequestResult::OK;

  raw_ptr<content::RenderFrameHost> last_media_check_rfh_ = nullptr;
  std::optional<url::Origin> last_media_check_origin_;
  std::optional<blink::mojom::MediaStreamType> last_media_check_type_;
  int media_check_count_ = 0;
  bool check_media_access_return_value_ = true;

  raw_ptr<content::RenderFrameHost> last_file_chooser_rfh_ = nullptr;
  std::optional<blink::mojom::FileChooserParams::Mode> last_file_chooser_mode_;
  int file_chooser_count_ = 0;
  bool should_drop_file_chooser_listener_ = false;
  bool should_select_file_ = false;

  raw_ptr<content::WebContents, DisableDanglingPtrDetection> last_drag_source_ =
      nullptr;
  std::optional<blink::DragOperationsMask> last_drag_operations_allowed_;
  int drag_enter_count_ = 0;
  bool can_drag_enter_return_value_ = true;

  raw_ptr<content::WebContents, DisableDanglingPtrDetection>
      last_draggable_regions_contents_ = nullptr;
  size_t last_draggable_regions_size_ = 0;
  int draggable_regions_count_ = 0;

  raw_ptr<content::WebContents> last_auto_resize_source_ = nullptr;
  std::optional<gfx::Size> last_auto_resize_size_;
  int auto_resize_count_ = 0;

  raw_ptr<content::WebContents, DisableDanglingPtrDetection>
      last_pre_keyboard_source_ = nullptr;
  std::optional<blink::WebInputEvent::Type> last_pre_event_type_;
  int pre_keyboard_event_count_ = 0;
  content::KeyboardEventProcessingResult pre_handle_keyboard_return_value_ =
      content::KeyboardEventProcessingResult::HANDLED;

  raw_ptr<content::RenderFrameHost> last_window_creation_opener_ = nullptr;
  GURL last_window_creation_url_;
  ui::mojom::WindowOpenDisposition last_window_creation_disposition_ =
      ui::mojom::WindowOpenDisposition::kUnknown;
  bool last_window_creation_user_gesture_ = false;
  url::Origin last_window_creation_initiator_origin_;
  int window_creation_count_ = 0;
  bool handle_window_creation_return_value_ = true;
};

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

TEST_F(PrivilegedWebContentsTest, EmbedderDelegateDefaultsToNull) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  EXPECT_EQ(pwc->embedder_delegate(), nullptr);
}

TEST_F(PrivilegedWebContentsTest, SetEmbedderDelegateUpdatesDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;

  pwc->SetEmbedderDelegate(&delegate);
  EXPECT_EQ(pwc->embedder_delegate(), &delegate);

  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_EQ(pwc->embedder_delegate(), nullptr);
}

TEST_F(PrivilegedWebContentsTest, ForwardsKeyboardEventToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* web_contents = pwc->web_contents();
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());

  // Returns false when no embedder delegate is set.
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->HandleKeyboardEvent(
      web_contents, event));

  pwc->SetEmbedderDelegate(&delegate);

  delegate.handle_keyboard_return_value_ = true;
  EXPECT_TRUE(pwc->web_contents()->GetDelegate()->HandleKeyboardEvent(
      web_contents, event));
  EXPECT_EQ(delegate.last_keyboard_source_, web_contents);
  EXPECT_EQ(delegate.last_event_type_, blink::WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(delegate.keyboard_event_count_, 1);

  delegate.handle_keyboard_return_value_ = false;
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->HandleKeyboardEvent(
      web_contents, event));
  EXPECT_EQ(delegate.keyboard_event_count_, 2);

  // Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->HandleKeyboardEvent(
      web_contents, event));
  EXPECT_EQ(delegate.keyboard_event_count_, 2);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsPreHandleKeyboardEventToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* pwc_contents = pwc->web_contents();
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());

  // 1. Returns NOT_HANDLED when no embedder delegate is set.
  EXPECT_EQ(
      pwc_contents->GetDelegate()->PreHandleKeyboardEvent(pwc_contents, event),
      content::KeyboardEventProcessingResult::NOT_HANDLED);

  pwc->SetEmbedderDelegate(&delegate);

  // 2. Embedder delegate handles and returns HANDLED.
  delegate.pre_handle_keyboard_return_value_ =
      content::KeyboardEventProcessingResult::HANDLED;
  EXPECT_EQ(
      pwc_contents->GetDelegate()->PreHandleKeyboardEvent(pwc_contents, event),
      content::KeyboardEventProcessingResult::HANDLED);
  EXPECT_EQ(delegate.last_pre_keyboard_source_, pwc_contents);
  EXPECT_EQ(delegate.last_pre_event_type_,
            blink::WebInputEvent::Type::kRawKeyDown);
  EXPECT_EQ(delegate.pre_keyboard_event_count_, 1);

  // 3. Embedder delegate returns NOT_HANDLED.
  delegate.pre_handle_keyboard_return_value_ =
      content::KeyboardEventProcessingResult::NOT_HANDLED;
  EXPECT_EQ(
      pwc_contents->GetDelegate()->PreHandleKeyboardEvent(pwc_contents, event),
      content::KeyboardEventProcessingResult::NOT_HANDLED);
  EXPECT_EQ(delegate.pre_keyboard_event_count_, 2);

  // 4. Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_EQ(
      pwc_contents->GetDelegate()->PreHandleKeyboardEvent(pwc_contents, event),
      content::KeyboardEventProcessingResult::NOT_HANDLED);
  EXPECT_EQ(delegate.pre_keyboard_event_count_, 2);
}

TEST_F(PrivilegedWebContentsTest,
       PreHandleKeyboardEvent_RejectsNonMatchingWebContents) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());

  // 1. Unrelated WebContents is rejected.
  content::WebContents* unrelated_contents = web_contents();
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->PreHandleKeyboardEvent(
                unrelated_contents, event),
            content::KeyboardEventProcessingResult::NOT_HANDLED);
  EXPECT_EQ(delegate.pre_keyboard_event_count_, 0);

  // 2. Null WebContents is rejected.
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->PreHandleKeyboardEvent(nullptr,
                                                                       event),
            content::KeyboardEventProcessingResult::NOT_HANDLED);
  EXPECT_EQ(delegate.pre_keyboard_event_count_, 0);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsContentsZoomChangeToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;

  // Does not crash when no embedder delegate is set.
  pwc->web_contents()->GetDelegate()->ContentsZoomChange(/*zoom_in=*/true);

  pwc->SetEmbedderDelegate(&delegate);

  pwc->web_contents()->GetDelegate()->ContentsZoomChange(/*zoom_in=*/true);
  EXPECT_EQ(delegate.zoom_change_count_, 1);
  EXPECT_EQ(delegate.last_zoom_in_, true);

  pwc->web_contents()->GetDelegate()->ContentsZoomChange(/*zoom_in=*/false);
  EXPECT_EQ(delegate.zoom_change_count_, 2);
  EXPECT_EQ(delegate.last_zoom_in_, false);

  // Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  pwc->web_contents()->GetDelegate()->ContentsZoomChange(/*zoom_in=*/true);
  EXPECT_EQ(delegate.zoom_change_count_, 2);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsDidChangeCloseSignalInterceptStatusToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;

  // Does not crash when no embedder delegate is set.
  pwc->web_contents()->GetDelegate()->DidChangeCloseSignalInterceptStatus();

  pwc->SetEmbedderDelegate(&delegate);
  pwc->web_contents()->GetDelegate()->DidChangeCloseSignalInterceptStatus();
  EXPECT_EQ(delegate.close_signal_intercept_status_change_count_, 1);

  // Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  pwc->web_contents()->GetDelegate()->DidChangeCloseSignalInterceptStatus();
  EXPECT_EQ(delegate.close_signal_intercept_status_change_count_, 1);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsRequestMediaAccessPermissionToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* web_contents = pwc->web_contents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();
  content::MediaStreamRequest request(
      main_rfh->GetProcess()->GetDeprecatedID(), main_rfh->GetRoutingID(),
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);

  // When no embedder delegate is set, callback runs with NOT_SUPPORTED.
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc->web_contents()->GetDelegate()->RequestMediaAccessPermission(
        web_contents, request, BindResultToFuture(future));
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
  }

  // Setting the delegate forwards the request and preserves parameters.
  pwc->SetEmbedderDelegate(&delegate);
  delegate.media_request_result_ = blink::mojom::MediaStreamRequestResult::OK;
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc->web_contents()->GetDelegate()->RequestMediaAccessPermission(
        web_contents, request, BindResultToFuture(future));
    EXPECT_EQ(delegate.media_request_count_, 1);
    EXPECT_EQ(delegate.last_media_request_source_, web_contents);
    ASSERT_TRUE(delegate.last_media_request_.has_value());
    EXPECT_EQ(delegate.last_media_request_->security_origin,
              request.security_origin);
    EXPECT_EQ(delegate.last_media_request_->audio_type, request.audio_type);
    EXPECT_EQ(delegate.last_media_request_->video_type, request.video_type);
    EXPECT_EQ(future.Get(), blink::mojom::MediaStreamRequestResult::OK);
  }

  // If the embedder delegate drops the callback, PWC's safe wrapper runs
  // the callback with NOT_SUPPORTED to avoid hanging the renderer.
  {
    delegate.should_drop_media_callback_ = true;
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc->web_contents()->GetDelegate()->RequestMediaAccessPermission(
        web_contents, request, BindResultToFuture(future));
    EXPECT_EQ(delegate.media_request_count_, 2);
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
    delegate.should_drop_media_callback_ = false;
  }

  // Clearing the delegate reverts to default NOT_SUPPORTED.
  pwc->SetEmbedderDelegate(nullptr);
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc->web_contents()->GetDelegate()->RequestMediaAccessPermission(
        web_contents, request, BindResultToFuture(future));
    EXPECT_EQ(delegate.media_request_count_, 2);
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
  }
}

TEST_F(PrivilegedWebContentsTest,
       RequestMediaAccessPermission_RejectsNonPrimaryMainFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  content::WebContents* pwc_contents = pwc->web_contents();

  // 1. Rejects a subframe (not in primary main frame).
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  content::MediaStreamRequest subframe_request(
      subframe->GetProcess()->GetDeprecatedID(), subframe->GetRoutingID(),
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc_contents->GetDelegate()->RequestMediaAccessPermission(
        pwc_contents, subframe_request, BindResultToFuture(future));
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
    EXPECT_EQ(delegate.media_request_count_, 0);
  }

  // 2. Rejects invalid IDs (no RFH found).
  content::MediaStreamRequest invalid_request(
      /*render_process_id=*/99999, /*render_frame_id=*/99999,
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc_contents->GetDelegate()->RequestMediaAccessPermission(
        pwc_contents, invalid_request, BindResultToFuture(future));
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
    EXPECT_EQ(delegate.media_request_count_, 0);
  }

  // 3. Rejects RFH from a different WebContents even if it is a primary main
  // frame.
  content::RenderFrameHost* unrelated_rfh = main_rfh();
  content::MediaStreamRequest unrelated_request(
      unrelated_rfh->GetProcess()->GetDeprecatedID(),
      unrelated_rfh->GetRoutingID(),
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  {
    base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
    pwc_contents->GetDelegate()->RequestMediaAccessPermission(
        pwc_contents, unrelated_request, BindResultToFuture(future));
    EXPECT_EQ(future.Get(),
              blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
    EXPECT_EQ(delegate.media_request_count_, 0);
  }
}

TEST_F(PrivilegedWebContentsTest,
       RequestMediaAccessPermission_RejectionIsAsynchronous) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* pwc_contents = pwc->web_contents();

  content::MediaStreamRequest invalid_request(
      /*render_process_id=*/99999, /*render_frame_id=*/99999,
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);

  base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
  pwc_contents->GetDelegate()->RequestMediaAccessPermission(
      pwc_contents, invalid_request, BindResultToFuture(future));

  // The callback must not be invoked synchronously.
  EXPECT_FALSE(future.IsReady());

  // Wait for the asynchronous dispatch using future.Get().
  EXPECT_EQ(future.Get(),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);
  EXPECT_TRUE(future.IsReady());
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsCheckMediaAccessPermissionToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::RenderFrameHost* rfh = pwc->web_contents()->GetPrimaryMainFrame();
  url::Origin origin = url::Origin::Create(GURL("https://pwc.example.com"));

  // Returns false when no embedder delegate is set.
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      rfh, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));

  // Null render frame host is rejected outright.
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      nullptr, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));

  pwc->SetEmbedderDelegate(&delegate);
  delegate.check_media_access_return_value_ = true;
  EXPECT_TRUE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      rfh, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
  EXPECT_EQ(delegate.media_check_count_, 1);
  EXPECT_EQ(delegate.last_media_check_rfh_, rfh);
  EXPECT_EQ(delegate.last_media_check_origin_, origin);
  EXPECT_EQ(delegate.last_media_check_type_,
            blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);

  delegate.check_media_access_return_value_ = false;
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      rfh, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
  EXPECT_EQ(delegate.media_check_count_, 2);

  // Clearing the delegate stops forwarding and returns false.
  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      rfh, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
  EXPECT_EQ(delegate.media_check_count_, 2);
}

TEST_F(PrivilegedWebContentsTest,
       CheckMediaAccessPermission_RejectsNonPrimaryMainFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  url::Origin origin = url::Origin::Create(GURL("https://pwc.example.com"));

  // 1. Subframe is rejected.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      subframe, origin, blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
  EXPECT_EQ(delegate.media_check_count_, 0);

  // 2. Unrelated WebContents RFH is rejected.
  content::RenderFrameHost* unrelated_rfh = main_rfh();
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CheckMediaAccessPermission(
      unrelated_rfh, origin,
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));
  EXPECT_EQ(delegate.media_check_count_, 0);
}

TEST_F(PrivilegedWebContentsTest, ForwardsRunFileChooserToEmbedderDelegate) {
  // Declare pwc before delegate so that delegate (and its
  // last_file_chooser_rfh_ pointer) is destroyed first, preventing a dangling
  // pointer.
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::RenderFrameHost* rfh = pwc->web_contents()->GetPrimaryMainFrame();
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;

  // 1. When no embedder delegate is set, cancels file selection.
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
  }

  pwc->SetEmbedderDelegate(&delegate);

  // 2. Embedder delegate handles and cancels file selection.
  {
    delegate.should_select_file_ = false;
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 1);
    EXPECT_EQ(delegate.last_file_chooser_rfh_, rfh);
    EXPECT_EQ(delegate.last_file_chooser_mode_,
              blink::mojom::FileChooserParams::Mode::kOpen);
  }

  // 3. Embedder delegate handles and selects files.
  {
    delegate.should_select_file_ = true;
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
    EXPECT_TRUE(listener->file_selected());
    EXPECT_FALSE(listener->canceled());
    EXPECT_EQ(delegate.file_chooser_count_, 2);
  }

  // 4. Embedder delegate drops listener without running;
  // ScopedFileSelectListener ensures FileSelectionCanceled is still invoked.
  {
    delegate.should_drop_file_chooser_listener_ = true;
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 3);
  }

  // 5. Clearing the delegate stops forwarding and cancels selection.
  pwc->SetEmbedderDelegate(nullptr);
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(rfh, listener, params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 3);
  }
}

TEST_F(PrivilegedWebContentsTest, RunFileChooser_RejectsNonPrimaryMainFrame) {
  NavigateAndCommit(GURL("https://example.com"));
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  blink::mojom::FileChooserParams params;

  // 1. Subframe is rejected and cancelled.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(subframe, listener,
                                                       params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 0);
  }

  // 2. Unrelated WebContents RFH is rejected and cancelled.
  content::RenderFrameHost* unrelated_rfh = main_rfh();
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(unrelated_rfh, listener,
                                                       params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 0);
  }

  // 3. Null RFH is rejected and cancelled.
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    pwc->web_contents()->GetDelegate()->RunFileChooser(nullptr, listener,
                                                       params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
    EXPECT_EQ(delegate.file_chooser_count_, 0);
  }
}

TEST_F(PrivilegedWebContentsTest, DefaultEmbedderDelegateMethods) {
  PrivilegedWebContents::EmbedderDelegate default_delegate;
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());

  EXPECT_FALSE(default_delegate.HandleKeyboardEvent(web_contents(), event));
  EXPECT_FALSE(default_delegate.HandleKeyboardEvent(/*source=*/nullptr, event));

  // Default ContentsZoomChange is a no-op that does not crash.
  default_delegate.ContentsZoomChange(/*zoom_in=*/true);
  default_delegate.ContentsZoomChange(/*zoom_in=*/false);

  // Default DidChangeCloseSignalInterceptStatus is a no-op that does not crash.
  default_delegate.DidChangeCloseSignalInterceptStatus();

  // Default RequestMediaAccessPermission invokes callback with NOT_SUPPORTED.
  content::MediaStreamRequest request(
      /*render_process_id=*/0, /*render_frame_id=*/0, /*page_request_id=*/0,
      url::Origin::Create(GURL("https://pwc.example.com")),
      /*user_gesture=*/true, blink::MEDIA_DEVICE_ACCESS,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  base::test::TestFuture<blink::mojom::MediaStreamRequestResult> future;
  default_delegate.RequestMediaAccessPermission(web_contents(), request,
                                                BindResultToFuture(future));
  EXPECT_EQ(future.Get(),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  // Default CheckMediaAccessPermission returns false.
  EXPECT_FALSE(default_delegate.CheckMediaAccessPermission(
      main_rfh(), url::Origin::Create(GURL("https://pwc.example.com")),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE));

  // Default RunFileChooser invokes FileSelectionCanceled.
  {
    auto listener = base::MakeRefCounted<TestFileSelectListener>();
    blink::mojom::FileChooserParams file_params;
    default_delegate.RunFileChooser(main_rfh(), listener, file_params);
    EXPECT_TRUE(listener->canceled());
    EXPECT_FALSE(listener->file_selected());
  }

  // Default CanDragEnter returns false.
  content::DropData drop_data;
  EXPECT_FALSE(default_delegate.CanDragEnter(web_contents(), drop_data,
                                             blink::kDragOperationCopy));

  // Default DraggableRegionsChanged is a no-op.
  std::vector<blink::mojom::DraggableRegionPtr> regions;
  default_delegate.DraggableRegionsChanged(regions, web_contents());

  // Default ResizeDueToAutoResize is a no-op.
  default_delegate.ResizeDueToAutoResize(web_contents(), gfx::Size(320, 240));
  default_delegate.ResizeDueToAutoResize(/*source=*/nullptr,
                                         gfx::Size(320, 240));

  // Default PreHandleKeyboardEvent returns NOT_HANDLED.
  input::NativeWebKeyboardEvent key_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  EXPECT_EQ(default_delegate.PreHandleKeyboardEvent(web_contents(), key_event),
            content::KeyboardEventProcessingResult::NOT_HANDLED);

  // Default HandleWindowCreation returns false.
  blink::mojom::WindowFeatures window_features;
  EXPECT_FALSE(default_delegate.HandleWindowCreation(
      main_rfh(), GURL("https://example.com"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, window_features,
      /*user_gesture=*/true, url::Origin()));
}

TEST_F(PrivilegedWebContentsTest, ForwardsCanDragEnterToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* pwc_contents = pwc->web_contents();
  content::DropData drop_data;
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // 1. When no embedder delegate is set, returns false.
  EXPECT_FALSE(
      pwc_contents->GetDelegate()->CanDragEnter(pwc_contents, drop_data, ops));

  pwc->SetEmbedderDelegate(&delegate);

  // 2. Embedder delegate handles and returns true.
  delegate.can_drag_enter_return_value_ = true;
  EXPECT_TRUE(
      pwc_contents->GetDelegate()->CanDragEnter(pwc_contents, drop_data, ops));
  EXPECT_EQ(delegate.drag_enter_count_, 1);
  EXPECT_EQ(delegate.last_drag_source_, pwc_contents);
  EXPECT_EQ(delegate.last_drag_operations_allowed_, ops);

  // 3. Embedder delegate handles and returns false.
  delegate.can_drag_enter_return_value_ = false;
  EXPECT_FALSE(
      pwc_contents->GetDelegate()->CanDragEnter(pwc_contents, drop_data, ops));
  EXPECT_EQ(delegate.drag_enter_count_, 2);

  // 4. Clearing the delegate stops forwarding and returns false.
  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_FALSE(
      pwc_contents->GetDelegate()->CanDragEnter(pwc_contents, drop_data, ops));
  EXPECT_EQ(delegate.drag_enter_count_, 2);
}

TEST_F(PrivilegedWebContentsTest, CanDragEnter_RejectsNonMatchingWebContents) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  content::DropData drop_data;
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // 1. Unrelated WebContents is rejected.
  content::WebContents* unrelated_contents = web_contents();
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CanDragEnter(
      unrelated_contents, drop_data, ops));
  EXPECT_EQ(delegate.drag_enter_count_, 0);

  // 2. Null WebContents is rejected.
  EXPECT_FALSE(pwc->web_contents()->GetDelegate()->CanDragEnter(
      nullptr, drop_data, ops));
  EXPECT_EQ(delegate.drag_enter_count_, 0);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsDraggableRegionsChangedToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* pwc_contents = pwc->web_contents();
  std::vector<blink::mojom::DraggableRegionPtr> regions;
  auto region = blink::mojom::DraggableRegion::New();
  region->bounds = gfx::Rect(0, 0, 100, 50);
  region->draggable = true;
  regions.push_back(std::move(region));

  // 1. When no embedder delegate is set, does nothing and does not crash.
  pwc_contents->GetDelegate()->DraggableRegionsChanged(regions, pwc_contents);
  EXPECT_EQ(delegate.draggable_regions_count_, 0);

  pwc->SetEmbedderDelegate(&delegate);

  // 2. Embedder delegate handles DraggableRegionsChanged.
  pwc_contents->GetDelegate()->DraggableRegionsChanged(regions, pwc_contents);
  EXPECT_EQ(delegate.draggable_regions_count_, 1);
  EXPECT_EQ(delegate.last_draggable_regions_contents_, pwc_contents);
  EXPECT_EQ(delegate.last_draggable_regions_size_, 1u);

  // 3. Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  pwc_contents->GetDelegate()->DraggableRegionsChanged(regions, pwc_contents);
  EXPECT_EQ(delegate.draggable_regions_count_, 1);
}

TEST_F(PrivilegedWebContentsTest,
       DraggableRegionsChanged_RejectsNonMatchingWebContents) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  pwc->SetEmbedderDelegate(&delegate);
  std::vector<blink::mojom::DraggableRegionPtr> regions;

  // 1. Unrelated WebContents is rejected.
  content::WebContents* unrelated_contents = web_contents();
  pwc->web_contents()->GetDelegate()->DraggableRegionsChanged(
      regions, unrelated_contents);
  EXPECT_EQ(delegate.draggable_regions_count_, 0);

  // 2. Null WebContents is rejected.
  pwc->web_contents()->GetDelegate()->DraggableRegionsChanged(regions, nullptr);
  EXPECT_EQ(delegate.draggable_regions_count_, 0);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsResizeDueToAutoResizeToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::WebContents* pwc_contents = pwc->web_contents();
  const gfx::Size target_size(400, 520);

  // 1. When no embedder delegate is set, does nothing and does not crash.
  pwc_contents->GetDelegate()->ResizeDueToAutoResize(pwc_contents, target_size);
  EXPECT_EQ(delegate.auto_resize_count_, 0);

  pwc->SetEmbedderDelegate(&delegate);

  // 2. Embedder delegate receives ResizeDueToAutoResize for matching source.
  pwc_contents->GetDelegate()->ResizeDueToAutoResize(pwc_contents, target_size);
  EXPECT_EQ(delegate.auto_resize_count_, 1);
  EXPECT_EQ(delegate.last_auto_resize_source_, pwc_contents);
  EXPECT_EQ(delegate.last_auto_resize_size_, target_size);

  // 3. Unrelated or null WebContents sources are ignored.
  pwc_contents->GetDelegate()->ResizeDueToAutoResize(web_contents(),
                                                     gfx::Size(500, 600));
  pwc_contents->GetDelegate()->ResizeDueToAutoResize(nullptr,
                                                     gfx::Size(500, 600));
  EXPECT_EQ(delegate.auto_resize_count_, 1);

  // 4. Clearing the delegate stops forwarding.
  pwc->SetEmbedderDelegate(nullptr);
  pwc_contents->GetDelegate()->ResizeDueToAutoResize(pwc_contents,
                                                     gfx::Size(400, 300));
  EXPECT_EQ(delegate.auto_resize_count_, 1);
}

TEST_F(PrivilegedWebContentsTest,
       ForwardsHandleWindowCreationToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  TestEmbedderDelegate delegate;
  content::RenderFrameHost* rfh = pwc->web_contents()->GetPrimaryMainFrame();
  GURL target_url("https://example.com");
  const url::Origin initiator_origin =
      url::Origin::Create(GURL("https://initiator.example"));
  blink::mojom::WindowFeatures features;

  // 1. When no embedder delegate is set, returns false without consuming
  // activation.
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  EXPECT_FALSE(pwc->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  pwc->SetEmbedderDelegate(&delegate);

  // 2. When delegate returns false (e.g. rejected URL), activation is NOT
  // consumed.
  delegate.handle_window_creation_return_value_ = false;
  EXPECT_FALSE(pwc->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_, initiator_origin);
  EXPECT_EQ(delegate.window_creation_count_, 1);
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  // 3. Delegate handles and returns true: forwards and consumes transient
  // user activation.
  delegate.handle_window_creation_return_value_ = true;
  EXPECT_TRUE(pwc->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_EQ(delegate.last_window_creation_opener_, rfh);
  EXPECT_EQ(delegate.last_window_creation_url_, target_url);
  EXPECT_EQ(delegate.last_window_creation_disposition_,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_, initiator_origin);
  EXPECT_EQ(delegate.window_creation_count_, 2);
  EXPECT_FALSE(rfh->HasTransientUserActivation());

  // 4. Without transient user activation (e.g. granted only via
  // transient_allow_popup_ or popup_delegation_token_), `user_gesture` is
  // sanitized to false.
  EXPECT_TRUE(pwc->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_FALSE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.window_creation_count_, 3);

  // 5. Opener from a different WebContents is rejected.
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  EXPECT_FALSE(pwc->HandleWindowCreation(
      main_rfh(), target_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, features,
      /*user_gesture=*/true, initiator_origin));
  EXPECT_EQ(delegate.window_creation_count_, 3);
  EXPECT_TRUE(main_rfh()->HasTransientUserActivation());

  // 6. Clearing the delegate stops forwarding and returns false.
  pwc->SetEmbedderDelegate(nullptr);
  EXPECT_FALSE(pwc->HandleWindowCreation(
      rfh, target_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      features, /*user_gesture=*/true, initiator_origin));
  EXPECT_EQ(delegate.window_creation_count_, 3);
}

TEST_F(PrivilegedWebContentsTest, OpenURLFromTab_ForwardsToEmbedderDelegate) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      pwc->web_contents(), GURL("https://pwc-test.example.com"));
  TestEmbedderDelegate delegate;
  delegate.handle_window_creation_return_value_ = true;
  pwc->SetEmbedderDelegate(&delegate);
  content::RenderFrameHost* rfh = pwc->web_contents()->GetPrimaryMainFrame();
  GURL target_url("https://example.com");
  const url::Origin initiator_origin =
      url::Origin::Create(GURL("https://initiator.example"));

  // 1. Valid source frame with transient activation forwards `user_gesture =
  // true` and consumes activation when handled.
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  content::OpenURLParams params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.source_render_process_id = rfh->GetProcess()->GetDeprecatedID();
  params.source_render_frame_id = rfh->GetRoutingID();
  params.user_gesture = true;
  params.initiator_origin = initiator_origin;

  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), params, /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 1);
  EXPECT_EQ(delegate.last_window_creation_opener_, rfh);
  EXPECT_EQ(delegate.last_window_creation_url_, target_url);
  EXPECT_EQ(delegate.last_window_creation_disposition_,
            ui::mojom::WindowOpenDisposition::kNewBackgroundTab);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_, initiator_origin);
  EXPECT_FALSE(rfh->HasTransientUserActivation());

  // 2. Spoofed `user_gesture = true` without browser-side activation or recent
  // interaction is sanitized to false. Omitted `initiator_origin` resolves once
  // to the frame's last committed origin.
  content::OpenURLParams spoofed_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewWindow, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  spoofed_params.source_render_process_id =
      rfh->GetProcess()->GetDeprecatedID();
  spoofed_params.source_render_frame_id = rfh->GetRoutingID();
  spoofed_params.user_gesture = true;
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), spoofed_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 2);
  EXPECT_EQ(delegate.last_window_creation_disposition_,
            ui::mojom::WindowOpenDisposition::kNewWindow);
  EXPECT_FALSE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_,
            rfh->GetLastCommittedOrigin());

  // 3. Preserves gesture when Blink consumed transient activation before
  // sending OpenURL (e.g. Ctrl+Click in main frame), and rejects a replay
  // without a new user interaction.
  content::RenderFrameHostTester::For(rfh)->InitializeRenderFrameIfNeeded();
  // Flush post-navigation paint-holding so ForwardMouseEvent() dispatches
  // immediately in unit tests without a real compositor frame.
  pwc->web_contents()->WasHidden();
  pwc->web_contents()->WasShown();
  blink::WebMouseEvent mouse_down(blink::WebInputEvent::Type::kMouseDown,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  mouse_down.button = blink::WebMouseEvent::Button::kLeft;
  mouse_down.SetPositionInWidget(1, 1);
  mouse_down.click_count = 1;
  rfh->GetRenderWidgetHost()->ForwardMouseEvent(mouse_down);
  ASSERT_TRUE(pwc->web_contents()->HasRecentInteraction());
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  ASSERT_TRUE(rfh->ConsumeTransientUserActivation());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), params, /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 3);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);

  // Second request for the same interaction has its gesture stripped.
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), params, /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 4);
  EXPECT_FALSE(delegate.last_window_creation_user_gesture_);

  // 4. Context-menu opens preserve `user_gesture = true` without requiring
  // transient activation.
  content::OpenURLParams context_menu_params =
      content::OpenURLParams::CreateBrowserInitiated(
          target_url, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
          ui::PAGE_TRANSITION_LINK, content::Referrer(),
          /*started_from_context_menu=*/true);
  context_menu_params.initiator_frame_token = rfh->GetFrameToken();
  context_menu_params.initiator_process_id =
      rfh->GetProcess()->GetDeprecatedID();
  context_menu_params.initiator_origin = initiator_origin;
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), context_menu_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 5);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_, initiator_origin);

  // 5. Prefers `initiator_frame_token` / `initiator_process_id` over
  // `source_render_frame_id` when resolving the initiating frame.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(rfh)->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example"), subframe);
  ASSERT_NE(subframe, nullptr);
  content::RenderFrameHostTester::For(subframe)->SimulateUserActivation();
  content::OpenURLParams subframe_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  subframe_params.source_render_process_id =
      rfh->GetProcess()->GetDeprecatedID();
  subframe_params.source_render_frame_id = rfh->GetRoutingID();
  subframe_params.initiator_frame_token = subframe->GetFrameToken();
  subframe_params.initiator_process_id =
      subframe->GetProcess()->GetDeprecatedID();
  subframe_params.user_gesture = true;
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), subframe_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 6);
  EXPECT_EQ(delegate.last_window_creation_opener_, subframe);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_EQ(delegate.last_window_creation_initiator_origin_,
            subframe->GetLastCommittedOrigin());

  // 6. When embedder rejects (returns false), activation is NOT consumed.
  delegate.handle_window_creation_return_value_ = false;
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), params, /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 7);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
  EXPECT_TRUE(rfh->HasTransientUserActivation());
  delegate.handle_window_creation_return_value_ = true;

  // 7. Missing / destroyed source frame returns nullptr without forwarding or
  // aliasing the primary main frame.
  content::OpenURLParams missing_rfh_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewPopup, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  missing_rfh_params.user_gesture = true;
  missing_rfh_params.initiator_origin = initiator_origin;
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), missing_rfh_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 7);

  // 8. Cross-WebContents initiator frame is rejected.
  content::RenderFrameHostTester::For(main_rfh())->SimulateUserActivation();
  content::OpenURLParams cross_wc_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  cross_wc_params.initiator_frame_token = main_rfh()->GetFrameToken();
  cross_wc_params.initiator_process_id =
      main_rfh()->GetProcess()->GetDeprecatedID();
  cross_wc_params.user_gesture = true;
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), cross_wc_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 7);
  EXPECT_TRUE(main_rfh()->HasTransientUserActivation());

  // 9. Different WebContents source is rejected.
  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                web_contents(), params, /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 7);
}

TEST_F(PrivilegedWebContentsTest,
       OpenURLFromTab_SubframeCannotReuseMainFrameInteraction) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      pwc->web_contents(), GURL("https://pwc-test.example.com"));
  TestEmbedderDelegate delegate;
  delegate.handle_window_creation_return_value_ = true;
  pwc->SetEmbedderDelegate(&delegate);

  content::RenderFrameHost* main_frame =
      pwc->web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_frame)->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example"), subframe);
  ASSERT_NE(subframe, nullptr);

  // Trigger a WebContents-level user interaction on the primary main frame,
  // with no transient user activation on the subframe.
  content::RenderFrameHostTester::For(main_frame)
      ->InitializeRenderFrameIfNeeded();
  pwc->web_contents()->WasHidden();
  pwc->web_contents()->WasShown();
  blink::WebMouseEvent mouse_down(blink::WebInputEvent::Type::kMouseDown,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  mouse_down.button = blink::WebMouseEvent::Button::kLeft;
  mouse_down.SetPositionInWidget(1, 1);
  mouse_down.click_count = 1;
  main_frame->GetRenderWidgetHost()->ForwardMouseEvent(mouse_down);
  ASSERT_TRUE(pwc->web_contents()->HasRecentInteraction());
  ASSERT_FALSE(subframe->HasTransientUserActivation());
  ASSERT_FALSE(main_frame->HasTransientUserActivation());

  // A subframe must not be able to ride on the WebContents-level recent
  // interaction without its own transient user activation.
  const GURL target_url("https://example.com");
  content::OpenURLParams subframe_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  subframe_params.initiator_frame_token = subframe->GetFrameToken();
  subframe_params.initiator_process_id =
      subframe->GetProcess()->GetDeprecatedID();
  subframe_params.user_gesture = true;

  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), subframe_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 1);
  EXPECT_EQ(delegate.last_window_creation_opener_, subframe);
  EXPECT_FALSE(delegate.last_window_creation_user_gesture_);

  // The primary main frame can still consume that unconsumed recent
  // interaction.
  content::OpenURLParams main_frame_params(
      target_url, content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  main_frame_params.initiator_frame_token = main_frame->GetFrameToken();
  main_frame_params.initiator_process_id =
      main_frame->GetProcess()->GetDeprecatedID();
  main_frame_params.user_gesture = true;

  EXPECT_EQ(pwc->web_contents()->GetDelegate()->OpenURLFromTab(
                pwc->web_contents(), main_frame_params,
                /*navigation_handle_callback=*/{}),
            nullptr);
  EXPECT_EQ(delegate.window_creation_count_, 2);
  EXPECT_EQ(delegate.last_window_creation_opener_, main_frame);
  EXPECT_TRUE(delegate.last_window_creation_user_gesture_);
}

TEST_F(PrivilegedWebContentsTest, PermissionDelegateDefaultsToNull) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  EXPECT_EQ(pwc->permission_delegate(), nullptr);
}

class PrivilegedWebContentsPermissionTest : public PrivilegedWebContentsTest {
 public:
  void SetUp() override {
    PrivilegedWebContentsTest::SetUp();
    pwc_ = PrivilegedWebContents::Create(PrivilegedComponent::kTestComponent,
                                         profile(), MakeTestDelegate());
    pwc_->SetPermissionDelegate(std::make_unique<TestPwcPermissionDelegate>());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        pwc_->web_contents(), GURL("https://pwc-test.example.com"));
  }

  void TearDown() override {
    pwc_.reset();
    PrivilegedWebContentsTest::TearDown();
  }

  PrivilegedWebContents* pwc() { return pwc_.get(); }
  TestPwcPermissionDelegate* delegate() {
    return static_cast<TestPwcPermissionDelegate*>(pwc_->permission_delegate());
  }
  content::WebContents* pwc_web_contents() { return pwc_->web_contents(); }
  content::RenderFrameHost* pwc_main_rfh() {
    return pwc_->web_contents()->GetPrimaryMainFrame();
  }

 private:
  std::unique_ptr<PrivilegedWebContents> pwc_;
};

TEST_F(PrivilegedWebContentsPermissionTest,
       SetPermissionDelegateUpdatesDelegate) {
  EXPECT_NE(pwc()->permission_delegate(), nullptr);
  pwc()->SetPermissionDelegate(nullptr);
  EXPECT_EQ(pwc()->permission_delegate(), nullptr);
  pwc()->SetPermissionDelegate(std::make_unique<TestPwcPermissionDelegate>());
  EXPECT_NE(pwc()->permission_delegate(), nullptr);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_NullRfhReturnsNullopt) {
  EXPECT_FALSE(PrivilegedWebContents::GetPermissionStatus(
                   nullptr, ContentSettingsType::MEDIASTREAM_MIC)
                   .has_value());
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_NonPwcReturnsNullopt) {
  // web_contents() is the harness WebContents, not a PrivilegedWebContents.
  EXPECT_FALSE(PrivilegedWebContents::GetPermissionStatus(
                   main_rfh(), ContentSettingsType::MEDIASTREAM_MIC)
                   .has_value());
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_NoDelegateReturnsDenied) {
  pwc()->SetPermissionDelegate(nullptr);
  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::MEDIASTREAM_MIC);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::FEATURE_POLICY);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_RejectsNonPrimaryMainFrame) {
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(pwc_main_rfh())
          ->AppendChild("subframe");
  ASSERT_TRUE(subframe);

  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(
          subframe, ContentSettingsType::MEDIASTREAM_MIC);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::FEATURE_POLICY);
  EXPECT_EQ(delegate()->call_count(), 0);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_DeniesUntrustedOriginWithoutCallingDelegate) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      pwc_web_contents(), GURL("https://navigation-only.example.com"));

  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::MEDIASTREAM_MIC);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::FEATURE_POLICY);
  EXPECT_EQ(delegate()->call_count(), 0);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_ForwardsToDelegateOnCapabilityOrigin) {
  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::MEDIASTREAM_MIC);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::GRANTED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::UNSPECIFIED);
  EXPECT_EQ(delegate()->call_count(), 1);
  EXPECT_EQ(delegate()->last_rfh(), pwc_main_rfh());
  EXPECT_EQ(delegate()->last_type(), ContentSettingsType::MEDIASTREAM_MIC);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_ReturnsDeniedWhenDelegateReturnsNullopt) {
  delegate()->set_result(std::nullopt);
  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::GEOLOCATION);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::FEATURE_POLICY);
  EXPECT_EQ(delegate()->call_count(), 1);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       GetPermissionStatus_SequentialCallsAndSourcePreserved) {
  // First call with custom KILL_SWITCH source.
  delegate()->set_result(
      content::PermissionResult(blink::mojom::PermissionStatus::DENIED,
                                content::PermissionStatusSource::KILL_SWITCH));
  std::optional<content::PermissionResult> result1 =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::MEDIASTREAM_MIC);
  ASSERT_TRUE(result1.has_value());
  EXPECT_EQ(result1->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result1->source, content::PermissionStatusSource::KILL_SWITCH);
  EXPECT_EQ(delegate()->call_count(), 1);
  EXPECT_EQ(delegate()->last_type(), ContentSettingsType::MEDIASTREAM_MIC);

  // Second sequential call with nullopt result (defaults to
  // DENIED/FEATURE_POLICY).
  delegate()->set_result(std::nullopt);
  std::optional<content::PermissionResult> result2 =
      PrivilegedWebContents::GetPermissionStatus(
          pwc_main_rfh(), ContentSettingsType::GEOLOCATION);
  ASSERT_TRUE(result2.has_value());
  EXPECT_EQ(result2->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result2->source, content::PermissionStatusSource::FEATURE_POLICY);
  EXPECT_EQ(delegate()->call_count(), 2);
  EXPECT_EQ(delegate()->last_type(), ContentSettingsType::GEOLOCATION);
}

TEST_F(PrivilegedWebContentsTest, OverrideZoomLevel) {
  std::unique_ptr<PrivilegedWebContents> pwc = PrivilegedWebContents::Create(
      PrivilegedComponent::kTestComponent, profile(), MakeTestDelegate());
  content::WebContentsDelegate* delegate = pwc->web_contents()->GetDelegate();
  ASSERT_EQ(delegate, pwc.get());

  // Defaults to std::nullopt.
  EXPECT_EQ(pwc->GetOverrideZoomLevel(pwc->web_contents()), std::nullopt);

  const double kZoom150 = blink::ZoomFactorToZoomLevel(1.5);
  pwc->SetOverrideZoomLevel(kZoom150);
  EXPECT_EQ(pwc->GetOverrideZoomLevel(pwc->web_contents()), kZoom150);
  EXPECT_DOUBLE_EQ(content::HostZoomMap::GetZoomLevel(pwc->web_contents()),
                   kZoom150);

  // Unrelated or null WebContents never receive this PWC's override zoom level.
  EXPECT_EQ(pwc->GetOverrideZoomLevel(web_contents()), std::nullopt);
  EXPECT_EQ(pwc->GetOverrideZoomLevel(nullptr), std::nullopt);

  // Clearing back to std::nullopt restores the default zoom level (0.0).
  pwc->SetOverrideZoomLevel(std::nullopt);
  EXPECT_EQ(pwc->GetOverrideZoomLevel(pwc->web_contents()), std::nullopt);
  EXPECT_DOUBLE_EQ(content::HostZoomMap::GetZoomLevel(pwc->web_contents()),
                   0.0);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       BlockedTypeReturnsDeniedRegardlessOfDelegate) {
  // TestPwcPermissionDelegate defaults to GRANTED. However, for kBlocked
  // non-permission site settings and metadata, PWC must enforce DENIED without
  // consulting the delegate.
  constexpr ContentSettingsType kType = ContentSettingsType::COOKIES;
  EXPECT_EQ(GetPwcContentSettingPolicy(kType),
            PwcContentSettingPolicy::kBlocked);
  std::optional<content::PermissionResult> result =
      PrivilegedWebContents::GetPermissionStatus(pwc_main_rfh(), kType);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(result->source, content::PermissionStatusSource::FEATURE_POLICY);
  EXPECT_EQ(delegate()->call_count(), 0);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       DelegatedTypeForwardsToDelegateAndDefaultsDenied) {
  constexpr ContentSettingsType kType = ContentSettingsType::GEOLOCATION;
  EXPECT_EQ(GetPwcContentSettingPolicy(kType),
            PwcContentSettingPolicy::kDelegated);

  // When delegate grants:
  delegate()->set_result(
      content::PermissionResult(blink::mojom::PermissionStatus::GRANTED,
                                content::PermissionStatusSource::UNSPECIFIED));
  std::optional<content::PermissionResult> granted_result =
      PrivilegedWebContents::GetPermissionStatus(pwc_main_rfh(), kType);
  ASSERT_TRUE(granted_result.has_value());
  EXPECT_EQ(granted_result->status, blink::mojom::PermissionStatus::GRANTED);

  // When delegate returns nullopt, it defaults to DENIED:
  delegate()->set_result(std::nullopt);
  std::optional<content::PermissionResult> denied_result =
      PrivilegedWebContents::GetPermissionStatus(pwc_main_rfh(), kType);
  ASSERT_TRUE(denied_result.has_value());
  EXPECT_EQ(denied_result->status, blink::mojom::PermissionStatus::DENIED);
  EXPECT_EQ(denied_result->source,
            content::PermissionStatusSource::FEATURE_POLICY);
}

TEST_F(PrivilegedWebContentsPermissionTest,
       AllWebPlatformPermissionsAreDelegated) {
  for (int i = 0; i <= static_cast<int>(ContentSettingsType::kMaxValue); ++i) {
    auto type = static_cast<ContentSettingsType>(i);
    if (permissions::PermissionUtil::IsPermission(type)) {
      EXPECT_EQ(GetPwcContentSettingPolicy(type),
                PwcContentSettingPolicy::kDelegated)
          << "Permission type " << static_cast<int>(type)
          << " must be delegated.";
    }
  }
}
}  // namespace
}  // namespace pwc
