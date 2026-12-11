// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/permission_request_manager.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/browser/permission_settings_registry.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/permissions/embedded_permission_prompt_flow_model.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_decision.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_data.h"
#include "components/permissions/permission_request_enums.h"
#include "components/permissions/permission_uma_util.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/prediction_service/permission_ui_selector.h"
#include "components/permissions/prediction_service/prediction_service_messages.pb.h"
#include "components/permissions/request_type.h"
#include "components/permissions/resolvers/content_setting_permission_resolver.h"
#include "components/permissions/resolvers/permission_prompt_options.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/permissions/test/test_permissions_client.h"
#include "components/prefs/testing_pref_service.h"
#include "components/ukm/content/source_url_recorder.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/unified_consent/pref_names.h"
#include "components/user_prefs/user_prefs.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_render_frame_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/permissions/android/android_permission_util.h"
#endif

namespace permissions {

namespace {

using QuietUiReason = PermissionUiSelector::QuietUiReason;
using Decision = PermissionUiSelector::Decision;

using testing::SizeIs;

constexpr int kPermissionTypeGeolocationWithOptions = 139;

MATCHER_P(MatchesGenericIssue, expected_error_type, "") {
  return arg->code == blink::mojom::InspectorIssueCode::kGenericIssue &&
         arg->details->generic_issue_details &&
         arg->details->generic_issue_details->error_type == expected_error_type;
}

}  // namespace

class PermissionRequestManagerTest : public content::RenderViewHostTestHarness {
 public:
  PermissionRequestManagerTest()
      : RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        request1_(RequestType::kGeolocation,
                  PermissionRequestGestureType::GESTURE),
        request2_(RequestType::kMultipleDownloads,
                  PermissionRequestGestureType::NO_GESTURE),
        request_mic_(RequestType::kMicStream,
                     PermissionRequestGestureType::NO_GESTURE),
        request_camera_(RequestType::kCameraStream,
                        PermissionRequestGestureType::NO_GESTURE),
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
        request_ptz_(RequestType::kCameraPanTiltZoom,
                     PermissionRequestGestureType::NO_GESTURE),
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
        iframe_request_same_domain_(GURL("https://www.google.com/some/url"),
                                    RequestType::kMidiSysex),
        iframe_request_other_domain_(GURL("https://www.youtube.com"),
                                     RequestType::kClipboard),
        iframe_request_camera_other_domain_(GURL("https://www.youtube.com"),
                                            RequestType::kStorageAccess),
        iframe_request_mic_other_domain_(GURL("https://www.youtube.com"),
                                         RequestType::kMicStream) {
  }

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    SetContents(CreateTestWebContents());
    NavigateAndCommit(GURL(MockPermissionRequest::kDefaultOrigin));

    PermissionRequestManager::CreateForWebContents(web_contents());
    manager_ = PermissionRequestManager::FromWebContents(web_contents());
    manager_->set_enabled_app_level_notification_permission_for_testing(true);
    prompt_factory_ = std::make_unique<MockPermissionPromptFactory>(manager_);

    // This is needed to make sure prefs initialized in PermissionsUmaUtil
    // class.
    user_prefs::UserPrefs::Set(browser_context(), &prefs_);
    prefs_.registry()->RegisterBooleanPref(
        unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled,
        false);
  }

  void TearDown() override {
    prompt_factory_ = nullptr;
    manager_ = nullptr;
    content::RenderViewHostTestHarness::TearDown();
  }

  void Accept(PromptOptions prompt_options = std::monostate()) {
    if (std::holds_alternative<std::monostate>(prompt_options) &&
        manager_->Requests().front()->GetContentSettingsType() ==
            ContentSettingsType::GEOLOCATION_WITH_OPTIONS) {
      prompt_options = PromptOptions(GeolocationPromptOptions{
          .selected_accuracy = GeolocationAccuracy::kPrecise});
    }
    manager_->Accept(prompt_options);
  }

  void AcceptThisTime(PromptOptions prompt_options = std::monostate()) {
    if (std::holds_alternative<std::monostate>(prompt_options) &&
        manager_->Requests().front()->GetContentSettingsType() ==
            ContentSettingsType::GEOLOCATION_WITH_OPTIONS) {
      prompt_options = PromptOptions(GeolocationPromptOptions{
          .selected_accuracy = GeolocationAccuracy::kPrecise});
    }
    manager_->AcceptThisTime(prompt_options);
  }

  void Deny() { manager_->Deny(/*prompt_options=*/std::monostate()); }

  void Dismiss() { manager_->Dismiss(/*prompt_options=*/std::monostate()); }

  void Ignore() { manager_->Ignore(/*prompt_options=*/std::monostate()); }

  void OpenHelpCenterLink() {
#if !BUILDFLAG(IS_ANDROID)
    const ui::MouseEvent event(ui::EventType::kMousePressed, gfx::Point(),
                               gfx::Point(), ui::EventTimeForNow(), 0, 0);
#else  // BUILDFLAG(IS_ANDROID)
    const ui::TouchEvent event(
        ui::EventType::kTouchMoved, gfx::PointF(), gfx::PointF(),
        ui::EventTimeForNow(),
        ui::PointerDetails(ui::EventPointerType::kTouch, 1));
#endif
    manager_->OpenHelpCenterLink(event);
  }

  void WaitForFrameLoad() {
    // PermissionRequestManager ignores all parameters. Yay?
    manager_->DOMContentLoaded(nullptr);
  }

  void WaitForBubbleToBeShown() {
    manager_->DocumentOnLoadCompletedInPrimaryMainFrame();
    if (!manager_->IsRequestInProgress() && manager_->has_pending_requests()) {
      PermissionRequestObserver observer(web_contents());
      observer.Wait();
    }
  }

  void MockTabSwitchAway() {
    manager_->OnVisibilityChanged(content::Visibility::HIDDEN);
  }

  void MockTabSwitchBack() {
    manager_->OnVisibilityChanged(content::Visibility::VISIBLE);
  }

  virtual void NavigationEntryCommitted(
      const content::LoadCommittedDetails& details) {
    manager_->NavigationEntryCommitted(details);
  }

  std::unique_ptr<MockPermissionRequest::MockPermissionRequestState>
  CreateAndAddRequest(RequestType type,
                      bool should_be_seen,
                      int expected_request_count) {
    auto request_state =
        std::make_unique<MockPermissionRequest::MockPermissionRequestState>();
    std::unique_ptr<MockPermissionRequest> request =
        std::make_unique<MockPermissionRequest>(
            type, PermissionRequestGestureType::GESTURE,
            request_state->GetWeakPtr());
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();
    if (should_be_seen) {
      EXPECT_TRUE(prompt_factory_->RequestTypeSeen(type));
    } else {
      EXPECT_FALSE(prompt_factory_->RequestTypeSeen(type));
    }
    EXPECT_EQ(prompt_factory_->TotalRequestCount(), expected_request_count);

    return request_state;
  }

  void WaitAndAcceptPromptForRequest(
      MockPermissionRequest::MockPermissionRequestState* request_state,
      const PromptOptions& prompt_options = std::monostate()) {
    WaitForBubbleToBeShown();

    EXPECT_FALSE(request_state->finished);
    EXPECT_TRUE(prompt_factory_->is_visible());
    ASSERT_EQ(prompt_factory_->request_count(), 1);

    Accept(prompt_options);
    EXPECT_TRUE(request_state->granted);
  }

 protected:
  std::unique_ptr<MockPermissionRequest> CreateRequest(
      std::pair<RequestType, PermissionRequestGestureType> request_params,
      base::WeakPtr<MockPermissionRequest::MockPermissionRequestState> state =
          nullptr) {
    return std::make_unique<permissions::MockPermissionRequest>(
        request_params.first, request_params.second, state);
  }

  std::unique_ptr<permissions::MockPermissionRequest> CreateRequest(
      std::pair<GURL, RequestType> request_params,
      base::WeakPtr<MockPermissionRequest::MockPermissionRequestState> state =
          nullptr) {
    return std::make_unique<permissions::MockPermissionRequest>(
        request_params.first, request_params.second, state);
  }

  std::pair<RequestType, PermissionRequestGestureType> request1_;
  std::pair<RequestType, PermissionRequestGestureType> request2_;
  std::pair<RequestType, PermissionRequestGestureType> request_mic_;
  std::pair<RequestType, PermissionRequestGestureType> request_camera_;
#if !BUILDFLAG(IS_ANDROID)
  std::pair<RequestType, PermissionRequestGestureType> request_ptz_;
#endif

  std::pair<GURL, RequestType> iframe_request_same_domain_;
  std::pair<GURL, RequestType> iframe_request_other_domain_;
  std::pair<GURL, RequestType> iframe_request_camera_other_domain_;
  std::pair<GURL, RequestType> iframe_request_mic_other_domain_;

  raw_ptr<PermissionRequestManager> manager_;
  std::unique_ptr<MockPermissionPromptFactory> prompt_factory_;
  TestPermissionsClient client_;
  base::test::ScopedFeatureList feature_list_;
  TestingPrefServiceSimple prefs_;
};

////////////////////////////////////////////////////////////////////////////////
// General
////////////////////////////////////////////////////////////////////////////////

TEST_F(PermissionRequestManagerTest, NoRequests) {
  WaitForBubbleToBeShown();
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
  EXPECT_FALSE(
      PermissionUtil::ShouldCurrentRequestUsePermissionElementSecondaryUI(
          manager_, web_contents()));
  EXPECT_FALSE(
      PermissionUtil::ShouldCurrentRequestUsePermissionElementSecondaryUI(
          manager_));
}

TEST_F(PermissionRequestManagerTest, SingleRequest) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);

  Accept();
  EXPECT_TRUE(request1_state.granted);
}

TEST_F(PermissionRequestManagerTest, EmptyOptionsForGeolocation) {
  base::test::ScopedFeatureList enable_approximate_location{
      content_settings::features::kApproximateGeolocationPermission};

  MockPermissionRequest::MockPermissionRequestState request_state;
  std::unique_ptr<MockPermissionRequest> request =
      std::make_unique<MockPermissionRequest>(
          RequestType::kGeolocation, PermissionRequestGestureType::GESTURE,
          request_state.GetWeakPtr());

  base::RunLoop run_loop;
  request->RegisterOnPermissionDecidedCallback(run_loop.QuitClosure());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);

  manager_->Accept(std::monostate());
  run_loop.Run();

  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request_state.selected_accuracy.has_value());
}

TEST_F(PermissionRequestManagerTest, SequentialRequests) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  Accept();
  EXPECT_TRUE(request1_state.granted);
  EXPECT_FALSE(prompt_factory_->is_visible());

  MockPermissionRequest::MockPermissionRequestState request2_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_TRUE(request2_state.granted);
}

TEST_F(PermissionRequestManagerTest, ForgetRequestsOnPageNavigation) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_other_domain_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_other_domain_,
                    iframe_request_other_domain_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);

  NavigateAndCommit(GURL("http://www2.google.com/"));
  WaitForBubbleToBeShown();

  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_TRUE(request1_state.finished);
  EXPECT_TRUE(request2_state.finished);
  EXPECT_TRUE(iframe_request_other_domain_state.finished);
}

TEST_F(PermissionRequestManagerTest, RequestsDontNeedUserGesture) {
  WaitForFrameLoad();
  WaitForBubbleToBeShown();
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(iframe_request_other_domain_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_));

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
}

TEST_F(PermissionRequestManagerTest, RequestsNotSupported) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  Accept();
  EXPECT_TRUE(request1_state.granted);

  manager_->set_web_contents_supports_permission_requests(false);

  MockPermissionRequest::MockPermissionRequestState request2_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  EXPECT_TRUE(request2_state.cancelled);
}

TEST_F(PermissionRequestManagerTest, AllowlistForPermissionRequests) {
  manager_->set_allowlist_for_permission_requests(
      base::flat_set<RequestType>{RequestType::kCameraStream});

  MockPermissionRequest::MockPermissionRequestState disallowed_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, disallowed_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(disallowed_state.cancelled);
  EXPECT_FALSE(prompt_factory_->is_visible());

  MockPermissionRequest::MockPermissionRequestState allowed_state;
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, allowed_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_TRUE(allowed_state.granted);

  manager_->set_allowlist_for_permission_requests(std::nullopt);
  MockPermissionRequest::MockPermissionRequestState reset_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, reset_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  Accept();
  EXPECT_TRUE(reset_state.granted);
}

TEST_F(PermissionRequestManagerTest, UkmSourceIdIsCorrectlyPopulated) {
  ukm::InitializeSourceUrlRecorderForWebContents(web_contents());
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  std::unique_ptr<MockPermissionRequest> request = CreateRequest(request1_);
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);

  const std::vector<std::unique_ptr<PermissionRequest>>& requests =
      manager_->Requests();
  ASSERT_EQ(requests.size(), 1u);
  EXPECT_NE(requests[0]->get_ukm_source_id(), ukm::kInvalidSourceId);
  EXPECT_EQ(requests[0]->get_ukm_source_id(),
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());
}

////////////////////////////////////////////////////////////////////////////////
// Requests grouping
////////////////////////////////////////////////////////////////////////////////

// Android is the only platform that does not support the permission chip.
#if BUILDFLAG(IS_ANDROID)
// Most requests should never be grouped.
// Grouping for chip feature is tested in ThreeRequestsStackOrderChip.
TEST_F(PermissionRequestManagerTest, TwoRequestsUngrouped) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request2_state.granted);

  ASSERT_EQ(prompt_factory_->show_count(), 2);
}

// Tests for non-Android platforms which support the permission chip.
#else   // BUILDFLAG(IS_ANDROID)
TEST_F(PermissionRequestManagerTest, ThreeRequestsStackOrderChip) {
  // Test new permissions order, requests shouldn't be grouped.
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Test new permissions order by adding requests one at a time.
TEST_F(PermissionRequestManagerTest, ThreeRequestsOneByOneStackOrderChip) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}
#endif  // BUILDFLAG(IS_ANDROID)

// Only mic/camera requests from the same origin should be grouped.
TEST_F(PermissionRequestManagerTest, MicCameraGrouped) {
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request_camera_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, request_camera_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 2);

  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_TRUE(request_camera_state.granted);
}

// If mic/camera requests come from different origins, they should not be
// grouped.
TEST_F(PermissionRequestManagerTest, MicCameraDifferentOrigins) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(iframe_request_mic_other_domain_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_camera_));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
}

