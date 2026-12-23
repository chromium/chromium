// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/html_user_media_element.h"

#include "base/test/metrics/histogram_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/strings/grit/permission_element_strings.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_capability_element_metrics_util.h"
#include "third_party/blink/renderer/core/html/html_permission_element_test_helper.h"
#include "third_party/blink/renderer/core/html/user_media_request_provider.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

using ::testing::_;

const char* kCameraString = "Use camera";
const char* kMicrophoneString = "Use microphone";
const char* kCameraMicrophoneString = "Use microphone and camera";
const char* kCameraAllowedString = "Camera allowed";
const char* kMicrophoneAllowedString = "Microphone allowed";
const char* kCameraMicrophoneAllowedString = "Camera and microphone allowed";

class LocalePlatformSupport : public TestingPlatformSupport {
 public:
  WebString QueryLocalizedString(int resource_id) override {
    switch (resource_id) {
      case IDS_PERMISSION_REQUEST_CAMERA:
        return WebString(kCameraString);
      case IDS_PERMISSION_REQUEST_MICROPHONE:
        return WebString(kMicrophoneString);
      case IDS_PERMISSION_REQUEST_CAMERA_MICROPHONE:
        return WebString(kCameraMicrophoneString);
      case IDS_PERMISSION_REQUEST_CAMERA_ALLOWED:
        return WebString(kCameraAllowedString);
      case IDS_PERMISSION_REQUEST_MICROPHONE_ALLOWED:
        return WebString(kMicrophoneAllowedString);
      case IDS_PERMISSION_REQUEST_CAMERA_MICROPHONE_ALLOWED:
        return WebString(kCameraMicrophoneAllowedString);
      default:
        break;
    }
    return TestingPlatformSupport::QueryLocalizedString(resource_id);
  }
};

class MockUserMediaRequestProvider final
    : public GarbageCollected<MockUserMediaRequestProvider>,
      public UserMediaRequestProvider {
 public:
  explicit MockUserMediaRequestProvider(LocalDOMWindow& window)
      : UserMediaRequestProvider(window) {}

  MOCK_METHOD(void,
              StartRequest,
              (HTMLMediaCaptureElementBase*,
               const Vector<mojom::blink::PermissionDescriptorPtr>&),
              (override));
  MOCK_METHOD(void, CancelRequest, (HTMLMediaCaptureElementBase*), (override));

  static MockUserMediaRequestProvider* CreateAndProvideTo(
      LocalDOMWindow& window) {
    auto* provider = MakeGarbageCollected<MockUserMediaRequestProvider>(window);
    Supplement<LocalDOMWindow>::ProvideTo(window, provider);
    return provider;
  }
};

class HTMLUserMediaElementTest : public PageTestBase {
 public:
  HTMLUserMediaElementTest() = default;

 protected:
  ScopedTestingPlatformSupport<LocalePlatformSupport> platform_support_;
  ScopedUserMediaElementLegacyForTest legacy_enabled_{false};
};

TEST_F(HTMLUserMediaElementTest, BranchingLogicBasedOnTypeAttribute) {
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Default state (New capability mode)
  EXPECT_FALSE(element->IsLegacyMode());

  // Setting type should not change the element to legacy mode.
  element->setAttribute(html_names::kTypeAttr, AtomicString("camera"));
  EXPECT_FALSE(element->IsLegacyMode());
}

TEST_F(HTMLUserMediaElementTest, CancelRequestOnRemovedFrom) {
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  GetDocument().body()->appendChild(element);
  element->SetMediaStreamRequestStartTimeForTesting(base::TimeTicks::Now());
  EXPECT_FALSE(element->MediaStreamRequestStartTime().is_null());

  EXPECT_CALL(*provider, CancelRequest(element)).Times(1);
  element->remove();
  EXPECT_TRUE(element->MediaStreamRequestStartTime().is_null());
}

TEST_F(HTMLUserMediaElementTest,
       NoCancelRequestOnRemovedFromWhenNoRequestInFlight) {
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  GetDocument().body()->appendChild(element);
  EXPECT_TRUE(element->MediaStreamRequestStartTime().is_null());

  EXPECT_CALL(*provider, CancelRequest(testing::_)).Times(0);
  element->remove();
}

