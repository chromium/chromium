// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/offline_items_collection/core/android/offline_item_bridge.h"

#include <vector>

#include "base/android/jni_android.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/offline_items_collection/core/native_j_unittests_jni_headers/OfflineItemBridgeUnitTest_jni.h"

using base::android::AttachCurrentThread;
using JOfflineItem =
    org::chromium::components::offline_items_collection::JOfflineItem;

namespace offline_items_collection {
namespace android {
namespace {

// Tests the JNI bridge that creates Java OfflineItem.
class OfflineItemBridgeUnitTest : public ::testing::Test {
 public:
  OfflineItemBridgeUnitTest()
      : j_test_(OfflineItemBridgeUnitTestJni::New(AttachCurrentThread())) {}

  const jni_zero::ScopedJavaGlobalRef<JOfflineItemBridgeUnitTest>& j_test() {
    return j_test_;
  }

 private:
  jni_zero::ScopedJavaGlobalRef<JOfflineItemBridgeUnitTest> j_test_;
};

// Verfies a default offline item can be created in Java.
TEST_F(OfflineItemBridgeUnitTest, CreateOfflineItem) {
  OfflineItem item;
  auto* env = AttachCurrentThread();
  auto j_offline_item =
      OfflineItemBridge::CreateOfflineItem(env, item).As<JOfflineItem>();
  j_test()->testCreateDefaultOfflineItem(env, j_offline_item);
}

OfflineItem MakeItem(int age_days, OfflineItemState state) {
  OfflineItem item;
  item.creation_time = base::Time::Now() - base::Days(age_days);
  item.state = state;
  return item;
}

TEST(OfflineItemBridgeSelectTest, KeepsAllItemsInOrderUnderLimit) {
  std::vector<OfflineItem> items = {
      MakeItem(3, OfflineItemState::COMPLETE),
      MakeItem(1, OfflineItemState::CANCELLED),
  };
  std::vector<const OfflineItem*> kept =
      OfflineItemBridge::SelectItemsForJava(items, 2);
  EXPECT_EQ(kept, (std::vector<const OfflineItem*>{&items[0], &items[1]}));
}

TEST(OfflineItemBridgeSelectTest, KeepsNewestOverLimit) {
  std::vector<OfflineItem> items = {
      MakeItem(3, OfflineItemState::COMPLETE),
      MakeItem(1, OfflineItemState::COMPLETE),
      MakeItem(2, OfflineItemState::COMPLETE),
  };
  std::vector<const OfflineItem*> kept =
      OfflineItemBridge::SelectItemsForJava(items, 2);
  EXPECT_EQ(kept, (std::vector<const OfflineItem*>{&items[1], &items[2]}));
}

TEST(OfflineItemBridgeSelectTest, KeepsActiveBeforeNewer) {
  std::vector<OfflineItem> items = {
      MakeItem(1, OfflineItemState::COMPLETE),
      MakeItem(9, OfflineItemState::IN_PROGRESS),
  };
  std::vector<const OfflineItem*> kept =
      OfflineItemBridge::SelectItemsForJava(items, 1);
  EXPECT_EQ(kept, (std::vector<const OfflineItem*>{&items[1]}));
}

// Newer items Download Home hides must not crowd out older shown ones.
TEST(OfflineItemBridgeSelectTest, HiddenItemsGoLast) {
  std::vector<OfflineItem> items = {
      MakeItem(1, OfflineItemState::CANCELLED),
      MakeItem(2, OfflineItemState::FAILED),
      MakeItem(3, OfflineItemState::COMPLETE),
      MakeItem(4, OfflineItemState::COMPLETE),
      MakeItem(5, OfflineItemState::COMPLETE),
      MakeItem(6, OfflineItemState::INTERRUPTED),
  };
  items[2].is_transient = true;
  items[3].externally_removed = true;
  std::vector<const OfflineItem*> kept =
      OfflineItemBridge::SelectItemsForJava(items, 2);
  EXPECT_EQ(kept, (std::vector<const OfflineItem*>{&items[4], &items[5]}));
}

}  // namespace
}  // namespace android
}  // namespace offline_items_collection

DEFINE_JNI(OfflineItemBridgeUnitTest)
