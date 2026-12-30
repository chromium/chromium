// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/gtest_util.h"
#include "base/threading/platform_thread.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/platform/runtime_enabled_feature_checks.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

// The setters are protected, and RuntimeEnabledFeatures only befriends named
// classes, so the tests reach them through this fixture.
class RuntimeEnabledFeaturesTest : public testing::Test {
 protected:
  void CheckAllDisabled() {
    CHECK(!TestFeatureEnabled());
    CHECK(!TestFeatureImpliedEnabled());
    CHECK(!TestFeatureDependentEnabled());
    CHECK(!OriginTrialsSampleAPIEnabledByRuntimeFlag());
    CHECK(!OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag());
    CHECK(!OriginTrialsSampleAPIDependentEnabledByRuntimeFlag());
  }
  void SetUp() override { CheckAllDisabled(); }
  void TearDown() override {
    backup_.Restore();
    CheckAllDisabled();
  }

  bool TestFeatureEnabled() {
    return RuntimeEnabledFeatures::TestFeatureEnabled();
  }

  bool TestFeatureImpliedEnabled() {
    return RuntimeEnabledFeatures::TestFeatureImpliedEnabled();
  }

  bool TestFeatureDependentEnabled() {
    return RuntimeEnabledFeatures::TestFeatureDependentEnabled();
  }

  bool OriginTrialsSampleAPIEnabledByRuntimeFlag() {
    return RuntimeEnabledFeatures::OriginTrialsSampleAPIEnabledByRuntimeFlag();
  }

  bool OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag() {
    return RuntimeEnabledFeatures::
        OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag();
  }

  bool OriginTrialsSampleAPIDependentEnabledByRuntimeFlag() {
    return RuntimeEnabledFeatures::
        OriginTrialsSampleAPIDependentEnabledByRuntimeFlag();
  }

  void SetTestFeatureEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetTestFeatureEnabled(enabled);
  }

  void SetTestFeatureImpliedEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetTestFeatureImpliedEnabled(enabled);
  }

  void SetTestFeatureDependentEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetTestFeatureDependentEnabled(enabled);
  }

  void SetOriginTrialsSampleAPIEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetOriginTrialsSampleAPIEnabled(enabled);
  }

  void SetOriginTrialsSampleAPIImpliedEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetOriginTrialsSampleAPIImpliedEnabled(enabled);
  }

  void SetOriginTrialsSampleAPIDependentEnabled(bool enabled) {
    RuntimeEnabledFeatures::SetOriginTrialsSampleAPIDependentEnabled(enabled);
  }

 private:
  RuntimeEnabledFeatures::Backup backup_;
};

// Test setup:
//   TestFeatureDependent
// depends_on
//   TestFeatureImplied
// implied_by
//   TestFeature
TEST_F(RuntimeEnabledFeaturesTest, Relationship) {
  // Internal status: false, false, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());

  SetTestFeatureEnabled(true);
  // Internal status: true, false, false.
  EXPECT_TRUE(TestFeatureEnabled());
  // Implied by TestFeature.
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());

  SetTestFeatureImpliedEnabled(true);
  // Internal status: true, true, false.
  EXPECT_TRUE(TestFeatureEnabled());
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());

  SetTestFeatureDependentEnabled(true);
  // Internal status: true, true, true.
  EXPECT_TRUE(TestFeatureEnabled());
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_TRUE(TestFeatureDependentEnabled());

  SetTestFeatureImpliedEnabled(false);
  // Internal status: true, false, true.
  EXPECT_TRUE(TestFeatureEnabled());
  // Implied by TestFeature.
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_TRUE(TestFeatureDependentEnabled());

  SetTestFeatureEnabled(false);
  // Internal status: false, false, true.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  // Depends on TestFeatureImplied.
  EXPECT_FALSE(TestFeatureDependentEnabled());

  SetTestFeatureImpliedEnabled(true);
  // Internal status: false, true, true.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_TRUE(TestFeatureDependentEnabled());

  SetTestFeatureDependentEnabled(false);
  // Internal status: false, true, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());
}

