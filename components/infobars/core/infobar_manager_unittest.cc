// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_manager.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace infobars {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

class TestDelegate : public InfoBarDelegate {
 public:
  TestDelegate(int tag, bool should_expire)
      : tag_(tag), should_expire_(should_expire) {}

  ~TestDelegate() override = default;

  int tag() const { return tag_; }

  InfoBarIdentifier GetIdentifier() const override { return TEST_INFOBAR; }

  bool ShouldExpire(const NavigationDetails&) const override {
    return should_expire_;
  }

 private:
  int tag_;
  bool should_expire_;
};

class TestInfoBarManager : public InfoBarManager {
 public:
  TestInfoBarManager() { set_animations_enabled(false); }

  ~TestInfoBarManager() override = default;

  int GetActiveEntryID() override { return 0; }

  void OpenURL(const GURL&,
               ui::mojom::WindowOpenDisposition,
               const std::string&) override {}
};

class RemovalObserver : public InfoBarManager::Observer {
 public:
  explicit RemovalObserver(
      InfoBarManager* manager,
      base::RepeatingCallback<void(int)> on_removed = base::NullCallback())
      : on_removed_(std::move(on_removed)) {
    observation_.Observe(manager);
  }

  ~RemovalObserver() override = default;

  const std::vector<int>& removed_tags() const { return removed_tags_; }

  void OnInfoBarRemoved(InfoBar* infobar, bool animate) override {
    const int tag = static_cast<TestDelegate*>(infobar->delegate())->tag();
    removed_tags_.push_back(tag);

    if (on_removed_) {
      on_removed_.Run(tag);
    }
  }

 private:
  base::RepeatingCallback<void(int)> on_removed_;
  std::vector<int> removed_tags_;
  base::ScopedObservation<InfoBarManager, InfoBarManager::Observer>
      observation_{this};
};

InfoBar* AddBar(TestInfoBarManager& manager, int tag, bool should_expire) {
  return manager.AddInfoBar(std::make_unique<InfoBar>(
      std::make_unique<TestDelegate>(tag, should_expire)));
}

TEST(InfoBarManagerTest, OnNavigationExpiresInReverseOrderAndKeepsOthers) {
  TestInfoBarManager manager;
  RemovalObserver observer(&manager);
  InfoBar* kept = AddBar(manager, /*tag=*/1, /*should_expire=*/false);
  AddBar(manager, /*tag=*/2, /*should_expire=*/true);
  AddBar(manager, /*tag=*/3, /*should_expire=*/true);

  manager.OnNavigation({});

  EXPECT_THAT(observer.removed_tags(), ElementsAre(3, 2));
  EXPECT_THAT(manager.infobars(), ElementsAre(kept));
}

TEST(InfoBarManagerTest, OnNavigationHandlesObserverRemovingAllInfoBars) {
  TestInfoBarManager manager;
  AddBar(manager, /*tag=*/1, /*should_expire=*/true);
  AddBar(manager, /*tag=*/2, /*should_expire=*/true);
  AddBar(manager, /*tag=*/3, /*should_expire=*/true);

  RemovalObserver observer(&manager, base::BindLambdaForTesting([&](int tag) {
    if (tag == 3) {
      manager.RemoveAllInfoBars(/*animate=*/false);
    }
  }));

  manager.OnNavigation({});

  EXPECT_THAT(observer.removed_tags(), ElementsAre(3, 2, 1));
  EXPECT_THAT(manager.infobars(), IsEmpty());
}

TEST(InfoBarManagerTest, OnNavigationHandlesObserverRemovingAdjacentInfoBar) {
  TestInfoBarManager manager;
  AddBar(manager, /*tag=*/1, /*should_expire=*/true);
  InfoBar* second = AddBar(manager, /*tag=*/2, /*should_expire=*/true);
  AddBar(manager, /*tag=*/3, /*should_expire=*/true);

  RemovalObserver observer(&manager, base::BindLambdaForTesting([&](int tag) {
    if (tag == 3) {
      manager.RemoveInfoBar(second);
    }
  }));

  manager.OnNavigation({});

  EXPECT_THAT(observer.removed_tags(), ElementsAre(3, 2, 1));
  EXPECT_THAT(manager.infobars(), IsEmpty());
}

TEST(InfoBarManagerTest, OnNavigationDoesNotExpireInfoBarAddedByObserver) {
  TestInfoBarManager manager;
  AddBar(manager, /*tag=*/1, /*should_expire=*/true);
  AddBar(manager, /*tag=*/2, /*should_expire=*/true);

  InfoBar* added = nullptr;
  RemovalObserver observer(&manager, base::BindLambdaForTesting([&](int tag) {
    if (tag == 2) {
      added = AddBar(manager, /*tag=*/3, /*should_expire=*/true);
    }
  }));

  manager.OnNavigation({});

  ASSERT_NE(nullptr, added);
  EXPECT_THAT(observer.removed_tags(), ElementsAre(2, 1));
  EXPECT_THAT(manager.infobars(), ElementsAre(added));
}

}  // namespace
}  // namespace infobars
