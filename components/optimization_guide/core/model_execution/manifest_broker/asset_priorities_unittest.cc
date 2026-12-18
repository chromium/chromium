// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/asset_priorities.h"

#include "base/files/file_path.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

BaseModelRecipeArgs GenericRecipeArgs() {
  return BaseModelRecipeArgs(
      proto::BaseModelRecipe::BACKEND_TYPE_CPU,
      proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {1}, 1024);
}

TEST(AssetPrioritiesTest, RaiseAndIsAtLeast) {
  AssetPriorities priorities;

  priorities.Raise(AssetPriority::kUninstall, {"uninstall_asset"});
  priorities.Raise(AssetPriority::kEvictable, {"evictable_asset"});
  priorities.Raise(AssetPriority::kRetain, {"retain_asset"});
  priorities.Raise(AssetPriority::kBestEffort, {"best_effort_asset"});
  priorities.Raise(AssetPriority::kUserBlocking, {"user_blocking_asset"});

  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kUninstall, "uninstall_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kEvictable, "uninstall_asset"));

  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kEvictable, "evictable_asset"));
  EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "evictable_asset"));

  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "retain_asset"));
  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kRetain, "retain_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "retain_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kUserBlocking, "retain_asset"));

  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kEvictable, "best_effort_asset"));
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kRetain, "best_effort_asset"));
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "best_effort_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kUserBlocking, "best_effort_asset"));

  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kEvictable, "user_blocking_asset"));
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kRetain, "user_blocking_asset"));
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "user_blocking_asset"));
  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUserBlocking,
                                   "user_blocking_asset"));

  // Unknown assets default to kEvictable.
  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "unknown_asset"));
  EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "unknown_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "unknown_asset"));

  // Raising to a lower priority does not decrease existing priority.
  priorities.Raise(AssetPriority::kBestEffort, {"user_blocking_asset"});
  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUserBlocking,
                                   "user_blocking_asset"));

  // Raising from kUninstall to a higher priority increases priority.
  priorities.Raise(AssetPriority::kEvictable, {"uninstall_asset"});
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kEvictable, "uninstall_asset"));

  // Raising to a higher priority increases priority.
  priorities.Raise(AssetPriority::kUserBlocking, {"best_effort_asset"});
  EXPECT_TRUE(
      priorities.IsAtLeast(AssetPriority::kUserBlocking, "best_effort_asset"));

  priorities.Clear();
  EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "retain_asset"));
  EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "retain_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "best_effort_asset"));
  EXPECT_FALSE(
      priorities.IsAtLeast(AssetPriority::kBestEffort, "user_blocking_asset"));
}

TEST(AssetPrioritiesTest, ComputeFromManifestAndUsageTracker) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  TestingPrefServiceSimple local_state;
  model_execution::prefs::RegisterLocalStatePrefs(local_state.registry());
  UsageTracker usage_tracker(&local_state);

  auto manifest = Manifest::Create(
      base::FilePath(),
      ManifestBuilder()
          .Add("asset_a", OnDemandComponent("key_a", "1.0"))
          .Add("asset_b", OnDemandComponent("key_b", "1.0"))
          .Add("shared_asset", OnDemandComponent("key_shared", "1.0"))
          .Add("shared_base",
               BaseModelRecipe(FileReference("shared_asset", "shared.bin"),
                               GenericRecipeArgs()))
          .Add("adapt_a", AdaptationRecipe("shared_base",
                                           FileReference("asset_a", "a.bin")))
          .Add("adapt_b", AdaptationRecipe("shared_base",
                                           FileReference("asset_b", "b.bin")))
          .Add({DeviceCategory::kCpu, "used_feature"},
               SolutionRecipe("adapt_a",
                              FileReference(kManifestAssetName, "config_a.pb")))
          .Add({DeviceCategory::kCpu, "unused_feature"},
               SolutionRecipe("adapt_b",
                              FileReference(kManifestAssetName, "config_b.pb")))
          .Build(),
      DeviceCategory::kCpu);
  ASSERT_TRUE(manifest.has_value());

  // Record usage for "used_feature", while "unused_feature" is never used.
  usage_tracker.RaisePriority("used_feature",
                              UsageTracker::Priority::kUserBlocking);
  {
    AssetPriorities priorities(*manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUserBlocking, "asset_a"));
    EXPECT_TRUE(
        priorities.IsAtLeast(AssetPriority::kUserBlocking, "shared_asset"));
    // "asset_b" is only required by never-used "unused_feature", so it defaults
    // to kEvictable.
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "asset_b"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_b"));
  }

  // Requesting uninstall for "used_feature" lowers both "asset_a" and
  // "shared_asset" to kUninstall, without never-used "unused_feature" raising
  // "shared_asset" back to kEvictable.
  usage_tracker.RequestUninstall("used_feature");
  {
    AssetPriorities priorities(*manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUninstall, "asset_a"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kEvictable, "asset_a"));
    EXPECT_TRUE(
        priorities.IsAtLeast(AssetPriority::kUninstall, "shared_asset"));
    EXPECT_FALSE(
        priorities.IsAtLeast(AssetPriority::kEvictable, "shared_asset"));
  }
}

