// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"

#import <memory>
#import <optional>

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class PasteboardServiceFactoryTest : public PlatformTest {
 public:
  PasteboardServiceFactoryTest()
      : profile_(TestProfileIOS::Builder().Build()) {}

  // Returns the regular test profile.
  ProfileIOS* profile() { return profile_.get(); }

  // Installs `fake_pasteboard_` as the writer for `service`.
  void InstallFakePasteboard(PasteboardService* service) {
    service->writer_ = fake_pasteboard_.Callback();
  }

  // Returns the fake pasteboard backing installed services.
  const FakePasteboard& fake_pasteboard() const { return fake_pasteboard_; }

 private:
  web::WebTaskEnvironment task_environment_;
  FakePasteboard fake_pasteboard_;
  std::unique_ptr<ProfileIOS> profile_;
};

// Tests that regular and off-the-record profiles each receive distinct
// `PasteboardService` instances.
TEST_F(PasteboardServiceFactoryTest, DistinctInstancesForRegularAndOTR) {
  PasteboardService* regular_service =
      PasteboardServiceFactory::GetForProfile(profile());
  PasteboardService* otr_service = PasteboardServiceFactory::GetForProfile(
      profile()->GetOffTheRecordProfile());

  EXPECT_TRUE(regular_service);
  EXPECT_TRUE(otr_service);
  EXPECT_NE(regular_service, otr_service);
}

// Tests that the service returned for a regular profile writes without
// restrictions.
TEST_F(PasteboardServiceFactoryTest, RegularProfileServiceWritesUnrestricted) {
  PasteboardService* service =
      PasteboardServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  InstallFakePasteboard(service);

  service->StoreText(@"text");

  ASSERT_TRUE(fake_pasteboard().last_options().has_value());
  EXPECT_FALSE(fake_pasteboard().last_options()->local_only);
  EXPECT_EQ(std::nullopt, fake_pasteboard().last_options()->expiration);
}

// Tests that the service returned for an off-the-record profile writes
// locally with expiration.
TEST_F(PasteboardServiceFactoryTest,
       OffTheRecordProfileServiceWritesRestricted) {
  PasteboardService* service = PasteboardServiceFactory::GetForProfile(
      profile()->GetOffTheRecordProfile());
  ASSERT_TRUE(service);
  InstallFakePasteboard(service);

  service->StoreText(@"text");

  ASSERT_TRUE(fake_pasteboard().last_options().has_value());
  EXPECT_TRUE(fake_pasteboard().last_options()->local_only);
  EXPECT_EQ(kRestrictedPasteboardExpiration,
            fake_pasteboard().last_options()->expiration);
}
