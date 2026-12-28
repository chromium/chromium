// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/boca/notifications/boca_notification_handler.h"

#include <string>

#include "chromeos/ash/components/boca/boca_app_client.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/message_center/fake_message_center.h"
#include "ui/message_center/message_center.h"

using ::testing::StrictMock;

namespace ash::boca {
namespace {
class MockBocaAppClient : public BocaAppClient {
 public:
  MOCK_METHOD(void, LaunchApp, (), (override));
};

// TODO(crbug.com/376592382): Move this to shared library after to be reused by
// onTask and other components. Mock message center as we don't have the
// necessary dependencies to verify real notification.
class TestMessageCenter : public message_center::FakeMessageCenter {
 public:
  TestMessageCenter() = default;

  TestMessageCenter(const TestMessageCenter&) = delete;
  TestMessageCenter& operator=(const TestMessageCenter&) = delete;

  ~TestMessageCenter() override = default;

  // message_center::FakeMessageCenter:
  void AddNotification(
      std::unique_ptr<message_center::Notification> notification) override {
    notifications_.emplace(notification->id(), *notification);
  }

  void UpdateNotification(
      const std::string& old_id,
      std::unique_ptr<message_center::Notification> new_notification) override {
    if (notifications_.contains(old_id)) {
      notifications_.erase(old_id);
      notifications_.emplace(new_notification->id(), *new_notification);
    }
  }

  void RemoveNotification(const std::string& id, bool by_user) override {
    if (!notifications_.contains(id)) {
      return;
    }
    notifications_.erase(id);
    for (auto& observer : observer_list()) {
      observer.OnNotificationRemoved(id, by_user);
    }
  }

  message_center::Notification* FindVisibleNotificationById(
      const std::string& id) override {
    if (notifications_.contains(id)) {
      return &notifications_.at(id);
    }
    return nullptr;
  }

  message_center::Notification* FindNotificationById(
      const std::string& id) override {
    if (notifications_.contains(id)) {
      return &notifications_.at(id);
    }
    return nullptr;
  }

  void ClickOnNotification(const std::string& id) override {
    auto* notification = &notifications_.at(id);
    EXPECT_TRUE(notification);
    for (auto& observer : observer_list()) {
      observer.OnNotificationClicked(id, std::nullopt, std::nullopt);
    }
  }

  void ClickOnNotificationButton(const std::string& id,
                                 int button_index) override {
    auto* notification = &notifications_.at(id);
    EXPECT_TRUE(notification);
    EXPECT_EQ(id, notification->id());
    notification->delegate()->Click(button_index, std::nullopt);

    for (auto& observer : observer_list()) {
      observer.OnNotificationClicked(id, button_index, std::nullopt);
    }
  }

 private:
  std::map<std::string, message_center::Notification> notifications_;
};

class BocaNotificationHandlerTest : public testing::Test {
 protected:
  BocaNotificationHandlerTest() = default;
  TestMessageCenter test_message_center_;
  BocaNotificationHandler handler_;
  StrictMock<MockBocaAppClient> boca_app_client_;
};

TEST_F(BocaNotificationHandlerTest,
       HandleSessionStartShouldCreateNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId);
  EXPECT_TRUE(notification);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_BOCA_CONNECTED_TO_CLASS_NOTIFICATION_MESSAGE),
            notification->message());
}

TEST_F(BocaNotificationHandlerTest, HandleClickButtonShouldOpenApp) {
  handler_.HandleSessionStartedNotification(&test_message_center_);
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
  EXPECT_CALL(boca_app_client_, LaunchApp()).Times(1);
  test_message_center_.ClickOnNotificationButton(
      /*id=*/handler_.kSessionNotificationId,
      /*button_index=*/0);
}

TEST_F(BocaNotificationHandlerTest,
       HandleSessionStartShouldRemoveNotification) {
  handler_.HandleSessionEndedNotification(&test_message_center_);
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
}

TEST_F(BocaNotificationHandlerTest,
       HandleCaptionOnShouldAddCaptionNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/true,
                                     /*is_session_caption_enabled=*/true);
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId);
  EXPECT_TRUE(notification);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_BOCA_MICROPHONE_IN_USE_NOTIFICATION_MESSAGE),
            notification->message());
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
}

TEST_F(BocaNotificationHandlerTest, HandleCaptionOffShouldRemoveNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/true,
                                     /*is_session_caption_enabled=*/true);
  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/false,
                                     /*is_session_caption_enabled=*/false);
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
}

TEST_F(BocaNotificationHandlerTest,
       HandleSessionEndShouldRemoveSessionCaptionNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/false,
                                     /*is_session_caption_enabled=*/true);
  handler_.HandleSessionEndedNotification(&test_message_center_);
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
}

TEST_F(BocaNotificationHandlerTest,
       HandleSessionEndShouldNotRemoveLocalCaptionNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/true,
                                     /*is_session_caption_enabled=*/true);
  handler_.HandleSessionEndedNotification(&test_message_center_);
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
}