TEST_F(RuntimeEnabledFeaturesTest, ScopedForTest) {
  // Internal status: false, false, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());
  {
    ScopedTestFeatureForTest f1(true);
    // Internal status: true, false, false.
    EXPECT_TRUE(TestFeatureEnabled());
    // Implied by TestFeature.
    EXPECT_TRUE(TestFeatureImpliedEnabled());
    EXPECT_FALSE(TestFeatureDependentEnabled());
    {
      ScopedTestFeatureImpliedForTest f2(true);
      // Internal status: true, true, false.
      EXPECT_TRUE(TestFeatureEnabled());
      EXPECT_TRUE(TestFeatureImpliedEnabled());
      EXPECT_FALSE(TestFeatureDependentEnabled());
      {
        ScopedTestFeatureDependentForTest f3(true);
        // Internal status: true, true, true.
        EXPECT_TRUE(TestFeatureEnabled());
        EXPECT_TRUE(TestFeatureImpliedEnabled());
        EXPECT_TRUE(TestFeatureDependentEnabled());
        {
          ScopedTestFeatureDependentForTest f3a(false);
          // Internal status: true, true, true.
          EXPECT_TRUE(TestFeatureEnabled());
          EXPECT_TRUE(TestFeatureImpliedEnabled());
          EXPECT_FALSE(TestFeatureDependentEnabled());
        }
        // Internal status: true, true, true.
        EXPECT_TRUE(TestFeatureEnabled());
        EXPECT_TRUE(TestFeatureImpliedEnabled());
        EXPECT_TRUE(TestFeatureDependentEnabled());
      }
    }
    // Internal status: true, false, false.
    EXPECT_TRUE(TestFeatureEnabled());
    // Implied by TestFeature.
    EXPECT_TRUE(TestFeatureImpliedEnabled());
    EXPECT_FALSE(TestFeatureDependentEnabled());
    {
      ScopedTestFeatureImpliedForTest f2a(false);
      // Internal status: true, false, false.
      EXPECT_TRUE(TestFeatureEnabled());
      // Implied by TestFeature.
      EXPECT_TRUE(TestFeatureImpliedEnabled());
      EXPECT_FALSE(TestFeatureDependentEnabled());
    }
  }
  // Internal status: false, false, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());
  {
    ScopedTestFeatureDependentForTest f3(true);
    // Internal status: false, false, true.
    EXPECT_FALSE(TestFeatureEnabled());
    EXPECT_FALSE(TestFeatureImpliedEnabled());
    // Depends on TestFeatureImplied.
    EXPECT_FALSE(TestFeatureDependentEnabled());
    {
      ScopedTestFeatureImpliedForTest f2(true);
      // Internal status: false, true, true.
      EXPECT_FALSE(TestFeatureEnabled());
      EXPECT_TRUE(TestFeatureImpliedEnabled());
      EXPECT_TRUE(TestFeatureDependentEnabled());
      {
        ScopedTestFeatureForTest f1(true);
        // Internal status: true, true, true.
        EXPECT_TRUE(TestFeatureEnabled());
        EXPECT_TRUE(TestFeatureImpliedEnabled());
        EXPECT_TRUE(TestFeatureDependentEnabled());
      }
      // Internal status: false, true, true.
      EXPECT_FALSE(TestFeatureEnabled());
      EXPECT_TRUE(TestFeatureImpliedEnabled());
      EXPECT_TRUE(TestFeatureDependentEnabled());
    }
    // Internal status: false, false, true.
    EXPECT_FALSE(TestFeatureEnabled());
    EXPECT_FALSE(TestFeatureImpliedEnabled());
    // Depends on TestFeatureImplied.
    EXPECT_FALSE(TestFeatureDependentEnabled());
    {
      ScopedTestFeatureImpliedForTest f2(true);
      // Internal status: false, true, true.
      EXPECT_FALSE(TestFeatureEnabled());
      EXPECT_TRUE(TestFeatureImpliedEnabled());
      EXPECT_TRUE(TestFeatureDependentEnabled());
    }
  }
  // Internal status: false, false, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());
}

TEST_F(RuntimeEnabledFeaturesTest, BackupRestore) {
  // Internal status: false, false, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());

  SetTestFeatureEnabled(true);
  SetTestFeatureDependentEnabled(true);
  // Internal status: true, false, true.
  EXPECT_TRUE(TestFeatureEnabled());
  // Implied by TestFeature.
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_TRUE(TestFeatureDependentEnabled());

  RuntimeEnabledFeatures::Backup backup;

  SetTestFeatureEnabled(false);
  SetTestFeatureImpliedEnabled(true);
  SetTestFeatureDependentEnabled(false);
  // Internal status: false, true, false.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_FALSE(TestFeatureDependentEnabled());

  backup.Restore();
  // Should restore the internal status to: true, false, true.
  EXPECT_TRUE(TestFeatureEnabled());
  // Implied by TestFeature.
  EXPECT_TRUE(TestFeatureImpliedEnabled());
  EXPECT_TRUE(TestFeatureDependentEnabled());

  SetTestFeatureEnabled(false);
  // Internal status: false, false, true.
  EXPECT_FALSE(TestFeatureEnabled());
  EXPECT_FALSE(TestFeatureImpliedEnabled());
  // Depends on TestFeatureImplied.
  EXPECT_FALSE(TestFeatureDependentEnabled());
}