TEST_F(HTMLUserMediaElementTest, StartRequestOnClick) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  // If permission is not granted, a click should not trigger a request.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Grant camera permission. Still should not trigger because we need both.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->OnPermissionStatusChange(mojom::blink::PermissionName::VIDEO_CAPTURE,
                                    mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Grant mic permission. Now it should trigger.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(1);
  element->OnPermissionStatusChange(mojom::blink::PermissionName::AUDIO_CAPTURE,
                                    mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, OnConstraintsSetTriggersRequest) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Initialize status to ASK
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  // Simulate a click to create a pending request
  element->click();

  // Grant camera permission. Still should not trigger.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->OnPermissionStatusChange(mojom::blink::PermissionName::VIDEO_CAPTURE,
                                    mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Grant mic permission. Now it should trigger.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(1);
  element->OnPermissionStatusChange(mojom::blink::PermissionName::AUDIO_CAPTURE,
                                    mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, NoRequestWhenNoPermissionGranted) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Initialize status to ASK (not granted)
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  // A click should NOT trigger a request because permission is not granted.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, DoNotStartRequestTwiceOnClick) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Initialize and grant both permissions.
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map);

  // First click: HandleActivation calls StartMediaStreamRequest.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(1);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Second click: HandleActivation calls StartMediaStreamRequest again,
  // but it returns early due to the timestamp.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Reset the timestamp as if the request finished.
  element->ResetMediaStreamRequestTime();

  // Third click: Should trigger a new request.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(1);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, GrantedTextStandardMode) {
  // Case 1: Camera initialized as GRANTED, Mic as ASK -> shows standard string
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_camera_only;
  init_map_camera_only.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                              mojom::blink::PermissionStatus::GRANTED);
  init_map_camera_only.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                              mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map_camera_only);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraMicrophoneString);

  // Case 2: Microphone initialized as GRANTED, Camera as ASK -> shows standard
  // string
  element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_mic_only;
  init_map_mic_only.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                           mojom::blink::PermissionStatus::GRANTED);
  init_map_mic_only.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                           mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map_mic_only);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraMicrophoneString);

  // Case 3: Both GRANTED -> still shows standard string (granted appearance
  // disabled in standard mode)
  element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_both;
  init_map_both.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                       mojom::blink::PermissionStatus::GRANTED);
  init_map_both.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                       mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map_both);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraMicrophoneString);
}

TEST_F(HTMLUserMediaElementTest, GrantedTextLegacyMode) {
  ScopedUserMediaElementLegacyForTest legacy_enabled(true);

  // Case 1: Camera only
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  element->setAttribute(html_names::kTypeAttr, AtomicString("camera"));
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_camera;
  init_map_camera.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                         mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map_camera);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraAllowedString);

  // Case 2: Microphone only
  element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  element->setAttribute(html_names::kTypeAttr, AtomicString("microphone"));
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_mic;
  init_map_mic.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                      mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map_mic);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kMicrophoneAllowedString);

  // Case 3: Camera and Microphone
  element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  element->setAttribute(html_names::kTypeAttr,
                        AtomicString("camera microphone"));
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map_both;
  init_map_both.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                       mojom::blink::PermissionStatus::GRANTED);
  init_map_both.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                       mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map_both);
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraMicrophoneAllowedString);
}

TEST_F(HTMLUserMediaElementTest,
       ClickWhilePermissionRequestInProgressFiresError) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider::CreateAndProvideTo(*GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Initialize status to ASK.
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  EXPECT_EQ(element->error(), nullptr);

  // First click: should trigger permission request.
  element->click();

  // Second click: should fail because the first request is still in progress.
  element->click();

  // It should fire error.
  ASSERT_NE(element->error(), nullptr);
  EXPECT_EQ(element->error()->code(),
            static_cast<uint16_t>(DOMExceptionCode::kInvalidStateError));
  EXPECT_EQ(element->error()->message(),
            "A permission request is already in progress.");
}

TEST_F(HTMLUserMediaElementTest, ClickWhenStyleIsInvalidFiresError) {
  GetDocument().domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString("https://example.com"));
  GetDocument()
      .domWindow()
      ->GetSecurityContext()
      .SetSecureContextModeForTesting(SecureContextMode::kSecureContext);

  PermissionElementTestPermissionService permission_service;
  GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::PermissionService::Name_,
      blink::BindRepeating(&PermissionElementTestPermissionService::BindHandle,
                           base::Unretained(&permission_service)));

  MockUserMediaRequestProvider::CreateAndProvideTo(*GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  // Initialize status to ASK.
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  // Set invalid style.
  element->setAttribute(html_names::kStyleAttr,
                        AtomicString("display: inline;"));
  GetDocument().body()->AppendChild(element);

  // Run lifecycle to trigger style recalc and DidFinishLifecycleUpdate.
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  // Wait for registration to complete.
  WaitForPermissionElementRegistration(element);

  EXPECT_EQ(element->error(), nullptr);

  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);

  // Click should fail because style is invalid (and recently attached).
  element->click();

  // It should fire error.
  ASSERT_NE(element->error(), nullptr);
  EXPECT_EQ(element->error()->code(),
            static_cast<uint16_t>(DOMExceptionCode::kInvalidStateError));

  String message = element->error()->message();
  EXPECT_TRUE(
      message.starts_with("The permission element is disabled due to:"));
  EXPECT_TRUE(message.contains("invalid style"));

  // Clean up binder.
  GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
      mojom::blink::PermissionService::Name_, {});
}