#if !BUILDFLAG(IS_ANDROID)
// Only camera/ptz requests from the same origin should be grouped.
TEST_F(PermissionRequestManagerTest, CameraPtzGrouped) {
  MockPermissionRequest::MockPermissionRequestState request_camera_state;
  MockPermissionRequest::MockPermissionRequestState request_ptz_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, request_camera_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_ptz_, request_ptz_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 2);

  Accept();
  EXPECT_TRUE(request_camera_state.granted);
  EXPECT_TRUE(request_ptz_state.granted);
}

TEST_F(PermissionRequestManagerTest, CameraPtzDifferentOrigins) {
  // If camera/ptz requests come from different origins, they should not be
  // grouped.
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(iframe_request_camera_other_domain_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_ptz_));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
}

// Only mic/camera/ptz requests from the same origin should be grouped.
TEST_F(PermissionRequestManagerTest, MicCameraPtzGrouped) {
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request_camera_state;
  MockPermissionRequest::MockPermissionRequestState request_ptz_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, request_camera_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_ptz_, request_ptz_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 3);

  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_TRUE(request_camera_state.granted);
  EXPECT_TRUE(request_ptz_state.granted);
}

// If mic/camera/ptz requests come from different origins, they should not be
// grouped.
TEST_F(PermissionRequestManagerTest, MicCameraPtzDifferentOrigins) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(iframe_request_mic_other_domain_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_camera_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_ptz_));
  WaitForBubbleToBeShown();

  // Requests should be split into two groups and each one will contain less
  // than 3 requests (1 request + 2 request for current logic and 2 requests + 1
  // request for chip).
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_LT(prompt_factory_->request_count(), 3);
  Accept();
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_LT(prompt_factory_->request_count(), 3);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests mix of grouped media requests and non-groupable request.
TEST_F(PermissionRequestManagerTest, MixOfMediaAndNotMediaRequests) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_camera_));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_mic_));
  WaitForBubbleToBeShown();

  // Requests should be split into two groups and each one will contain less
  // than 3 requests (1 request + 2 request for current logic and 2 requests + 1
  // request for chip).
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_LT(prompt_factory_->request_count(), 3);
  Accept();
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_LT(prompt_factory_->request_count(), 3);
  Accept();
}

TEST_F(PermissionRequestManagerTest, OpenHelpCenterLink) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(iframe_request_camera_other_domain_));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  OpenHelpCenterLink();
  SUCCEED();
}

TEST_F(PermissionRequestManagerTest, OpenHelpCenterLink_RequestNotSupported) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  EXPECT_DEATH_IF_SUPPORTED(OpenHelpCenterLink(), "");
}

////////////////////////////////////////////////////////////////////////////////
// Tab switching
////////////////////////////////////////////////////////////////////////////////

#if BUILDFLAG(IS_ANDROID)
TEST_F(PermissionRequestManagerTest, TwoRequestsTabSwitch) {
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request_camera_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, request_camera_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 2);

  MockTabSwitchAway();
  EXPECT_TRUE(prompt_factory_->is_visible());

  MockTabSwitchBack();
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 2);

  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_TRUE(request_camera_state.granted);
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(PermissionRequestManagerTest, PermissionRequestWhileTabSwitchedAway) {
  MockTabSwitchAway();
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  WaitForBubbleToBeShown();
  EXPECT_FALSE(prompt_factory_->is_visible());

  MockTabSwitchBack();
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
}

////////////////////////////////////////////////////////////////////////////////
// Duplicated requests
////////////////////////////////////////////////////////////////////////////////

TEST_F(PermissionRequestManagerTest, SameRequestRejected) {
  auto request1_state = CreateAndAddRequest(request1_.first, true, 1);
  auto dupe_request1_state = CreateAndAddRequest(request1_.first, true, 1);

  EXPECT_FALSE(request1_state->finished);

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state->granted);
  EXPECT_FALSE(prompt_factory_->is_visible());
}

class QuicklyDeletedRequest : public PermissionRequest {
 public:
  QuicklyDeletedRequest(const GURL& requesting_origin,
                        RequestType request_type,
                        PermissionRequestGestureType gesture_type)
      : PermissionRequest(
            std::make_unique<PermissionRequestData>(
                request_type,
                /*user_gesture=*/gesture_type ==
                    PermissionRequestGestureType::GESTURE,
                requesting_origin),
            base::BindLambdaForTesting(
                [](const PermissionPromptDecision& decision,
                   const PermissionRequestData&) { NOTREACHED(); })) {}

  static std::unique_ptr<QuicklyDeletedRequest> CreateRequest(
      MockPermissionRequest* request) {
    return std::make_unique<QuicklyDeletedRequest>(request->requesting_origin(),
                                                   request->request_type(),
                                                   request->GetGestureType());
  }
};

TEST_F(PermissionRequestManagerTest, DuplicateRequest) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request1_dupe_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request2_dupe_state;

  auto request1 = std::make_unique<MockPermissionRequest>(
      request1_.first, PermissionRequestGestureType::GESTURE,
      request1_state.GetWeakPtr());
  auto request1_dupe =
      request1->CreateDuplicateRequest(request1_dupe_state.GetWeakPtr());
  auto request2 = std::make_unique<MockPermissionRequest>(
      request2_.first, PermissionRequestGestureType::GESTURE,
      request2_state.GetWeakPtr());
  auto request2_dupe =
      request2->CreateDuplicateRequest(request2_dupe_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request2));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1_dupe));
  EXPECT_FALSE(request1_dupe_state.finished);
  EXPECT_FALSE(request1_state.finished);

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request2_dupe));
  EXPECT_FALSE(request2_dupe_state.finished);
  EXPECT_FALSE(request2_state.finished);

  WaitForBubbleToBeShown();
  Accept();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request2_dupe_state.finished);
    EXPECT_TRUE(request2_state.finished);
  } else {
    EXPECT_TRUE(request1_dupe_state.finished);
    EXPECT_TRUE(request1_state.finished);
  }

  WaitForBubbleToBeShown();
  Accept();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request1_dupe_state.finished);
    EXPECT_TRUE(request1_state.finished);
  } else {
    EXPECT_TRUE(request2_dupe_state.finished);
    EXPECT_TRUE(request2_state.finished);
  }
}

namespace {

enum class NestedDecisionType {
  kAccept,
  kAcceptThisTime,
  kDeny,
  kDismiss,
  kIgnore,
};

// Counts decisions, and optionally runs `on_decided` from `OnRequestDecided()`.
class DecisionObserver : public PermissionRequestManager::Observer {
 public:
  DecisionObserver(PermissionRequestManager* manager,
                   base::RepeatingClosure on_decided)
      : on_decided_(std::move(on_decided)) {
    observation_.Observe(manager);
  }

  int decision_count() const { return decision_count_; }

  // PermissionRequestManager::Observer:
  void OnRequestDecided(PermissionAction action) override {
    ++decision_count_;
    if (on_decided_) {
      on_decided_.Run();
    }
  }

 private:
  base::RepeatingClosure on_decided_;
  int decision_count_ = 0;
  base::ScopedObservation<PermissionRequestManager,
                          PermissionRequestManager::Observer>
      observation_{this};
};

// Runs each decision method both as the outer decision and as the nested one,
// so every method's guard is exercised on both sides.
class PermissionRequestManagerNestedDecisionTest
    : public PermissionRequestManagerTest,
      public testing::WithParamInterface<NestedDecisionType> {
 protected:
  void Decide() {
    switch (GetParam()) {
      case NestedDecisionType::kAccept:
        Accept();
        break;
      case NestedDecisionType::kAcceptThisTime:
        AcceptThisTime();
        break;
      case NestedDecisionType::kDeny:
        Deny();
        break;
      case NestedDecisionType::kDismiss:
        Dismiss();
        break;
      case NestedDecisionType::kIgnore:
        Ignore();
        break;
    }
  }
};

// A request's callback can lead to another decision on the requests that are
// being decided, e.g. when the location bar refreshes and resets its permission
// chip (crbug.com/593522968). The nested decision must be ignored, since
// finalizing the requests would free them while the outer decision is still
// using them.
TEST_P(PermissionRequestManagerNestedDecisionTest,
       NestedDecisionFromRequestCallbackIsIgnored) {
  auto request = std::make_unique<MockPermissionRequest>(
      request1_.first, PermissionRequestGestureType::GESTURE);
  auto request_dupe = request->CreateDuplicateRequest();
  bool request_in_progress_after_nested_decision = false;
  request_dupe->RegisterOnPermissionDecidedCallback(
      base::BindLambdaForTesting([&] {
        Decide();
        request_in_progress_after_nested_decision =
            manager_->IsRequestInProgress();
      }));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request_dupe));
  DecisionObserver observer(manager_, base::RepeatingClosure());

  Decide();

  EXPECT_TRUE(request_in_progress_after_nested_decision);
  EXPECT_EQ(observer.decision_count(), 1);
  EXPECT_FALSE(manager_->IsRequestInProgress());
}

// Same as above, but the nested decision comes from an observer of the outer
// decision, e.g. `ChipController::OnRequestDecided()` resetting the chip.
TEST_P(PermissionRequestManagerNestedDecisionTest,
       NestedDecisionFromObserverIsIgnored) {
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  WaitForBubbleToBeShown();
  bool request_in_progress_after_nested_decision = false;
  DecisionObserver observer(manager_, base::BindLambdaForTesting([&] {
                              Ignore();
                              request_in_progress_after_nested_decision =
                                  manager_->IsRequestInProgress();
                            }));

  Decide();

  EXPECT_TRUE(request_in_progress_after_nested_decision);
  EXPECT_EQ(observer.decision_count(), 1);
  EXPECT_FALSE(manager_->IsRequestInProgress());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PermissionRequestManagerNestedDecisionTest,
    testing::Values(NestedDecisionType::kAccept,
                    NestedDecisionType::kAcceptThisTime,
                    NestedDecisionType::kDeny,
                    NestedDecisionType::kDismiss,
                    NestedDecisionType::kIgnore),
    [](const testing::TestParamInfo<NestedDecisionType>& info) {
      switch (info.param) {
        case NestedDecisionType::kAccept:
          return "Accept";
        case NestedDecisionType::kAcceptThisTime:
          return "AcceptThisTime";
        case NestedDecisionType::kDeny:
          return "Deny";
        case NestedDecisionType::kDismiss:
          return "Dismiss";
        case NestedDecisionType::kIgnore:
          return "Ignore";
      }
      NOTREACHED();
    });

}  // namespace

TEST_F(PermissionRequestManagerTest,
       QueuedRequestFromDetachedSubframeCancelsDuplicates) {
  MockPermissionRequest::MockPermissionRequestState active_state;
  MockPermissionRequest::MockPermissionRequestState subframe_primary_state;
  MockPermissionRequest::MockPermissionRequestState subframe_dupe_state;
  MockPermissionRequest::MockPermissionRequestState later_request_state;

  // Show an initial active prompt on the primary main frame.
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request_mic_, active_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());

  // Create a child frame and queue a low-priority request and its duplicate so
  // it stays queued behind the active prompt on chip platforms as well.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  const GURL kRequesterOrigin("https://requester.example.com");
  const GURL kEmbedderOriginA(MockPermissionRequest::kDefaultOrigin);
  auto subframe_primary = std::make_unique<MockPermissionRequest>(
      std::make_unique<PermissionRequestData>(
          RequestType::kNotifications, /*user_gesture=*/true, kRequesterOrigin,
          kEmbedderOriginA),
      subframe_primary_state.GetWeakPtr());
  auto subframe_dupe = subframe_primary->CreateDuplicateRequest(
      subframe_dupe_state.GetWeakPtr());

  manager_->AddRequest(subframe, std::move(subframe_primary));
  manager_->AddRequest(subframe, std::move(subframe_dupe));
  EXPECT_FALSE(subframe_primary_state.finished);
  EXPECT_FALSE(subframe_dupe_state.finished);

  // Detach the subframe while its primary request is queued.
  content::RenderFrameHostTester::For(subframe)->Detach();

  // Accepting the active prompt schedules DequeueRequestIfNeeded(), which
  // pops the next request with an inactive source frame and must cancel and
  // finish both the primary and its duplicate.
  Accept();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return subframe_primary_state.finished && subframe_dupe_state.finished;
  }));
  EXPECT_TRUE(active_state.granted);
  EXPECT_TRUE(subframe_primary_state.cancelled);
  EXPECT_TRUE(subframe_primary_state.finished);
  EXPECT_FALSE(subframe_primary_state.granted);
  EXPECT_TRUE(subframe_dupe_state.cancelled);
  EXPECT_TRUE(subframe_dupe_state.finished);
  EXPECT_FALSE(subframe_dupe_state.granted);
  EXPECT_FALSE(prompt_factory_->is_visible());

  // Navigating to another site and accepting a request for the same requesting
  // origin must only grant the new request.
  const GURL kEmbedderOriginB("https://other-embedder.example.com");
  NavigateAndCommit(kEmbedderOriginB);
  auto later_request = std::make_unique<MockPermissionRequest>(
      std::make_unique<PermissionRequestData>(
          RequestType::kNotifications, /*user_gesture=*/true, kRequesterOrigin,
          kEmbedderOriginB),
      later_request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(later_request));
  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_TRUE(later_request_state.granted);
  EXPECT_TRUE(later_request_state.finished);
  EXPECT_FALSE(subframe_dupe_state.granted);
}

