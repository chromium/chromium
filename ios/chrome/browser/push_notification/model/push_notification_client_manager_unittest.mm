// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/model/push_notification_client_manager.h"

#import <UserNotifications/UserNotifications.h>

#import "base/test/task_environment.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client.h"
#import "ios/chrome/browser/push_notification/model/test_push_notification_client.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

void GenerateClients(std::unique_ptr<PushNotificationClientManager>& manager,
                     size_t number_of_clients) {
  for (size_t i = 0; i < number_of_clients; i++) {
    std::unique_ptr<PushNotificationClient> client =
        std::make_unique<TestPushNotificationClient>(i + 1);
    manager->AddPushNotificationClient(std::move(client));
  }
}

TestPushNotificationClient* GetClient(
    std::unique_ptr<PushNotificationClientManager>& manager,
    size_t index) {
  return const_cast<TestPushNotificationClient*>(
      static_cast<const TestPushNotificationClient*>(
          manager->GetPushNotificationClients()[index]));
}

}  // namespace

class PushNotificationClientManagerTest : public PlatformTest {
 protected:
  PushNotificationClientManagerTest() {
    size_t number_of_clients = manager_->GetPushNotificationClients().size();

    for (size_t i = 0; i < number_of_clients; i++) {
      manager_->RemovePushNotificationClient(
          GetClient(manager_, 0)->GetClientId());
    }
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  const scoped_refptr<base::SequencedTaskRunner> main_task_runner_{
      base::SequencedTaskRunner::GetCurrentDefault()};

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<PushNotificationClientManager> manager_ =
      std::make_unique<PushNotificationClientManager>(main_task_runner_);
};

TEST_F(PushNotificationClientManagerTest, AddClient) {
  const unsigned long number_of_clients = 1;
  GenerateClients(manager_, number_of_clients);

  ASSERT_EQ(number_of_clients, manager_->GetPushNotificationClients().size());
}

TEST_F(PushNotificationClientManagerTest, AddMultipleClients) {
  const unsigned long number_of_clients = 5;
  GenerateClients(manager_, number_of_clients);

  ASSERT_EQ(number_of_clients, manager_->GetPushNotificationClients().size());
}

TEST_F(PushNotificationClientManagerTest,
       HandleNotificationReceptionWithInvalidData) {
  const unsigned long number_of_clients = 5;
  GenerateClients(manager_, number_of_clients);

  ASSERT_EQ(UIBackgroundFetchResultFailed,
            manager_->HandleNotificationReception(nil));
}

TEST_F(PushNotificationClientManagerTest, HandleNotificationInteraction) {
  const unsigned long number_of_clients = 1;
  GenerateClients(manager_, number_of_clients);

  manager_->HandleNotificationInteraction(nil);
  ASSERT_TRUE(GetClient(manager_, 0)->HasNotificationReceivedInteraction());
}

TEST_F(PushNotificationClientManagerTest,
       HandleNotificationInteractionWithMultipleClients) {
  const unsigned long number_of_clients = 5;
  GenerateClients(manager_, number_of_clients);

  manager_->HandleNotificationInteraction(nil);
  for (size_t i = 0; i < manager_->GetPushNotificationClients().size(); i++) {
    ASSERT_TRUE(GetClient(manager_, i)->HasNotificationReceivedInteraction());
  }
}

TEST_F(PushNotificationClientManagerTest, BrowserReady) {
  GenerateClients(manager_, 1);
  EXPECT_FALSE(GetClient(manager_, 0)->IsBrowserReady());
  manager_->OnSceneActiveForegroundBrowserReady();
  EXPECT_TRUE(GetClient(manager_, 0)->IsBrowserReady());
}

TEST_F(PushNotificationClientManagerTest, GetClientForNotification) {
  GenerateClients(manager_, 3);
  GetClient(manager_, 0)->SetCanHandleNotification(false);
  GetClient(manager_, 1)->SetCanHandleNotification(true);
  GetClient(manager_, 2)->SetCanHandleNotification(false);

  id mock_notification = OCMClassMock([UNNotification class]);

  EXPECT_EQ(manager_->GetClientForNotification(mock_notification),
            GetClient(manager_, 1));
}

// Tests that GetActionableNotificationCategories() returns the union of every
// client's categories without registering them with iOS.
TEST_F(PushNotificationClientManagerTest, GetActionableNotificationCategories) {
  id mock_center = OCMClassMock([UNUserNotificationCenter class]);
  UNUserNotificationCenter* (^swizzle_block)() = ^UNUserNotificationCenter*() {
    return mock_center;
  };
  ScopedBlockSwizzler swizzler([UNUserNotificationCenter class],
                               @selector(currentNotificationCenter),
                               swizzle_block);
  OCMReject([mock_center setNotificationCategories:OCMOCK_ANY]);

  GenerateClients(manager_, 3);
  UNNotificationCategory* category_a = [UNNotificationCategory
      categoryWithIdentifier:@"A"
                     actions:@[]
           intentIdentifiers:@[]
                     options:UNNotificationCategoryOptionNone];
  UNNotificationCategory* category_b = [UNNotificationCategory
      categoryWithIdentifier:@"B"
                     actions:@[]
           intentIdentifiers:@[]
                     options:UNNotificationCategoryOptionNone];
  GetClient(manager_, 0)->SetActionableNotificationCategories(@[ category_a ]);
  // Exercise a client returning nil (e.g.
  // CrossPlatformPromosNotificationClient).
  GetClient(manager_, 1)->SetActionableNotificationCategories(nil);
  GetClient(manager_, 2)->SetActionableNotificationCategories(@[ category_b ]);

  NSSet<UNNotificationCategory*>* categories =
      manager_->GetActionableNotificationCategories();

  NSSet<UNNotificationCategory*>* expected =
      [NSSet setWithObjects:category_a, category_b, nil];
  EXPECT_NSEQ(expected, categories);
  EXPECT_OCMOCK_VERIFY(mock_center);
}