TEST_F(HTMLUserMediaElementTest, UntrustedClickFiresError) {
  // Disable web test mode to force IsRunningWebTest() to return false,
  // so the untrusted event check is not bypassed.
  ScopedWebTestMode web_test_mode(false);
  base::HistogramTester histogram_tester;

  GetDocument().domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString("https://example.com"));
  GetDocument()
      .domWindow()
      ->GetSecurityContext()
      .SetSecureContextModeForTesting(SecureContextMode::kSecureContext);

  // Do NOT bypass security.
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  EXPECT_EQ(element->error(), nullptr);

  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kInteraction);

  // Click programmatically (untrusted).
  element->click();

  // It should fire error because the click was untrusted.
  ASSERT_NE(element->error(), nullptr);
  EXPECT_EQ(element->error()->code(),
            static_cast<uint16_t>(DOMExceptionCode::kInvalidStateError));
  EXPECT_EQ(element->error()->message(),
            "The permission element activation must be triggered by a user "
            "gesture.");
  histogram_tester.ExpectUniqueSample(
      "Blink.CapabilityElement.UserMedia.RequestOutcome",
      CapabilityElementMediaRequestOutcome::kActivationFailed, 1);
}

TEST_F(HTMLUserMediaElementTest,
       EmbeddedPermissionsDecidedDismissedOrDeniedMetrics) {
  base::HistogramTester histogram_tester;
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  element->OnEmbeddedPermissionsDecided(
      mojom::blink::EmbeddedPermissionControlResult::kDismissed);

  histogram_tester.ExpectBucketCount(
      "Blink.CapabilityElement.UserMedia.RequestOutcome",
      CapabilityElementMediaRequestOutcome::kNotAllowedError, 1);

  element->OnEmbeddedPermissionsDecided(
      mojom::blink::EmbeddedPermissionControlResult::kDenied);

  histogram_tester.ExpectBucketCount(
      "Blink.CapabilityElement.UserMedia.RequestOutcome",
      CapabilityElementMediaRequestOutcome::kNotAllowedError, 2);
}

TEST_F(HTMLUserMediaElementTest, LegacyModeDoesNotRequestMediaStream) {
  ScopedUserMediaElementLegacyForTest legacy_enabled(true);
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(*GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  // Set type to enter legacy mode
  element->setAttribute(html_names::kTypeAttr, AtomicString("camera"));
  EXPECT_TRUE(element->IsLegacyMode());

  // Initialize permission status
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus> init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);

  // Click it. It should NOT trigger StartRequest (media stream).
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);

  // Grant the permission. It should still NOT trigger StartRequest.
  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->OnPermissionStatusChange(mojom::blink::PermissionName::VIDEO_CAPTURE,
                                    mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, TypeAttributeIgnoredWhenLegacyDisabled) {
  ScopedUserMediaElementLegacyForTest legacy_disabled(false);
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  EXPECT_FALSE(element->IsLegacyMode());
  EXPECT_EQ(element->GetPermissionDescriptors().size(), 2U);

  // Set type, should be ignored.
  element->setAttribute(html_names::kTypeAttr, AtomicString("camera"));
  EXPECT_FALSE(element->IsLegacyMode());
  EXPECT_EQ(element->GetPermissionDescriptors().size(), 2U);
}