TEST_F(PermissionRequestManagerTest,
       ReprioritizeFromDetachedSubframeCancelsDuplicates) {
  MockPermissionRequest::MockPermissionRequestState active_state;
  MockPermissionRequest::MockPermissionRequestState subframe_primary_state;
  MockPermissionRequest::MockPermissionRequestState subframe_dupe_state;
  MockPermissionRequest::MockPermissionRequestState trigger_state;
  MockPermissionRequest::MockPermissionRequestState later_request_state;

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  const GURL kRequesterOrigin("https://requester.example.com");
  const GURL kEmbedderOriginA(MockPermissionRequest::kDefaultOrigin);
  auto subframe_primary = std::make_unique<MockPermissionRequest>(
      std::make_unique<PermissionRequestData>(
          RequestType::kStorageAccess, /*user_gesture=*/true, kRequesterOrigin,
          kEmbedderOriginA),
      subframe_primary_state.GetWeakPtr());
  auto subframe_dupe = subframe_primary->CreateDuplicateRequest(
      subframe_dupe_state.GetWeakPtr());

  if (PermissionUtil::DoesPlatformSupportChip()) {
    // Show the Storage Access request and coalesce its duplicate, then preempt
    // it back to the front of the pending queue with a non-low-priority
    // request.
    manager_->AddRequest(subframe, std::move(subframe_primary));
    manager_->AddRequest(subframe, std::move(subframe_dupe));
    WaitForBubbleToBeShown();
    ASSERT_TRUE(prompt_factory_->is_visible());

    manager_->AddRequest(
        web_contents()->GetPrimaryMainFrame(),
        CreateRequest(request_mic_, active_state.GetWeakPtr()));
    WaitForBubbleToBeShown();
    ASSERT_TRUE(prompt_factory_->is_visible());
  } else {
    // On non-chip platforms, queue the Storage Access request and its duplicate
    // behind an active prompt.
    manager_->AddRequest(
        web_contents()->GetPrimaryMainFrame(),
        CreateRequest(request_mic_, active_state.GetWeakPtr()));
    WaitForBubbleToBeShown();
    ASSERT_TRUE(prompt_factory_->is_visible());

    manager_->AddRequest(subframe, std::move(subframe_primary));
    manager_->AddRequest(subframe, std::move(subframe_dupe));
  }

  EXPECT_FALSE(subframe_primary_state.finished);
  EXPECT_FALSE(subframe_dupe_state.finished);

  // Detach the subframe while its Storage Access primary is at the front of
  // the pending queue, then add a new low-priority request to trigger
  // ReprioritizeCurrentRequestIfNeeded().
  content::RenderFrameHostTester::For(subframe)->Detach();
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, trigger_state.GetWeakPtr()));

  // ReprioritizeCurrentRequestIfNeeded() must have popped and cancelled both
  // the detached primary and its duplicate immediately.
  EXPECT_TRUE(subframe_primary_state.cancelled);
  EXPECT_TRUE(subframe_primary_state.finished);
  EXPECT_FALSE(subframe_primary_state.granted);
  EXPECT_TRUE(subframe_dupe_state.cancelled);
  EXPECT_TRUE(subframe_dupe_state.finished);
  EXPECT_FALSE(subframe_dupe_state.granted);

  // Navigating to another site and accepting a Storage Access request for the
  // same requesting origin must only grant the new request.
  const GURL kEmbedderOriginB("https://other-embedder.example.com");
  NavigateAndCommit(kEmbedderOriginB);
  auto later_request = std::make_unique<MockPermissionRequest>(
      std::make_unique<PermissionRequestData>(
          RequestType::kStorageAccess, /*user_gesture=*/true, kRequesterOrigin,
          kEmbedderOriginB),
      later_request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(later_request));
  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_TRUE(later_request_state.granted);
  EXPECT_TRUE(later_request_state.finished);
  EXPECT_FALSE(subframe_dupe_state.granted);
}

TEST_F(PermissionRequestManagerTest,
       GroupedRequestFromDetachedSubframeCancelsDuplicates) {
  MockPermissionRequest::MockPermissionRequestState main_request_state;
  MockPermissionRequest::MockPermissionRequestState subframe_request_state;
  MockPermissionRequest::MockPermissionRequestState subframe_dupe_state;

  content::RenderFrameHost* subframe1 =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe1");
  content::RenderFrameHost* subframe2 =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe2");

  auto req_camera =
      CreateRequest(request_camera_, main_request_state.GetWeakPtr());
  auto req_mic =
      CreateRequest(request_mic_, subframe_request_state.GetWeakPtr());
  auto req_mic_dupe =
      req_mic->CreateDuplicateRequest(subframe_dupe_state.GetWeakPtr());

  // Queue both groupable media requests before the bubble is shown, ordering
  // them so `req_camera` is dequeued first and `req_mic` is inspected in the
  // grouping loop of DequeueRequestIfNeeded.
  if (PermissionUtil::DoesPlatformSupportChip()) {
    manager_->AddRequest(subframe2, std::move(req_mic));
    manager_->AddRequest(subframe2, std::move(req_mic_dupe));
    manager_->AddRequest(subframe1, std::move(req_camera));
  } else {
    manager_->AddRequest(subframe1, std::move(req_camera));
    manager_->AddRequest(subframe2, std::move(req_mic));
    manager_->AddRequest(subframe2, std::move(req_mic_dupe));
  }

  content::RenderFrameHostTester::For(subframe2)->Detach();

  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  EXPECT_TRUE(subframe_request_state.cancelled);
  EXPECT_TRUE(subframe_request_state.finished);
  EXPECT_TRUE(subframe_dupe_state.cancelled);
  EXPECT_TRUE(subframe_dupe_state.finished);

  Accept();
  EXPECT_TRUE(main_request_state.granted);
  EXPECT_TRUE(main_request_state.finished);
  EXPECT_FALSE(subframe_dupe_state.granted);
}

TEST_F(PermissionRequestManagerTest,
       PostponedEmbeddedRequestDoesNotCancelQueuedNonEmbeddedDuplicates) {
#if BUILDFLAG(IS_ANDROID)
  base::AutoReset<bool> enable_android_permissions =
      EnableAllAndroidPermissionsForTesting();
#endif
  const GURL origin(MockPermissionRequest::kDefaultOrigin);
  // Pre-allow mic while leaving camera undecided so the embedded prompt flow
  // shows camera (kAsk) and postpones mic (kPreviouslyGranted).
  client_.GetSettingsMap(browser_context())
      ->SetContentSettingDefaultScope(origin, origin,
                                      ContentSettingsType::MEDIASTREAM_MIC,
                                      CONTENT_SETTING_ALLOW);

  MockPermissionRequest::MockPermissionRequestState pepc_camera_state;
  MockPermissionRequest::MockPermissionRequestState pepc_mic_state;
  MockPermissionRequest::MockPermissionRequestState js_mic_primary_state;
  MockPermissionRequest::MockPermissionRequestState js_mic_dupe_state;

  auto pepc_camera = std::make_unique<MockPermissionRequest>(
      origin, RequestType::kCameraStream,
      /*embedded_permission_element_initiated=*/true,
      pepc_camera_state.GetWeakPtr());
  auto pepc_mic = std::make_unique<MockPermissionRequest>(
      origin, RequestType::kMicStream,
      /*embedded_permission_element_initiated=*/true,
      pepc_mic_state.GetWeakPtr());

  // Queue both grouped PEPC requests before showing the bubble.
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(pepc_camera));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(pepc_mic));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  ASSERT_NE(manager_->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(manager_->GetEmbeddedPromptFlowModel()->prompt_variant(),
            EmbeddedPermissionPromptFlowModel::Variant::kAsk);
  ASSERT_EQ(manager_->Requests().size(), 1u);
  EXPECT_EQ(manager_->Requests()[0]->request_type(),
            RequestType::kCameraStream);

  // While `pepc_mic` is postponed (not in `requests_` or
  // `pending_permission_requests_`), queue a non-PEPC mic request (kMedium
  // priority) and its duplicate.
  auto js_mic_primary =
      CreateRequest(request_mic_, js_mic_primary_state.GetWeakPtr());
  auto js_mic_dupe =
      js_mic_primary->CreateDuplicateRequest(js_mic_dupe_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(js_mic_primary));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(js_mic_dupe));
  EXPECT_FALSE(js_mic_primary_state.finished);
  EXPECT_FALSE(js_mic_dupe_state.finished);

  // Dismissing the PEPC camera prompt finalizes `pepc_mic` via
  // FinalizeAndCancelRequest(). Because `js_mic_primary` is live in
  // `pending_permission_requests_` (in a different priority bucket),
  // HasMatchingLiveRequest() must return true and leave `js_mic_dupe` intact.
  Dismiss();
  EXPECT_TRUE(pepc_camera_state.cancelled);
  EXPECT_TRUE(pepc_camera_state.finished);
  EXPECT_TRUE(pepc_mic_state.cancelled);
  EXPECT_TRUE(pepc_mic_state.finished);
  EXPECT_FALSE(js_mic_primary_state.cancelled);
  EXPECT_FALSE(js_mic_primary_state.finished);
  EXPECT_FALSE(js_mic_dupe_state.cancelled);
  EXPECT_FALSE(js_mic_dupe_state.finished);

  // When the queued non-PEPC mic prompt is shown and accepted, both
  // `js_mic_primary` and `js_mic_dupe` must be granted.
  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_TRUE(js_mic_primary_state.granted);
  EXPECT_TRUE(js_mic_primary_state.finished);
  EXPECT_TRUE(js_mic_dupe_state.granted);
  EXPECT_TRUE(js_mic_dupe_state.finished);
}

TEST_F(PermissionRequestManagerTest,
       GeolocationDifferentPromptTypeNotCoalesced) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      content_settings::features::kApproximateGeolocationPermission);

  MockPermissionRequest::MockPermissionRequestState request_approximate_state;
  MockPermissionRequest::MockPermissionRequestState request_upgrade_state;

  auto request_approximate = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kGeolocation,
      PermissionRequestGestureType::GESTURE,
      GeolocationPromptType::kApproximateOnly,
      request_approximate_state.GetWeakPtr());
  auto request_upgrade = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kGeolocation,
      PermissionRequestGestureType::GESTURE,
      GeolocationPromptType::kUpgradeToPrecise,
      request_upgrade_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request_approximate));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);

  // A precise/upgrade request must not be coalesced into duplicate_requests_
  // of an approximate-only request
  // (https://issues.chromium.org/issues/569012366).
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request_upgrade));
  EXPECT_FALSE(request_approximate_state.finished);
  EXPECT_FALSE(request_upgrade_state.finished);

  // Accept the approximate prompt. Only the approximate request should finish.
  Accept();
  EXPECT_TRUE(request_approximate_state.finished);
  EXPECT_TRUE(request_approximate_state.granted);
  EXPECT_FALSE(request_upgrade_state.finished);

  // The upgrade request must be shown as its own separate prompt.
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);

  // Accept the upgrade prompt.
  Accept();
  EXPECT_TRUE(request_upgrade_state.finished);
  EXPECT_TRUE(request_upgrade_state.granted);
  EXPECT_FALSE(prompt_factory_->is_visible());
}

TEST_F(PermissionRequestManagerTest, GeolocationSamePromptTypeCoalesced) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      content_settings::features::kApproximateGeolocationPermission);

  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;

  auto request1 = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kGeolocation,
      PermissionRequestGestureType::GESTURE,
      GeolocationPromptType::kApproximateOnly, request1_state.GetWeakPtr());
  auto request2 = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kGeolocation,
      PermissionRequestGestureType::GESTURE,
      GeolocationPromptType::kApproximateOnly, request2_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);

  // A request with the same prompt type should be coalesced as a duplicate.
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request2));
  EXPECT_FALSE(request1_state.finished);
  EXPECT_FALSE(request2_state.finished);

  // Accepting the visible prompt resolves both requests simultaneously.
  Accept();
  EXPECT_TRUE(request1_state.finished);
  EXPECT_TRUE(request1_state.granted);
  EXPECT_TRUE(request2_state.finished);
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(prompt_factory_->is_visible());
}

////////////////////////////////////////////////////////////////////////////////
// Requests from iframes
////////////////////////////////////////////////////////////////////////////////

TEST_F(PermissionRequestManagerTest, MainFrameNoRequestIFrameRequest) {
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_same_domain_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_same_domain_,
                    iframe_request_same_domain_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  WaitForFrameLoad();

  EXPECT_TRUE(prompt_factory_->is_visible());
  Dismiss();
  EXPECT_TRUE(iframe_request_same_domain_state.finished);
}

TEST_F(PermissionRequestManagerTest, MainFrameAndIFrameRequestSameDomain) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_same_domain_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_same_domain_,
                    iframe_request_same_domain_state.GetWeakPtr()));
  WaitForFrameLoad();
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(1, prompt_factory_->request_count());
  Dismiss();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(iframe_request_same_domain_state.finished);
    EXPECT_FALSE(request1_state.finished);
  } else {
    EXPECT_TRUE(request1_state.finished);
    EXPECT_FALSE(iframe_request_same_domain_state.finished);
  }

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(1, prompt_factory_->request_count());

  Dismiss();
  EXPECT_FALSE(prompt_factory_->is_visible());
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request1_state.finished);
  } else {
    EXPECT_TRUE(iframe_request_same_domain_state.finished);
  }
}

TEST_F(PermissionRequestManagerTest, MainFrameAndIFrameRequestOtherDomain) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_other_domain_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_other_domain_,
                    iframe_request_other_domain_state.GetWeakPtr()));
  WaitForFrameLoad();
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  Dismiss();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
    EXPECT_FALSE(request1_state.finished);
  } else {
    EXPECT_TRUE(request1_state.finished);
    EXPECT_FALSE(iframe_request_other_domain_state.finished);
  }

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  Dismiss();
  EXPECT_TRUE(iframe_request_other_domain_state.finished);
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request1_state.finished);
  } else {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
  }
}

TEST_F(PermissionRequestManagerTest, IFrameRequestWhenMainRequestVisible) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_other_domain_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_same_domain_,
                    iframe_request_other_domain_state.GetWeakPtr()));
  WaitForFrameLoad();
  WaitForBubbleToBeShown();
  ASSERT_EQ(prompt_factory_->request_count(), 1);
  Dismiss();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
    EXPECT_FALSE(request1_state.finished);
  } else {
    EXPECT_TRUE(request1_state.finished);
    EXPECT_FALSE(iframe_request_other_domain_state.finished);
  }

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);
  Dismiss();
  EXPECT_TRUE(iframe_request_other_domain_state.finished);
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request1_state.finished);
  } else {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
  }
}

TEST_F(PermissionRequestManagerTest,
       IFrameRequestOtherDomainWhenMainRequestVisible) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState
      iframe_request_other_domain_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(iframe_request_other_domain_,
                    iframe_request_other_domain_state.GetWeakPtr()));
  WaitForFrameLoad();
  WaitForBubbleToBeShown();
  Dismiss();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
    EXPECT_FALSE(request1_state.finished);
  } else {
    EXPECT_TRUE(request1_state.finished);
    EXPECT_FALSE(iframe_request_other_domain_state.finished);
  }

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  Dismiss();
  if (PermissionUtil::DoesPlatformSupportChip()) {
    EXPECT_TRUE(request1_state.finished);
  } else {
    EXPECT_TRUE(iframe_request_other_domain_state.finished);
  }
}

////////////////////////////////////////////////////////////////////////////////
// UMA logging
////////////////////////////////////////////////////////////////////////////////