// Test setup:
// OriginTrialsSampleAPIImplied   impled_by  \
//                                             OriginTrialsSampleAPI
// OriginTrialsSampleAPIDependent depends_on /
TEST_F(RuntimeEnabledFeaturesTest, OriginTrialsByRuntimeEnabled) {
  // Internal status: false, false, false.
  EXPECT_FALSE(OriginTrialsSampleAPIEnabledByRuntimeFlag());
  EXPECT_FALSE(OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag());
  EXPECT_FALSE(OriginTrialsSampleAPIDependentEnabledByRuntimeFlag());

  SetOriginTrialsSampleAPIEnabled(true);
  // Internal status: true, false, false.
  EXPECT_TRUE(OriginTrialsSampleAPIEnabledByRuntimeFlag());
  // Implied by OriginTrialsSampleAPI.
  EXPECT_TRUE(OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag());
  EXPECT_FALSE(OriginTrialsSampleAPIDependentEnabledByRuntimeFlag());

  SetOriginTrialsSampleAPIImpliedEnabled(true);
  SetOriginTrialsSampleAPIDependentEnabled(true);
  // Internal status: true, true, true.
  EXPECT_TRUE(OriginTrialsSampleAPIEnabledByRuntimeFlag());
  EXPECT_TRUE(OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag());
  EXPECT_TRUE(OriginTrialsSampleAPIDependentEnabledByRuntimeFlag());

  SetOriginTrialsSampleAPIEnabled(false);
  // Internal status: false, true, true.
  EXPECT_FALSE(OriginTrialsSampleAPIEnabledByRuntimeFlag());
  EXPECT_TRUE(OriginTrialsSampleAPIImpliedEnabledByRuntimeFlag());
  // Depends on OriginTrialsSampleAPI.
  EXPECT_FALSE(OriginTrialsSampleAPIDependentEnabledByRuntimeFlag());
}

TEST_F(RuntimeEnabledFeaturesTest, CopiedFromBaseFaetureIf) {
  using base::FeatureList;
  const base::Feature& kFeature = features::kTestBlinkFeatureDefault;
  ASSERT_TRUE(FeatureList::IsEnabled(kFeature));
  ASSERT_TRUE(FeatureList::GetInstance()->IsFeatureOverridden(kFeature.name));
  ASSERT_FALSE(FeatureList::GetStateIfOverridden(kFeature));
  WebRuntimeFeatures::UpdateStatusFromBaseFeatures();
  EXPECT_FALSE(RuntimeEnabledFeatures::TestBlinkFeatureDefaultEnabled());
}

TEST_F(RuntimeEnabledFeaturesTest,
       ApplyXSLTEnterprisePolicySwitchesFromCommandLine) {
  const base::span<const features::EnterprisePolicyFeatureEntry> entries =
      features::GetEnterprisePolicyFeatureEntries();
  EXPECT_FALSE(entries.empty());

  bool did_find_xslt_policy = false;
  for (const auto& entry : entries) {
    if (std::string_view(entry.policy_name) == "XSLTEnabled") {
      EXPECT_STREQ("policy.xslt_enabled", entry.pref_name);
      EXPECT_STREQ(switches::kXSLTEnabledPolicy, entry.switch_name);
      did_find_xslt_policy = true;
    }
  }
  EXPECT_TRUE(did_find_xslt_policy);

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitchASCII(switches::kXSLTEnabledPolicy, "true");
  WebRuntimeFeatures::ApplyEnterprisePolicySwitchesFromCommandLine(
      command_line);
  EXPECT_TRUE(RuntimeEnabledFeatures::XSLTEnabledByRuntimeFlag());

  base::CommandLine reverse_command_line(base::CommandLine::NO_PROGRAM);
  reverse_command_line.AppendSwitchASCII(switches::kXSLTEnabledPolicy, "false");
  WebRuntimeFeatures::ApplyEnterprisePolicySwitchesFromCommandLine(
      reverse_command_line);
  EXPECT_FALSE(RuntimeEnabledFeatures::XSLTEnabledByRuntimeFlag());
}

