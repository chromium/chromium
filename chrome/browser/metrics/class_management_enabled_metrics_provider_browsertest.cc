// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/class_management_enabled_metrics_provider.h"

#include <memory>
#include <optional>
#include <string_view>

#include "ash/constants/ash_switches.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/login/test/logged_in_user_mixin.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_browser_test.h"
#include "chrome/browser/ash/policy/test_support/embedded_policy_test_server_mixin.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "components/metrics/metrics_service.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/test_support/embedded_policy_test_server.h"
#include "components/policy/test_support/policy_storage.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "content/public/test/browser_test.h"

namespace {

using ClassManagementEnabled =
    ClassManagementEnabledMetricsProvider::ClassManagementEnabled;

constexpr char kAffiliationId[] = "test-affiliation-id";
constexpr char kDifferentAffiliationId[] = "different-affiliation-id";
constexpr std::string_view kClassManagementDisabled = "disabled";
constexpr std::string_view kClassManagementStudent = "student";
constexpr std::string_view kClassManagementTeacher = "teacher";
constexpr std::string_view kHistogramName = "ChromeOS.ClassManagementEnabled";

void ProvideHistograms() {
  // The purpose of the below call is to avoid a DCHECK failure in an unrelated
  // metrics provider, in |FieldTrialsProvider::ProvideCurrentSessionData()|.
  metrics::SystemProfileProto system_profile_proto;
  // Downstream functions do not use system_profile_proto so there is no risk of
  // UAF.
  g_browser_process->metrics_service()
      ->GetDelegatingProviderForTesting()
      ->ProvideSystemProfileMetricsWithLogCreationTime(base::TimeTicks::Now(),
                                                       &system_profile_proto);
  g_browser_process->metrics_service()
      ->GetDelegatingProviderForTesting()
      ->OnDidCreateMetricsLog();
}

const user_manager::User* GetPrimaryUser() {
  const session_manager::Session* const primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  if (!primary_session) {
    return nullptr;
  }
  return user_manager::UserManager::Get()->FindUser(
      primary_session->account_id());
}

class TestCase {
 public:
  TestCase(std::optional<std::string_view> policy_value,
           ClassManagementEnabled segment)
      : policy_value_(policy_value), segment_(segment) {}

  ClassManagementEnabled GetSegment() const { return segment_; }
  std::optional<std::string_view> GetPolicyValue() const {
    return policy_value_;
  }

 private:
  const std::optional<std::string_view> policy_value_;
  const ClassManagementEnabled segment_;
};

class ClassManagementEnabledMetricsProviderTest
    : public policy::DevicePolicyCrosBrowserTest,
      public testing::WithParamInterface<TestCase> {
 protected:
  ClassManagementEnabledMetricsProviderTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kClassManagementEnabledMetricsProvider);
  }

  void SetUpInProcessBrowserTestFixture() override {
    policy::DevicePolicyCrosBrowserTest::SetUpInProcessBrowserTestFixture();
    auto device_policy_update = device_state_.RequestDevicePolicyUpdate();
    device_policy_update->policy_data()->add_device_affiliation_ids(
        kAffiliationId);
    logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
        ->server()
        ->policy_storage()
        ->add_device_affiliation_id(kAffiliationId);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(ash::switches::kOobeSkipPostLogin);
    DevicePolicyCrosBrowserTest::SetUpCommandLine(command_line);
  }

  void LogInUser() {
    {
      std::unique_ptr<ash::ScopedUserPolicyUpdate> policy =
          logged_in_user_mixin_.GetUserPolicyMixin()->RequestPolicyUpdate();
      policy->policy_data()->add_user_affiliation_ids(kAffiliationId);
      if (GetParam().GetPolicyValue().has_value()) {
        policy->policy_payload()
            ->mutable_subproto1()
            ->mutable_classmanagementenabled()
            ->set_value(*GetParam().GetPolicyValue());
      }
    }
    logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
        ->server()
        ->policy_storage()
        ->add_user_affiliation_id(kAffiliationId);
    logged_in_user_mixin_.LogInUser();
  }

  int GetExpectedUmaValue() {
    return static_cast<int>(GetParam().GetSegment());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ash::LoggedInUserMixin logged_in_user_mixin_{
      &mixin_host_, /*test_base=*/this, embedded_test_server(),
      ash::LoggedInUserMixin::LogInType::kManaged};
};