// This code path (calling Accept on a non-merged bubble, with no accepted
// permission) would never be used in actual Chrome, but its still tested for
// completeness.
TEST_F(PermissionRequestManagerTest, UMAForSimpleDeniedBubbleAlternatePath) {
  base::HistogramTester histograms;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  WaitForBubbleToBeShown();
  // No need to test UMA for showing prompts again, they were tested in
  // UMAForSimpleAcceptedBubble.

  Deny();
  histograms.ExpectUniqueSample(
      PermissionUmaUtil::kPermissionsPromptDenied,
      static_cast<base::HistogramBase::Sample32>(
          base::FeatureList::IsEnabled(
              content_settings::features::kApproximateGeolocationPermission)
              ? RequestTypeForUma::PERMISSION_GEOLOCATION_APPROXIMATE_OR_PRECISE
              : RequestTypeForUma::PERMISSION_GEOLOCATION),
      1);
}

TEST_F(PermissionRequestManagerTest, UMAForTabSwitching) {
  base::HistogramTester histograms;

  RequestTypeForUma geolocation_request_type =
      base::FeatureList::IsEnabled(
          content_settings::features::kApproximateGeolocationPermission)
          ? RequestTypeForUma::PERMISSION_GEOLOCATION_APPROXIMATE_OR_PRECISE
          : RequestTypeForUma::PERMISSION_GEOLOCATION;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_));
  WaitForBubbleToBeShown();
  histograms.ExpectUniqueSample(
      PermissionUmaUtil::kPermissionsPromptShown,
      static_cast<base::HistogramBase::Sample32>(geolocation_request_type), 1);

  MockTabSwitchAway();
  MockTabSwitchBack();
  histograms.ExpectUniqueSample(
      PermissionUmaUtil::kPermissionsPromptShown,
      static_cast<base::HistogramBase::Sample32>(geolocation_request_type), 1);
}

////////////////////////////////////////////////////////////////////////////////
// UI selectors
////////////////////////////////////////////////////////////////////////////////

// Simulate a PermissionUiSelector that simply returns a predefined |ui_to_use|
// every time.
class MockNotificationGeolocationPermissionUiSelector
    : public PermissionUiSelector {
 public:
  explicit MockNotificationGeolocationPermissionUiSelector(
      const Decision& decision,
      std::optional<PermissionUiSelector::PredictionGrantLikelihood>
          prediction_likelihood,
      std::optional<base::TimeDelta> async_delay)
      : decision_(decision),
        prediction_likelihood_(prediction_likelihood),
        async_delay_(async_delay) {}

  void SelectUiToUse(content::WebContents* web_contents,
                     PermissionRequest* request,
                     DecisionMadeCallback callback) override {
    selected_ui_to_use_ = true;
    if (async_delay_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              &MockNotificationGeolocationPermissionUiSelector::RunCallback,
              weak_factory_.GetWeakPtr(), std::move(callback)),
          async_delay_.value());
    } else {
      std::move(callback).Run(decision_);
    }
  }

  void Cancel() override { weak_factory_.InvalidateWeakPtrs(); }

  bool IsPermissionRequestSupported(RequestType request_type) override {
    return request_type == RequestType::kNotifications ||
           request_type == RequestType::kGeolocation;
  }

  std::optional<PermissionUiSelector::PredictionGrantLikelihood>
  PredictedGrantLikelihoodForUKM() override {
    return prediction_likelihood_;
  }

  static void CreateForManager(
      PermissionRequestManager* manager,
      const Decision& decision,
      std::optional<base::TimeDelta> async_delay,
      std::optional<PermissionUiSelector::PredictionGrantLikelihood>
          prediction_likelihood = std::nullopt) {
    manager->add_permission_ui_selector_for_testing(
        std::make_unique<MockNotificationGeolocationPermissionUiSelector>(
            decision, prediction_likelihood, async_delay));
  }

  bool selected_ui_to_use() const { return selected_ui_to_use_; }

 private:
  void RunCallback(DecisionMadeCallback callback) {
    std::move(callback).Run(decision_);
  }

  Decision decision_;
  std::optional<PermissionUiSelector::PredictionGrantLikelihood>
      prediction_likelihood_;
  std::optional<base::TimeDelta> async_delay_;
  bool selected_ui_to_use_ = false;
  base::WeakPtrFactory<MockNotificationGeolocationPermissionUiSelector>
      weak_factory_{this};
};

// Same as the MockNotificationGeolocationPermissionUiSelector but handling only
// the Camera stream request type
class MockCameraStreamPermissionUiSelector
    : public MockNotificationGeolocationPermissionUiSelector {
 public:
  explicit MockCameraStreamPermissionUiSelector(
      const Decision& decision,
      std::optional<PermissionUiSelector::PredictionGrantLikelihood>
          prediction_likelihood,
      std::optional<base::TimeDelta> async_delay)
      : MockNotificationGeolocationPermissionUiSelector(decision,
                                                        prediction_likelihood,
                                                        async_delay) {}

  bool IsPermissionRequestSupported(RequestType request_type) override {
    return request_type == RequestType::kCameraStream;
  }

  static void CreateForManager(
      PermissionRequestManager* manager,
      const Decision& decision,
      std::optional<base::TimeDelta> async_delay,
      std::optional<PermissionUiSelector::PredictionGrantLikelihood>
          prediction_likelihood = std::nullopt) {
    manager->add_permission_ui_selector_for_testing(
        std::make_unique<MockCameraStreamPermissionUiSelector>(
            decision, prediction_likelihood, async_delay));
  }
};

TEST_F(PermissionRequestManagerTest,
       UiSelectorNotUsedForPermissionsOtherThanNotification) {
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(PermissionUiSelector::QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  MockPermissionRequest::MockPermissionRequestState request_camera_state;
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_camera_, request_camera_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  ASSERT_TRUE(
      prompt_factory_->RequestTypeSeen(request_camera_state.request_type));
  EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();

  EXPECT_TRUE(request_camera_state.granted);
}

TEST_F(PermissionRequestManagerTest, UiSelectorUsedForNotifications) {
  const struct {
    Decision decision;
    std::optional<base::TimeDelta> async_delay;
  } kTests[] = {
      {Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                            Decision::ShowNoWarning()),
       std::make_optional<base::TimeDelta>()},
      {Decision::UseNormalUiAndShowNoWarning(),
       std::make_optional<base::TimeDelta>()},
      {Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                            Decision::ShowNoWarning()),
       std::nullopt},
      {Decision::UseNormalUiAndShowNoWarning(), std::nullopt},
  };

  for (const auto& test : kTests) {
    manager_->clear_permission_ui_selector_for_testing();
    MockNotificationGeolocationPermissionUiSelector::CreateForManager(
        manager_, test.decision, test.async_delay);

    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
        request_state.GetWeakPtr());

    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(prompt_factory_->is_visible());
    EXPECT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
    EXPECT_EQ(test.decision.quiet_ui_reason.has_value(),
              manager_->ShouldCurrentRequestUseQuietUI());
    Accept();

    EXPECT_TRUE(request_state.granted);
  }
}

TEST_F(PermissionRequestManagerTest, UiSelectorUsedForGeolocation) {
  base::test::ScopedFeatureList enable_approximate_location;
  enable_approximate_location
      .InitWithFeatures(/*enabled_features=*/
                        {features::kPermissionPredictionsGeolocationAccuracy,
                         content_settings::features::
                             kApproximateGeolocationPermission},
                        /*disabled_features=*/{});

  const struct {
    Decision decision;
    std::optional<base::TimeDelta> async_delay;
    GeolocationAccuracy expected_accuracy;
  } kTests[] = {
      {
          Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                               Decision::ShowNoWarning()),
          std::make_optional<base::TimeDelta>(),
          GeolocationAccuracy::kPrecise,
      },
      {
          Decision::UseNormalUiAndShowNoWarning(),
          std::make_optional<base::TimeDelta>(),
          GeolocationAccuracy::kPrecise,
      },
      {
          Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                               Decision::ShowNoWarning()),
          std::nullopt,
          GeolocationAccuracy::kPrecise,
      },
      {
          Decision::UseNormalUiAndShowNoWarning(),
          std::nullopt,
          GeolocationAccuracy::kPrecise,
      },
      {
          Decision::UseNormalUi(
              Decision::ShowNoWarning(),
              PermissionUiSelector::GeolocationAccuracy::kApproximate),
          std::nullopt,
          GeolocationAccuracy::kApproximate,
      },
      {
          Decision::UseNormalUi(
              Decision::ShowNoWarning(),
              PermissionUiSelector::GeolocationAccuracy::kPrecise),
          std::nullopt,
          GeolocationAccuracy::kPrecise,
      },
  };

  for (const auto& test : kTests) {
    ukm::InitializeSourceUrlRecorderForWebContents(web_contents());
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    manager_->clear_permission_ui_selector_for_testing();
    MockNotificationGeolocationPermissionUiSelector::CreateForManager(
        manager_, test.decision, test.async_delay);

    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::GESTURE,
        request_state.GetWeakPtr());

    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(prompt_factory_->is_visible());
    EXPECT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
    EXPECT_EQ(test.decision.quiet_ui_reason.has_value(),
              manager_->ShouldCurrentRequestUseQuietUI());
    EXPECT_EQ(test.expected_accuracy,
              manager_->GetInitialGeolocationAccuracySelection());
    Accept();

    EXPECT_TRUE(request_state.granted);

    const auto entries = ukm_recorder.GetEntriesByName("Permission");
    ASSERT_EQ(1u, entries.size());
    const auto* entry = entries.back().get();
    EXPECT_EQ(*ukm_recorder.GetEntryMetric(
                  entry, "InitialGeolocationAccuracySelection"),
              static_cast<int64_t>(test.expected_accuracy));
  }
}

// Regression test for crbug.com/548056474.
TEST_F(PermissionRequestManagerTest,
       WebContentsDestroyedWithInFlightGeolocationAccuracySelector) {
  base::test::ScopedFeatureList enable_approximate_location;
  enable_approximate_location.InitWithFeatures(
      /*enabled_features=*/
      {features::kPermissionPredictionsGeolocationAccuracy,
       content_settings::features::kApproximateGeolocationPermission},
      /*disabled_features=*/{});

  ukm::InitializeSourceUrlRecorderForWebContents(web_contents());
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_, Decision::UseNormalUiAndShowNoWarning(),
      /*async_delay=*/base::Days(1));

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kGeolocation, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return manager_->IsRequestInProgress(); }));

  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_TRUE(manager_->IsRequestInProgress());

  prompt_factory_.reset();
  manager_ = nullptr;
  DeleteContents();

  EXPECT_TRUE(request_state.cancelled);

  const auto entries = ukm_recorder.GetEntriesByName("Permission");
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(*ukm_recorder.GetEntryMetric(entries.back().get(),
                                         "InitialGeolocationAccuracySelection"),
            static_cast<int64_t>(GeolocationAccuracy::kPrecise));
}

TEST_F(PermissionRequestManagerTest,
       UiSelectionHappensSeparatelyForEachRequest) {
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::make_optional<base::TimeDelta>());
  auto request1 = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE);
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();

  auto request2 = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE);
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_, Decision::UseNormalUiAndShowNoWarning(),
      std::make_optional<base::TimeDelta>());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request2));
  WaitForBubbleToBeShown();
  EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();
}

TEST_F(PermissionRequestManagerTest, SkipNextUiSelector) {
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      /* async_delay */ std::nullopt);
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_, Decision::UseNormalUiAndShowNoWarning(),
      /* async_delay */ std::nullopt);
  auto request1 = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE);
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();
  auto* next_selector =
      manager_->get_permission_ui_selectors_for_testing().back().get();
  EXPECT_FALSE(static_cast<MockNotificationGeolocationPermissionUiSelector*>(
                   next_selector)
                   ->selected_ui_to_use());
  EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();
}