TEST_F(RuntimeEnabledFeaturesTest,
       ApplyEnterprisePolicySwitchesFromCommandLine) {
  const base::span<const features::EnterprisePolicyFeatureEntry> entries =
      features::GetEnterprisePolicyFeatureEntries();

  bool did_find_test_policy = false;
  for (const auto& entry : entries) {
    if (std::string_view(entry.policy_name) ==
        "TestFeatureEnterprisePolicyEnabled") {
      EXPECT_STREQ("policy.test_feature_enterprise_policy_enabled",
                   entry.pref_name);
      EXPECT_STREQ("test-feature-enterprise-policy-enabled-policy",
                   entry.switch_name);
      did_find_test_policy = true;
    }
  }
  EXPECT_TRUE(did_find_test_policy);
  EXPECT_FALSE(RuntimeEnabledFeatures::TestFeatureEnterprisePolicyEnabled());

  base::CommandLine enable_command_line(base::CommandLine::NO_PROGRAM);
  enable_command_line.AppendSwitchASCII(
      "test-feature-enterprise-policy-enabled-policy", "true");
  WebRuntimeFeatures::ApplyEnterprisePolicySwitchesFromCommandLine(
      enable_command_line);
  EXPECT_TRUE(RuntimeEnabledFeatures::TestFeatureEnterprisePolicyEnabled());

  base::CommandLine disable_command_line(base::CommandLine::NO_PROGRAM);
  disable_command_line.AppendSwitchASCII(
      "test-feature-enterprise-policy-enabled-policy", "false");
  WebRuntimeFeatures::ApplyEnterprisePolicySwitchesFromCommandLine(
      disable_command_line);
  EXPECT_FALSE(RuntimeEnabledFeatures::TestFeatureEnterprisePolicyEnabled());
}

TEST_F(RuntimeEnabledFeaturesTest, FocusgroupV2CanBeToggled) {
  ScopedFocusgroupV2ForTest v2_disabled(false);
  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupV2Enabled());

  {
    ScopedFocusgroupV2ForTest v2_enabled(true);
    EXPECT_TRUE(RuntimeEnabledFeatures::FocusgroupV2Enabled());
  }

  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupV2Enabled());
}

TEST_F(RuntimeEnabledFeaturesTest, FocusgroupV2DependsOnFocusgroup) {
  ScopedFocusgroupForTest focusgroup_disabled(false);
  ScopedFocusgroupV2ForTest v2_disabled(false);
  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupEnabled());
  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupV2Enabled());

  {
    ScopedFocusgroupV2ForTest v2_enabled(true);
    EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupV2Enabled());
  }

  {
    ScopedFocusgroupForTest focusgroup_enabled(true);
    ScopedFocusgroupV2ForTest v2_enabled(true);
    EXPECT_TRUE(RuntimeEnabledFeatures::FocusgroupEnabled());
    EXPECT_TRUE(RuntimeEnabledFeatures::FocusgroupV2Enabled());
  }

  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupEnabled());
  EXPECT_FALSE(RuntimeEnabledFeatures::FocusgroupV2Enabled());
}

TEST_F(RuntimeEnabledFeaturesTest, CustomEnableCheckAllowed) {
  ScopedTestFeatureAllowedForTest allowed(true);

  EXPECT_FALSE(RuntimeEnabledFeatures::TestFeatureCustomEnableCheckEnabled());
  {
    ScopedTestFeatureCustomEnableCheckForTest enabled(true);
    EXPECT_TRUE(RuntimeEnabledFeatures::TestFeatureCustomEnableCheckEnabled());
    EXPECT_TRUE(RuntimeEnabledFeatures::IsFeatureEnabledFromString(
        "TestFeatureCustomEnableCheck"));
  }
  EXPECT_FALSE(RuntimeEnabledFeatures::TestFeatureCustomEnableCheckEnabled());
}

TEST_F(RuntimeEnabledFeaturesTest, CustomEnableCheckDisallowed) {
  ScopedTestFeatureAllowedForTest disallowed(false);

  EXPECT_FALSE(RuntimeEnabledFeatures::TestFeatureCustomEnableCheckEnabled());
  EXPECT_FALSE(RuntimeEnabledFeatures::IsFeatureEnabledFromString(
      "TestFeatureCustomEnableCheck"));
}

