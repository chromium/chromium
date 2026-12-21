// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/public/browser_actuator_log_service.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/dependency_graph.h"
#include "components/keyed_service/core/dependency_node.h"
#include "components/signin/public/base/consent_level.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

constexpr char kProfileName[] = "profile";

class ScopedMetricsReportingOverride {
 public:
  explicit ScopedMetricsReportingOverride(bool enabled) : enabled_(enabled) {
    ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(
        &enabled_);
  }
  ~ScopedMetricsReportingOverride() {
    ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(
        nullptr);
  }

  ScopedMetricsReportingOverride(const ScopedMetricsReportingOverride&) =
      delete;
  ScopedMetricsReportingOverride& operator=(
      const ScopedMetricsReportingOverride&) = delete;

  void SetEnabled(bool enabled) { enabled_ = enabled; }

 private:
  bool enabled_;
};

BrowserActuatorLogService* GetService(Profile* profile) {
  return BrowserActuatorLogServiceFactory::GetForProfile(profile);
}

// Returns the features whose state in the test is `enabled`.
std::vector<base::test::FeatureRef> FeaturesWithState(
    bool enabled,
    bool browser_actuator_enabled,
    bool flow_logging_enabled) {
  std::vector<base::test::FeatureRef> features;
  if (browser_actuator_enabled == enabled) {
    features.push_back(kBrowserActuator);
  }
  if (flow_logging_enabled == enabled) {
    features.push_back(kBrowserActuatorFlowLogging);
  }
  return features;
}

class BrowserActuatorLogServiceFactoryTest : public testing::Test {
 protected:
  BrowserActuatorLogServiceFactoryTest()
      : BrowserActuatorLogServiceFactoryTest(
            /*browser_actuator_enabled=*/true,
            /*flow_logging_enabled=*/true) {}

  // Sets the feature state before `task_environment_` starts its threads, so
  // that no task reads the `FeatureList` while it changes.
  BrowserActuatorLogServiceFactoryTest(bool browser_actuator_enabled,
                                       bool flow_logging_enabled)
      : feature_list_(
            /*enabled_features=*/FeaturesWithState(/*enabled=*/true,
                                                   browser_actuator_enabled,
                                                   flow_logging_enabled),
            /*disabled_features=*/FeaturesWithState(/*enabled=*/false,
                                                    browser_actuator_enabled,
                                                    flow_logging_enabled)),
        profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  void SetUp() override { ASSERT_TRUE(profile_manager_.SetUp()); }

  TestingProfile* CreateProfile() {
    return profile_manager_.CreateTestingProfile(kProfileName);
  }

  TestingProfile* CreateSignedInProfile(
      std::optional<IdentityTestEnvironmentProfileAdaptor>* identity_adaptor) {
    TestingProfile* profile = profile_manager_.CreateTestingProfile(
        kProfileName,
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories(),
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_));
    identity_adaptor->emplace(profile);
    (*identity_adaptor)
        ->identity_test_env()
        ->MakePrimaryAccountAvailable("test@example.com",
                                      signin::ConsentLevel::kSignin);
    (*identity_adaptor)
        ->identity_test_env()
        ->SetAutomaticIssueOfAccessTokens(true);
    return profile;
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  // Outlives the profiles in `profile_manager_` that use it.
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingProfileManager profile_manager_;
};

TEST_F(BrowserActuatorLogServiceFactoryTest, CreatesServiceForRegularProfile) {
  TestingProfile* profile = CreateProfile();

  BrowserActuatorLogService* service = GetService(profile);

  ASSERT_NE(nullptr, service);
  EXPECT_EQ(service, GetService(profile));
}

TEST_F(BrowserActuatorLogServiceFactoryTest,
       ReturnsNullForOffTheRecordProfile) {
  Profile* otr_profile =
      CreateProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_EQ(nullptr, GetService(otr_profile));
}

// Guest browsing uses the OffTheRecord profile of the Guest profile.
TEST_F(BrowserActuatorLogServiceFactoryTest, ReturnsNullForGuestProfile) {
  Profile* guest_profile = profile_manager_.CreateGuestProfile();
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/false);
  ASSERT_NE(nullptr, guest_otr_profile);

  EXPECT_EQ(nullptr, GetService(guest_profile));
  EXPECT_EQ(nullptr, GetService(guest_otr_profile));
}

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
TEST_F(BrowserActuatorLogServiceFactoryTest, ReturnsNullForSystemProfile) {
  EXPECT_EQ(nullptr, GetService(profile_manager_.CreateSystemProfile()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)

// Smoke test: signs in a primary account, records a flow so an upload request
// is dispatched via the profile's URL loader factory, and verifies that the
// two-phase `KeyedService` shutdown cancels the in-flight request and destroys
// the service with the profile cleanly.
TEST_F(BrowserActuatorLogServiceFactoryTest,
       ProfileTeardownAfterRecordFlowsDoesNotCrash) {
  ScopedMetricsReportingOverride metrics_override(/*enabled=*/true);
  std::optional<IdentityTestEnvironmentProfileAdaptor> identity_adaptor;
  TestingProfile* profile = CreateSignedInProfile(&identity_adaptor);

  BrowserActuatorLogService* service = GetService(profile);
  ASSERT_NE(nullptr, service);

  service->RecordFlows("session-1", /*task_id=*/7,
                       BROWSER_ACTUATOR_CLIENT_UNSPECIFIED,
                       std::vector<BrowserActuatorFlow>(1));
  // Avoid `NumPending()` inside `RunUntil()`, since `NumPending()` spins a
  // nested `RunLoop` that can time out under `CFRunLoop`'s idle observer.
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return test_url_loader_factory_.pending_requests()->size() == 1u;
  }));
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);

  identity_adaptor.reset();
  profile_manager_.DeleteTestingProfile(kProfileName);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
}

