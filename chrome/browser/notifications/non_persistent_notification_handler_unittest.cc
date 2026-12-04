// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/notifications/non_persistent_notification_handler.h"

#include <memory>
#include <optional>
#include <string>

#include "base/test/test_future.h"
#include "chrome/browser/notifications/notification_display_service_impl.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/notifications/platform_notification_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

constexpr char kTestNotificationId[] = "test_notification_id";

}  // namespace

class NonPersistentNotificationHandlerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(NonPersistentNotificationHandlerTest,
       OnClick_ProfileDestroyedBeforeAsyncClose) {
  auto profile = std::make_unique<TestingProfile>();
  NotificationDisplayServiceTester display_service_tester(profile.get());

  NotificationDisplayServiceImpl* display_service =
      NotificationDisplayServiceImpl::GetForProfile(profile.get());
  ASSERT_TRUE(display_service);
  NotificationHandler* handler = display_service->GetNotificationHandler(
      NotificationHandler::Type::WEB_NON_PERSISTENT);
  ASSERT_TRUE(handler);

  base::test::TestFuture<void> completed;
  handler->OnClick(profile.get(), GURL(), kTestNotificationId,
                   /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
                   completed.GetCallback());
  ASSERT_FALSE(completed.IsReady());

  // Destroy the profile and its notification handler before the queued async
  // close task runs.
  handler = nullptr;
  display_service = nullptr;
  profile.reset();

  EXPECT_TRUE(completed.Wait());
}

TEST_F(NonPersistentNotificationHandlerTest,
       OnClick_NullPlatformNotificationServiceRunsCompletedClosure) {
  auto profile = std::make_unique<TestingProfile>();
  NotificationDisplayServiceTester display_service_tester(profile.get());
  PlatformNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile.get(), BrowserContextKeyedServiceFactory::TestingFactory());
  ASSERT_EQ(PlatformNotificationServiceFactory::GetForProfile(profile.get()),
            nullptr);

  NotificationDisplayServiceImpl* display_service =
      NotificationDisplayServiceImpl::GetForProfile(profile.get());
  ASSERT_TRUE(display_service);
  NotificationHandler* handler = display_service->GetNotificationHandler(
      NotificationHandler::Type::WEB_NON_PERSISTENT);
  ASSERT_TRUE(handler);

  base::test::TestFuture<void> completed;
  handler->OnClick(profile.get(), GURL(), kTestNotificationId,
                   /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
                   completed.GetCallback());
  ASSERT_FALSE(completed.IsReady());

  EXPECT_TRUE(completed.Wait());
}
