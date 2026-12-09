// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/readaloud/read_aloud_service_factory.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/readaloud/read_aloud_service.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"

namespace readaloud {

class ReadAloudServiceFactoryTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(ReadAloudServiceFactoryTest, AllGatingFeaturesDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          features::kReadAloudNative,
#if !BUILDFLAG(IS_ANDROID)
          features::kReadAnythingReadAloudExperimentalPlaybackUi,
#endif
      });

  TestingProfile profile;
  EXPECT_EQ(ReadAloudServiceFactory::GetForProfile(&profile), nullptr);
}

TEST_F(ReadAloudServiceFactoryTest, FeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kReadAloudNative);

  TestingProfile profile;
  EXPECT_NE(ReadAloudServiceFactory::GetForProfile(&profile), nullptr);
}

TEST_F(ReadAloudServiceFactoryTest, GetForProfileIfExistsDoesNotCreate) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kReadAloudNative);

  TestingProfile profile;
  EXPECT_EQ(ReadAloudServiceFactory::GetForProfileIfExists(&profile), nullptr);
  ReadAloudService* service = ReadAloudServiceFactory::GetForProfile(&profile);
  ASSERT_NE(service, nullptr);
  EXPECT_EQ(ReadAloudServiceFactory::GetForProfileIfExists(&profile), service);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ReadAloudServiceFactoryTest, ExperimentalPlaybackUiFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::
                                kReadAnythingReadAloudExperimentalPlaybackUi},
      /*disabled_features=*/{features::kReadAloudNative});

  TestingProfile profile;
  EXPECT_NE(ReadAloudServiceFactory::GetForProfile(&profile), nullptr);
}
#endif

TEST_F(ReadAloudServiceFactoryTest, OffTheRecordProfile) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kReadAloudNative);

  TestingProfile profile;
  Profile* otr_profile = profile.GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);

  EXPECT_EQ(ReadAloudServiceFactory::GetForProfile(otr_profile), nullptr);
}

TEST_F(ReadAloudServiceFactoryTest, GuestProfile) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kReadAloudNative);

  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  EXPECT_EQ(ReadAloudServiceFactory::GetForProfile(guest_profile.get()),
            nullptr);
  EXPECT_EQ(ReadAloudServiceFactory::GetForProfile(
                guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true)),
            nullptr);
}

TEST_F(ReadAloudServiceFactoryTest, ServerSynthesizerBothDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kReadAloudNative,
                             features::kReadAloudServerSynthesizer});

  EXPECT_FALSE(features::IsReadAloudServerSynthesizerEnabled());
}

TEST_F(ReadAloudServiceFactoryTest, ServerSynthesizerDirectlyEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kReadAloudServerSynthesizer},
      /*disabled_features=*/{features::kReadAloudNative});

  EXPECT_TRUE(features::IsReadAloudServerSynthesizerEnabled());
}

TEST_F(ReadAloudServiceFactoryTest, NativeEnabledImplicitServerSynthesizer) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kReadAloudNative);

  EXPECT_TRUE(features::IsReadAloudServerSynthesizerEnabled());
}

TEST_F(ReadAloudServiceFactoryTest,
       NativeEnabledServerSynthesizerExplicitlyDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kReadAloudNative},
      /*disabled_features=*/{features::kReadAloudServerSynthesizer});

  EXPECT_FALSE(features::IsReadAloudServerSynthesizerEnabled());
}

}  // namespace readaloud
