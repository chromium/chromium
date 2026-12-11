// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/payments/browser_binding/browser_bound_key_deleter_service_factory.h"

#include <memory>
#include <utility>

#include "chrome/browser/payments/browser_binding/mock_browser_bound_key_deleter_service.h"
#include "chrome/browser/webdata_services/web_data_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace payments {

namespace {

class BrowserBoundKeyDeleterServiceFactoryTest : public testing::Test {
 public:
  void TearDown() override {
    BrowserBoundKeyDeleterServiceFactory::GetInstance()->SetServiceForTesting(
        nullptr);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
};

// The factory declares ServiceIsCreatedWithBrowserContext(), so profile
// creation itself must build the service, which kicks off the browser bound
// key cleanup. DependencyManager::CreateContextServices() takes the same
// path for testing and production contexts.
TEST_F(BrowserBoundKeyDeleterServiceFactoryTest, RemoveInvalidBBKsIsCalled) {
  // The deleter factory's constructor DependsOn() the
  // WebDataServiceWrapperFactory singleton, which browser startup (and the
  // desktop unit test suite) construct before any factory runs.
  WebDataServiceFactory::GetInstance();

  auto service = std::make_unique<MockBrowserBoundKeyDeleterService>();
  MockBrowserBoundKeyDeleterService* service_ptr = service.get();
  EXPECT_CALL(*service_ptr, RemoveInvalidBBKs);
  BrowserBoundKeyDeleterServiceFactory::GetInstance()->SetServiceForTesting(
      std::move(service));

  TestingProfile profile;

  EXPECT_TRUE(testing::Mock::VerifyAndClearExpectations(service_ptr));
}

}  // namespace

}  // namespace payments