TEST_F(HTMLUserMediaElementTest, NonSecureContextBlocked) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(false);
  GetDocument().domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString("http://example.com"));
  GetDocument()
      .domWindow()
      ->GetSecurityContext()
      .SetSecureContextModeForTesting(SecureContextMode::kInsecureContext);

  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map);

  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, MissingTransientUserActivationBlocked) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(false);
  GetDocument().domWindow()->GetSecurityContext().SetSecurityOriginForTesting(
      SecurityOrigin::CreateFromString("https://example.com"));
  GetDocument()
      .domWindow()
      ->GetSecurityContext()
      .SetSecureContextModeForTesting(SecureContextMode::kSecureContext);

  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map);

  EXPECT_CALL(*provider, StartRequest(element, _)).Times(0);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, DefaultConstraintsNoSetConstraintsClick) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  GetDocument().body()->AppendChild(element);

  // Run pending tasks to let the deferred ApplyDefaultConstraints execute!
  test::RunPendingTasks();

  const auto& descriptors = element->GetPermissionDescriptors();
  ASSERT_EQ(descriptors.size(), 2U);

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::GRANTED);
  element->OnPermissionStatusInitialized(init_map);

  EXPECT_CALL(*provider, StartRequest(element, _)).Times(1);
  element->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);
}

TEST_F(HTMLUserMediaElementTest, DisplayModeIconOnlyNotSupported) {
  ScopedCapabilityElementIconOnlyModeForTest scoped_feature(true);
  auto* element = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      init_map;
  init_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  init_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                  mojom::blink::PermissionStatus::ASK);
  element->OnPermissionStatusInitialized(init_map);
  EXPECT_FALSE(element->IsIconOnly());
  EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
            kCameraMicrophoneString);

  for (const QualifiedName& attr :
       {html_names::kDisplayhintAttr, html_names::kDisplaymodeAttr}) {
    element->setAttribute(attr, AtomicString("icon-only"));
    EXPECT_FALSE(element->IsIconOnly());
    EXPECT_EQ(element->permission_text_span_for_testing()->innerText(),
              kCameraMicrophoneString);
    element->removeAttribute(attr);
  }
}

TEST_F(HTMLUserMediaElementTest, RequestInitiationFlowMetrics) {
  ScopedBypassPepcSecurityForTestingForTest bypass_pepc(true);
  MockUserMediaRequestProvider* provider =
      MockUserMediaRequestProvider::CreateAndProvideTo(
          *GetDocument().domWindow());

  base::HistogramTester histogram_tester;

  // 1. Click with permission already granted.
  auto* element1 = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  GetDocument().body()->AppendChild(element1);
  test::RunPendingTasks();

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus>
      granted_map;
  granted_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                     mojom::blink::PermissionStatus::GRANTED);
  granted_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                     mojom::blink::PermissionStatus::GRANTED);
  element1->OnPermissionStatusInitialized(granted_map);

  EXPECT_CALL(*provider, StartRequest(element1, _)).Times(1);
  element1->click();
  ::testing::Mock::VerifyAndClearExpectations(provider);

  histogram_tester.ExpectUniqueSample(
      "Blink.CapabilityElement.UserMedia.RequestInitiationFlow",
      CapabilityElementMediaRequestFlow::kClickWithPermissionAlreadyGranted, 1);

  // 2. Click with prompt granted.
  auto* element2 = MakeGarbageCollected<HTMLUserMediaElement>(GetDocument());
  GetDocument().body()->AppendChild(element2);
  test::RunPendingTasks();

  HashMap<mojom::blink::PermissionName, mojom::blink::PermissionStatus> ask_map;
  ask_map.insert(mojom::blink::PermissionName::VIDEO_CAPTURE,
                 mojom::blink::PermissionStatus::ASK);
  ask_map.insert(mojom::blink::PermissionName::AUDIO_CAPTURE,
                 mojom::blink::PermissionStatus::ASK);
  element2->OnPermissionStatusInitialized(ask_map);

  // Simulate click to start request flow.
  element2->click();

  // Prompt granted for both camera and microphone.
  EXPECT_CALL(*provider, StartRequest(element2, _)).Times(0);
  element2->OnPermissionStatusChange(
      mojom::blink::PermissionName::VIDEO_CAPTURE,
      mojom::blink::PermissionStatus::GRANTED);
  EXPECT_CALL(*provider, StartRequest(element2, _)).Times(1);
  element2->OnPermissionStatusChange(
      mojom::blink::PermissionName::AUDIO_CAPTURE,
      mojom::blink::PermissionStatus::GRANTED);
  ::testing::Mock::VerifyAndClearExpectations(provider);

  histogram_tester.ExpectBucketCount(
      "Blink.CapabilityElement.UserMedia.RequestInitiationFlow",
      CapabilityElementMediaRequestFlow::kClickWithPromptGranted, 1);
}

}  // namespace blink
