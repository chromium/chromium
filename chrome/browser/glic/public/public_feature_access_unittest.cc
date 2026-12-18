// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/public_feature_access.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/user_education/common/feature_promo/feature_promo_registry.h"
#include "components/user_education/common/user_education_metadata.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

TEST(PublicFeatureAccessTest, RegisterContextMenuNewBadge) {
  user_education::NewBadgeRegistry registry;
  RegisterContextMenuNewBadge(
      registry, user_education::Metadata(146, "owner@google.com", "Test"));

  EXPECT_TRUE(registry.IsFeatureRegistered(features::kGlicContextMenu));
  const auto* spec = registry.GetParamsForFeature(features::kGlicContextMenu);
  ASSERT_NE(spec, nullptr);
  EXPECT_EQ(spec->metadata.launch_milestone, 146);
  EXPECT_EQ(spec->metadata.owners, "owner@google.com");
  EXPECT_EQ(spec->metadata.additional_description, "Test");
}

TEST(PublicFeatureAccessTest, MaybeShowContextMenuNewBadgeOtrProfile) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(features::kGlicContextMenu);
  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_FALSE(MaybeShowContextMenuNewBadge(otr_profile));
}

}  // namespace
}  // namespace glic
