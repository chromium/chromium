// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/backend_promo/model/backend_promo_profile_agent.h"

#import <memory>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/backend_promo/model/backend_promo_service.h"
#import "ios/chrome/browser/backend_promo/model/backend_promo_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class FakeBackendPromoService : public BackendPromoService {
 public:
  FakeBackendPromoService() = default;
  ~FakeBackendPromoService() override = default;

  void NotifyBackendAppForegroundActive() override { notify_count_++; }

  void Start() override { start_count_++; }
  void Stop() override { stop_count_++; }

  int notify_count() const { return notify_count_; }
  int start_count() const { return start_count_; }
  int stop_count() const { return stop_count_; }

 private:
  int notify_count_ = 0;
  int start_count_ = 0;
  int stop_count_ = 0;
};

}  // namespace

class BackendPromoProfileAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        BackendPromoServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeBackendPromoService>));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_;

    agent_ = [[BackendPromoProfileAgent alloc] init];
    [profile_state_ addAgent:agent_];
  }

  void TearDown() override {
    if (agent_) {
      [profile_state_ removeAgent:agent_];
      agent_ = nil;
    }
    profile_state_.profile = nullptr;
    profile_state_ = nil;
    PlatformTest::TearDown();
  }

  // Makes another profile the personal profile, as
  // `MakePersonalProfileManagedWithGaiaID()` does when the personal profile
  // becomes managed.
  void MakeAnotherProfilePersonal() {
    profile_manager_.GetProfileAttributesStorage()->SetPersonalProfileName(
        profile_manager_.ReserveNewProfileName());
  }

  FakeBackendPromoService* GetBackendPromoService() {
    return static_cast<FakeBackendPromoService*>(
        BackendPromoServiceFactory::GetForProfile(profile_));
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  ProfileState* profile_state_;
  BackendPromoProfileAgent* agent_;
};

// Tests that if a scene becomes foreground active before kFinal, the service
// is notified once the profile reaches kFinal init stage.
TEST_F(BackendPromoProfileAgentTest, NotifyWhenProfileReachesFinal) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kUIReady);

  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.profileState = profile_state_;
  [profile_state_ sceneStateConnected:scene_state];

  // At kUIReady, scene entering foreground should not notify service yet.
  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(0, GetBackendPromoService()->notify_count());

  // Transitioning to kFinal while scene is foreground active should notify
  // once.
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  EXPECT_EQ(1, GetBackendPromoService()->notify_count());
}

// Tests that scene activation changes trigger notifications when profile stage
// is kFinal.
TEST_F(BackendPromoProfileAgentTest, NotifyOnForegroundActiveTransitions) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.profileState = profile_state_;
  [profile_state_ sceneStateConnected:scene_state];

  EXPECT_EQ(0, GetBackendPromoService()->notify_count());

  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(1, GetBackendPromoService()->notify_count());

  scene_state.activationLevel = SceneActivationLevelBackground;
  EXPECT_EQ(1, GetBackendPromoService()->notify_count());

  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(2, GetBackendPromoService()->notify_count());
}

// Tests that the service is started once the personal profile reaches kFinal.
TEST_F(BackendPromoProfileAgentTest, StartsServiceWhenPersonalProfileIsFinal) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  EXPECT_EQ(1, GetBackendPromoService()->start_count());
}

// Tests that the service is not created for a profile that is not the personal
// profile, even when reaching kFinal with a foreground-active scene.
TEST_F(BackendPromoProfileAgentTest, DoesNotCreateServiceWhenProfileIsManaged) {
  MakeAnotherProfilePersonal();

  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.profileState = profile_state_;
  [profile_state_ sceneStateConnected:scene_state];
  scene_state.activationLevel = SceneActivationLevelForegroundActive;

  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
  EXPECT_EQ(nullptr,
            BackendPromoServiceFactory::GetForProfileIfExists(profile_));

  scene_state.activationLevel = SceneActivationLevelBackground;
  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_EQ(nullptr,
            BackendPromoServiceFactory::GetForProfileIfExists(profile_));
}

// Tests that the service is stopped once the personal profile has become a
// managed profile.
TEST_F(BackendPromoProfileAgentTest,
       StopsServiceWhenProfileIsNoLongerPersonal) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  MakeAnotherProfilePersonal();

  EXPECT_EQ(1, GetBackendPromoService()->stop_count());
}

// Tests that the service is not stopped after the agent is removed from its
// profile state.
TEST_F(BackendPromoProfileAgentTest, DoesNotStopServiceAfterAgentIsRemoved) {
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  // Re-attach the agent to a fresh ProfileState so its local state
  // observation would still resolve `profile_` if `setProfileState:nil` failed
  // to unregister it.
  [profile_state_ removeAgent:agent_];
  ProfileState* new_profile_state = [[ProfileState alloc] initWithAppState:nil];
  new_profile_state.profile = profile_;
  [new_profile_state addAgent:agent_];

  MakeAnotherProfilePersonal();

  EXPECT_EQ(0, GetBackendPromoService()->stop_count());

  [new_profile_state removeAgent:agent_];
  agent_ = nil;
  new_profile_state.profile = nullptr;
}
