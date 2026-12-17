// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chromeos/extensions/login_screen/login/cleanup/notification_cleanup_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/constants/notifier_catalogs.h"
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/message_center_observer.h"
#include "ui/message_center/notification_blocker.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#include "url/gurl.h"

namespace chromeos {

namespace {

constexpr AccountId::Literal kTestAccountId =
    AccountId::Literal::FromUserEmailGaiaId("test-user@example.com",
                                            GaiaId::Literal("1234567890"));

std::unique_ptr<message_center::Notification> CreateNotification(
    const std::string& id,
    message_center::NotifierId notifier_id,
    bool pinned = false) {
  message_center::RichNotificationData data;
  data.pinned = pinned;
  return std::make_unique<message_center::Notification>(
      message_center::NOTIFICATION_TYPE_SIMPLE, id, u"Title", u"Message",
      ui::ImageModel(), u"Source", GURL("https://example.com"),
      std::move(notifier_id), data, /*delegate=*/nullptr);
}

// NotificationBlocker that hides all notifications, simulating
// `SessionStateNotificationBlocker` while the screen is locked.
class BlockAllNotificationBlocker : public message_center::NotificationBlocker {
 public:
  explicit BlockAllNotificationBlocker(
      message_center::MessageCenter* message_center)
      : NotificationBlocker(message_center) {}

  // message_center::NotificationBlocker:
  bool ShouldShowNotification(
      const message_center::Notification& notification) const override {
    return false;
  }

  bool ShouldShowNotificationAsPopup(
      const message_center::Notification& notification) const override {
    return false;
  }
};

// Observer that reentrantly removes a sibling notification whenever a target
// notification is removed (simulating `NotificationGroupingController`).
class ReentrantRemoverObserver : public message_center::MessageCenterObserver {
 public:
  // `message_center` must be non-null and outlive this observer.
  ReentrantRemoverObserver(message_center::MessageCenter* message_center,
                           std::string trigger_id,
                           std::string sibling_id)
      : message_center_(CHECK_DEREF(message_center)),
        trigger_id_(std::move(trigger_id)),
        sibling_id_(std::move(sibling_id)) {
    observation_.Observe(&*message_center_);
  }

  // message_center::MessageCenterObserver:
  void OnNotificationRemoved(const std::string& notification_id,
                             bool by_user) override {
    if (notification_id == trigger_id_) {
      message_center_->RemoveNotification(sibling_id_, /*by_user=*/false);
    } else if (notification_id == sibling_id_) {
      message_center_->RemoveNotification(trigger_id_, /*by_user=*/false);
    }
  }

 private:
  const raw_ref<message_center::MessageCenter> message_center_;
  std::string trigger_id_;
  std::string sibling_id_;
  base::ScopedObservation<message_center::MessageCenter,
                          message_center::MessageCenterObserver>
      observation_{this};
};

}  // namespace

class NotificationCleanupHandlerUnittest : public testing::Test {
 protected:
  // testing::Test:
  void SetUp() override { message_center::MessageCenter::Initialize(); }

  void TearDown() override {
    if (message_center::MessageCenter::Get()) {
      message_center::MessageCenter::Shutdown();
    }
  }

  std::optional<std::string> RunCleanup(const AccountId& account_id) {
    base::test::TestFuture<const std::optional<std::string>&> future;
    handler_.Cleanup(account_id, future.GetCallback());
    return future.Get();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  NotificationCleanupHandler handler_;
};

TEST_F(NotificationCleanupHandlerUnittest, RemovesProfileNotifications) {
  auto* message_center = message_center::MessageCenter::Get();

  message_center::NotifierId web_notifier(GURL("https://example.com"));
  web_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("web-notif", web_notifier));

  message_center::NotifierId ext_notifier(
      message_center::NotifierType::APPLICATION, "ext-id");
  ext_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("ext-notif", ext_notifier));

  message_center::NotifierId pinned_notifier(
      message_center::NotifierType::SYSTEM_COMPONENT, "download-id",
      ash::NotificationCatalogName::kTestCatalogName);
  pinned_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("pinned-notif", pinned_notifier, /*pinned=*/true));

  ASSERT_EQ(3u, message_center->GetNotifications().size());

  EXPECT_EQ(std::nullopt, RunCleanup(kTestAccountId));
  EXPECT_TRUE(message_center->GetNotifications().empty());
}