TEST_F(PermissionRequestManagerTest, MultipleUiSelectors) {
  base::test::ScopedFeatureList
      enable_permission_predictions_geolocation_accuracy(
          features::kPermissionPredictionsGeolocationAccuracy);

  const struct {
    std::vector<Decision> decisions;
    std::vector<bool> simulate_delayed_decision;
    std::optional<QuietUiReason> expected_reason;
    GeolocationAccuracy expected_accuracy;
  } kTests[] = {
      // Simple sync selectors, first one should take priority.
      {
          {Decision::UseQuietUi(QuietUiReason::kTriggeredByCrowdDeny,
                                Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {false, false},
          QuietUiReason::kTriggeredByCrowdDeny,
          GeolocationAccuracy::kPrecise,
      },
      {
          {Decision::UseQuietUi(
               QuietUiReason::kTriggeredDueToDisruptiveBehavior,
               Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {false, false},
          QuietUiReason::kTriggeredDueToDisruptiveBehavior,
          GeolocationAccuracy::kPrecise,
      },
      {
          {Decision::UseQuietUi(
               QuietUiReason::kTriggeredDueToDisruptiveBehavior,
               Decision::ShowNoWarning()),
           Decision::UseQuietUi(
               QuietUiReason::kServicePredictedVeryUnlikelyGrant,
               Decision::ShowNoWarning())},
          {false, false},
          QuietUiReason::kTriggeredDueToDisruptiveBehavior,
          GeolocationAccuracy::kPrecise,
      },
      {
          {Decision::UseQuietUi(
               QuietUiReason::kTriggeredDueToDisruptiveBehavior,
               Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kTriggeredByCrowdDeny,
                                Decision::ShowNoWarning())},
          {false, false},
          QuietUiReason::kTriggeredDueToDisruptiveBehavior,
          GeolocationAccuracy::kPrecise,
      },
      // First selector is async but should still take priority even if it
      // returns later.
      {
          {Decision::UseQuietUi(QuietUiReason::kTriggeredByCrowdDeny,
                                Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {true, false},
          QuietUiReason::kTriggeredByCrowdDeny,
          GeolocationAccuracy::kPrecise,
      },
      {
          {Decision::UseQuietUi(
               QuietUiReason::kTriggeredDueToDisruptiveBehavior,
               Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {true, false},
          QuietUiReason::kTriggeredDueToDisruptiveBehavior,
          GeolocationAccuracy::kPrecise,
      },
      // The first selector that has a quiet ui decision should be used.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kTriggeredDueToAbusiveContent,
                                Decision::ShowNoWarning()),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {false, true, true, false},
          QuietUiReason::kTriggeredDueToAbusiveContent,
          GeolocationAccuracy::kPrecise,
      },
      // If all selectors return a normal ui, it should use a normal ui.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning()},
          {false, true},
          std::nullopt,
          GeolocationAccuracy::kPrecise,
      },
      // If all selectors return a normal ui, geolocation accuracy should
      // reflect the accuracy returned by the highest priority selection.
      {
          {Decision::UseNormalUi(
               Decision::ShowNoWarning(),
               PermissionUiSelector::GeolocationAccuracy::kApproximate),
           Decision::UseNormalUiAndShowNoWarning()},
          {false, true},
          std::nullopt,
          GeolocationAccuracy::kApproximate,
      },
      {
          {Decision::UseNormalUi(
               Decision::ShowNoWarning(),
               PermissionUiSelector::GeolocationAccuracy::kApproximate),
           Decision::UseNormalUi(
               Decision::ShowNoWarning(),
               PermissionUiSelector::GeolocationAccuracy::kPrecise)},
          {false, true},
          std::nullopt,
          GeolocationAccuracy::kApproximate,
      },
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUi(
               Decision::ShowNoWarning(),
               PermissionUiSelector::GeolocationAccuracy::kApproximate)},
          {false, true},
          std::nullopt,
          GeolocationAccuracy::kApproximate,
      },

      // Use a bunch of selectors both async and sync.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kTriggeredDueToAbusiveRequests,
                                Decision::ShowNoWarning()),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {false, true, false, true, true, true, false, false},
          QuietUiReason::kTriggeredDueToAbusiveRequests,
          GeolocationAccuracy::kPrecise,
      },
      // Use a bunch of selectors all sync.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kTriggeredDueToAbusiveRequests,
                                Decision::ShowNoWarning()),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {false, false, false, false, false, false, false, false},
          QuietUiReason::kTriggeredDueToAbusiveRequests,
          GeolocationAccuracy::kPrecise,
      },
      // Use a bunch of selectors all async.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kTriggeredDueToAbusiveRequests,
                                Decision::ShowNoWarning()),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {true, true, true, true, true, true, true, true},
          QuietUiReason::kTriggeredDueToAbusiveRequests,
          GeolocationAccuracy::kPrecise,
      },
      // Use a bunch of selectors both async and sync.
      {
          {Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(
               QuietUiReason::kTriggeredDueToDisruptiveBehavior,
               Decision::ShowNoWarning()),
           Decision::UseNormalUiAndShowNoWarning(),
           Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                Decision::ShowNoWarning())},
          {true, false, false, true, true, true, false, false},
          QuietUiReason::kTriggeredDueToDisruptiveBehavior,
          GeolocationAccuracy::kPrecise,
      },
  };

  for (const auto& test : kTests) {
    manager_->clear_permission_ui_selector_for_testing();
    for (size_t i = 0; i < test.decisions.size(); ++i) {
      MockNotificationGeolocationPermissionUiSelector::CreateForManager(
          manager_, test.decisions[i],
          test.simulate_delayed_decision[i]
              ? std::make_optional<base::TimeDelta>()
              : std::nullopt);
    }

    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::GESTURE,
        request_state.GetWeakPtr());

    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(prompt_factory_->is_visible());
    EXPECT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
    if (test.expected_reason.has_value()) {
      EXPECT_EQ(test.expected_reason, manager_->ReasonForUsingQuietUi());
    } else {
      EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
    }
    EXPECT_EQ(test.expected_accuracy,
              manager_->GetInitialGeolocationAccuracySelection());

    Accept();
    EXPECT_TRUE(request_state.granted);
  }
}

TEST_F(PermissionRequestManagerTest, SelectorsPredictionLikelihood) {
  using PredictionLikelihood = PermissionUiSelector::PredictionGrantLikelihood;
  const auto VeryLikely = PredictionLikelihood::
      PermissionPrediction_Likelihood_DiscretizedLikelihood_VERY_LIKELY;
  const auto Neutral = PredictionLikelihood::
      PermissionPrediction_Likelihood_DiscretizedLikelihood_NEUTRAL;

  const struct {
    std::vector<bool> enable_quiet_uis;
    std::vector<std::optional<PredictionLikelihood>> prediction_likelihoods;
    std::vector<bool> simulate_delayed_decision;
    std::optional<PredictionLikelihood> expected_prediction_likelihood;
  } kTests[] = {
      // Sanity check: prediction likelihood is populated correctly.
      {{true}, {VeryLikely}, {false}, VeryLikely},
      {{false}, {Neutral}, {false}, Neutral},

      // Prediction likelihood is populated only if the selector was considered.
      {{true, true}, {std::nullopt, VeryLikely}, {false, false}, std::nullopt},
      {{false, true}, {std::nullopt, VeryLikely}, {false, false}, VeryLikely},
      {{false, false}, {std::nullopt, VeryLikely}, {false, false}, VeryLikely},

      // Prediction likelihood is populated only if the selector was considered,
      // even if the second selector returns first.
      {{true, true}, {std::nullopt, VeryLikely}, {true, false}, std::nullopt},
      {{false, true}, {std::nullopt, VeryLikely}, {true, false}, VeryLikely},
      {{false, false}, {std::nullopt, VeryLikely}, {true, false}, VeryLikely},

      // First considered selector is preserved.
      {{true, true}, {Neutral, VeryLikely}, {false, false}, Neutral},
      {{false, true}, {Neutral, VeryLikely}, {false, false}, Neutral},
      {{false, false}, {Neutral, VeryLikely}, {false, false}, Neutral},

      // First considered selector is preserved, even if the second selector
      // returns first.
      {{true, true}, {Neutral, VeryLikely}, {true, false}, Neutral},
      {{false, true}, {Neutral, VeryLikely}, {true, false}, Neutral},
      {{false, false}, {Neutral, VeryLikely}, {true, false}, Neutral},
  };

  for (const auto& test : kTests) {
    manager_->clear_permission_ui_selector_for_testing();
    for (size_t i = 0; i < test.enable_quiet_uis.size(); ++i) {
      MockNotificationGeolocationPermissionUiSelector::CreateForManager(
          manager_,
          test.enable_quiet_uis[i]
              ? Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                                     Decision::ShowNoWarning())
              : Decision::UseNormalUiAndShowNoWarning(),
          test.simulate_delayed_decision[i]
              ? std::make_optional<base::TimeDelta>()
              : std::nullopt,
          test.prediction_likelihoods[i]);
    }

    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
        request_state.GetWeakPtr());

    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(prompt_factory_->is_visible());
    EXPECT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
    EXPECT_EQ(test.expected_prediction_likelihood,
              manager_->prediction_grant_likelihood_for_testing());

    Accept();
    EXPECT_TRUE(request_state.granted);
  }
}

TEST_F(PermissionRequestManagerTest, SelectorRequestTypes) {
  const struct {
    RequestType request_type;
    bool should_request_use_quiet_ui;
  } kTests[] = {
      {RequestType::kNotifications, true},
      {RequestType::kGeolocation, true},
      {RequestType::kCameraStream, false},
  };
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::make_optional<base::TimeDelta>());
  for (const auto& test : kTests) {
    auto request = std::make_unique<MockPermissionRequest>(
        test.request_type, PermissionRequestGestureType::GESTURE);
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();
    EXPECT_EQ(test.should_request_use_quiet_ui,
              manager_->ShouldCurrentRequestUseQuietUI());
    Accept();
  }
  // Adding a mock PermissionUiSelector that handles Camera stream.
  MockCameraStreamPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::make_optional<base::TimeDelta>());
  // Now the RequestType::kCameraStream should show a quiet UI as well
  auto request2 = std::make_unique<MockPermissionRequest>(
      RequestType::kCameraStream, PermissionRequestGestureType::GESTURE);
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request2));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();
}

namespace {

class TestFullscreenWebContentsDelegate : public content::WebContentsDelegate {
 public:
  bool IsFullscreenForTabOrPending(
      const content::WebContents* web_contents) override {
    return is_fullscreen_;
  }

  void ExitFullscreenModeForTab(content::WebContents* web_contents) override {
    is_fullscreen_ = false;
    if (exit_fullscreen_callback_) {
      std::move(exit_fullscreen_callback_).Run();
    }
  }

  void SetFullscreen(bool is_fullscreen) { is_fullscreen_ = is_fullscreen; }

  void set_exit_fullscreen_callback(base::OnceClosure callback) {
    exit_fullscreen_callback_ = std::move(callback);
  }

 private:
  bool is_fullscreen_ = false;
  base::OnceClosure exit_fullscreen_callback_;
};

}  // namespace

TEST_F(PermissionRequestManagerTest,
       DidToggleFullscreenModeForTabDismissesPrompt) {
  MockPermissionRequest::MockPermissionRequestState request_camera_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kCameraStream, PermissionRequestGestureType::GESTURE,
      request_camera_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_TRUE(manager_->IsRequestInProgress());

  // Exiting fullscreen should not dismiss the prompt.
  manager_->DidToggleFullscreenModeForTab(/*entered_fullscreen=*/false,
                                          /*will_cause_resize=*/false);
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_TRUE(manager_->IsRequestInProgress());

  // Entering fullscreen should ignore the displaying prompt.
  manager_->DidToggleFullscreenModeForTab(/*entered_fullscreen=*/true,
                                          /*will_cause_resize=*/false);
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_FALSE(request_camera_state.granted);
  EXPECT_TRUE(request_camera_state.cancelled);
}

TEST_F(PermissionRequestManagerTest,
       DidToggleFullscreenModeForTabDismissesQuietPrompt) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(PermissionUiSelector::QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      /*async_delay=*/std::nullopt);

  MockPermissionRequest::MockPermissionRequestState request_notification_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_notification_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_TRUE(manager_->IsRequestInProgress());

  // Entering fullscreen should ignore the displaying quiet prompt.
  manager_->DidToggleFullscreenModeForTab(/*entered_fullscreen=*/true,
                                          /*will_cause_resize=*/false);
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_FALSE(request_notification_state.granted);
  EXPECT_TRUE(request_notification_state.cancelled);
}

TEST_F(PermissionRequestManagerTest,
       QuietPromptInFullscreenIsIgnoredRightAway) {
  TestFullscreenWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  delegate.SetFullscreen(true);
  ASSERT_TRUE(web_contents()->IsFullscreen());

  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(PermissionUiSelector::QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      /*async_delay=*/std::nullopt);

  MockPermissionRequest::MockPermissionRequestState request_notification_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_notification_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_FALSE(request_notification_state.granted);
  EXPECT_TRUE(request_notification_state.cancelled);

  web_contents()->SetDelegate(nullptr);
}

TEST_F(PermissionRequestManagerTest, RequestCancelledWhileExitingFullscreen) {
  TestFullscreenWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  delegate.SetFullscreen(true);
  ASSERT_TRUE(web_contents()->IsFullscreen());

  bool exit_fullscreen_called = false;
  delegate.set_exit_fullscreen_callback(base::BindLambdaForTesting([&]() {
    exit_fullscreen_called = true;
    // Simulate the request being cancelled (e.g. due to navigation) while
    // dropping fullscreen.
    manager_->Ignore(/*prompt_options=*/std::monostate());
  }));

  MockPermissionRequest::MockPermissionRequestState request_camera_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kCameraStream, PermissionRequestGestureType::GESTURE,
      request_camera_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(exit_fullscreen_called);
  EXPECT_FALSE(web_contents()->IsFullscreen());
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_FALSE(request_camera_state.granted);
  EXPECT_TRUE(request_camera_state.cancelled);

  web_contents()->SetDelegate(nullptr);
}

////////////////////////////////////////////////////////////////////////////////
// Quiet UI chip. Low priority for Notifications & Geolocation.
////////////////////////////////////////////////////////////////////////////////

TEST_F(PermissionRequestManagerTest, NotificationsSingleBubbleAndChipRequest) {
  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  ASSERT_EQ(prompt_factory_->request_count(), 1);

  Accept();
  EXPECT_TRUE(request_state.granted);
  EXPECT_EQ(prompt_factory_->show_count(), 1);
}

// Android is the only platform that does not support the permission chip.
#if BUILDFLAG(IS_ANDROID)
// Quiet UI feature is disabled. Chip is disabled. No low priority requests, the
// first request is always shown.
//
// Permissions requested in order:
// 1. Notification (non abusive)
// 2. Geolocation
// 3. Camera
//
// Prompt display order:
// 1. Notification request shown
// 2. Geolocation request shown
// 3. Camera request shown
TEST_F(PermissionRequestManagerTest,
       NotificationsGeolocationCameraBubbleRequest) {
  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/true, 1);
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/false, 1);
  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/false, 1);

  WaitAndAcceptPromptForRequest(request_notifications.get());
  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_camera.get());

  EXPECT_EQ(prompt_factory_->show_count(), 3);
}

// Tests for non-Android platforms which support the permission chip.
#else  // BUILDFLAG(IS_ANDROID)
// Quiet UI feature is disabled, no low priority requests, the last request is
// always shown.
//
// Permissions requested in order:
// 1. Camera
// 2. Clipboard
// 3. MIDI
//
// Prompt display order:
// 1. Camera request shown but is preempted
// 2. Clipboard request shown but is preempted
// 3. MIDI request shown
// 4. Clipboard request shown again
// 5. Camera request shown again
TEST_F(PermissionRequestManagerTest,
       CameraNotificationsGeolocationChipRequest) {
  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/true, 1);
  auto request_clipboard =
      CreateAndAddRequest(RequestType::kClipboard, /*should_be_seen=*/true, 2);
  auto request_midi =
      CreateAndAddRequest(RequestType::kMidiSysex, /*should_be_seen=*/true, 3);

  WaitAndAcceptPromptForRequest(request_midi.get());
  WaitAndAcceptPromptForRequest(request_clipboard.get());
  WaitAndAcceptPromptForRequest(request_camera.get());

  EXPECT_EQ(prompt_factory_->show_count(), 5);
}

// Verifies order of simultaneous requests, with quiet chip enabled.
// Simultaneous new requests are coming while we are waiting for UI selector
// decisions.
//
// Permissions requested in order:
// 1. Geolocation, UI selector takes 2 seconds to decide.
// 2. Notification then mic. Notification will preempt geolocation
//
// Prompt display order:
// 1. Mic
// 2. Clipboard
// 3. Geolocation
TEST_F(PermissionRequestManagerTest, NewHighPriorityRequestDuringUIDecision) {
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(QuietUiReason::kTriggeredDueToAbusiveRequests,
                           Decision::ShowNoWarning()),
      std::make_optional<base::TimeDelta>(base::Seconds(2)));
  MockPermissionRequest::MockPermissionRequestState request1_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));

  task_environment()->FastForwardBy(base::Seconds(1));

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kClipboard, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  manager_->clear_permission_ui_selector_for_testing();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Class to run tests both with kApproximateGeolocationPermission enabled and
// disabled;
class PermissionRequestManagerAlsoWithApproximateGeolocationTest
    : public PermissionRequestManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  PermissionRequestManagerAlsoWithApproximateGeolocationTest() {
    if (GetParam()) {
      scoped_feature_list_.InitAndEnableFeature(
          content_settings::features::kApproximateGeolocationPermission);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          content_settings::features::kApproximateGeolocationPermission);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that the quiet UI chip is not ignored if another request came in
// less than 8.5 seconds after.
// Permissions requested in order:
// 1. Notification (abusive)
// 2. After less than 8.5 seconds Geolocation
//
// Prompt display order:
// 1. Notifications request shown but is preempted because of quiet UI.
// 2. Geolocation request shown
// 3. Notifications request shown again
TEST_P(PermissionRequestManagerAlsoWithApproximateGeolocationTest,
       AbusiveNotificationsGeolocationQuietUIChipRequest) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(
          PermissionUiSelector::QuietUiReason::kTriggeredDueToAbusiveRequests,
          Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/true, 1);

  // Less then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(5000));

  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 2);

  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_notifications.get());

  EXPECT_EQ(prompt_factory_->show_count(), 3);
}

