// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/permissions_reprompt_controller_android.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/with_feature_override.h"
#include "components/content_settings/core/common/content_settings_utils.h"
#include "components/content_settings/core/common/features.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/test/test_permissions_client.h"
#include "content/public/test/test_renderer_host.h"
#include "ui/gfx/geometry/size.h"

namespace permissions {

class PermissionsRepromptControllerAndroidTest
    : public content::RenderViewHostTestHarness {
 public:
  PermissionsRepromptControllerAndroidTest() = default;
  ~PermissionsRepromptControllerAndroidTest() override = default;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    PermissionsRepromptControllerAndroid::CreateForWebContents(web_contents());
    controller_ =
        PermissionsRepromptControllerAndroid::FromWebContents(web_contents());
    client_ = std::make_unique<RepromptTestPermissionsClient>(controller_);
  }

  void RepromtMissingLocation(base::OnceCallback<void(bool)> callback) {
    controller_->RepromptPermissionRequestInternal(
        {content_settings::GeolocationContentSettingsType()},
        {content_settings::GeolocationContentSettingsType()},
        content_settings::GeolocationContentSettingsType(),
        std::move(callback));
  }

  void RepromtMissingCameraMediaStream(
      base::OnceCallback<void(bool)> callback) {
    controller_->RepromptPermissionRequestInternal(
        {ContentSettingsType::MEDIASTREAM_CAMERA},
        {ContentSettingsType::MEDIASTREAM_CAMERA},
        ContentSettingsType::MEDIASTREAM_CAMERA, std::move(callback));
  }

  void RepromtMissingCameraAR(base::OnceCallback<void(bool)> callback) {
    controller_->RepromptPermissionRequestInternal(
        {ContentSettingsType::MEDIASTREAM_CAMERA},
        {ContentSettingsType::MEDIASTREAM_CAMERA}, ContentSettingsType::AR,
        std::move(callback));
  }

  void RepromptMissingLocalNetworkAccess(
      base::OnceCallback<void(bool)> callback) {
    controller_->RepromptPermissionRequestInternal(
        {ContentSettingsType::LOCAL_NETWORK_ACCESS},
        {ContentSettingsType::LOCAL_NETWORK_ACCESS},
        ContentSettingsType::LOCAL_NETWORK_ACCESS, std::move(callback));
  }

  size_t GetPendingCallbackCount() const {
    size_t callback_count = 0;
    for (const auto& it : controller_->pending_callbacks_) {
      callback_count += it.second.callbacks.size();
    }

    return callback_count;
  }

  size_t GetRepromptCount() const { return client_->reprompt_count(); }

  void WaitForNextReprompting() { client_->WaitForNextReprompting(); }

  void DestroyController() {
    controller_ = nullptr;
    client_->ClearController();
    web_contents()->RemoveUserData(
        PermissionsRepromptControllerAndroid::UserDataKey());
  }

 private:
  class RepromptTestPermissionsClient : public TestPermissionsClient {
   public:
    explicit RepromptTestPermissionsClient(
        PermissionsRepromptControllerAndroid* controller)
        : controller_(controller) {}
    ~RepromptTestPermissionsClient() override = default;

    RepromptTestPermissionsClient(const RepromptTestPermissionsClient&) =
        delete;
    RepromptTestPermissionsClient& operator=(
        const RepromptTestPermissionsClient&) = delete;

    // Getters
    size_t reprompt_count() const { return reprompt_count_; }

    void ClearController() { controller_ = nullptr; }

    void WaitForNextReprompting() {
      base::RunLoop run_loop;
      run_loop_ = &run_loop;
      run_loop_->Run();
      run_loop_ = nullptr;
    }

   private:
    void RepromptForAndroidPermissions(
        content::WebContents* web_contents,
        const std::vector<ContentSettingsType>& content_settings_types,
        const std::vector<ContentSettingsType>& filtered_content_settings_types,
        const std::vector<std::string>& required_permissions,
        const std::vector<std::string>& optional_permissions,
        PermissionsUpdatedCallback callback) override {
      ++reprompt_count_;

      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &RepromptTestPermissionsClient::OnRepromptPermissionDone,
              base::Unretained(this), std::move(callback)));
    }

    void OnRepromptPermissionDone(PermissionsUpdatedCallback callback) {
      if (run_loop_) {
        run_loop_->Quit();
      }
      std::move(callback).Run(false);
    }

    size_t reprompt_count_ = 0;
    raw_ptr<PermissionsRepromptControllerAndroid> controller_ = nullptr;
    raw_ptr<base::RunLoop> run_loop_ = nullptr;
  };

  raw_ptr<PermissionsRepromptControllerAndroid> controller_;
  std::unique_ptr<RepromptTestPermissionsClient> client_;
};