TEST_F(NotificationCleanupHandlerUnittest,
       PreservesSystemAndOtherProfileNotifications) {
  auto* message_center = message_center::MessageCenter::Get();

  message_center::NotifierId user_notifier(GURL("https://example.com"));
  user_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("user-notif", user_notifier));

  static constexpr AccountId::Literal kOtherAccountId =
      AccountId::Literal::FromUserEmailGaiaId("other-user@example.com",
                                              GaiaId::Literal("0987654321"));
  message_center::NotifierId other_user_notifier(GURL("https://other.example"));
  other_user_notifier.profile_id = AccountId(kOtherAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("other-user-notif", other_user_notifier));

  message_center::NotifierId system_notifier(
      message_center::NotifierType::SYSTEM_COMPONENT, "ash.battery",
      ash::NotificationCatalogName::kTestCatalogName);
  message_center->AddNotification(
      CreateNotification("system-notif", system_notifier));

  ASSERT_EQ(3u, message_center->GetNotifications().size());

  EXPECT_EQ(std::nullopt, RunCleanup(kTestAccountId));

  EXPECT_EQ(nullptr, message_center->FindNotificationById("user-notif"));
  EXPECT_NE(nullptr, message_center->FindNotificationById("other-user-notif"));
  EXPECT_NE(nullptr, message_center->FindNotificationById("system-notif"));
}

TEST_F(NotificationCleanupHandlerUnittest, RemovesHiddenBlockedNotifications) {
  auto* message_center = message_center::MessageCenter::Get();

  message_center::NotifierId web_notifier(GURL("https://example.com"));
  web_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(
      CreateNotification("hidden-notif", web_notifier));

  BlockAllNotificationBlocker blocker(message_center);
  blocker.Init();
  ASSERT_TRUE(message_center->GetVisibleNotifications().empty());
  ASSERT_EQ(1u, message_center->GetNotifications().size());

  EXPECT_EQ(std::nullopt, RunCleanup(kTestAccountId));
  EXPECT_TRUE(message_center->GetNotifications().empty());
}

TEST_F(NotificationCleanupHandlerUnittest,
       HandlesObserverRemovingSiblingNotification) {
  auto* message_center = message_center::MessageCenter::Get();

  message_center::NotifierId web_notifier(GURL("https://example.com"));
  web_notifier.profile_id = AccountId(kTestAccountId).GetUserEmail();
  message_center->AddNotification(CreateNotification("notif-1", web_notifier));
  message_center->AddNotification(CreateNotification("notif-2", web_notifier));
  message_center->AddNotification(CreateNotification("notif-3", web_notifier));

  // Synchronously removes "notif-2" from `OnNotificationRemoved("notif-1")`.
  ReentrantRemoverObserver observer(message_center, "notif-1", "notif-2");

  EXPECT_EQ(std::nullopt, RunCleanup(kTestAccountId));
  EXPECT_TRUE(message_center->GetNotifications().empty());
}

TEST_F(NotificationCleanupHandlerUnittest,
       EmptyAccountIdDoesNotRemoveSystemNotifications) {
  auto* message_center = message_center::MessageCenter::Get();

  message_center::NotifierId system_notifier(
      message_center::NotifierType::SYSTEM_COMPONENT, "ash.battery",
      ash::NotificationCatalogName::kTestCatalogName);
  message_center->AddNotification(
      CreateNotification("system-notif", system_notifier));

  EXPECT_EQ(std::nullopt, RunCleanup(EmptyAccountId()));
  EXPECT_NE(nullptr, message_center->FindNotificationById("system-notif"));
}

TEST_F(NotificationCleanupHandlerUnittest,
       ReturnsErrorWhenMessageCenterNotInitialized) {
  message_center::MessageCenter::Shutdown();
  ASSERT_EQ(nullptr, message_center::MessageCenter::Get());

  std::optional<std::string> error = RunCleanup(kTestAccountId);
  EXPECT_TRUE(error.has_value());
}

}  // namespace chromeos