IN_PROC_BROWSER_TEST_P(ClassManagementEnabledMetricsProviderTest, Uma) {
  base::HistogramTester histogram_tester;

  // Simulate calling ProvideHistograms() prior to logging in.
  ProvideHistograms();

  // No metrics were recorded.
  histogram_tester.ExpectTotalCount(kHistogramName, 0);

  LogInUser();

  const user_manager::User* const primary_user = GetPrimaryUser();
  ASSERT_TRUE(primary_user);
  ASSERT_EQ(primary_user->is_managed(), true);
  ASSERT_TRUE(primary_user->IsAffiliated());

  // Simulate calling ProvideHistograms() after logging in.
  ProvideHistograms();

  histogram_tester.ExpectUniqueSample(kHistogramName, GetExpectedUmaValue(), 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ClassManagementEnabledMetricsProviderTest,
    testing::Values(
        TestCase(std::nullopt, ClassManagementEnabled::kDisabled),
        TestCase(kClassManagementDisabled, ClassManagementEnabled::kDisabled),
        TestCase(kClassManagementStudent, ClassManagementEnabled::kStudent),
        TestCase(kClassManagementTeacher, ClassManagementEnabled::kTeacher)));

class ClassManagementEnabledMetricsProviderUnaffiliatedTest
    : public policy::DevicePolicyCrosBrowserTest {
 protected:
  ClassManagementEnabledMetricsProviderUnaffiliatedTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kClassManagementEnabledMetricsProvider);
  }

  void SetUpInProcessBrowserTestFixture() override {
    policy::DevicePolicyCrosBrowserTest::SetUpInProcessBrowserTestFixture();
    auto device_policy_update = device_state_.RequestDevicePolicyUpdate();
    device_policy_update->policy_data()->add_device_affiliation_ids(
        kAffiliationId);
    logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
        ->server()
        ->policy_storage()
        ->add_device_affiliation_id(kAffiliationId);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(ash::switches::kOobeSkipPostLogin);
    DevicePolicyCrosBrowserTest::SetUpCommandLine(command_line);
  }

  void LogInUnaffiliatedManagedUser() {
    {
      std::unique_ptr<ash::ScopedUserPolicyUpdate> policy =
          logged_in_user_mixin_.GetUserPolicyMixin()->RequestPolicyUpdate();
      policy->policy_data()->add_user_affiliation_ids(kDifferentAffiliationId);
      policy->policy_payload()
          ->mutable_subproto1()
          ->mutable_classmanagementenabled()
          ->set_value(kClassManagementTeacher);
    }
    logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()
        ->server()
        ->policy_storage()
        ->add_user_affiliation_id(kDifferentAffiliationId);
    logged_in_user_mixin_.LogInUser();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ash::LoggedInUserMixin logged_in_user_mixin_{
      &mixin_host_, /*test_base=*/this, embedded_test_server(),
      ash::LoggedInUserMixin::LogInType::kManaged};
};

IN_PROC_BROWSER_TEST_F(ClassManagementEnabledMetricsProviderUnaffiliatedTest,
                       SkipsUnaffiliatedManagedUser) {
  base::HistogramTester histogram_tester;

  LogInUnaffiliatedManagedUser();

  const user_manager::User* const primary_user = GetPrimaryUser();
  ASSERT_TRUE(primary_user);
  ASSERT_EQ(primary_user->is_managed(), true);
  ASSERT_FALSE(primary_user->IsAffiliated());

  ProvideHistograms();

  histogram_tester.ExpectTotalCount(kHistogramName, 0);
}

class ClassManagementEnabledMetricsProviderConsumerTest
    : public MixinBasedInProcessBrowserTest {
 protected:
  ClassManagementEnabledMetricsProviderConsumerTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kClassManagementEnabledMetricsProvider);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(ash::switches::kOobeSkipPostLogin);
    MixinBasedInProcessBrowserTest::SetUpCommandLine(command_line);
  }

  void LogInConsumerUser() { logged_in_user_mixin_.LogInUser(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  ash::LoggedInUserMixin logged_in_user_mixin_{
      &mixin_host_, /*test_base=*/this, embedded_test_server(),
      ash::LoggedInUserMixin::LogInType::kConsumer};
};

IN_PROC_BROWSER_TEST_F(ClassManagementEnabledMetricsProviderConsumerTest,
                       SkipsUnmanagedConsumerUser) {
  base::HistogramTester histogram_tester;

  LogInConsumerUser();

  const user_manager::User* const primary_user = GetPrimaryUser();
  ASSERT_TRUE(primary_user);
  ASSERT_EQ(primary_user->is_managed(), false);
  ASSERT_FALSE(primary_user->IsAffiliated());

  ProvideHistograms();

  histogram_tester.ExpectTotalCount(kHistogramName, 0);
}

}  // namespace