// Verifies that the quiet UI chip is ignored if another request came in more
// than 8.5 seconds after.
//
// Permissions requested in order:
// 1. Notification (abusive)
// 2. After more than 8.5 seconds Geolocation
//
// Prompt display order:
// 1. Notifications request shown but is preempted because of quiet UI.
// 2. Geolocation request shown
TEST_P(PermissionRequestManagerAlsoWithApproximateGeolocationTest,
       AbusiveNotificationsShownLongEnough) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(
          PermissionUiSelector::QuietUiReason::kTriggeredDueToAbusiveRequests,
          Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/true, 1);

  // More then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(9000));

  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 2);

  // The second permission was requested after 8.5 second window, the quiet UI
  // Notifiations request for an abusive origin is automatically ignored.
  EXPECT_FALSE(request_notifications->granted);
  EXPECT_TRUE(request_notifications->finished);

  WaitAndAcceptPromptForRequest(request_geolocation.get());

  EXPECT_EQ(prompt_factory_->show_count(), 2);
}

// Verifies that the quiet UI chip is not ignored if another request came in
// more than 8.5 seconds after. Verify different requests priority. Camera
// request is shown despite being requested last.
//
// Permissions requested in order:
// 1. Notification (abusive)
// 2. After less than 8.5 seconds Geolocation
// 3. Camera
//
// Prompt display order:
// 1. Notifications request shown but is preempted because of quiet UI.
// 2. Geolocation request shown but is preempted because of low priority.
// 3. Camera request shown
// 4. Geolocation request shown again
// 5. Notifications quiet UI request shown again
TEST_P(PermissionRequestManagerAlsoWithApproximateGeolocationTest,
       AbusiveNotificationsShownLongEnoughCamera) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(
          PermissionUiSelector::QuietUiReason::kTriggeredDueToAbusiveRequests,
          Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/true, 1);
  // Less then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(5000));

  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 2);
  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/true, 3);

  // The second permission was requested in 8.5 second window, the quiet UI
  // Notifiations request for an abusive origin is not automatically ignored.
  EXPECT_FALSE(request_notifications->granted);
  EXPECT_FALSE(request_notifications->finished);

  WaitAndAcceptPromptForRequest(request_camera.get());
  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_notifications.get());

  EXPECT_EQ(prompt_factory_->show_count(), 5);
}

INSTANTIATE_TEST_SUITE_P(
    kApproximateGeolocationPermissionFeature,
    PermissionRequestManagerAlsoWithApproximateGeolocationTest,
    testing::Values(false, true));
// Verifies that the quiet UI chip is not ignored if another request came in
// more than 8.5 seconds after. Verify different requests priority. Camera
// request is not preemted.
//
// Permissions requested in order:
// 1. Camera
// 2. Notification (abusive)
// 3. After less than 8.5 seconds Geolocation
//
// Prompt display order:
// 1. Camera request shown
// 2. Geolocation request shown
// 3. Camera request shown
TEST_F(PermissionRequestManagerTest, CameraAbusiveNotificationsGeolocation) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(
          PermissionUiSelector::QuietUiReason::kTriggeredDueToAbusiveRequests,
          Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/true, 1);

  // Quiet UI is not shown because Camera has higher priority.
  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/false, 1);
  // Less then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(5000));

  // Geolocation is not shown because Camera has higher priority.
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/false, 1);

  // The second permission after quiet UI was requested in 8.5 second window,
  // the quiet UI Notifiations request for an abusive origin is not
  // automatically ignored.
  EXPECT_FALSE(request_notifications->granted);
  EXPECT_FALSE(request_notifications->finished);

  WaitAndAcceptPromptForRequest(request_camera.get());
  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_notifications.get());

  EXPECT_EQ(prompt_factory_->show_count(), 3);
}

// Verifies that the quiet UI chip is not ignored if another request came in
// more than 8.5 seconds after. Verify different requests priority. Camera
// request is not preemted.
//
// Permissions requested in order:
// 1. Camera
// 2. Notification (abusive)
// 3. After less than 8.5 seconds Geolocation
// 4. MIDI
//
// Prompt display order:
// 1. Camera request shown
// 2. MIDI request shown (or MIDI and then Camera, the order depends on
// `PermissionUtil::DoesPlatformSupportChip()`)
// 3. Geolocation request shown
// 4. Notifications request shown
// If Chip is enabled MIDI will replace Camera, hence 5 prompts will be
// shown. Otherwise 4.
TEST_F(PermissionRequestManagerTest,
       CameraAbusiveNotificationsGeolocationMIDI) {
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(
          PermissionUiSelector::QuietUiReason::kTriggeredDueToAbusiveRequests,
          Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/true, 1);

  // Quiet UI is not shown because Camera has higher priority.
  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/false, 1);
  // Less then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(5000));

  // Geolocation is not shown because Camera has higher priority.
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/false, 1);

  // Since the chip is enabled, MIDI should be shown.
  auto request_midi = CreateAndAddRequest(RequestType::kMidiSysex,
                                          /*should_be_seen=*/true, 2);

  // The second permission after quiet UI was requested in 8.5 second window,
  // the quiet UI Notifiations request for an abusive origin is not
  // automatically ignored.
  EXPECT_FALSE(request_notifications->granted);
  EXPECT_FALSE(request_notifications->finished);

  WaitAndAcceptPromptForRequest(request_midi.get());
  WaitAndAcceptPromptForRequest(request_camera.get());
  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_notifications.get());

  EXPECT_EQ(prompt_factory_->show_count(), 5);
}

// Verifies that non abusive chip behaves similar to others when Quiet UI Chip
// is enabled.
//
// Permissions requested in order:
// 1. Camera
// 2. Notification (non abusive)
// 3. After less than 8.5 seconds Geolocation
// 4. MIDI
//
// Prompt display order:
// 1. Camera request shown
// 2. MIDI request shown (or MIDI and then Camera, the order depends on
// `PermissionUtil::DoesPlatformSupportChip()`)
// 3. Geolocation request shown
// 4. Notifications request shown
// If Chip is enabled MIDI will replace Camera, hence 5 prompts will be
// shown. Otherwise 4.
TEST_F(PermissionRequestManagerTest,
       CameraNonAbusiveNotificationsGeolocationMIDI) {
  auto request_camera = CreateAndAddRequest(RequestType::kCameraStream,
                                            /*should_be_seen=*/true, 1);

  // Quiet UI is not shown because Camera has higher priority.
  auto request_notifications = CreateAndAddRequest(RequestType::kNotifications,
                                                   /*should_be_seen=*/false, 1);
  // Less then 8.5 seconds.
  manager_->set_current_request_first_display_time_for_testing(
      base::Time::Now() - base::Milliseconds(5000));

  // Geolocation is not shown because Camera has higher priority.
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/false, 1);

  // If Chip is enabled, MIDI should be shown, otherwise MIDI should not be
  // shown.
  auto request_midi = CreateAndAddRequest(RequestType::kMidiSysex,
                                          /*should_be_seen=*/true, 2);

  // The second permission after quiet UI was requested in 8.5 second window,
  // the quiet UI Notifiations request for an abusive origin is not
  // automatically ignored.
  EXPECT_FALSE(request_notifications->granted);
  EXPECT_FALSE(request_notifications->finished);

  WaitAndAcceptPromptForRequest(request_midi.get());
  WaitAndAcceptPromptForRequest(request_camera.get());
  WaitAndAcceptPromptForRequest(request_geolocation.get());
  WaitAndAcceptPromptForRequest(request_notifications.get());

  EXPECT_EQ(prompt_factory_->show_count(), 5);
}

// Verifies that a high-priority request cannot preempt a low-priority request
// if the high-priority request comes in as the result of a permission prompt
// being accepted.
// Permissions requested in order:
// 1. Gelocation (low)
// 2. Mic (high)
TEST_F(PermissionRequestManagerTest, ReentrantPermissionRequestAccept) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  auto request1 = CreateRequest(request1_, request1_state.GetWeakPtr());
  request1->RegisterOnPermissionDecidedCallback(
      base::BindLambdaForTesting([&]() {
        manager_->AddRequest(
            web_contents()->GetPrimaryMainFrame(),
            CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
      }));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
  EXPECT_FALSE(request_mic_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
}

// Verifies that a high-priority request cannot preempt a low-priority request
// if the high-priority request comes in as the result of a permission prompt
// being accepted once.
// Permissions requested in order:
// 1. Gelocation (low)
// 2. Mic (high)
TEST_F(PermissionRequestManagerTest, ReentrantPermissionRequestAcceptOnce) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  auto request1 = CreateRequest(request1_, request1_state.GetWeakPtr());

  request1->RegisterOnPermissionDecidedCallback(
      base::BindLambdaForTesting([&]() {
        manager_->AddRequest(
            web_contents()->GetPrimaryMainFrame(),
            CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
      }));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  AcceptThisTime();
  EXPECT_TRUE(request1_state.granted);
  EXPECT_FALSE(request_mic_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
}

// Verifies that a high-priority request cannot preempt a low-priority request
// if the high-priority request comes in as the result of a permission prompt
// being denied.
// Permissions requested in order:
// 1. Gelocation (low)
// 2. Mic (high)
TEST_F(PermissionRequestManagerTest, ReentrantPermissionRequestDeny) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  auto request1 = CreateRequest(request1_, request1_state.GetWeakPtr());
  request1->RegisterOnPermissionDecidedCallback(
      base::BindLambdaForTesting([&]() {
        manager_->AddRequest(
            web_contents()->GetPrimaryMainFrame(),
            CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
      }));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Deny();
  EXPECT_FALSE(request1_state.granted);
  EXPECT_FALSE(request_mic_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_FALSE(request1_state.granted);
  EXPECT_TRUE(request_mic_state.granted);
}

// Verifies that a high-priority request cannot preempt a low-priority request
// if the high-priority request comes in as the result of a permission prompt
// being dismissed.
// Permissions requested in order:
// 1. Gelocation (low)
// 2. Mic (high)
TEST_F(PermissionRequestManagerTest, ReentrantPermissionRequestCancelled) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  auto request1 = CreateRequest(request1_, request1_state.GetWeakPtr());
  request1->RegisterOnPermissionDecidedCallback(
      base::BindLambdaForTesting([&]() {
        manager_->AddRequest(
            web_contents()->GetPrimaryMainFrame(),
            CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
      }));

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request1));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Dismiss();
  EXPECT_TRUE(request1_state.cancelled);
  EXPECT_FALSE(request_mic_state.cancelled);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_FALSE(request1_state.granted);
  EXPECT_TRUE(request_mic_state.granted);
}

// Verifies order of requests with mixed low-high priority requests input, with
// both chip and quiet chip enabled. New permissions are added and accepted one
// by one.
//
// Permissions requested in order:
// 1. Multiple Download (high)
// 2. Geolocation (low)
// 3. Mic (high)
//
// Prompt display order:
// 1. Mic
// 2. Multiple Download
// 3. Geolocation
TEST_F(PermissionRequestManagerTest, Mixed1Low2HighPriorityRequests) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Verifies order of requests with mixed low-high priority requests input, with
// both chip and quiet chip enabled. New permissions are added and accepted one
// by one.
//
// Permissions requested in order:
// 1. Geolocation (low)
// 2. Mic (high)
// 3. Notification (low)
//
// Prompt display order:
// 1. Mic
// 2. Notification
// 3. Geolocation
TEST_F(PermissionRequestManagerTest, Mixed2Low1HighRequests) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Verifies order of requests with mixed low-high priority requests input, added
// simultaneously, with both chip and quiet chip enabled.
//
// Permissions requested in order:
// 1. Geolocation (low)
// 2. Mic (high)
// 3. Notification (low)
//
// Prompt display order:
// 1. Mic
// 2. Notification
// 3. Geolocation
TEST_F(PermissionRequestManagerTest, MultipleSimultaneous2Low1HighRequests) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Verifies order of requests with mixed low-high priority requests input,
// added simultaneously, with both chip and quiet chip enabled.
//
// Permissions requested in order:
// 1. MIDI (high)
// 2. Geolocation (low)
// 3. Mic (high)
// 4. Notification (low)
// 5. Multiple Download (high)
//
// Prompt display order:
// 1. Multiple Download
// 2. Mic
// 3. Midi
// 4. Notification
// 5. Geolocation
TEST_F(PermissionRequestManagerTest, MultipleSimultaneous2Low3HighRequests) {
  MockPermissionRequest::MockPermissionRequestState request_midi_state;
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request_notification_state;

  auto request_midi = std::make_unique<MockPermissionRequest>(
      RequestType::kMidiSysex, PermissionRequestGestureType::GESTURE,
      request_midi_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request_midi));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  auto request_notification = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_notification_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request_notification));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_FALSE(request_mic_state.granted);
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(request_notification_state.granted);
  EXPECT_FALSE(request1_state.granted);
  EXPECT_FALSE(request_midi_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request_notification_state.granted);
  EXPECT_FALSE(request1_state.granted);
  EXPECT_FALSE(request_midi_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_FALSE(request_notification_state.granted);
  EXPECT_FALSE(request1_state.granted);
  EXPECT_TRUE(request_midi_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_notification_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

// Verifies order of requests with mixed low-high priority requests input, added
// simultaneously several times, with both chip and quiet chip enabled.
//
// Permissions requested in order:
// 1. Geolocation(low) then Notification(low)
// 2. Mic (high) then multiple downloads (high)
// Prompt display order:
// 1. Multiple Download
// 2. Mic
// 3. Notification
// 4. Geolocation
TEST_F(PermissionRequestManagerTest, MultipleSimultaneous2Low2HighRequests) {
  MockPermissionRequest::MockPermissionRequestState request_state;
  MockPermissionRequest::MockPermissionRequestState request1_state;
  MockPermissionRequest::MockPermissionRequestState request2_state;
  MockPermissionRequest::MockPermissionRequestState request_mic_state;

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request2_, request2_state.GetWeakPtr()));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request2_state.granted);
  EXPECT_FALSE(request_mic_state.granted);
  EXPECT_FALSE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_mic_state.granted);
  EXPECT_FALSE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request1_state.granted);
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->request_count(), 1);
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