#if defined(GTEST_HAS_DEATH_TEST) && !BUILDFLAG(IS_ANDROID)
TEST(RuntimeEnabledFeaturesCustomEnableCheckDeathTest, SetButNotAllowed) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  ScopedTestFeatureCustomEnableCheckForTest enabled(true);
  ScopedTestFeatureAllowedForTest disallowed(false);

  EXPECT_CHECK_DEATH(
      RuntimeEnabledFeatures::TestFeatureCustomEnableCheckEnabled());
  EXPECT_CHECK_DEATH(RuntimeEnabledFeatures::IsFeatureEnabledFromString(
      "TestFeatureCustomEnableCheck"));
}
#endif  // defined(GTEST_HAS_DEATH_TEST) && !BUILDFLAG(IS_ANDROID)

// blink_platform_unittests enables test-only features, which grants all of the
// MojoJS permissions, so both features should be enabled and readable here.
TEST_F(RuntimeEnabledFeaturesTest, MojoJSAllowedByTestOnlyFeatures) {
  EXPECT_TRUE(RuntimeEnabledFeatures::MojoJSEnabled());
  EXPECT_TRUE(RuntimeEnabledFeatures::MojoJSTestEnabled());
}

// With the permission granted, the MojoJS features behave like any other
// runtime feature.
TEST_F(RuntimeEnabledFeaturesTest, MojoJSCanBeToggledWhenAllowed) {
  ASSERT_TRUE(IsMojoJSAllowedForProcess());

  ScopedMojoJSForTest disabled(false);
  EXPECT_FALSE(RuntimeEnabledFeatures::MojoJSEnabled());
  {
    ScopedMojoJSForTest enabled(true);
    EXPECT_TRUE(RuntimeEnabledFeatures::MojoJSEnabled());
  }
  EXPECT_FALSE(RuntimeEnabledFeatures::MojoJSEnabled());
}

#if defined(GTEST_HAS_DEATH_TEST) && !BUILDFLAG(IS_ANDROID)
TEST(RuntimeEnabledFeaturesMojoJSDeathTest, SetButNotAllowed) {
  GTEST_FLAG_SET(death_test_style, "threadsafe");

  EXPECT_CHECK_DEATH({
    // Enabling the flag in `RuntimeEnabledFeatures` in a disallowed process
    // should crash with a CHECK failure.
    ScopedDisallowMojoJsForTesting disallowed;
    ScopedMojoJSForTest enabled(true);
    (void)RuntimeEnabledFeatures::MojoJSEnabled();
  });
}
#endif  // defined(GTEST_HAS_DEATH_TEST) && !BUILDFLAG(IS_ANDROID)

TEST_F(RuntimeEnabledFeaturesTest, ConcurrentReadAndWrite) {
  constexpr int kIterations = 10000;
  base::WaitableEvent started;
  std::atomic<bool> done{false};

  class ReaderThread : public base::PlatformThread::Delegate {
   public:
    // `started` and `done` must be non-null and outlive this object.
    ReaderThread(base::WaitableEvent* started, const std::atomic<bool>* done)
        : started_(started), done_(done) {}

    void ThreadMain() override {
      started_->Signal();
      do {
        if (RuntimeEnabledFeatures::TestFeatureEnabled()) {
          ++enabled_count_;
        }
        ++read_count_;
      } while (!done_->load(std::memory_order_acquire));
    }

    uint64_t enabled_count() const { return enabled_count_; }
    uint64_t read_count() const { return read_count_; }

   private:
    const raw_ptr<base::WaitableEvent> started_;
    const raw_ptr<const std::atomic<bool>> done_;
    uint64_t enabled_count_ = 0;
    uint64_t read_count_ = 0;
  };

  ReaderThread reader(&started, &done);
  base::PlatformThreadHandle thread_handle;
  ASSERT_TRUE(base::PlatformThread::Create(0, &reader, &thread_handle));
  started.Wait();

  for (int i = 0; i < kIterations; ++i) {
    SetTestFeatureEnabled((i % 2) == 0);
  }

  done.store(true, std::memory_order_release);
  base::PlatformThread::Join(thread_handle);
  EXPECT_GT(reader.read_count(), uint64_t{0});
  EXPECT_LE(reader.enabled_count(), reader.read_count());
}

}  // namespace blink
