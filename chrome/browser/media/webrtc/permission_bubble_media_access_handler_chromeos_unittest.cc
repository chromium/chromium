// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/permission_bubble_media_access_handler.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/media/webrtc/capture_access_handler_test_utils_chromeos.h"
#include "chrome/browser/media/webrtc/capture_policy_utils.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session_manager.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_permission_manager.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "url/gurl.h"

namespace {

using blink::mojom::MediaStreamRequestResult;
using blink::mojom::MediaStreamType;
using blink::mojom::PermissionStatus;
using capture_test_utils::PrimaryTestAccountId;
using capture_test_utils::SwitchToSecondaryUser;

constexpr char kOrigin[] = "https://example.com/";
constexpr char kMicrophoneId[] = "microphone";
constexpr char kCameraId[] = "camera";

// Keeps a permission request pending, like an open permission prompt, until
// the test resolves it. `GetPermissionResultForCurrentDocument()` returns the
// default `PermissionResult`, whose status is `ASK`.
class PendingPermissionManager : public content::MockPermissionManager {
 public:
  // content::PermissionControllerDelegate:
  void RequestPermissionsFromCurrentDocument(
      content::RenderFrameHost* render_frame_host,
      const content::PermissionRequestDescription& request_description,
      base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
          callback) override {
    EXPECT_FALSE(has_pending_request());
    permission_count_ = request_description.permissions.size();
    pending_callback_ = std::move(callback);
  }

  bool has_pending_request() const { return !pending_callback_.is_null(); }

  // Resolves all permissions of the pending request with `status`.
  void ResolvePendingRequest(
      PermissionStatus status = PermissionStatus::GRANTED) {
    ASSERT_TRUE(has_pending_request());
    std::move(pending_callback_)
        .Run(std::vector<content::PermissionResult>(
            permission_count_, content::PermissionResult(status)));
  }

  // Drops the pending request without resolving it.
  void ClearPendingRequest() { pending_callback_.Reset(); }

 private:
  size_t permission_count_ = 0;
  base::OnceCallback<void(const std::vector<content::PermissionResult>&)>
      pending_callback_;
};

// Records the response to a single media access request. `result` is unset
// until the request is resolved.
struct RequestOutcome {
  std::optional<MediaStreamRequestResult> result;
  size_t device_count = 0;
};

}  // namespace

class PermissionBubbleMediaAccessHandlerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  PermissionBubbleMediaAccessHandlerTest()
      : ChromeRenderViewHostTestHarness(
            LogInParams{.account_id = PrimaryTestAccountId()}) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    permission_manager_ = &InstallPermissionManager(*profile());

    auto* dispatcher = MediaCaptureDevicesDispatcher::GetInstance();
    dispatcher->SetTestAudioCaptureDevices({blink::MediaStreamDevice(
        MediaStreamType::DEVICE_AUDIO_CAPTURE, kMicrophoneId, "Microphone")});
    dispatcher->SetTestVideoCaptureDevices({blink::MediaStreamDevice(
        MediaStreamType::DEVICE_VIDEO_CAPTURE, kCameraId, "Camera")});

    NavigateAndCommit(GURL(kOrigin));
    handler_ = std::make_unique<PermissionBubbleMediaAccessHandler>();
  }

  void TearDown() override {
    handler_.reset();
    permission_manager_->ClearPendingRequest();
    permission_manager_ = nullptr;
    auto* dispatcher = MediaCaptureDevicesDispatcher::GetInstance();
    dispatcher->SetTestAudioCaptureDevices({});
    dispatcher->SetTestVideoCaptureDevices({});
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  // Installs a `PendingPermissionManager` as the permission controller
  // delegate of `profile`, which owns it.
  static PendingPermissionManager& InstallPermissionManager(
      TestingProfile& profile) {
    auto permission_manager =
        std::make_unique<testing::NiceMock<PendingPermissionManager>>();
    PendingPermissionManager& permission_manager_ref = *permission_manager;
    profile.SetPermissionControllerDelegate(std::move(permission_manager));
    return permission_manager_ref;
  }

  // Sends a microphone and/or camera request from `web_contents()` to
  // `handler_`, and records its response in `outcome`.
  void HandleRequest(RequestOutcome* outcome,
                     bool request_audio = true,
                     bool request_video = true) {
    content::RenderFrameHost* rfh = main_rfh();
    content::MediaStreamRequest request(
        rfh->GetProcess()->GetDeprecatedID(), rfh->GetRoutingID(),
        next_page_request_id_++, rfh->GetLastCommittedOrigin(),
        /*user_gesture=*/true, blink::MEDIA_GENERATE_STREAM,
        request_audio ? std::vector<std::string>{kMicrophoneId}
                      : std::vector<std::string>(),
        request_video ? std::vector<std::string>{kCameraId}
                      : std::vector<std::string>(),
        request_audio ? MediaStreamType::DEVICE_AUDIO_CAPTURE
                      : MediaStreamType::NO_SERVICE,
        request_video ? MediaStreamType::DEVICE_VIDEO_CAPTURE
                      : MediaStreamType::NO_SERVICE,
        /*disable_local_echo=*/false,
        /*request_pan_tilt_zoom_permission=*/false,
        /*captured_surface_control_active=*/false);
    handler_->HandleRequest(
        web_contents(), request,
        base::BindOnce(
            [](RequestOutcome* outcome,
               const blink::mojom::StreamDevicesSet& stream_devices_set,
               MediaStreamRequestResult result,
               std::unique_ptr<content::MediaStreamUI> ui) {
              outcome->result = result;
              outcome->device_count =
                  stream_devices_set.stream_devices.empty()
                      ? 0u
                      : blink::CountDevices(
                            *stream_devices_set.stream_devices[0]);
            },
            outcome),
        /*extension=*/nullptr);
  }

  raw_ptr<PendingPermissionManager> permission_manager_ = nullptr;
  std::unique_ptr<PermissionBubbleMediaAccessHandler> handler_;

 private:
  int next_page_request_id_ = 0;
};

