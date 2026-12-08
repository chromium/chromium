// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/badging/badge_manager_delegate_linux.h"

#include <stdint.h>

#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "chrome/browser/badging/badge_manager.h"
#include "chrome/browser/badging/badge_manager_factory.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/test/base/testing_profile.h"
#include "components/dbus/utils/read_value.h"
#include "components/dbus/utils/variant.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/browser_task_environment.h"
#include "dbus/bus.h"
#include "dbus/message.h"
#include "dbus/mock_bus.h"
#include "dbus/mock_exported_object.h"
#include "dbus/object_path.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace badging {

namespace {

using testing::_;
using testing::Return;

constexpr char kAppId[] = "abcdefghijklmnop";

struct RecordedUpdateSignal {
  std::string interface;
  std::string member;
  std::string app_uri;
  int64_t count = -1;
  bool count_visible = false;
  bool urgent = false;
};

RecordedUpdateSignal ParseUpdateSignal(dbus::Signal* signal) {
  RecordedUpdateSignal recorded;
  recorded.interface = signal->GetInterface();
  recorded.member = signal->GetMember();

  dbus::MessageReader reader(signal);
  auto app_uri = dbus_utils::ReadValue<std::string>(reader);
  EXPECT_TRUE(app_uri.has_value());
  if (app_uri) {
    recorded.app_uri = std::move(*app_uri);
  }

  auto properties =
      dbus_utils::ReadValue<std::map<std::string, dbus_utils::Variant>>(reader);
  EXPECT_TRUE(properties.has_value());
  EXPECT_FALSE(reader.HasMoreData());
  if (properties) {
    EXPECT_EQ(3u, properties->size());
    auto count_it = properties->find("count");
    EXPECT_NE(count_it, properties->end());
    if (count_it != properties->end()) {
      auto count = std::move(count_it->second).Take<int64_t>();
      EXPECT_TRUE(count.has_value());
      if (count) {
        recorded.count = *count;
      }
    }

    auto visible_it = properties->find("count-visible");
    EXPECT_NE(visible_it, properties->end());
    if (visible_it != properties->end()) {
      auto visible = std::move(visible_it->second).Take<bool>();
      EXPECT_TRUE(visible.has_value());
      if (visible) {
        recorded.count_visible = *visible;
      }
    }

    auto urgent_it = properties->find("urgent");
    EXPECT_NE(urgent_it, properties->end());
    if (urgent_it != properties->end()) {
      auto urgent = std::move(urgent_it->second).Take<bool>();
      EXPECT_TRUE(urgent.has_value());
      if (urgent) {
        recorded.urgent = *urgent;
      }
    }
  }

  return recorded;
}

class BadgeManagerDelegateLinuxTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    bus_ = base::MakeRefCounted<dbus::MockBus>(dbus::Bus::Options());

    EXPECT_CALL(*bus_, AssertOnOriginThread()).WillRepeatedly([] {});
    EXPECT_CALL(*bus_, GetDBusTaskRunner())
        .WillRepeatedly(
            Return(base::SingleThreadTaskRunner::GetCurrentDefault().get()));
    EXPECT_CALL(*bus_, GetExportedObject(_))
        .WillRepeatedly([this](const dbus::ObjectPath& path) {
          exported_object_ =
              base::MakeRefCounted<dbus::MockExportedObject>(bus_.get(), path);
          EXPECT_CALL(*exported_object_, SendSignal(_))
              .WillRepeatedly([this](dbus::Signal* signal) {
                signals_.push_back(ParseUpdateSignal(signal));
                if (on_signal_sent_) {
                  std::move(on_signal_sent_).Run();
                }
              });
          return exported_object_.get();
        });

