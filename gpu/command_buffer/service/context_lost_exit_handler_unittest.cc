// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/context_lost_exit_handler.h"

#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_preferences.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gpu {
namespace {

TEST(ContextLostExitHandlerTest, MaybeExitInvokesRegisteredCallback) {
  auto& handler = ContextLostExitHandler::GetInstance();
  base::ScopedClosureRunner reset_handler(base::BindOnce(
      &ContextLostExitHandler::SetExitCallback, base::Unretained(&handler),
      ContextLostExitHandler::ExitCallback()));

  // No-op when no callback is registered.
  handler.MaybeExit("ignored");

  int call_count = 0;
  std::string last_reason;
  handler.SetExitCallback(
      base::BindLambdaForTesting([&](std::string_view reason) {
        ++call_count;
        last_reason = std::string(reason);
      }));

  handler.MaybeExit("test context lost");
  EXPECT_EQ(call_count, 1);
  EXPECT_EQ(last_reason, "test context lost");

  handler.SetExitCallback({});
  handler.MaybeExit("ignored again");
  EXPECT_EQ(call_count, 1);
}

TEST(ContextLostExitHandlerTest, ShouldAlwaysExitOnContextLost) {
  GpuPreferences prefs;
  prefs.use_passthrough_cmd_decoder = false;
  prefs.gr_context_type = GrContextType::kGL;
  EXPECT_TRUE(ShouldAlwaysExitOnContextLost(prefs));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAlwaysExitOnContextLost);
  EXPECT_FALSE(ShouldAlwaysExitOnContextLost(prefs));

  prefs.use_passthrough_cmd_decoder = true;
  EXPECT_TRUE(ShouldAlwaysExitOnContextLost(prefs));

  prefs.use_passthrough_cmd_decoder = false;
  prefs.gr_context_type = GrContextType::kVulkan;
  EXPECT_TRUE(ShouldAlwaysExitOnContextLost(prefs));

  prefs.gr_context_type = GrContextType::kGraphiteDawn;
  EXPECT_TRUE(ShouldAlwaysExitOnContextLost(prefs));
}

}  // namespace
}  // namespace gpu
