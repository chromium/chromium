// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/android/optimization_guide_bridge.h"

#include "base/memory/raw_ptr.h"
#include "base/test/gmock_callback_support.h"
#include "chrome/browser/optimization_guide/chrome_hints_manager.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/optimization_guide/core/hints/prefs.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/optimization_guide/android/native_j_unittests_jni_headers/OptimizationGuideBridgeNativeUnitTest_jni.h"

using ::testing::_;
using ::testing::An;
using ::testing::ByRef;
using ::testing::DoAll;
using ::testing::Eq;
using ::testing::NotNull;
using ::testing::Return;
using ::testing::SetArgPointee;
using ::testing::UnorderedElementsAre;

namespace optimization_guide {
namespace android {

class OptimizationGuideBridgeTest : public testing::Test {
 public:
  OptimizationGuideBridgeTest() = default;
  ~OptimizationGuideBridgeTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(profile_manager_.SetUp(temp_dir_.GetPath()));
    profile_ = profile_manager_.CreateTestingProfile(chrome::kInitialProfile);
    pref_service_ = std::make_unique<TestingPrefServiceSimple>();
    optimization_guide::prefs::RegisterProfilePrefs(pref_service_->registry());

    optimization_guide_keyed_service_ = CreateMockService(profile_);
    j_test_ = OptimizationGuideBridgeNativeUnitTestJni::New(
        env_, optimization_guide_keyed_service_->GetJavaObject());
  }

  MockOptimizationGuideKeyedService* CreateMockService(Profile* profile) {
    return static_cast<MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile,
                base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<MockOptimizationGuideKeyedService>();
                })));
  }

  void RegisterOptimizationTypes() {
    optimization_guide_keyed_service_->RegisterOptimizationTypes(
        {optimization_guide::proto::DEFER_ALL_SCRIPT,
         optimization_guide::proto::LOADING_PREDICTOR});
  }

  TestingProfileManager& profile_manager() { return profile_manager_; }
  TestingProfile* profile() { return profile_; }

 protected:
  jni_zero::ScopedJavaGlobalRef<JOptimizationGuideBridgeNativeUnitTest> j_test_;
  raw_ptr<JNIEnv> env_ = jni_zero::AttachCurrentThread();
  raw_ptr<MockOptimizationGuideKeyedService> optimization_guide_keyed_service_;

 private:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestingPrefServiceSimple> pref_service_;
};

TEST_F(OptimizationGuideBridgeTest, RegisterOptimizationTypes) {
  EXPECT_CALL(*optimization_guide_keyed_service_,
              RegisterOptimizationTypes(UnorderedElementsAre(
                  optimization_guide::proto::LOADING_PREDICTOR,
                  optimization_guide::proto::DEFER_ALL_SCRIPT)));

  j_test_->testRegisterOptimizationTypes(env_);
}

TEST_F(OptimizationGuideBridgeTest, CanApplyOptimizationHasHint) {
  RegisterOptimizationTypes();
  optimization_guide::proto::LoadingPredictorMetadata hints_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(optimization_guide::AnyWrapProto(hints_metadata));
  EXPECT_CALL(*optimization_guide_keyed_service_,
              CanApplyOptimization(
                  GURL("https://example.com/"),
                  optimization_guide::proto::LOADING_PREDICTOR,
                  An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          ByRef(metadata)));

  j_test_->testCanApplyOptimizationHasHint(env_);
}

TEST_F(OptimizationGuideBridgeTest, SyncCanApplyOptimizationHasHint) {
  RegisterOptimizationTypes();
  optimization_guide::proto::LoadingPredictorMetadata hints_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(optimization_guide::AnyWrapProto(hints_metadata));
  EXPECT_CALL(
      *optimization_guide_keyed_service_,
      CanApplyOptimization(GURL("https://example.com/"),
                           optimization_guide::proto::LOADING_PREDICTOR,
                           An<optimization_guide::OptimizationMetadata*>()))
      .WillOnce(
          DoAll(SetArgPointee<2>(metadata),
                Return(optimization_guide::OptimizationGuideDecision::kTrue)));

  j_test_->testSyncCanApplyOptimizationHasHint(env_);
}