    badge_manager_ = BadgeManagerFactory::GetForProfile(profile_.get());
    badge_manager_->SetDelegate(std::make_unique<BadgeManagerDelegateLinux>(
        profile_.get(), badge_manager_, bus_));
  }

  void TearDown() override {
    badge_manager_->SetDelegate(nullptr);
    badge_manager_ = nullptr;
    profile_.reset();
  }

  std::string ExpectedAppUri(const std::string& app_id) const {
    return "application://" +
           shell_integration_linux::GetXdgAppIdForWebApp(app_id,
                                                         profile_->GetPath()) +
           ".desktop";
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  scoped_refptr<dbus::MockBus> bus_;
  scoped_refptr<dbus::MockExportedObject> exported_object_;
  raw_ptr<BadgeManager> badge_manager_ = nullptr;
  ukm::TestUkmRecorder ukm_recorder_;
  std::vector<RecordedUpdateSignal> signals_;
  base::OnceClosure on_signal_sent_;
};

TEST_F(BadgeManagerDelegateLinuxTest, SetNumericFlagAndClearBadge) {
  EXPECT_CALL(*bus_, Connect()).WillOnce(Return(true));
  EXPECT_CALL(*bus_, SetUpAsyncOperations()).WillOnce(Return(true));

  base::RunLoop run_loop;
  on_signal_sent_ = run_loop.QuitClosure();
  badge_manager_->SetBadgeForTesting(kAppId, 5, &ukm_recorder_);
  run_loop.Run();

  ASSERT_EQ(1u, signals_.size());
  EXPECT_EQ("com.canonical.Unity.LauncherEntry", signals_[0].interface);
  EXPECT_EQ("Update", signals_[0].member);
  EXPECT_EQ(ExpectedAppUri(kAppId), signals_[0].app_uri);
  EXPECT_EQ(5, signals_[0].count);
  EXPECT_TRUE(signals_[0].count_visible);
  EXPECT_FALSE(signals_[0].urgent);

  // Flag badge uses urgent=true with count hidden.
  badge_manager_->SetBadgeForTesting(kAppId, std::nullopt, &ukm_recorder_);
  ASSERT_EQ(2u, signals_.size());
  EXPECT_EQ(0, signals_[1].count);
  EXPECT_FALSE(signals_[1].count_visible);
  EXPECT_TRUE(signals_[1].urgent);

  // Large numeric badge clamps to INT32_MAX while keeping int64 wire type.
  badge_manager_->SetBadgeForTesting(
      kAppId, std::numeric_limits<uint64_t>::max(), &ukm_recorder_);
  ASSERT_EQ(3u, signals_.size());
  EXPECT_EQ(std::numeric_limits<int32_t>::max(), signals_[2].count);
  EXPECT_TRUE(signals_[2].count_visible);
  EXPECT_FALSE(signals_[2].urgent);

  // Clearing badge resets count, visibility, and urgent state.
  badge_manager_->ClearBadgeForTesting(kAppId, &ukm_recorder_);
  ASSERT_EQ(4u, signals_.size());
  EXPECT_EQ(0, signals_[3].count);
  EXPECT_FALSE(signals_[3].count_visible);
  EXPECT_FALSE(signals_[3].urgent);

  // Unchanged states are not re-sent.
  badge_manager_->ClearBadgeForTesting(kAppId, &ukm_recorder_);
  badge_manager_->SetBadgeForTesting(kAppId, 9, &ukm_recorder_);
  badge_manager_->SetBadgeForTesting(kAppId, 9, &ukm_recorder_);
  EXPECT_EQ(5u, signals_.size());
}

