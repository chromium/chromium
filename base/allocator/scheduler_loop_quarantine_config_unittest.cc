// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/allocator/scheduler_loop_quarantine_config.h"

#include "base/allocator/partition_alloc_features.h"
#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

namespace base::allocator {
namespace {

constexpr char kValidTestingConfigJSON[] = R"({
  // Process-wildcard.
  "*": {
    "global": {
      "enable-quarantine": true,
      "leak-on-destruction": true,
      "branch-capacity-in-bytes": 100
    },
    "main": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "branch-capacity-in-bytes": 200
    },
  },
  // Browser process.
  "browser": {
    "*": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "branch-capacity-in-bytes": 300
    },
    "main": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "enable-task-controlled-purge": true,
      "pause-in-between-tasks": true,
      "exclude-non-ipc-tasks": true,
      "branch-capacity-in-bytes": 400
    },
  },
  // Renderer process.
  "renderer": {
    "global": {
      "enable-quarantine": true,
      "leak-on-destruction": true,
      "branch-capacity-in-bytes": 500
    },
  },
  // Network process.
  "utility.network.mojom.NetworkService": {
    "global": {
      "enable-quarantine": true,
      "leak-on-destruction": true,
      "branch-capacity-in-bytes": 600
    },
  },
  // GPU process.
  "gpu-process": {
    "*": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "branch-capacity-in-bytes": 900
    },
    "viz-compositor": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "branch-capacity-in-bytes": 700
    },
    "compositor-gpu": {
      "enable-quarantine": true,
      "leak-on-destruction": false,
      "branch-capacity-in-bytes": 800
    },
  },
})";

