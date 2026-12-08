// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/notifications/notification_platform_bridge.h"

#include <memory>
#include <string>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "build/build_config.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <cstdint>
#include <optional>
#include <utility>

#include "base/android/jni_android.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/notifications/notification_display_service_impl.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/notifications/notification_platform_bridge_android.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "ui/base/models/image_model.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#include "url/gurl.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

#if BUILDFLAG(IS_ANDROID)
class TestDeviceConnectionHandler : public NotificationHandler {
 public:
  TestDeviceConnectionHandler() = default;
  ~TestDeviceConnectionHandler() override = default;

  void OnClick(Profile* profile,
               const GURL& origin,
               const std::string& notification_id,
               const std::optional<int>& action_index,
               const std::optional<std::u16string>& reply,
               base::OnceClosure completed_closure) override {
    ++click_count_;
    last_notification_id_ = notification_id;
    last_action_index_ = action_index;
    std::move(completed_closure).Run();
  }

  void OnClose(Profile* profile,
               const GURL& origin,
               const std::string& notification_id,
               bool by_user,
               base::OnceClosure completed_closure) override {
    ++close_count_;
    last_by_user_ = by_user;
    std::move(completed_closure).Run();
  }

  int click_count() const { return click_count_; }
  const std::string& last_notification_id() const {
    return last_notification_id_;
  }
  const std::optional<int>& last_action_index() const {
    return last_action_index_;
  }
  int close_count() const { return close_count_; }
  bool last_by_user() const { return last_by_user_; }

 private:
  int click_count_ = 0;
  std::string last_notification_id_;
  std::optional<int> last_action_index_;
  int close_count_ = 0;
  bool last_by_user_ = false;
};

message_center::Notification CreateTestDeviceConnectionNotification(
    const std::string& notification_id) {
  message_center::RichNotificationData rich_data;
  rich_data.buttons.emplace_back(u"HID settings");
  return message_center::Notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, notification_id,
      u"Extension is using a HID device", u"Test Extension", ui::ImageModel(),
      /*display_source=*/std::u16string(), /*origin_url=*/GURL(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 notification_id),
      rich_data, /*delegate=*/nullptr);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

class NotificationPlatformBridgeTest
    : public testing::TestWithParam<base::FilePath> {};

TEST_P(NotificationPlatformBridgeTest, ProfileIdConversion) {
  content::BrowserTaskEnvironment task_environment;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath profile_basename = GetParam();

  // Create a profile.
  TestingProfile::Builder profile_builder;
  profile_builder.SetPath(temp_dir.GetPath().Append(profile_basename));
  std::unique_ptr<Profile> profile = profile_builder.Build();
  ASSERT_EQ(profile_basename, profile->GetBaseName());

  // Convert to profile ID and back.
  std::string profile_id =
      NotificationPlatformBridge::GetProfileId(profile.get());
  EXPECT_EQ(
      profile_basename,
      NotificationPlatformBridge::GetProfileBaseNameFromProfileId(profile_id));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NotificationPlatformBridgeTest,
    testing::Values(
        // Default profile directories.
        base::FilePath(FILE_PATH_LITERAL("Default")),
        base::FilePath(FILE_PATH_LITERAL("Profile 7")),
        // Custom directory.
        base::FilePath(FILE_PATH_LITERAL("CustomDir")),
        // Non-ASCII string.
        base::FilePath(FILE_PATH_LITERAL("\u0645\u0635\u0631"))));

#if BUILDFLAG(IS_ANDROID)
class NotificationPlatformBridgeAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    profile_ = profile_manager_->CreateTestingProfile("Default");

    auto handler = std::make_unique<TestDeviceConnectionHandler>();
    handler_ = handler.get();
    auto* display_service =
        NotificationDisplayServiceImpl::GetForProfile(profile_);
    if (display_service->GetNotificationHandler(
            NotificationHandler::Type::DEVICE_CONNECTION)) {
      display_service->OverrideNotificationHandlerForTesting(
          NotificationHandler::Type::DEVICE_CONNECTION, std::move(handler));
    } else {
      display_service->AddNotificationHandler(
          NotificationHandler::Type::DEVICE_CONNECTION, std::move(handler));
    }
  }

  void TearDown() override {
    handler_ = nullptr;
    profile_ = nullptr;
    profile_manager_.reset();
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<TestDeviceConnectionHandler> handler_ = nullptr;
  NotificationPlatformBridgeAndroid bridge_;
};

TEST_F(NotificationPlatformBridgeAndroidTest,
       DeviceConnectionDisplayClickAndClose) {
  const std::string kNotificationId = "chrome://device_indicator/hid/Default";
  message_center::Notification notification =
      CreateTestDeviceConnectionNotification(kNotificationId);

  bridge_.Display(NotificationHandler::Type::DEVICE_CONNECTION, profile_,
                  notification, /*metadata=*/nullptr);

  const std::string profile_id =
      NotificationPlatformBridge::GetProfileId(profile_);
  const int32_t java_device_connection_type =
      static_cast<int32_t>(NotificationHandler::Type::DEVICE_CONNECTION);

  // Clicking the settings action button routes through ProfileManager and
  // NotificationDisplayServiceImpl to the registered DEVICE_CONNECTION handler.
  bridge_.OnNotificationClicked(kNotificationId, java_device_connection_type,
                                /*origin=*/"", /*scope_url=*/"", profile_id,
                                /*incognito=*/false, /*webapk_package=*/"",
                                /*action_index=*/0, /*reply=*/std::nullopt);
  EXPECT_EQ(handler_->click_count(), 1);
  EXPECT_EQ(handler_->last_notification_id(), kNotificationId);
  EXPECT_EQ(handler_->last_action_index(), 0);

  // User dismissal routes OnClose to the handler.
  bridge_.OnNotificationClosed(base::android::AttachCurrentThread(),
                               kNotificationId, java_device_connection_type,
                               /*origin=*/"", profile_id,
                               /*incognito=*/false, /*by_user=*/true);
  EXPECT_EQ(handler_->close_count(), 1);
  EXPECT_TRUE(handler_->last_by_user());

  // Re-displaying and closing programmatically succeeds cleanly.
  bridge_.Display(NotificationHandler::Type::DEVICE_CONNECTION, profile_,
                  notification, /*metadata=*/nullptr);
  bridge_.Close(profile_, kNotificationId);
  EXPECT_EQ(handler_->close_count(), 1);
}
#endif  // BUILDFLAG(IS_ANDROID)