TEST_F(BadgeManagerDelegateLinuxTest,
       CoalescesUpdatesWhileConnectingAndClearsOnDestroy) {
  EXPECT_CALL(*bus_, Connect()).WillOnce(Return(true));
  EXPECT_CALL(*bus_, SetUpAsyncOperations()).WillOnce(Return(true));

  base::RunLoop run_loop;
  on_signal_sent_ = run_loop.QuitClosure();
  badge_manager_->SetBadgeForTesting(kAppId, 1, &ukm_recorder_);
  badge_manager_->SetBadgeForTesting(kAppId, 4, &ukm_recorder_);
  EXPECT_TRUE(signals_.empty());

  run_loop.Run();
  ASSERT_EQ(1u, signals_.size());
  EXPECT_EQ(4, signals_[0].count);
  EXPECT_TRUE(signals_[0].count_visible);
  EXPECT_FALSE(signals_[0].urgent);

  // Destroying the delegate clears active badges.
  badge_manager_->SetDelegate(nullptr);
  ASSERT_EQ(2u, signals_.size());
  EXPECT_EQ(ExpectedAppUri(kAppId), signals_[1].app_uri);
  EXPECT_EQ(0, signals_[1].count);
  EXPECT_FALSE(signals_[1].count_visible);
  EXPECT_FALSE(signals_[1].urgent);
}

TEST_F(BadgeManagerDelegateLinuxTest, BusConnectFailureIsNoOp) {
  EXPECT_CALL(*bus_, Connect()).WillOnce(Return(false));

  badge_manager_->SetBadgeForTesting(kAppId, 3, &ukm_recorder_);
  task_environment_.RunUntilIdle();

  // Subsequent updates do not retry or send signals.
  badge_manager_->SetBadgeForTesting(kAppId, 7, &ukm_recorder_);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(signals_.empty());
}

TEST_F(BadgeManagerDelegateLinuxTest, InactiveBadgeDoesNotConnect) {
  EXPECT_CALL(*bus_, GetExportedObject(_)).Times(0);
  EXPECT_CALL(*bus_, Connect()).Times(0);

  badge_manager_->SetBadgeForTesting(kAppId, 0, &ukm_recorder_);
  badge_manager_->ClearBadgeForTesting(kAppId, &ukm_recorder_);
  // App IDs without a desktop ID are skipped too.
  badge_manager_->SetBadgeForTesting("", 1, &ukm_recorder_);
  badge_manager_->SetBadgeForTesting(web_app::kCrxAppPrefix, 1, &ukm_recorder_);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(signals_.empty());
}

TEST_F(BadgeManagerDelegateLinuxTest, DestroyWhileConnecting) {
  EXPECT_CALL(*bus_, Connect()).WillRepeatedly(Return(true));
  EXPECT_CALL(*bus_, SetUpAsyncOperations()).WillRepeatedly(Return(true));

  badge_manager_->SetBadgeForTesting(kAppId, 2, &ukm_recorder_);
  badge_manager_->SetDelegate(nullptr);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(signals_.empty());
}

TEST_F(BadgeManagerDelegateLinuxTest, ClearsOnlyRemainingActiveAppOnDestroy) {
  constexpr char kOtherAppId[] = "ponmlkjihgfedcba";
  EXPECT_CALL(*bus_, Connect()).WillOnce(Return(true));
  EXPECT_CALL(*bus_, SetUpAsyncOperations()).WillOnce(Return(true));

  badge_manager_->SetBadgeForTesting(kAppId, 1, &ukm_recorder_);
  badge_manager_->SetBadgeForTesting(kOtherAppId, 2, &ukm_recorder_);
  ASSERT_TRUE(base::test::RunUntil([&] { return signals_.size() == 2u; }));

  badge_manager_->ClearBadgeForTesting(kAppId, &ukm_recorder_);
  ASSERT_EQ(3u, signals_.size());
  EXPECT_EQ(ExpectedAppUri(kAppId), signals_[2].app_uri);

  badge_manager_->SetDelegate(nullptr);
  ASSERT_EQ(4u, signals_.size());
  EXPECT_EQ(ExpectedAppUri(kOtherAppId), signals_[3].app_uri);
  EXPECT_FALSE(signals_[3].count_visible);
  EXPECT_FALSE(signals_[3].urgent);
}

}  // namespace

}  // namespace badging