class PermissionsRepromptControllerAndroidWithApproximateLocationTest
    : public base::test::WithFeatureOverride,
      public PermissionsRepromptControllerAndroidTest {
 public:
  PermissionsRepromptControllerAndroidWithApproximateLocationTest()
      : base::test::WithFeatureOverride(
            content_settings::features::kApproximateGeolocationPermission) {}
};

// Duplicated requests from different contexts. All callbacks are expected to be
// called but only 1 prompt should be shown.
TEST_F(PermissionsRepromptControllerAndroidTest,
       DuplicatedRequestsDifferentContexts) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromtMissingCameraMediaStream(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromtMissingCameraAR(mock_callback2.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();

  EXPECT_EQ(1u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    PermissionsRepromptControllerAndroidWithApproximateLocationTest);

// Duplicated requests from same contexts. Callback from same context will be
// ignored and no new prompt will be shown
TEST_P(PermissionsRepromptControllerAndroidWithApproximateLocationTest,
       DuplicatedRequestSameContext) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromtMissingLocation(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromtMissingLocation(mock_callback2.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  EXPECT_CALL(mock_callback2, Run).Times(0);
  WaitForNextReprompting();
  EXPECT_EQ(1u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

// Duplicated requests for LOCAL_NETWORK_ACCESS context. All callbacks must be
// preserved and called when the prompt completes to avoid dropping Mojo
// callbacks.
TEST_F(PermissionsRepromptControllerAndroidTest,
       DuplicatedRequestSameContext_LocalNetworkAccess) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromptMissingLocalNetworkAccess(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromptMissingLocalNetworkAccess(mock_callback2.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();
  EXPECT_EQ(1u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

// Different requests, all callbacks are expected to be called, and new prompt
// should be shown
TEST_P(PermissionsRepromptControllerAndroidWithApproximateLocationTest,
       DifferentRequests) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromtMissingLocation(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromtMissingCameraAR(mock_callback2.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  WaitForNextReprompting();
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();
  EXPECT_EQ(2u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

// Mixed requests including both duplicated and different request.
TEST_P(PermissionsRepromptControllerAndroidWithApproximateLocationTest,
       MixedRequests) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  base::MockOnceCallback<void(bool)> mock_callback3;
  base::MockOnceCallback<void(bool)> mock_callback4;
  RepromtMissingLocation(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromtMissingCameraMediaStream(mock_callback2.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  RepromtMissingLocation(mock_callback3.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  RepromtMissingCameraAR(mock_callback4.Get());
  EXPECT_EQ(3u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();
  EXPECT_CALL(mock_callback4, Run(false));
  EXPECT_CALL(mock_callback3, Run).Times(0);
  WaitForNextReprompting();
  EXPECT_EQ(2u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

// Reprompt missing permission again after finished the last ones.
TEST_P(PermissionsRepromptControllerAndroidWithApproximateLocationTest,
       OnRepromptPermissionDone) {
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  base::MockOnceCallback<void(bool)> mock_callback3;
  base::MockOnceCallback<void(bool)> mock_callback4;
  RepromtMissingLocation(mock_callback1.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  RepromtMissingCameraMediaStream(mock_callback2.Get());
  EXPECT_EQ(2u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback1, Run(false));
  WaitForNextReprompting();
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();
  EXPECT_EQ(0u, GetPendingCallbackCount());
  RepromtMissingLocation(mock_callback3.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback3, Run(false));
  WaitForNextReprompting();
  EXPECT_EQ(0u, GetPendingCallbackCount());
  RepromtMissingCameraAR(mock_callback4.Get());
  EXPECT_EQ(1u, GetPendingCallbackCount());
  EXPECT_CALL(mock_callback4, Run(false));
  WaitForNextReprompting();
  EXPECT_EQ(4u, GetRepromptCount());
  EXPECT_EQ(0u, GetPendingCallbackCount());
}

TEST_F(PermissionsRepromptControllerAndroidTest,
       NotifiesPermissionPromptObserver) {
  class RecordingObserver : public PermissionPromptObserver::Observer {
   public:
    void OnPermissionPromptChanged(bool is_showing,
                                   const gfx::Size& prompt_size) override {
      history.push_back(is_showing);
    }
    std::vector<bool> history;
  };

  PermissionPromptObserver::CreateForWebContents(web_contents());
  auto* prompt_observer =
      PermissionPromptObserver::FromWebContents(web_contents());
  RecordingObserver recording_observer;
  prompt_observer->AddObserver(&recording_observer);

  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromtMissingLocation(mock_callback1.Get());
  EXPECT_TRUE(prompt_observer->is_showing());
  ASSERT_EQ(1u, recording_observer.history.size());
  EXPECT_TRUE(recording_observer.history[0]);

  // Starting a second reprompt while one is active does not emit a duplicate
  // `true` notification.
  RepromtMissingCameraMediaStream(mock_callback2.Get());
  EXPECT_TRUE(prompt_observer->is_showing());
  EXPECT_EQ(1u, recording_observer.history.size());

  // Finishing the first reprompt keeps `is_showing` true while the second is
  // still pending.
  EXPECT_CALL(mock_callback1, Run(false));
  WaitForNextReprompting();
  EXPECT_TRUE(prompt_observer->is_showing());
  EXPECT_EQ(1u, recording_observer.history.size());

  // Finishing the second reprompt releases the last scope before invoking the
  // callback and notifies `false`.
  bool is_showing_in_callback = true;
  EXPECT_CALL(mock_callback2, Run(false)).WillOnce([&](bool) {
    is_showing_in_callback = prompt_observer->is_showing();
  });
  WaitForNextReprompting();
  EXPECT_FALSE(is_showing_in_callback);
  EXPECT_FALSE(prompt_observer->is_showing());
  ASSERT_EQ(2u, recording_observer.history.size());
  EXPECT_FALSE(recording_observer.history[1]);

  prompt_observer->RemoveObserver(&recording_observer);
}

TEST_F(PermissionsRepromptControllerAndroidTest,
       DestroyingControllerReleasesAllScopesBeforeRunningCallbacks) {
  PermissionPromptObserver::CreateForWebContents(web_contents());
  auto* prompt_observer =
      PermissionPromptObserver::FromWebContents(web_contents());

  bool is_showing_in_callback1 = true;
  bool is_showing_in_callback2 = true;
  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  EXPECT_CALL(mock_callback1, Run(false)).WillOnce([&](bool) {
    is_showing_in_callback1 = prompt_observer->is_showing();
  });
  EXPECT_CALL(mock_callback2, Run(false)).WillOnce([&](bool) {
    is_showing_in_callback2 = prompt_observer->is_showing();
  });

  RepromtMissingLocation(mock_callback1.Get());
  RepromtMissingCameraMediaStream(mock_callback2.Get());
  EXPECT_TRUE(prompt_observer->is_showing());

  // Removing the controller destroys it while keeping
  // `PermissionPromptObserver` alive. All prompt-showing scopes must be
  // released before any pending callback runs.
  DestroyController();
  EXPECT_FALSE(is_showing_in_callback1);
  EXPECT_FALSE(is_showing_in_callback2);
  EXPECT_FALSE(prompt_observer->is_showing());
}

TEST_F(PermissionsRepromptControllerAndroidTest,
       CoalescedDuplicateRequestsAcquireSingleScope) {
  class RecordingObserver : public PermissionPromptObserver::Observer {
   public:
    void OnPermissionPromptChanged(bool is_showing,
                                   const gfx::Size& prompt_size) override {
      history.push_back(is_showing);
    }
    std::vector<bool> history;
  };

  PermissionPromptObserver::CreateForWebContents(web_contents());
  auto* prompt_observer =
      PermissionPromptObserver::FromWebContents(web_contents());
  RecordingObserver recording_observer;
  prompt_observer->AddObserver(&recording_observer);

  base::MockOnceCallback<void(bool)> mock_callback1;
  base::MockOnceCallback<void(bool)> mock_callback2;
  RepromtMissingCameraMediaStream(mock_callback1.Get());
  RepromtMissingCameraAR(mock_callback2.Get());
  EXPECT_TRUE(prompt_observer->is_showing());
  ASSERT_EQ(1u, recording_observer.history.size());
  EXPECT_TRUE(recording_observer.history[0]);

  EXPECT_CALL(mock_callback1, Run(false));
  EXPECT_CALL(mock_callback2, Run(false));
  WaitForNextReprompting();
  EXPECT_FALSE(prompt_observer->is_showing());
  ASSERT_EQ(2u, recording_observer.history.size());
  EXPECT_FALSE(recording_observer.history[1]);

  prompt_observer->RemoveObserver(&recording_observer);
}

}  // namespace permissions
