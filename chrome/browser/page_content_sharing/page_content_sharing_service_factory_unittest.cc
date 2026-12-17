// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_sharing/page_content_sharing_service_factory.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/page_content_sharing/page_content_sharing_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace page_content_sharing {
namespace {

// Both tests cover the same profile types:
// - a regular profile,
// - its primary off-the-record (Incognito) profile,
// - a non-primary off-the-record profile of it (as used by e.g. DevTools),
// - a Guest profile, and
// - the Guest profile's primary off-the-record profile, which is the
//   user-visible Guest profile. Guest profiles have no other off-the-record
//   profiles.
//
// The ScopedFeatureList in each test is initialized before the
// BrowserTaskEnvironment is constructed, as recommended by
// base/test/scoped_feature_list.h.

TEST(PageContentSharingServiceFactoryTest, NoServiceWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kPageContentSharing);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  Profile* incognito_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Profile* non_primary_otr_profile = profile.GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_EQ(PageContentSharingServiceFactory::GetForProfile(&profile), nullptr);
  EXPECT_EQ(PageContentSharingServiceFactory::GetForProfile(incognito_profile),
            nullptr);
  EXPECT_EQ(
      PageContentSharingServiceFactory::GetForProfile(non_primary_otr_profile),
      nullptr);
  EXPECT_EQ(
      PageContentSharingServiceFactory::GetForProfile(guest_profile.get()),
      nullptr);
  EXPECT_EQ(PageContentSharingServiceFactory::GetForProfile(guest_otr_profile),
            nullptr);
}

TEST(PageContentSharingServiceFactoryTest,
     OnlyRegularProfileGetsServiceWhenEnabled) {
  base::test::ScopedFeatureList feature_list(features::kPageContentSharing);
  content::BrowserTaskEnvironment task_environment;

  TestingProfile profile;
  Profile* incognito_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Profile* non_primary_otr_profile = profile.GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());
  ASSERT_TRUE(guest_profile->IsGuestSession());
  ASSERT_TRUE(guest_otr_profile->IsGuestSession());

  // Only the regular profile gets a service.
  EXPECT_NE(PageContentSharingServiceFactory::GetForProfile(&profile), nullptr);

  // Incognito and other off-the-record profiles of a regular profile get none.
  EXPECT_EQ(PageContentSharingServiceFactory::GetForProfile(incognito_profile),
            nullptr);
  EXPECT_EQ(
      PageContentSharingServiceFactory::GetForProfile(non_primary_otr_profile),
      nullptr);

  // Guest profiles, including the user-visible off-the-record one, get none.
  EXPECT_EQ(
      PageContentSharingServiceFactory::GetForProfile(guest_profile.get()),
      nullptr);
  EXPECT_EQ(PageContentSharingServiceFactory::GetForProfile(guest_otr_profile),
            nullptr);
}

}  // namespace
}  // namespace page_content_sharing
