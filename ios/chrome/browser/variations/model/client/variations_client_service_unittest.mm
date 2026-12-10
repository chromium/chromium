// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/variations/model/client/variations_client_service.h"

#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class VariationsClientServiceTest : public PlatformTest {
 protected:
  VariationsClientServiceTest() {
    profile_ = TestProfileIOS::Builder().Build();
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  std::unique_ptr<TestProfileIOS> profile_;
};

TEST_F(VariationsClientServiceTest, RegularProfileReturnsHeaders) {
  scoped_variations_ids_provider_->ForceVariationIdsForTesting({"123"}, "");

  VariationsClientService service(profile_.get());
  EXPECT_FALSE(service.IsOffTheRecord());
  EXPECT_FALSE(service.GetVariationsHeaders().is_null());
}

TEST_F(VariationsClientServiceTest, OffTheRecordProfileReturnsNull) {
  scoped_variations_ids_provider_->ForceVariationIdsForTesting({"123"}, "");

  VariationsClientService service(profile_->GetOffTheRecordProfile());
  EXPECT_TRUE(service.IsOffTheRecord());
  EXPECT_TRUE(service.GetVariationsHeaders().is_null());
}

}  // namespace
