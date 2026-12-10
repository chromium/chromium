// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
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

  // Installs a recording writer on `service` and stores written options in
  // `recorded_options_`.
  void InstallRecordingWriter(PasteboardService* service) {
    service->writer_ = base::BindRepeating(
        &PasteboardServiceFactoryTest::RecordWrite, weak_factory_.GetWeakPtr());
  }

  // Returns the options passed to the most recent recorded write.
  const std::optional<PasteboardWriteOptions>& recorded_options() const {
    return recorded_options_;
  }

 private:
  // Records `options` from a pasteboard write and runs `completion`.
  void RecordWrite(NSArray<NSDictionary<NSString*, id>*>* items,
                   PasteboardWriteOptions options,
                   base::OnceClosure completion) {
    recorded_options_ = options;
    std::move(completion).Run();
  }

  web::WebTaskEnvironment task_environment_;
  std::optional<PasteboardWriteOptions> recorded_options_;
  std::unique_ptr<ProfileIOS> profile_;
  base::WeakPtrFactory<PasteboardServiceFactoryTest> weak_factory_{this};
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
  InstallRecordingWriter(service);

  service->StoreText(@"text");

  ASSERT_TRUE(recorded_options().has_value());
  EXPECT_FALSE(recorded_options()->local_only);
  EXPECT_EQ(std::nullopt, recorded_options()->expiration);
}

// Tests that the service returned for an off-the-record profile writes
// locally with expiration.
TEST_F(PasteboardServiceFactoryTest,
       OffTheRecordProfileServiceWritesRestricted) {
  PasteboardService* service = PasteboardServiceFactory::GetForProfile(
      profile()->GetOffTheRecordProfile());
  ASSERT_TRUE(service);
  InstallRecordingWriter(service);

  service->StoreText(@"text");

  ASSERT_TRUE(recorded_options().has_value());
  EXPECT_TRUE(recorded_options()->local_only);
  EXPECT_EQ(kRestrictedPasteboardExpiration, recorded_options()->expiration);
}
