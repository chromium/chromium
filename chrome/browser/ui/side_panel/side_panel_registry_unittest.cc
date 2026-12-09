// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/side_panel_registry.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_waiter.h"
#include "chrome/browser/ui/side_panel/side_panel_ui_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/views/view.h"

namespace {

std::unique_ptr<SidePanelEntry> CreateEntry(const SidePanelEntryKey& key) {
  return std::make_unique<SidePanelEntry>(
      key, base::BindRepeating([](SidePanelEntryScope&) {
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback());
}

class CallbackOnDestroyView : public views::View {
 public:
  explicit CallbackOnDestroyView(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}
  ~CallbackOnDestroyView() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }

 private:
  base::OnceClosure on_destroy_;
};

class SidePanelRegistryTest : public testing::Test {
 public:
  void SetUp() override {
    ON_CALL(browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(host_));
    side_panel_ui_ =
        std::make_unique<testing::NiceMock<MockSidePanelUI>>(host_);
    registry_ = std::make_unique<SidePanelRegistry>(&browser_);
  }

 protected:
  ui::UnownedUserDataHost host_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  std::unique_ptr<testing::NiceMock<MockSidePanelUI>> side_panel_ui_;
  std::unique_ptr<SidePanelRegistry> registry_;
};

TEST_F(SidePanelRegistryTest, NestedDeregisterPreservesOuterKeyGuard) {
  const SidePanelEntryKey key_a(SidePanelEntryId::kBookmarks);
  const SidePanelEntryKey key_b(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(registry_->Register(CreateEntry(key_a)));
  ASSERT_TRUE(registry_->Register(CreateEntry(key_b)));

  ON_CALL(*side_panel_ui_, IsSidePanelEntryShowing(testing::_, false))
      .WillByDefault(testing::Return(true));

  int close_count = 0;
  bool reentrant_deregister_a = true;
  EXPECT_CALL(*side_panel_ui_, Close(testing::_, testing::_))
      .Times(2)
      .WillRepeatedly([&](SidePanelEntryHideReason, bool) {
        ++close_count;
        if (close_count == 1) {
          EXPECT_TRUE(registry_->Deregister(key_b));
        } else if (close_count == 2) {
          reentrant_deregister_a = registry_->Deregister(key_a);
        }
      });

  EXPECT_TRUE(registry_->Deregister(key_a));
  EXPECT_FALSE(reentrant_deregister_a);
  EXPECT_EQ(registry_->GetEntryForKey(key_a), nullptr);
  EXPECT_EQ(registry_->GetEntryForKey(key_b), nullptr);
}

TEST_F(SidePanelRegistryTest, DeregisterExtractsEntryBeforeDestruction) {
  const SidePanelEntryKey key_a(SidePanelEntryId::kBookmarks);
  const SidePanelEntryKey key_b(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(registry_->Register(CreateEntry(key_a)));
  registry_->SetActiveEntry(registry_->GetEntryForKey(key_a));

  bool saw_entry_removed = false;
  bool reentrant_deregister = true;
  registry_->GetEntryForKey(key_a)->CacheView(
      std::make_unique<CallbackOnDestroyView>(base::BindOnce(
          [](SidePanelRegistry* registry, SidePanelEntryKey k_a,
             SidePanelEntryKey k_b, bool* saw_removed, bool* deregistered) {
            *saw_removed = registry->GetEntryForKey(k_a) == nullptr;
            *deregistered = registry->Deregister(k_a);
            registry->Register(CreateEntry(k_b));
          },
          registry_.get(), key_a, key_b, &saw_entry_removed,
          &reentrant_deregister)));

  EXPECT_TRUE(registry_->Deregister(key_a));
  EXPECT_TRUE(saw_entry_removed);
  EXPECT_FALSE(reentrant_deregister);
  EXPECT_FALSE(registry_->GetActiveEntry().has_value());
  EXPECT_EQ(registry_->GetEntryForKey(key_a), nullptr);
  EXPECT_NE(registry_->GetEntryForKey(key_b), nullptr);
}

TEST_F(SidePanelRegistryTest, ClearCachedEntryViewsAllowsReentrantDeregister) {
  const SidePanelEntryKey key_a(SidePanelEntryId::kBookmarks);
  const SidePanelEntryKey key_b(SidePanelEntryId::kReadingList);
  const SidePanelEntryKey key_c(SidePanelEntryId::kHistoryClusters);
  const SidePanelEntryKey key_d(SidePanelEntryId::kLens);
  const SidePanelEntryKey key_e(SidePanelEntryId::kShoppingInsights);
  ASSERT_TRUE(registry_->Register(CreateEntry(key_a)));
  ASSERT_TRUE(registry_->Register(CreateEntry(key_b)));

  registry_->GetEntryForKey(key_a)->CacheView(
      std::make_unique<CallbackOnDestroyView>(base::BindOnce(
          [](SidePanelRegistry* registry, SidePanelEntryKey k_b,
             SidePanelEntryKey k_c, SidePanelEntryKey k_d,
             SidePanelEntryKey k_e) {
            // Reallocate `entries_` while ClearCachedEntryViews() is running.
            registry->Register(CreateEntry(k_c));
            registry->Register(CreateEntry(k_d));
            registry->Register(CreateEntry(k_e));
            registry->Deregister(k_b);
          },
          registry_.get(), key_b, key_c, key_d, key_e)));
  registry_->GetEntryForKey(key_b)->CacheView(std::make_unique<views::View>());

  registry_->ClearCachedEntryViews();

  EXPECT_EQ(registry_->GetEntryForKey(key_a)->CachedView(), nullptr);
  EXPECT_EQ(registry_->GetEntryForKey(key_b), nullptr);
  EXPECT_NE(registry_->GetEntryForKey(key_e), nullptr);
}

TEST_F(SidePanelRegistryTest, GetContentDuringDeregisterCloseCheckFails) {
  const SidePanelEntryKey key_a(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(registry_->Register(CreateEntry(key_a)));
  ON_CALL(*side_panel_ui_, IsSidePanelEntryShowing(testing::_, false))
      .WillByDefault(testing::Return(true));
  ON_CALL(*side_panel_ui_, Close(testing::_, testing::_))
      .WillByDefault([&](SidePanelEntryHideReason, bool) {
        if (SidePanelEntry* entry = registry_->GetEntryForKey(key_a)) {
          entry->GetContent();
        }
      });

  EXPECT_CHECK_DEATH(registry_->Deregister(key_a));
}

TEST_F(SidePanelRegistryTest, DestroyingEntryDuringGetContentCheckFails) {
  const SidePanelEntryKey key(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(registry_->Register(std::make_unique<SidePanelEntry>(
      key, base::BindLambdaForTesting([&](SidePanelEntryScope&) {
        registry_->Deregister(key);
        return SidePanelNativeView(std::make_unique<views::View>());
      }),
      /*default_content_width_callback=*/base::NullCallback())));

  SidePanelEntryWaiter waiter;
  SidePanelEntry* entry = registry_->GetEntryForKey(key);
  EXPECT_CHECK_DEATH(waiter.WaitForEntry(
      entry, base::BindOnce(
                 [](SidePanelEntry*, std::optional<SidePanelNativeView>) {})));
}

TEST_F(SidePanelRegistryTest, NestedScopedDisallowDeletionGuards) {
  const SidePanelEntryKey key(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(registry_->Register(CreateEntry(key)));
  SidePanelEntry* entry = registry_->GetEntryForKey(key);

  {
    SidePanelEntry::ScopedDisallowDeletion outer_guard(entry);
    {
      SidePanelEntry::ScopedDisallowDeletion inner_guard(entry);
    }
    EXPECT_CHECK_DEATH(registry_->Deregister(key));
  }
  EXPECT_TRUE(registry_->Deregister(key));
}

}  // namespace