TEST_F(PermissionRequestManagerTest, PEPCRequestNeverQuiet) {
  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(PermissionUiSelector::QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  // PEPC request is not quieted by selector.
  MockPermissionRequest::MockPermissionRequestState pepc_request_state;
  auto pepc_request = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kNotifications,
      /*embedded_permission_element_initiated=*/true,
      pepc_request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(pepc_request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  ASSERT_TRUE(
      prompt_factory_->RequestTypeSeen(pepc_request_state.request_type));
  EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();

  // Regular request is quieted by selector.
  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  ASSERT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
  EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
  Accept();
}

TEST_F(PermissionRequestManagerTest,
       AllowlistedSurfaceRequestNeverQuietAndInitializesFlowModel) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      omnibox_feature_configs::kEmbeddedPermissionEnabled);
  client_.SetIsPrivilegedInternalWebUI(true);

  manager_->clear_permission_ui_selector_for_testing();
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_,
      Decision::UseQuietUi(PermissionUiSelector::QuietUiReason::kEnabledInPrefs,
                           Decision::ShowNoWarning()),
      std::nullopt /* async_delay */);

  // Allowlisted surface request is not quieted by selector and initializes flow
  // model.
  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::GESTURE,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  ASSERT_TRUE(prompt_factory_->RequestTypeSeen(request_state.request_type));
  EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
  EXPECT_NE(nullptr, manager_->GetEmbeddedPromptFlowModel());
  Accept();
}

#endif  // BUILDFLAG(IS_ANDROID)

class PermissionRequestManagerApproximateGeolocationTest
    : public PermissionRequestManagerTest,
      public testing::WithParamInterface<GeolocationAccuracy> {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      content_settings::features::kApproximateGeolocationPermission};
};

constexpr int64_t kPromptOptionsApproximate = static_cast<int64_t>(
    permissions::UkmPermissionPromptOptions::APPROXIMATE_LOCATION);
constexpr int64_t kPromptOptionsPrecise = static_cast<int64_t>(
    permissions::UkmPermissionPromptOptions::PRECISE_LOCATION);

TEST_P(PermissionRequestManagerApproximateGeolocationTest,
       ReportAccuracyInUmaAOnAccept) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 1);

  GeolocationAccuracy accuracy = GetParam();
  WaitAndAcceptPromptForRequest(request_geolocation.get(),
                                GeolocationPromptOptions{accuracy});

  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Accepted.Accuracy",
      /*sample=*/static_cast<int>(accuracy),
      /*expected_bucket_count=*/1);

  const std::vector<raw_ptr<const ukm::mojom::UkmEntry>>& entries =
      test_ukm_recorder.GetEntriesByName("Permission");
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(
      *test_ukm_recorder.GetEntryMetric(entries.front(), "PermissionType"),
      kPermissionTypeGeolocationWithOptions);
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "Action"),
            static_cast<int64_t>(PermissionAction::GRANTED));
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "PromptOptions"),
            accuracy == GeolocationAccuracy::kPrecise
                ? kPromptOptionsPrecise
                : kPromptOptionsApproximate);
}

TEST_P(PermissionRequestManagerApproximateGeolocationTest,
       ReportAccuracyInUmaOnAcceptThisTime) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 1);

  GeolocationAccuracy accuracy = GetParam();
  AcceptThisTime(GeolocationPromptOptions{accuracy});

  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.AcceptedOnce.Accuracy",
      /*sample=*/static_cast<int>(accuracy),
      /*expected_bucket_count=*/1);

  const std::vector<raw_ptr<const ukm::mojom::UkmEntry>>& entries =
      test_ukm_recorder.GetEntriesByName("Permission");
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(
      *test_ukm_recorder.GetEntryMetric(entries.front(), "PermissionType"),
      kPermissionTypeGeolocationWithOptions);
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "Action"),
            static_cast<int64_t>(PermissionAction::GRANTED_ONCE));
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "PromptOptions"),
            accuracy == GeolocationAccuracy::kPrecise
                ? kPromptOptionsPrecise
                : kPromptOptionsApproximate);
}

TEST_P(PermissionRequestManagerApproximateGeolocationTest,
       ReportAccuracyInUmaOnDeny) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 1);

  GeolocationAccuracy accuracy = GetParam();
  manager_->Deny(GeolocationPromptOptions{accuracy});

  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Denied.Accuracy",
      /*sample=*/static_cast<int>(accuracy),
      /*expected_bucket_count=*/1);
  const std::vector<raw_ptr<const ukm::mojom::UkmEntry>>& entries =
      test_ukm_recorder.GetEntriesByName("Permission");
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(
      *test_ukm_recorder.GetEntryMetric(entries.front(), "PermissionType"),
      kPermissionTypeGeolocationWithOptions);
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "Action"),
            static_cast<int64_t>(PermissionAction::DENIED));
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "PromptOptions"),
            accuracy == GeolocationAccuracy::kPrecise
                ? kPromptOptionsPrecise
                : kPromptOptionsApproximate);
}

TEST_P(PermissionRequestManagerApproximateGeolocationTest,
       ReportAccuracyInUmaOnDismiss) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 1);

  GeolocationAccuracy accuracy = GetParam();
  manager_->Dismiss(GeolocationPromptOptions{accuracy});

  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Dismissed.Accuracy",
      /*sample=*/static_cast<int>(accuracy),
      /*expected_bucket_count=*/1);
  const std::vector<raw_ptr<const ukm::mojom::UkmEntry>>& entries =
      test_ukm_recorder.GetEntriesByName("Permission");
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(
      *test_ukm_recorder.GetEntryMetric(entries.front(), "PermissionType"),
      kPermissionTypeGeolocationWithOptions);
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "Action"),
            static_cast<int64_t>(PermissionAction::DISMISSED));
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "PromptOptions"),
            accuracy == GeolocationAccuracy::kPrecise
                ? kPromptOptionsPrecise
                : kPromptOptionsApproximate);
}

TEST_P(PermissionRequestManagerApproximateGeolocationTest,
       ReportAccuracyInUmaOnIgnore) {
  base::HistogramTester histograms;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  auto request_geolocation = CreateAndAddRequest(RequestType::kGeolocation,
                                                 /*should_be_seen=*/true, 1);

  GeolocationAccuracy accuracy = GetParam();
  manager_->Ignore(GeolocationPromptOptions{accuracy});

  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Ignored.Accuracy",
      /*sample=*/static_cast<int>(accuracy),
      /*expected_bucket_count=*/1);

  const std::vector<raw_ptr<const ukm::mojom::UkmEntry>>& entries =
      test_ukm_recorder.GetEntriesByName("Permission");
  ASSERT_THAT(entries, SizeIs(1));
  EXPECT_EQ(
      *test_ukm_recorder.GetEntryMetric(entries.front(), "PermissionType"),
      kPermissionTypeGeolocationWithOptions);
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "Action"),
            static_cast<int64_t>(PermissionAction::IGNORED));
  EXPECT_EQ(*test_ukm_recorder.GetEntryMetric(entries.front(), "PromptOptions"),
            accuracy == GeolocationAccuracy::kPrecise
                ? kPromptOptionsPrecise
                : kPromptOptionsApproximate);
}

INSTANTIATE_TEST_SUITE_P(Accuracies,
                         PermissionRequestManagerApproximateGeolocationTest,
                         testing::Values(GeolocationAccuracy::kPrecise,
                                         GeolocationAccuracy::kApproximate));

struct GestureGatedTestcase {
  std::string test_name;
  RequestType request_type;
  PermissionRequestGestureType gesture_type;
  std::optional<QuietUiReason> quiet_ui_reason;
  bool is_quiet_ui;
  bool mute_notifications;
  bool mute_geolocation;
  std::optional<std::string> warning_message;
};

class PermissionRequestManagerSameOriginGestureTest
    : public PermissionRequestManagerTest {
 public:
  void SetUp() override {
    PermissionRequestManagerTest::SetUp();
    manager_->clear_permission_ui_selector_for_testing();
    manager_->add_permission_ui_selector_for_testing(
        std::make_unique<MockNotificationGeolocationPermissionUiSelector>(
            Decision::UseNormalUiAndShowNoWarning(),
            /*prediction_likelihood=*/std::nullopt,
            /*async_delay=*/std::nullopt));
  }
};

TEST_F(PermissionRequestManagerSameOriginGestureTest,
       ExcludeSameOriginNavigationsEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kPermissionsGestureGatedPrompts,
      {{"mute_geolocation", "true"},
       {"exclude_same_origin_navigations", "true"}});

  // 1. Initial navigation (not same-origin): gestureless prompt is muted.
  {
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
    EXPECT_EQ(manager_->ReasonForUsingQuietUi(),
              QuietUiReason::kTriggeredDueToLackOfGesture);

    Accept();
    EXPECT_TRUE(request_state.granted);
  }

  // 2. Same-origin navigation: gestureless prompt is NOT muted when exclude
  // param is true.
  NavigateAndCommit(GURL("https://www.google.com/foo"));
  {
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_FALSE(manager_->ShouldCurrentRequestUseQuietUI());
    EXPECT_EQ(manager_->ReasonForUsingQuietUi(), std::nullopt);

    Accept();
    EXPECT_TRUE(request_state.granted);
  }

  // 3. Cross-origin navigation: gestureless prompt is muted again.
  NavigateAndCommit(GURL("https://www.youtube.com/foo"));
  {
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
    EXPECT_EQ(manager_->ReasonForUsingQuietUi(),
              QuietUiReason::kTriggeredDueToLackOfGesture);

    Accept();
    EXPECT_TRUE(request_state.granted);
  }
}

TEST_F(PermissionRequestManagerSameOriginGestureTest,
       ExcludeSameOriginNavigationsDisabledByDefault) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kPermissionsGestureGatedPrompts,
      {{"mute_geolocation", "true"},
       {"exclude_same_origin_navigations", "false"}});

  // Same-origin navigation still mutes gestureless prompt when exclude param is
  // false.
  NavigateAndCommit(GURL("https://www.google.com/foo"));
  {
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                         std::move(request));
    WaitForBubbleToBeShown();

    EXPECT_TRUE(manager_->ShouldCurrentRequestUseQuietUI());
    EXPECT_EQ(manager_->ReasonForUsingQuietUi(),
              QuietUiReason::kTriggeredDueToLackOfGesture);

    Accept();
    EXPECT_TRUE(request_state.granted);
  }
}

TEST_F(PermissionRequestManagerTest, CancelPendingRequest) {
  MockPermissionRequest::MockPermissionRequestState request1_state;
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  manager_->CancelAllRequestsWithType(request1_.first);

  EXPECT_TRUE(request1_state.cancelled);
  EXPECT_TRUE(request1_state.finished);

  WaitForBubbleToBeShown();

  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->show_count(), 0);
}

TEST_F(PermissionRequestManagerTest,
       CancelPendingRequestWhileAnotherRequestIsActive) {
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request1_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));
  EXPECT_FALSE(request1_state.finished);

  // Cancelling a queued request finalizes and destroys it immediately without
  // waiting for the currently active request to be resolved.
  manager_->CancelAllRequestsWithType(request1_.first);
  EXPECT_TRUE(request1_state.cancelled);
  EXPECT_TRUE(request1_state.finished);
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_FALSE(request_mic_state.finished);

  Accept();
  EXPECT_TRUE(request_mic_state.granted);

  WaitForBubbleToBeShown();
  EXPECT_FALSE(prompt_factory_->is_visible());
}

TEST_F(PermissionRequestManagerTest, CancelActiveRequest) {
  MockPermissionRequest::MockPermissionRequestState request_mic_state;
  MockPermissionRequest::MockPermissionRequestState request1_state;

  manager_->AddRequest(
      web_contents()->GetPrimaryMainFrame(),
      CreateRequest(request_mic_, request_mic_state.GetWeakPtr()));
  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       CreateRequest(request1_, request1_state.GetWeakPtr()));

  manager_->CancelAllRequestsWithType(request_mic_.first);
  EXPECT_TRUE(request_mic_state.cancelled);
  EXPECT_TRUE(request_mic_state.finished);
  EXPECT_FALSE(request1_state.finished);

  WaitForBubbleToBeShown();
  EXPECT_TRUE(prompt_factory_->is_visible());
  Accept();
  EXPECT_TRUE(request1_state.granted);
}

TEST_F(PermissionRequestManagerTest,
       GeolocationPromptWithoutUserGestureReportDevtoolsIssue) {
  content::TestRenderFrameHost* test_rfh =
      static_cast<content::TestRenderFrameHost*>(
          web_contents()->GetPrimaryMainFrame());

  base::MockRepeatingCallback<void(const blink::mojom::InspectorIssueInfoPtr&)>
      issue_callback;
  test_rfh->set_report_inspector_issue_callback(issue_callback.Get());

  // 1. Geolocation request without user gesture reports an issue.
  {
    EXPECT_CALL(issue_callback, Run(MatchesGenericIssue(
                                    blink::mojom::GenericIssueErrorType::
                                        kGeolocationPromptWithoutUserGesture)));
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }

  // 2. Geolocation request with user gesture does not report an issue.
  {
    EXPECT_CALL(issue_callback, Run).Times(0);
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }

  // 3. Other permission request (e.g. camera) without user gesture does not
  // report this issue.
  {
    EXPECT_CALL(issue_callback, Run).Times(0);
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kCameraStream, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }

  // 4. Embedded permission element initiated request does not report an issue.
  {
#if BUILDFLAG(IS_ANDROID)
    base::AutoReset<bool> enable_system_location =
        EnableSystemLocationSettingForTesting();
#endif
    EXPECT_CALL(issue_callback, Run).Times(0);
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kGeolocation,
        /*embedded_permission_element_initiated=*/true,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }

  // 5. Geolocation request without user gesture after a same-origin navigation
  // does not report an issue.
  NavigateAndCommit(GURL("https://www.google.com/foo"));
  test_rfh = static_cast<content::TestRenderFrameHost*>(
      web_contents()->GetPrimaryMainFrame());
  test_rfh->set_report_inspector_issue_callback(issue_callback.Get());
  {
    EXPECT_CALL(issue_callback, Run).Times(0);
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }

  // 6. Cross-origin navigation resets same-origin navigation state, so issue is
  // reported again.
  NavigateAndCommit(GURL("https://www.youtube.com/foo"));
  test_rfh = static_cast<content::TestRenderFrameHost*>(
      web_contents()->GetPrimaryMainFrame());
  test_rfh->set_report_inspector_issue_callback(issue_callback.Get());
  {
    EXPECT_CALL(issue_callback, Run(MatchesGenericIssue(
                                    blink::mojom::GenericIssueErrorType::
                                        kGeolocationPromptWithoutUserGesture)));
    MockPermissionRequest::MockPermissionRequestState request_state;
    auto request = std::make_unique<MockPermissionRequest>(
        RequestType::kGeolocation, PermissionRequestGestureType::NO_GESTURE,
        request_state.GetWeakPtr());
    manager_->AddRequest(test_rfh, std::move(request));
    WaitForBubbleToBeShown();
    Accept();
    testing::Mock::VerifyAndClearExpectations(&issue_callback);
  }
}

