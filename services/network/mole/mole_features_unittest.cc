// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/feature_list.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "services/network/public/cpp/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace network::mole {
namespace {

TEST(MoleFeaturesTest, DefaultValues) {
  EXPECT_FALSE(base::FeatureList::IsEnabled(features::kMole));
  EXPECT_EQ(features::kMoleLockInDuration.Get(), base::Days(60));
  EXPECT_EQ(features::kMoleMaxModeratorsPerSite.Get(), 1);
  EXPECT_EQ(features::kMolePresentationCooldownWindow.Get(), base::Hours(48));
  EXPECT_EQ(features::kMoleMaxPresentationsPerSiteWindow.Get(), 2);
}

TEST(MoleFeaturesTest, FeatureParamsCanBeOverridden) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kMole, {{"lock_in_duration", "7d"},
                        {"max_moderators_per_site", "2"},
                        {"presentation_cooldown_window", "24h"},
                        {"max_presentations_per_site_window", "4"}});

  EXPECT_TRUE(base::FeatureList::IsEnabled(features::kMole));
  EXPECT_EQ(features::kMoleLockInDuration.Get(), base::Days(7));
  EXPECT_EQ(features::kMoleMaxModeratorsPerSite.Get(), 2);
  EXPECT_EQ(features::kMolePresentationCooldownWindow.Get(), base::Hours(24));
  EXPECT_EQ(features::kMoleMaxPresentationsPerSiteWindow.Get(), 4);
}

}  // namespace
}  // namespace network::mole