TEST_F(BocaNotificationHandlerTest, HandleShareStartShouldCreateNotification) {
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "receiver1");
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  EXPECT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to receiver1",
            notification->message());
}

TEST_F(BocaNotificationHandlerTest,
       HandleShareStartShouldCreateNotificationWithEmptyName) {
  handler_.HandleScreenShareStartedNotification(&test_message_center_, "");
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  EXPECT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to an unknown receiver",
            notification->message());
}

TEST_F(BocaNotificationHandlerTest,
       HandleShareStartShouldSanitizeReceiverNameOnAddAndUpdate) {
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "Room\n\u202e101\u200b\tTV");
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to Room 101 TV",
            notification->message());

  // Update path must also sanitize and fall back when empty after stripping.
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                " \n\u202e\u2066\u200b ");
  notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to an unknown receiver",
            notification->message());
}

TEST_F(BocaNotificationHandlerTest,
       HandleShareStartShouldShortenLongReceiverName) {
  constexpr size_t kMaxLength =
      BocaNotificationHandler::kMaxNotificationReceiverNameLength;
  // A name that fits is shown in full.
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                std::string(kMaxLength, 'A'));
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to " +
                std::u16string(kMaxLength, u'A'),
            notification->message());

  // A longer name keeps whole characters and ends in an ellipsis.
  std::string long_name;
  std::u16string expected_name;
  for (size_t i = 0; i < kMaxLength + 1; ++i) {
    long_name += "😀";
    if (i < kMaxLength - 1) {
      expected_name += u"😀";
    }
  }
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                long_name);
  notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(
      u"Class Tools is sharing your screen to " + expected_name + u"\u2026",
      notification->message());
}

TEST_F(BocaNotificationHandlerTest,
       HandleShareStartShouldIsolateRtlReceiverName) {
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "غرفة ١");
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(
      u"Class Tools is sharing your screen to \u200e\u202bغرفة ١\u202c\u200e",
      notification->message());
}

TEST_F(BocaNotificationHandlerTest, HandleShareEndedShouldRemoveNotification) {
  handler_.HandleScreenShareEndedNotification(&test_message_center_);
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  EXPECT_FALSE(notification);
}

TEST_F(BocaNotificationHandlerTest,
       HandleSessionStartShouldNotRemoveCaptionNotification) {
  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/true,
                                     /*is_session_caption_enabled=*/false);
  ASSERT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));

  handler_.HandleSessionStartedNotification(&test_message_center_);
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
}

TEST_F(BocaNotificationHandlerTest,
       HandleSessionCaptionOnlyShouldAddCaptionNotification) {
  handler_.HandleSessionStartedNotification(&test_message_center_);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/false,
                                     /*is_session_caption_enabled=*/true);
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId);
  ASSERT_TRUE(notification);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_BOCA_MICROPHONE_IN_USE_NOTIFICATION_MESSAGE),
            notification->message());
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kSessionNotificationId));
}

TEST_F(BocaNotificationHandlerTest, HandleShareStartShouldUpdateNotification) {
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "receiver1");
  auto* notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  EXPECT_TRUE(notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to receiver1",
            notification->message());

  // Start sharing to another receiver without explicitly ending the first one.
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "receiver2");
  notification = test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId);
  EXPECT_TRUE(notification);
  // This expectation will fail on vulnerable code because of the early return.
  EXPECT_EQ(u"Class Tools is sharing your screen to receiver2",
            notification->message());
}

TEST_F(BocaNotificationHandlerTest,
       ScreenShareNotificationDoesNotInterfereWithCaptionNotification) {
  EXPECT_STRNE(handler_.kScreenShareNotificationId,
               handler_.kCaptionNotificationId);

  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/false,
                                     /*is_session_caption_enabled=*/true);
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "receiver1");

  auto* caption_notification = test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId);
  ASSERT_TRUE(caption_notification);
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_BOCA_MICROPHONE_IN_USE_NOTIFICATION_MESSAGE),
            caption_notification->message());

  auto* screen_share_notification =
      test_message_center_.FindVisibleNotificationById(
          handler_.kScreenShareNotificationId);
  ASSERT_TRUE(screen_share_notification);
  EXPECT_EQ(u"Class Tools is sharing your screen to receiver1",
            screen_share_notification->message());

  // Ending screen share must not remove the caption notification.
  handler_.HandleScreenShareEndedNotification(&test_message_center_);
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId));
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));

  // Disabling captions must not remove the screen share notification.
  handler_.HandleScreenShareStartedNotification(&test_message_center_,
                                                "receiver1");
  handler_.HandleCaptionNotification(&test_message_center_,
                                     /*is_local_caption_enabled=*/false,
                                     /*is_session_caption_enabled=*/false);
  EXPECT_FALSE(test_message_center_.FindVisibleNotificationById(
      handler_.kCaptionNotificationId));
  EXPECT_TRUE(test_message_center_.FindVisibleNotificationById(
      handler_.kScreenShareNotificationId));
}
}  // namespace
}  // namespace ash::boca