TEST_F(BrowserActuatorLogServiceFactoryTest,
       DropsFlowsWhenMetricsReportingDisabled) {
  ScopedMetricsReportingOverride metrics_override(/*enabled=*/false);
  std::optional<IdentityTestEnvironmentProfileAdaptor> identity_adaptor;
  TestingProfile* profile = CreateSignedInProfile(&identity_adaptor);

  BrowserActuatorLogService* service = GetService(profile);
  ASSERT_NE(nullptr, service);

  service->RecordFlows("session-1", /*task_id=*/7,
                       BROWSER_ACTUATOR_CLIENT_UNSPECIFIED,
                       std::vector<BrowserActuatorFlow>(1));

  EXPECT_FALSE(
      identity_adaptor->identity_test_env()->IsAccessTokenRequestPending());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  identity_adaptor.reset();
  profile_manager_.DeleteTestingProfile(kProfileName);
}

TEST_F(BrowserActuatorLogServiceFactoryTest,
       UploadsFlowsAfterMetricsReportingEnabledAtRuntime) {
  ScopedMetricsReportingOverride metrics_override(/*enabled=*/false);
  std::optional<IdentityTestEnvironmentProfileAdaptor> identity_adaptor;
  TestingProfile* profile = CreateSignedInProfile(&identity_adaptor);

  BrowserActuatorLogService* service = GetService(profile);
  ASSERT_NE(nullptr, service);

  service->RecordFlows("session-1", /*task_id=*/7,
                       BROWSER_ACTUATOR_CLIENT_UNSPECIFIED,
                       std::vector<BrowserActuatorFlow>(1));
  EXPECT_FALSE(
      identity_adaptor->identity_test_env()->IsAccessTokenRequestPending());
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  metrics_override.SetEnabled(true);
  service->RecordFlows("session-1", /*task_id=*/7,
                       BROWSER_ACTUATOR_CLIENT_UNSPECIFIED,
                       std::vector<BrowserActuatorFlow>(1));
  ASSERT_TRUE(base::test::RunUntil([this]() {
    return test_url_loader_factory_.pending_requests()->size() == 1u;
  }));
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 1);

  identity_adaptor.reset();
  profile_manager_.DeleteTestingProfile(kProfileName);
}

// The log service depends on `IdentityManager` so it must shut down before
// `IdentityManager`. (Its reverse ordering relative to caller services such as
// `ActorKeyedService` is verified in `ActorKeyedServiceFactoryTest`.)
TEST_F(BrowserActuatorLogServiceFactoryTest, ShutsDownBeforeIdentityManager) {
  auto* log_factory = BrowserActuatorLogServiceFactory::GetInstance();
  auto* identity_factory = IdentityManagerFactory::GetInstance();

  DependencyGraph& graph = BrowserContextDependencyManager::GetInstance()
                               ->GetDependencyGraphForTesting();
  std::vector<raw_ptr<DependencyNode, DanglingUntriaged>> destruction_order;
  ASSERT_TRUE(graph.GetDestructionOrder(&destruction_order));
  auto log_it = std::ranges::find(destruction_order, log_factory);
  auto identity_it = std::ranges::find(destruction_order, identity_factory);
  ASSERT_NE(log_it, destruction_order.end());
  ASSERT_NE(identity_it, destruction_order.end());
  EXPECT_LT(log_it, identity_it);
}

class BrowserActuatorLogServiceFactoryDisabledTest
    : public BrowserActuatorLogServiceFactoryTest {
 protected:
  BrowserActuatorLogServiceFactoryDisabledTest()
      : BrowserActuatorLogServiceFactoryTest(
            /*browser_actuator_enabled=*/false,
            /*flow_logging_enabled=*/true) {}
};

TEST_F(BrowserActuatorLogServiceFactoryDisabledTest, ReturnsNull) {
  EXPECT_EQ(nullptr, GetService(CreateProfile()));
}

class BrowserActuatorLogServiceFactoryFlowLoggingDisabledTest
    : public BrowserActuatorLogServiceFactoryTest {
 protected:
  BrowserActuatorLogServiceFactoryFlowLoggingDisabledTest()
      : BrowserActuatorLogServiceFactoryTest(
            /*browser_actuator_enabled=*/true,
            /*flow_logging_enabled=*/false) {}
};

TEST_F(BrowserActuatorLogServiceFactoryFlowLoggingDisabledTest, ReturnsNull) {
  EXPECT_EQ(nullptr, GetService(CreateProfile()));
}

}  // namespace
}  // namespace browser_actuator