TEST_F(OptimizationGuideBridgeTest, CanApplyOptimizationOnDemand) {
  optimization_guide::proto::LoadingPredictorMetadata lp_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(optimization_guide::AnyWrapProto(lp_metadata));

  optimization_guide::proto::StringValue ds_metadata;
  optimization_guide::OptimizationMetadata metadata2;
  metadata2.set_any_metadata(optimization_guide::AnyWrapProto(ds_metadata));

  base::flat_map<optimization_guide::proto::OptimizationType,
                 optimization_guide::OptimizationGuideDecisionWithMetadata>
      url1_decisions = {
          {optimization_guide::proto::LOADING_PREDICTOR,
           {optimization_guide::OptimizationGuideDecision::kTrue, metadata}},
          {optimization_guide::proto::DEFER_ALL_SCRIPT,
           {optimization_guide::OptimizationGuideDecision::kFalse}},
      };
  base::flat_map<optimization_guide::proto::OptimizationType,
                 optimization_guide::OptimizationGuideDecisionWithMetadata>
      url2_decisions = {
          {optimization_guide::proto::LOADING_PREDICTOR,
           {optimization_guide::OptimizationGuideDecision::kFalse}},
          {optimization_guide::proto::DEFER_ALL_SCRIPT,
           {optimization_guide::OptimizationGuideDecision::kTrue, metadata2}},
      };

  EXPECT_CALL(
      *optimization_guide_keyed_service_,
      CanApplyOptimizationOnDemand(
          UnorderedElementsAre(GURL("https://example.com/"),
                               GURL("https://example2.com/")),
          UnorderedElementsAre(optimization_guide::proto::LOADING_PREDICTOR,
                               optimization_guide::proto::DEFER_ALL_SCRIPT),
          optimization_guide::proto::CONTEXT_PAGE_INSIGHTS_HUB,
          base::test::IsNotNullCallback(),
          An<std::optional<
              optimization_guide::proto::RequestContextMetadata>>()))
      .WillOnce(DoAll(base::test::RunCallback<3>(GURL("https://example.com/"),
                                                 ByRef(url1_decisions)),
                      base::test::RunCallback<3>(GURL("https://example2.com/"),
                                                 ByRef(url2_decisions))));

  j_test_->testCanApplyOptimizationOnDemand(env_);
}

TEST_F(OptimizationGuideBridgeTest,
       TeardownClearsNativePointerOnProfileDeletion) {
  TestingProfile* secondary_profile =
      profile_manager().CreateTestingProfile("Profile 1");
  MockOptimizationGuideKeyedService* secondary_service =
      CreateMockService(secondary_profile);
  auto j_secondary_test = OptimizationGuideBridgeNativeUnitTestJni::New(
      env_, secondary_service->GetJavaObject());

  // Deleting the secondary profile destroys its OptimizationGuideKeyedService
  // and OptimizationGuideBridge, which must clear the Java native pointer.
  profile_manager().DeleteTestingProfile("Profile 1");

  j_secondary_test->testDestroyedBridgeNoOps(env_);

  // The initial profile's bridge remains functional.
  EXPECT_CALL(*optimization_guide_keyed_service_,
              RegisterOptimizationTypes(UnorderedElementsAre(
                  optimization_guide::proto::LOADING_PREDICTOR,
                  optimization_guide::proto::DEFER_ALL_SCRIPT)));
  j_test_->testRegisterOptimizationTypes(env_);
}

TEST_F(OptimizationGuideBridgeTest,
       TeardownClearsNativePointerOnOffTheRecordProfileDeletion) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  MockOptimizationGuideKeyedService* otr_service =
      CreateMockService(otr_profile);
  auto j_otr_test = OptimizationGuideBridgeNativeUnitTestJni::New(
      env_, otr_service->GetJavaObject());

  profile()->DestroyOffTheRecordProfile(otr_profile);

  j_otr_test->testDestroyedBridgeNoOps(env_);

  // The regular profile's bridge remains functional.
  EXPECT_CALL(*optimization_guide_keyed_service_,
              RegisterOptimizationTypes(UnorderedElementsAre(
                  optimization_guide::proto::LOADING_PREDICTOR,
                  optimization_guide::proto::DEFER_ALL_SCRIPT)));
  j_test_->testRegisterOptimizationTypes(env_);
}

TEST_F(OptimizationGuideBridgeTest,
       ShutdownClearsNativePointerAndPreventsBridgeRecreation) {
  TestingProfile* secondary_profile =
      profile_manager().CreateTestingProfile("Profile 2");
  auto secondary_service =
      std::make_unique<OptimizationGuideKeyedService>(secondary_profile);
  auto j_secondary_test = OptimizationGuideBridgeNativeUnitTestJni::New(
      env_, secondary_service->GetJavaObject());

  // Shut down the service while it is still alive (before destruction).
  static_cast<KeyedService*>(secondary_service.get())->Shutdown();

  EXPECT_TRUE(secondary_service->GetJavaObject().is_null());
  j_secondary_test->testDestroyedBridgeNoOps(env_);
}

}  // namespace android
}  // namespace optimization_guide

DEFINE_JNI(OptimizationGuideBridgeNativeUnitTest)
