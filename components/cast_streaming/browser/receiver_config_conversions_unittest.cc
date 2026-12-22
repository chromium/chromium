// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_streaming/browser/receiver_config_conversions.h"

#include "base/test/scoped_feature_list.h"
#include "components/cast_streaming/browser/public/receiver_config.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace cast_streaming {
namespace {

TEST(ReceiverConfigConversionsTest, DscpDisabledByDefault) {
  EXPECT_FALSE(ToOpenscreenConstraints(ReceiverConfig()).enable_dscp);
}

TEST(ReceiverConfigConversionsTest, DscpEnabledWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kCastStreamingReceiverDscp);

  EXPECT_TRUE(ToOpenscreenConstraints(ReceiverConfig()).enable_dscp);
}

TEST(ReceiverConfigConversionsTest, DscpDisabledWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kCastStreamingReceiverDscp);

  EXPECT_FALSE(ToOpenscreenConstraints(ReceiverConfig()).enable_dscp);
}

}  // namespace
}  // namespace cast_streaming