// A request from the active user is granted, and a request from a user who is
// not the active user is denied when it is received, even while another
// request is pending. A request that is not granted at the prompt keeps its
// result.
TEST_F(PermissionBubbleMediaAccessHandlerTest, GetUserMediaRequiresActiveUser) {
  RequestOutcome granted_outcome;
  HandleRequest(&granted_outcome);
  permission_manager_->ResolvePendingRequest();
  EXPECT_EQ(granted_outcome.result, MediaStreamRequestResult::OK);
  EXPECT_EQ(granted_outcome.device_count, 2u);

  // Keep a request pending at the prompt, so that the next request would
  // otherwise be queued and only the check in `HandleRequest()` can deny it.
  RequestOutcome pending_outcome;
  HandleRequest(&pending_outcome, /*request_audio=*/true,
                /*request_video=*/false);
  ASSERT_TRUE(permission_manager_->has_pending_request());

  SwitchToSecondaryUser();
  RequestOutcome outcome;
  HandleRequest(&outcome, /*request_audio=*/false, /*request_video=*/true);
  EXPECT_EQ(outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  EXPECT_EQ(pending_outcome.result, std::nullopt);

  permission_manager_->ResolvePendingRequest(PermissionStatus::DENIED);
  EXPECT_EQ(pending_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_CONTROLLER);
}

// A request is denied without a permission prompt while the screen is locked.
TEST_F(PermissionBubbleMediaAccessHandlerTest, GetUserMediaDeniedWhileLocked) {
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  RequestOutcome outcome;
  HandleRequest(&outcome);
  EXPECT_EQ(outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  EXPECT_FALSE(permission_manager_->has_pending_request());
}

// A request from the active user's Incognito profile is allowed.
TEST_F(PermissionBubbleMediaAccessHandlerTest,
       GetUserMediaAllowedForActiveUserIncognito) {
  auto* otr_profile = static_cast<TestingProfile*>(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  PendingPermissionManager& otr_permission_manager =
      InstallPermissionManager(*otr_profile);
  SetContents(content::WebContentsTester::CreateTestWebContents(
      otr_profile, /*instance=*/nullptr));
  NavigateAndCommit(GURL(kOrigin));

  RequestOutcome outcome;
  HandleRequest(&outcome);
  otr_permission_manager.ResolvePendingRequest();
  EXPECT_EQ(outcome.result, MediaStreamRequestResult::OK);
}

// The active user is checked again when the permission prompt is resolved, and
// when each queued request is processed, which is then denied without a
// permission prompt.
TEST_F(PermissionBubbleMediaAccessHandlerTest,
       RequiresActiveUserAfterPromptAndForQueuedRequest) {
  RequestOutcome audio_outcome;
  RequestOutcome video_outcome;
  RequestOutcome audio_video_outcome;
  HandleRequest(&audio_outcome, /*request_audio=*/true,
                /*request_video=*/false);
  HandleRequest(&video_outcome, /*request_audio=*/false,
                /*request_video=*/true);
  HandleRequest(&audio_video_outcome);
  ASSERT_TRUE(permission_manager_->has_pending_request());

  SwitchToSecondaryUser();
  permission_manager_->ResolvePendingRequest();
  EXPECT_EQ(audio_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  EXPECT_EQ(audio_outcome.device_count, 0u);
  EXPECT_EQ(video_outcome.result, std::nullopt);

  // Neither queued request is covered by the denied request ahead of it, so
  // each one is processed, and denied, in turn.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return audio_video_outcome.result.has_value(); }));
  EXPECT_EQ(video_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  EXPECT_EQ(audio_video_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
  EXPECT_FALSE(permission_manager_->has_pending_request());
}

// With `kDesktopCaptureRequireActiveUserSession` disabled, the active user
// requirement is not applied.
TEST_F(PermissionBubbleMediaAccessHandlerTest,
       GetUserMediaAllowedWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      capture_policy::kDesktopCaptureRequireActiveUserSession);
  SwitchToSecondaryUser();

  RequestOutcome outcome;
  HandleRequest(&outcome);
  permission_manager_->ResolvePendingRequest();
  EXPECT_EQ(outcome.result, MediaStreamRequestResult::OK);
}

// In the `RMA` session state, only the Shimless RMA diagnostics app is allowed,
// and it is not allowed in other session states.
TEST_F(PermissionBubbleMediaAccessHandlerTest,
       GetUserMediaAllowedForShimlessRmaAppInRmaSession) {
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::RMA);
  RequestOutcome user_outcome;
  HandleRequest(&user_outcome);
  EXPECT_EQ(user_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);

  TestingProfile::Builder builder;
  builder.SetPath(
      ash::BrowserContextHelper::Get()->GetShimlessRmaAppBrowserContextPath());
  std::unique_ptr<TestingProfile> rma_profile = builder.Build();
  PendingPermissionManager& rma_permission_manager =
      InstallPermissionManager(*rma_profile);
  // The `WebContents` and any pending request must be destroyed before
  // `rma_profile`.
  absl::Cleanup cleanup = [this, &rma_permission_manager] {
    handler_.reset();
    rma_permission_manager.ClearPendingRequest();
    DeleteContents();
  };
  SetContents(content::WebContentsTester::CreateTestWebContents(
      rma_profile.get(), /*instance=*/nullptr));
  NavigateAndCommit(GURL(kOrigin));

  RequestOutcome rma_outcome;
  HandleRequest(&rma_outcome);
  rma_permission_manager.ResolvePendingRequest();
  EXPECT_EQ(rma_outcome.result, MediaStreamRequestResult::OK);

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::ACTIVE);
  RequestOutcome active_outcome;
  HandleRequest(&active_outcome);
  EXPECT_EQ(active_outcome.result,
            MediaStreamRequestResult::PERMISSION_DENIED_BY_SYSTEM);
}