#if defined(ADDRESS_SANITIZER)
namespace {

class SyncDestroyUiSelector : public PermissionUiSelector {
 public:
  explicit SyncDestroyUiSelector(content::RenderViewHostTestHarness* harness)
      : harness_(harness) {}

  void SelectUiToUse(content::WebContents* web_contents,
                     PermissionRequest* request,
                     DecisionMadeCallback callback) override {
    harness_->DeleteContents();
    std::move(callback).Run(
        PermissionUiSelector::Decision::UseNormalUiAndShowNoWarning());
  }

  bool IsPermissionRequestSupported(RequestType request_type) override {
    return true;
  }
  void Cancel() override {}

 private:
  raw_ptr<content::RenderViewHostTestHarness> harness_;
};

}  // namespace

// This test reproduces a Use-After-Free (UAF) scenario where a permission UI
// selector synchronously destroys the WebContents during SelectUiToUse().
// Destroying the WebContents triggers the destruction of
// PermissionRequestManager. We register two selectors: the first triggers
// destruction, and the second forces the permission_ui_selectors_ loop to
// evaluate the next index. Without the weak_this guard, evaluating
// permission_ui_selectors_.size() on the destroyed manager constitutes a UAF,
// which is caught deterministically by AddressSanitizer (ASan).
TEST_F(PermissionRequestManagerTest, UAFOnWebContentsDestroyedInFullscreen) {
  manager_->add_permission_ui_selector_for_testing(
      std::make_unique<SyncDestroyUiSelector>(this));
  MockNotificationGeolocationPermissionUiSelector::CreateForManager(
      manager_, PermissionUiSelector::Decision::UseNormalUiAndShowNoWarning(),
      /*async_delay=*/std::nullopt);

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      RequestType::kNotifications, PermissionRequestGestureType::NO_GESTURE,
      request_state.GetWeakPtr());
  auto* manager = manager_.get();
  // Reset the test's raw_ptr<PermissionRequestManager> to avoid a dangling
  // pointer warning when the WebContents and its attached manager are
  // synchronously destroyed during the test.
  manager_ = nullptr;
  manager->AddRequest(web_contents()->GetPrimaryMainFrame(),
                      std::move(request));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return web_contents() == nullptr; }));
}
#endif  // defined(ADDRESS_SANITIZER)

class PermissionRequestManagerEnforceGestureTest
    : public PermissionRequestManagerTest,
      public testing::WithParamInterface<GestureGatedTestcase> {
 public:
  PermissionRequestManagerEnforceGestureTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kPermissionsGestureGatedPrompts,
        {{"mute_notifications",
          GetParam().mute_notifications ? "true" : "false"},
         {"mute_geolocation", GetParam().mute_geolocation ? "true" : "false"}});
  }

  void SetUp() override {
    PermissionRequestManagerTest::SetUp();
    manager_->clear_permission_ui_selector_for_testing();
    manager_->add_permission_ui_selector_for_testing(
        std::make_unique<MockNotificationGeolocationPermissionUiSelector>(
            Decision::UseNormalUiAndShowNoWarning(),
            /*prediction_likelihood=*/std::nullopt,
            /*async_delay=*/std::nullopt));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(PermissionRequestManagerEnforceGestureTest,
       GesturelessNotificationRequestUsesQuietUi) {
  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      GetParam().request_type, GetParam().gesture_type,
      request_state.GetWeakPtr());

  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(manager_->ShouldCurrentRequestUseQuietUI(), GetParam().is_quiet_ui);
  EXPECT_EQ(manager_->ReasonForUsingQuietUi(), GetParam().quiet_ui_reason);

  const auto& messages = static_cast<content::TestRenderFrameHost*>(
                             web_contents()->GetPrimaryMainFrame())
                             ->GetConsoleMessages();

  if (GetParam().warning_message.has_value()) {
    EXPECT_EQ(1u, messages.size());
    EXPECT_EQ(GetParam().warning_message.value(), messages[0]);
  } else {
    EXPECT_TRUE(messages.empty());
  }

  Accept();
  EXPECT_TRUE(request_state.granted);
}

INSTANTIATE_TEST_SUITE_P(
    GestureGatedPermissions,
    PermissionRequestManagerEnforceGestureTest,
    testing::Values(
        GestureGatedTestcase{
            /*test_name=*/"GesturelessNotificationsRequestUsesQuietUi",
            /*request_type=*/RequestType::kNotifications,
            /*gesture_type=*/PermissionRequestGestureType::NO_GESTURE,
            /*quiet_ui_reason=*/
            QuietUiReason::kTriggeredDueToLackOfGesture,
            /*is_quiet_ui=*/true,
            /*mute_notifications=*/true,
            /*mute_geolocation=*/false,
            /*warning_message=*/kGestureGatedNotificationMessage,
        },
        GestureGatedTestcase{
            /*test_name=*/"GesturelessNotificationsRequestUsesNormalUi",
            /*request_type=*/RequestType::kNotifications,
            /*gesture_type=*/PermissionRequestGestureType::NO_GESTURE,
            /*quiet_ui_reason=*/std::nullopt,
            /*is_quiet_ui=*/false,
            /*mute_notifications=*/false,
            /*mute_geolocation=*/false,
            /*warning_message=*/std::nullopt,
        },
        GestureGatedTestcase{
            /*test_name=*/"GesturelessGeolocationRequestUsesQuietUi",
            /*request_type=*/RequestType::kGeolocation,
            /*gesture_type=*/PermissionRequestGestureType::NO_GESTURE,
            /*quiet_ui_reason=*/
            QuietUiReason::kTriggeredDueToLackOfGesture,
            /*is_quiet_ui=*/true,
            /*mute_notifications=*/false,
            /*mute_geolocation=*/true,
            /*warning_message=*/kGestureGatedGeolocationMessage,
        },
        GestureGatedTestcase{
            /*test_name=*/"GesturelessGeolocationRequestUsesNormalUi",
            /*request_type=*/RequestType::kGeolocation,
            /*gesture_type=*/PermissionRequestGestureType::NO_GESTURE,
            /*quiet_ui_reason=*/std::nullopt,
            /*is_quiet_ui=*/false,
            /*mute_notifications=*/true,
            /*mute_geolocation=*/false,
            /*warning_message=*/std::nullopt,
        },
        GestureGatedTestcase{
            /*test_name=*/"GesturedNotificationsRequestUsesNormalUi",
            /*request_type=*/RequestType::kNotifications,
            /*gesture_type=*/PermissionRequestGestureType::GESTURE,
            /*quiet_ui_reason=*/std::nullopt,
            /*is_quiet_ui=*/false,
            /*mute_notifications=*/true,
            /*mute_geolocation=*/true,
            /*warning_message=*/std::nullopt,
        }),
    /*name_generator=*/
    [](const testing::TestParamInfo<
        PermissionRequestManagerEnforceGestureTest::ParamType>& info) {
      return info.param.test_name;
    });

// Regression tests for https://crbug.com/585118316: when an embedded permission
// request is accepted while the underlying content setting in
// HostContentSettingsMap remains CONTENT_SETTING_ASK (e.g. shadowed by a
// managed policy or extension), the embedded prompt flow must finalize instead
// of recreating Variant::kAsk for the already-decided PermissionRequest.
TEST_F(PermissionRequestManagerTest,
       EmbeddedPromptAcceptFinalizesWhenContentSettingRemainsAsk) {
#if BUILDFLAG(IS_ANDROID)
  base::AutoReset<bool> enable_android_permissions =
      EnableAllAndroidPermissionsForTesting();
#endif
  MockPermissionRequest::MockPermissionRequestState request_state;
  const GURL origin(MockPermissionRequest::kDefaultOrigin);
  auto request = std::make_unique<MockPermissionRequest>(
      origin, RequestType::kGeolocation,
      /*embedded_permission_element_initiated=*/true,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->show_count(), 1);
  ASSERT_NE(manager_->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(manager_->GetEmbeddedPromptFlowModel()->prompt_variant(),
            EmbeddedPermissionPromptFlowModel::Variant::kAsk);

  Accept();

  // Since we used a MockPermissionRequest, the geolocation setting should still
  // be undecided.
  const ContentSettingsType geolocation_type =
      content_settings::GeolocationContentSettingsType();
  const content_settings::PermissionSettingsInfo* permission_info =
      content_settings::PermissionSettingsRegistry::GetInstance()->Get(
          geolocation_type);
  ASSERT_TRUE(permission_info->delegate().IsUndecided(
      client_.GetSettingsMap(browser_context())
          ->GetPermissionSetting(origin, origin, geolocation_type)));

  EXPECT_TRUE(request_state.granted);
  EXPECT_TRUE(request_state.finished);
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_EQ(prompt_factory_->show_count(), 1);
}

// Regression test for https://crbug.com/585118316: when an embedded permission
// request is accepted one-time from the PreviouslyDenied screen while the
// underlying content setting in HostContentSettingsMap remains
// CONTENT_SETTING_BLOCK, the embedded prompt flow must finalize instead of
// recreating Variant::kPreviouslyDenied for the already-decided
// PermissionRequest.
TEST_F(PermissionRequestManagerTest,
       EmbeddedPromptAcceptThisTimeFinalizesWhenContentSettingRemainsBlocked) {
#if BUILDFLAG(IS_ANDROID)
  base::AutoReset<bool> enable_android_permissions =
      EnableAllAndroidPermissionsForTesting();
#endif
  const GURL origin(MockPermissionRequest::kDefaultOrigin);
  client_.GetSettingsMap(browser_context())
      ->SetContentSettingDefaultScope(origin, origin,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      origin, RequestType::kCameraStream,
      /*embedded_permission_element_initiated=*/true,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->show_count(), 1);
  ASSERT_NE(manager_->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(manager_->GetEmbeddedPromptFlowModel()->prompt_variant(),
            EmbeddedPermissionPromptFlowModel::Variant::kPreviouslyDenied);

  AcceptThisTime();

  EXPECT_TRUE(request_state.granted);
  EXPECT_TRUE(request_state.finished);
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_EQ(prompt_factory_->show_count(), 1);
}

#if !BUILDFLAG(IS_ANDROID)
// Regression test for https://crbug.com/585118316: when an embedded permission
// request is accepted while the underlying content setting in
// HostContentSettingsMap remains CONTENT_SETTING_ASK and an OS-level permission
// prompt is still required, the embedded prompt flow must advance to
// Variant::kOsPrompt and then finalize cleanly once the OS prompt resolves
// rather than looping back to Variant::kAsk.
TEST_F(PermissionRequestManagerTest,
       EmbeddedPromptAdvancesToOsPromptWhenContentSettingRemainsAsk) {
  client_.SetCanPromptSystemPermission(true);

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kCameraStream,
      /*embedded_permission_element_initiated=*/true,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();

  ASSERT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->show_count(), 1);
  ASSERT_NE(manager_->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(manager_->GetEmbeddedPromptFlowModel()->prompt_variant(),
            EmbeddedPermissionPromptFlowModel::Variant::kAsk);

  // Accepting the site-level prompt should advance to Variant::kOsPrompt even
  // though HostContentSettingsMap still reports CONTENT_SETTING_ASK.
  Accept();

  EXPECT_TRUE(request_state.granted);
  EXPECT_FALSE(request_state.finished);
  EXPECT_TRUE(prompt_factory_->is_visible());
  EXPECT_EQ(prompt_factory_->show_count(), 2);
  ASSERT_NE(manager_->GetEmbeddedPromptFlowModel(), nullptr);
  EXPECT_EQ(manager_->GetEmbeddedPromptFlowModel()->prompt_variant(),
            EmbeddedPermissionPromptFlowModel::Variant::kOsPrompt);

  // Once the OS permission prompt resolves, the flow should finalize cleanly
  // rather than looping back to Variant::kAsk.
  client_.SetCanPromptSystemPermission(false);
  manager_->AdvanceOrFinalizeEmbeddedPromptFlow();
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(request_state.finished);
  EXPECT_FALSE(prompt_factory_->is_visible());
  EXPECT_FALSE(manager_->IsRequestInProgress());
  EXPECT_EQ(prompt_factory_->show_count(), 2);
}

// When accepting an embedded permission prompt advances the flow to a prompt
// whose view can't be created, `RecreateView()` ignores the requests from
// within the accept. That `Ignore()` must still finalize them.
TEST_F(PermissionRequestManagerTest,
       EmbeddedPromptFinalizesWhenNextViewCannotBeCreatedDuringAccept) {
  client_.SetCanPromptSystemPermission(true);

  MockPermissionRequest::MockPermissionRequestState request_state;
  auto request = std::make_unique<MockPermissionRequest>(
      GURL(MockPermissionRequest::kDefaultOrigin), RequestType::kCameraStream,
      /*embedded_permission_element_initiated=*/true,
      request_state.GetWeakPtr());
  manager_->AddRequest(web_contents()->GetPrimaryMainFrame(),
                       std::move(request));
  WaitForBubbleToBeShown();
  ASSERT_TRUE(prompt_factory_->is_visible());

  manager_->set_view_factory_for_testing(base::BindRepeating(
      [](content::WebContents*, PermissionPrompt::Delegate*)
          -> std::unique_ptr<PermissionPrompt> { return nullptr; }));
  Accept();

  EXPECT_TRUE(request_state.finished);
  EXPECT_FALSE(manager_->IsRequestInProgress());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace permissions