TEST(SchedulerLoopQuarantineConfigTest, ValidConfig) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kValidTestingConfigJSON}});

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.leak_on_destruction);
  EXPECT_FALSE(config.enable_task_controlled_purge);
  EXPECT_FALSE(config.pause_in_between_tasks);
  EXPECT_FALSE(config.exclude_non_ipc_tasks);
  EXPECT_EQ(100, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/global");

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_FALSE(config.enable_task_controlled_purge);
  EXPECT_FALSE(config.pause_in_between_tasks);
  EXPECT_FALSE(config.exclude_non_ipc_tasks);
  EXPECT_EQ(300, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/*");

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_TRUE(config.enable_task_controlled_purge);
  EXPECT_TRUE(config.pause_in_between_tasks);
  EXPECT_TRUE(config.exclude_non_ipc_tasks);
  EXPECT_EQ(400, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/main");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.leak_on_destruction);
  EXPECT_EQ(500, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/global");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/*");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(200, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/main");

  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.network.mojom.NetworkService",
      SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.leak_on_destruction);
  EXPECT_EQ(600, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "utility.net..workService/global");

  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kVizCompositor);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(700, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/viz-compositor");

  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kCompositorGpu);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(800, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/compositor-gpu");

  // 1. ThreadLocalDefault in gpu-process gets its own "*" entry.
  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(900, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/*");

  // 2. Main in gpu-process falls back to gpu-process's "*" entry.
  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(900, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/main");

  // 3. IO in gpu-process falls back to gpu-process's "*" entry.
  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kIO);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(900, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/io");

  // 4. Global in gpu-process falls back to "*" process wildcard's "global"
  // entry!
  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.leak_on_destruction);
  EXPECT_EQ(100, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "gpu-process/global");
}

constexpr char kWildcardMatchingConfigJSON[] = R"({
  "*": {
    "global": {
      "branch-capacity-in-bytes": 100
    },
  },
  "utility.*": {
    "*": {
      "branch-capacity-in-bytes": 200
    },
    "main": {
      "branch-capacity-in-bytes": 250
    }
  },
  "utility.network.*": {
    "global": {
      "branch-capacity-in-bytes": 300
    }
  },
  "utility.network.mojom.NetworkService": {
    "global": {
      "branch-capacity-in-bytes": 400
    },
  },
})";

TEST(SchedulerLoopQuarantineConfigTest, WildcardMatching) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kWildcardMatchingConfigJSON}});

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  // 1. Exact process match wins.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.network.mojom.NetworkService",
      SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_EQ(400, config.branch_capacity_in_bytes);

  // 2. Longest process prefix wins ("utility.network.*" > "utility.*").
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.network.mojom.FooService",
      SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_EQ(300, config.branch_capacity_in_bytes);

  // 3. Prefix match wins over global wildcard ("utility.*" > "*").
  // This also tests branch-level wildcard fallback within the same process
  // match.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.other.Service", SchedulerLoopQuarantineBranchType::kIO);
  EXPECT_EQ(200, config.branch_capacity_in_bytes);

  // 4. Exact branch match within a process match.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.other.Service", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_EQ(250, config.branch_capacity_in_bytes);

  // 5. Fallback across process patterns.
  // "utility.network.mojom.FooService" matches "utility.network.*", but that
  // entry only has "global". So it should fall back to "utility.*" which has
  // a "main" branch.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.network.mojom.FooService",
      SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_EQ(250, config.branch_capacity_in_bytes);

  // 6. Global wildcard fallback.
  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_EQ(100, config.branch_capacity_in_bytes);
}

constexpr char kPurgeHeadroomConfigJSON[] = R"({
  "browser": {
    "main": {
      "enable-quarantine": true,
      "purge-headroom-percent": 10
    },
    "io": {
      "enable-quarantine": true,
      "purge-headroom-percent": 1000
    },
    "*": {
      "enable-quarantine": true,
      "purge-headroom-percent": -1
    },
  },
})";

TEST(SchedulerLoopQuarantineConfigTest, PurgeHeadroomPercent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kPurgeHeadroomConfigJSON}});

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_EQ(10u, config.purge_headroom_percent);

  // Too large values are clamped.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kIO);
  EXPECT_EQ(partition_alloc::internal::kMaxPurgeHeadroomPercent,
            config.purge_headroom_percent);

  // Negative values are ignored.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_EQ(0u, config.purge_headroom_percent);

  // Defaults to 0.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_EQ(0u, config.purge_headroom_percent);
}

constexpr char kZapMaxConfigJSON[] = R"({
  "browser": {
    "main": {
      "enable-quarantine": true,
      "zap-max": 64
    },
    "io": {
      "enable-quarantine": true,
      "zap-max": 0
    },
    "*": {
      "enable-quarantine": true,
      "zap-max": -1
    },
  },
})";

TEST(SchedulerLoopQuarantineConfigTest, ZapMax) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kZapMaxConfigJSON}});

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_EQ(64u, config.zap_max);

  // Zero and negative values are ignored.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kIO);
  EXPECT_EQ(partition_alloc::BucketIndexLookup::kMaxBucketSize, config.zap_max);

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_EQ(partition_alloc::BucketIndexLookup::kMaxBucketSize, config.zap_max);

  // Defaults to `BucketIndexLookup::kMaxBucketSize`.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_EQ(partition_alloc::BucketIndexLookup::kMaxBucketSize, config.zap_max);
}

constexpr char kInvalidTestingConfigJSON[] = "nyan";

TEST(SchedulerLoopQuarantineConfigTest, InvalidConfig) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kInvalidTestingConfigJSON}});

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/global");

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/*");

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "browser/main");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/global");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/*");

  config = GetSchedulerLoopQuarantineConfiguration(
      "renderer", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_FALSE(config.enable_quarantine);
  EXPECT_FALSE(config.leak_on_destruction);
  EXPECT_EQ(0, config.branch_capacity_in_bytes);
  EXPECT_STREQ(config.branch_name, "renderer/main");
}

TEST(SchedulerLoopQuarantineConfigTest, CommandLineOverride) {
  base::test::ScopedCommandLine scoped_command_line;
  base::test::ScopedFeatureList feature_list;
  // Enable the feature, but with a config that we expect to be overridden.
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
        kValidTestingConfigJSON}});

  // Set the command line switch with a different config.
  constexpr char kCommandLineConfigJSON[] = R"({
    "browser": {
      "global": {
        "enable-quarantine": true,
        "branch-capacity-in-bytes": 999
      }
    }
  })";

  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kPartitionAllocSchedulerLoopQuarantine, kCommandLineConfigJSON);

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  // This should use the command line config, not the feature param config.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_EQ(999, config.branch_capacity_in_bytes);
}

TEST(SchedulerLoopQuarantineConfigTest, CommandLineOverrideFeatureDisabled) {
  base::test::ScopedCommandLine scoped_command_line;
  base::test::ScopedFeatureList feature_list;
  // Disable the feature.
  feature_list.InitAndDisableFeature(
      base::features::kPartitionAllocSchedulerLoopQuarantine);

  // Set the command line switch.
  constexpr char kCommandLineConfigJSON[] = R"({
    "browser": {
      "global": {
        "enable-quarantine": true,
        "branch-capacity-in-bytes": 999
      }
    }
  })";

  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kPartitionAllocSchedulerLoopQuarantine, kCommandLineConfigJSON);

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  // This should still use the command line config, even though the feature is
  // disabled.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_EQ(999, config.branch_capacity_in_bytes);
}

TEST(SchedulerLoopQuarantineConfigTest, FeatureDisabledNoSwitch) {
  base::test::ScopedFeatureList feature_list;
  // Disable the feature.
  feature_list.InitAndDisableFeature(
      base::features::kPartitionAllocSchedulerLoopQuarantine);

  partition_alloc::internal::SchedulerLoopQuarantineConfig config;

  // This should return disabled config.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_FALSE(config.enable_quarantine);
}

TEST(SchedulerLoopQuarantineConfigTest, HasSchedulerLoopQuarantineTaskControl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{"PartitionAllocSchedulerLoopQuarantineConfig", R"({
          "browser": {
            "main": {
              "enable-task-controlled-purge": true,
              "pause-in-between-tasks": true
            }
          },
          "gpu": {
            "main": {
              "enable-task-controlled-purge": true,
              "pause-in-between-tasks": false
            }
          },
          "utility": {
            "main": {
              "enable-task-controlled-purge": false,
              "pause-in-between-tasks": true
            }
          },
          "network": {
            "main": {
              "exclude-non-ipc-tasks": true
            }
          },
          "renderer": {
            "main": {
              "enable-task-controlled-purge": false,
              "pause-in-between-tasks": false
            }
          }
        })"}});

  // Enables both.
  EXPECT_TRUE(HasSchedulerLoopQuarantineTaskControl("browser"));
  // Enables task-controlled purge only.
  EXPECT_TRUE(HasSchedulerLoopQuarantineTaskControl("gpu"));
  // Enables pause-in-between-tasks only.
  EXPECT_TRUE(HasSchedulerLoopQuarantineTaskControl("utility"));
  // Enables exclude-non-ipc-tasks only.
  EXPECT_TRUE(HasSchedulerLoopQuarantineTaskControl("network"));
  // Enables neither.
  EXPECT_FALSE(HasSchedulerLoopQuarantineTaskControl("renderer"));
}

TEST(SchedulerLoopQuarantineConfigTest, ActivateLazily) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name, R"({
          "*": {
            "amsc": {
              "enable-quarantine": true
            },
            "main": {
              "enable-quarantine": true
            }
          },
          "browser": {
            "main": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          },
          "renderer": {
            "*": {
              "enable-quarantine": true,
              "activate-lazily": true
            },
            "main": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          },
          "gpu-process": {
            "*": {
              "enable-quarantine": true
            },
            "main": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          },
          "utility.disabled": {
            "main": {
              "enable-quarantine": false,
              "activate-lazily": true
            }
          }
        })"}});

  // `browser/main` overrides wildcard `*/main` with `activate-lazily: true`.
  partition_alloc::internal::SchedulerLoopQuarantineConfig config =
      GetSchedulerLoopQuarantineConfiguration(
          "browser", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);

  // `amsc` defaults `activate_lazily` to false.
  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kSanitizedObject);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.activate_lazily);

  // `browser` has only a lazy MiracleObject branch (AMSC excluded, wildcard
  // `*/main` shadowed by `browser/main`).
  MiracleObjectActivationConfig activation =
      GetMiracleObjectActivationConfig("browser");
  EXPECT_FALSE(activation.has_eager_branch);
  EXPECT_TRUE(activation.has_lazy_branch);

  // `renderer` has lazy `*` and lazy `main`.
  activation = GetMiracleObjectActivationConfig("renderer");
  EXPECT_FALSE(activation.has_eager_branch);
  EXPECT_TRUE(activation.has_lazy_branch);

  // `gpu-process` has eager `*` and lazy `main`.
  activation = GetMiracleObjectActivationConfig("gpu-process");
  EXPECT_TRUE(activation.has_eager_branch);
  EXPECT_TRUE(activation.has_lazy_branch);

  // `utility.eager` inherits eager `*/main`.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.eager", SchedulerLoopQuarantineBranchType::kMain);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_FALSE(config.activate_lazily);
  activation = GetMiracleObjectActivationConfig("utility.eager");
  EXPECT_TRUE(activation.has_eager_branch);
  EXPECT_FALSE(activation.has_lazy_branch);

  // `utility.disabled` overrides `main` with `enable-quarantine: false`, so
  // `activate-lazily: true` does not report an active lazy branch.
  activation = GetMiracleObjectActivationConfig("utility.disabled");
  EXPECT_FALSE(activation.has_eager_branch);
  EXPECT_FALSE(activation.has_lazy_branch);
}

TEST(SchedulerLoopQuarantineConfigTest, ActivateLazilyUnsupportedBranches) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      base::features::kPartitionAllocSchedulerLoopQuarantine,
      {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name, R"({
          "browser": {
            "global": {
              "enable-quarantine": true,
              "activate-lazily": true
            },
            "amsc": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          },
          "gpu-process": {
            "viz-compositor": {
              "enable-quarantine": true,
              "activate-lazily": true
            },
            "compositor-gpu": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          },
          "utility.amsc_only": {
            "amsc": {
              "enable-quarantine": true,
              "activate-lazily": true
            }
          }
        })"}});

  // Non-thread-bound branches (`global` and `amsc`) parse `activate-lazily` as
  // configured (silently ignored at branch configuration time).
  partition_alloc::internal::SchedulerLoopQuarantineConfig config =
      GetSchedulerLoopQuarantineConfiguration(
          "browser", SchedulerLoopQuarantineBranchType::kGlobal);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);

  config = GetSchedulerLoopQuarantineConfiguration(
      "browser", SchedulerLoopQuarantineBranchType::kSanitizedObject);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);

  // `global` ignores `activate-lazily`, so `GetMiracleObjectActivationConfig()`
  // classifies it as eager.
  MiracleObjectActivationConfig activation =
      GetMiracleObjectActivationConfig("browser");
  EXPECT_TRUE(activation.has_eager_branch);
  EXPECT_FALSE(activation.has_lazy_branch);

  // Thread-bound MiracleObject branches support `activate-lazily: true`.
  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kVizCompositor);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);

  config = GetSchedulerLoopQuarantineConfiguration(
      "gpu-process", SchedulerLoopQuarantineBranchType::kCompositorGpu);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);

  activation = GetMiracleObjectActivationConfig("gpu-process");
  EXPECT_FALSE(activation.has_eager_branch);
  EXPECT_TRUE(activation.has_lazy_branch);

  // `amsc` is excluded from MiracleObject activation config even when enabled.
  config = GetSchedulerLoopQuarantineConfiguration(
      "utility.amsc_only", SchedulerLoopQuarantineBranchType::kSanitizedObject);
  EXPECT_TRUE(config.enable_quarantine);
  EXPECT_TRUE(config.activate_lazily);
  activation = GetMiracleObjectActivationConfig("utility.amsc_only");
  EXPECT_FALSE(activation.has_eager_branch);
  EXPECT_FALSE(activation.has_lazy_branch);
}

TEST(SchedulerLoopQuarantineConfigTest, BrowserMainActivateLazilyDefault) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        base::features::kPartitionAllocSchedulerLoopQuarantine,
        {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
          R"({
            "browser": {
              "main": {
                "enable-quarantine": true
              }
            },
            "gpu-process": {
              "*": {
                "enable-quarantine": true
              }
            },
            "renderer": {
              "main": {
                "enable-quarantine": true
              }
            }
          })"}});

    // Omitting `activate-lazily` defaults to true on `browser/main` so live
    // Finch configs preserve historic deferred browser startup.
    partition_alloc::internal::SchedulerLoopQuarantineConfig config =
        GetSchedulerLoopQuarantineConfiguration(
            "browser", SchedulerLoopQuarantineBranchType::kMain);
    EXPECT_TRUE(config.enable_quarantine);
    EXPECT_TRUE(config.activate_lazily);

    MiracleObjectActivationConfig activation =
        GetMiracleObjectActivationConfig("browser");
    EXPECT_FALSE(activation.has_eager_branch);
    EXPECT_TRUE(activation.has_lazy_branch);

    // Other processes still default `activate-lazily` to false (eager) so
    // processes without an `ActivateMiracleObject()` call site (like
    // `gpu-process`) stay active immediately.
    config = GetSchedulerLoopQuarantineConfiguration(
        "gpu-process", SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
    EXPECT_TRUE(config.enable_quarantine);
    EXPECT_FALSE(config.activate_lazily);
    activation = GetMiracleObjectActivationConfig("gpu-process");
    EXPECT_TRUE(activation.has_eager_branch);
    EXPECT_FALSE(activation.has_lazy_branch);

    config = GetSchedulerLoopQuarantineConfiguration(
        "renderer", SchedulerLoopQuarantineBranchType::kMain);
    EXPECT_TRUE(config.enable_quarantine);
    EXPECT_FALSE(config.activate_lazily);
    activation = GetMiracleObjectActivationConfig("renderer");
    EXPECT_TRUE(activation.has_eager_branch);
    EXPECT_FALSE(activation.has_lazy_branch);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        base::features::kPartitionAllocSchedulerLoopQuarantine,
        {{base::features::kPartitionAllocSchedulerLoopQuarantineConfig.name,
          R"({
            "browser": {
              "main": {
                "enable-quarantine": true,
                "activate-lazily": false
              },
              "io": {
                "enable-quarantine": true
              }
            }
          })"}});

    // Explicit `"activate-lazily": false` overrides the `browser/main` default.
    partition_alloc::internal::SchedulerLoopQuarantineConfig config =
        GetSchedulerLoopQuarantineConfiguration(
            "browser", SchedulerLoopQuarantineBranchType::kMain);
    EXPECT_TRUE(config.enable_quarantine);
    EXPECT_FALSE(config.activate_lazily);

    // Non-main browser branches also default to false.
    config = GetSchedulerLoopQuarantineConfiguration(
        "browser", SchedulerLoopQuarantineBranchType::kIO);
    EXPECT_TRUE(config.enable_quarantine);
    EXPECT_FALSE(config.activate_lazily);

    MiracleObjectActivationConfig activation =
        GetMiracleObjectActivationConfig("browser");
    EXPECT_TRUE(activation.has_eager_branch);
    EXPECT_FALSE(activation.has_lazy_branch);
  }
}

}  // namespace
}  // namespace base::allocator

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