TEST(AssetPrioritiesTest, QuarantinedSolutionCapsPriorityToRetain) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  TestingPrefServiceSimple local_state;
  model_execution::prefs::RegisterLocalStatePrefs(local_state.registry());
  UsageTracker usage_tracker(&local_state);

  auto create_manifest = []() {
    return Manifest::Create(
        base::FilePath(),
        ManifestBuilder()
            .Add("asset_q", OnDemandComponent("key_q", "1.0"))
            .Add("asset_ok", OnDemandComponent("key_ok", "1.0"))
            .Add("shared_asset", OnDemandComponent("key_shared", "1.0"))
            .Add("shared_base",
                 BaseModelRecipe(FileReference("shared_asset", "shared.bin"),
                                 GenericRecipeArgs()))
            .Add("adapt_q", AdaptationRecipe("shared_base",
                                             FileReference("asset_q", "q.bin")))
            .Add("adapt_ok",
                 AdaptationRecipe("shared_base",
                                  FileReference("asset_ok", "ok.bin")))
            .Add(
                {DeviceCategory::kCpu, "manifest_quarantined"},
                SolutionRecipe(
                    "adapt_q", FileReference(kManifestAssetName, "config_q.pb"),
                    proto::SolutionRecipe::SERVING_POLICY_QUARANTINED))
            .Add({DeviceCategory::kCpu, "healthy_feature"},
                 SolutionRecipe("adapt_ok", FileReference(kManifestAssetName,
                                                          "config_ok.pb")))
            .Build(),
        DeviceCategory::kCpu);
  };
  auto manifest = create_manifest();
  ASSERT_TRUE(manifest.has_value());

  // Usage is user-blocking for manifest-quarantined feature, but priority is
  // capped at kRetain so installed weights stay on disk without downloading.
  usage_tracker.RaisePriority("manifest_quarantined",
                              UsageTracker::Priority::kUserBlocking);
  {
    AssetPriorities priorities(*manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_q"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kBestEffort, "asset_q"));
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kRetain, "shared_asset"));
    EXPECT_FALSE(
        priorities.IsAtLeast(AssetPriority::kBestEffort, "shared_asset"));
  }

  // Healthy feature using the shared asset raises shared_asset to
  // kUserBlocking, while asset_q remains capped at kRetain.
  usage_tracker.RaisePriority("healthy_feature",
                              UsageTracker::Priority::kUserBlocking);
  {
    AssetPriorities priorities(*manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_q"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kBestEffort, "asset_q"));
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUserBlocking, "asset_ok"));
    EXPECT_TRUE(
        priorities.IsAtLeast(AssetPriority::kUserBlocking, "shared_asset"));
  }

  // Quarantining the remaining feature via FeatureParams also caps asset_ok
  // at kRetain.
  base::test::ScopedFeatureList quarantine_feature;
  quarantine_feature.InitAndEnableFeatureWithParameters(
      kOnDeviceModelQuarantine,
      {{"solution_recipe_ids", "cpu_healthy_feature_solution"}});
  auto finch_manifest = create_manifest();
  ASSERT_TRUE(finch_manifest.has_value());
  {
    AssetPriorities priorities(*finch_manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_ok"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kBestEffort, "asset_ok"));
  }

  // Expired usage on a quarantined feature stays kEvictable rather than being
  // promoted to kRetain.
  task_environment.FastForwardBy(kRetentionPeriod.Get() + base::Days(1));
  {
    AssetPriorities priorities(*finch_manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "asset_q"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_q"));
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kEvictable, "asset_ok"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kRetain, "asset_ok"));
  }

  // Explicit uninstall still lowers priority to kUninstall.
  usage_tracker.RequestUninstall("manifest_quarantined");
  {
    AssetPriorities priorities(*finch_manifest, usage_tracker);
    EXPECT_TRUE(priorities.IsAtLeast(AssetPriority::kUninstall, "asset_q"));
    EXPECT_FALSE(priorities.IsAtLeast(AssetPriority::kEvictable, "asset_q"));
  }
}

}  // namespace
}  // namespace optimization_guide
