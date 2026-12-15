// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_container.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobar_manager.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "url/gurl.h"

namespace infobars {
namespace {

class TestDelegate : public InfoBarDelegate {
 public:
  TestDelegate() = default;
  ~TestDelegate() override = default;
  InfoBarIdentifier GetIdentifier() const override { return TEST_INFOBAR; }
};

class TestInfoBar : public InfoBar {
 public:
  explicit TestInfoBar(std::unique_ptr<InfoBarDelegate> delegate)
      : InfoBar(std::move(delegate)) {}
  ~TestInfoBar() override = default;
};

class TestInfoBarContainer : public InfoBarContainer {
 public:
  class MockDelegate : public InfoBarContainer::Delegate {
   public:
    void InfoBarContainerStateChanged(bool) override {}
  };

  explicit TestInfoBarContainer(Delegate* delegate)
      : InfoBarContainer(delegate) {}
  ~TestInfoBarContainer() override = default;

  size_t add_calls() const { return add_calls_; }
  size_t remove_calls() const { return remove_calls_; }
  size_t shown_calls() const { return shown_calls_; }

  void set_events(std::vector<std::string>* events) { events_ = events; }

 protected:
  void PlatformSpecificAddInfoBar(InfoBar* infobar, size_t) override {
    ++add_calls_;
  }

  void PlatformSpecificRemoveInfoBar(InfoBar* infobar) override {
    ++remove_calls_;
  }

  void PlatformSpecificInfoBarShown(InfoBar* infobar) override {
    ++shown_calls_;
    if (events_) {
      events_->push_back("shown");
    }
  }

 private:
  size_t add_calls_ = 0;
  size_t remove_calls_ = 0;
  size_t shown_calls_ = 0;
  raw_ptr<std::vector<std::string>> events_ = nullptr;
};

class TestInfoBarManager : public InfoBarManager {
 public:
  TestInfoBarManager() { set_animations_enabled(false); }
  ~TestInfoBarManager() override = default;
  int GetActiveEntryID() override { return 0; }
  void OpenURL(const GURL&,
               ui::mojom::WindowOpenDisposition,
               const std::string&) override {}

  using InfoBarManager::AddInfoBar;
  using InfoBarManager::RemoveInfoBar;
  using InfoBarManager::set_animations_enabled;
};

TEST(InfoBarContainerTest, AddsInfoBarsSequentially) {
  TestInfoBarContainer::MockDelegate delegate;
  TestInfoBarContainer container(&delegate);
  TestInfoBarManager manager;
  container.ChangeInfoBarManager(&manager);

  // Add multiple infobars.
  auto* infobar1 = manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>()));
  auto* infobar2 = manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>()));
  auto* infobar3 = manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>()));

  // In the base container, all three should have been added directly to the
  // view without any queuing.
  EXPECT_EQ(3u, container.add_calls());

  // Clean up.
  manager.RemoveInfoBar(infobar1);
  manager.RemoveInfoBar(infobar2);
  manager.RemoveInfoBar(infobar3);
  EXPECT_EQ(3u, container.remove_calls());
}

// Removes the most recently added infobar from `manager` the next time the
// container reports a state change, like a layout that ends up closing the
// tab's infobars while the new one is being shown.
class RemovingDelegate : public InfoBarContainer::Delegate {
 public:
  explicit RemovingDelegate(TestInfoBarManager& manager) : manager_(manager) {}

  void set_remove_on_next_change(bool remove) {
    remove_on_next_change_ = remove;
  }

  void InfoBarContainerStateChanged(bool) override {
    if (!std::exchange(remove_on_next_change_, false) ||
        manager_->infobars().empty()) {
      return;
    }
    manager_->RemoveInfoBar(manager_->infobars().back());
  }

 private:
  raw_ref<TestInfoBarManager> manager_;
  bool remove_on_next_change_ = false;
};

// Ensure an infobar removed while it is being shown isn't used afterwards
// (crbug.com/591244120).
TEST(InfoBarContainerTest, RemovedWhileShowing) {
  TestInfoBarManager manager;
  RemovingDelegate delegate(manager);
  TestInfoBarContainer container(&delegate);
  container.ChangeInfoBarManager(&manager);

  delegate.set_remove_on_next_change(true);
  EXPECT_FALSE(manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>())));

  EXPECT_TRUE(manager.infobars().empty());
  EXPECT_EQ(0u, container.shown_calls());
}

// Same as above, but with infobar animations on and rich animations off, so the
// infobar is shown through a zero-duration slide animation.
TEST(InfoBarContainerTest, RemovedWhileShowingWithZeroDurationAnimation) {
  auto render_mode = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  TestInfoBarManager manager;
  manager.set_animations_enabled(true);
  RemovingDelegate delegate(manager);
  TestInfoBarContainer container(&delegate);
  container.ChangeInfoBarManager(&manager);

  delegate.set_remove_on_next_change(true);
  EXPECT_FALSE(manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>())));

  EXPECT_TRUE(manager.infobars().empty());
  EXPECT_EQ(0u, container.shown_calls());
}

// Verify PlatformSpecificInfoBarShown() runs after
// InfoBarContainerStateChanged() so layout updates container visibility before
// focus restoration runs.
TEST(InfoBarContainerTest, PlatformSpecificInfoBarShownRunsAfterStateChanged) {
  class RecordingDelegate : public InfoBarContainer::Delegate {
   public:
    // `events` must be non-null and outlive this delegate.
    explicit RecordingDelegate(std::vector<std::string>* events)
        : events_(CHECK_DEREF(events)) {}
    void InfoBarContainerStateChanged(bool /*is_animating*/) override {
      events_->push_back("state_changed");
    }

   private:
    const raw_ref<std::vector<std::string>> events_;
  };

  std::vector<std::string> events;
  RecordingDelegate delegate(&events);
  TestInfoBarContainer container(&delegate);
  container.set_events(&events);
  TestInfoBarManager manager;
  container.ChangeInfoBarManager(&manager);

  ASSERT_TRUE(manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>())));

  EXPECT_EQ(events, (std::vector<std::string>{"state_changed", "shown"}));
}

// Same as above, but for an animation ending after the infobar was shown.
TEST(InfoBarContainerTest, RemovedWhenAnimationEnds) {
  TestInfoBarManager manager;
  RemovingDelegate delegate(manager);
  TestInfoBarContainer container(&delegate);
  container.ChangeInfoBarManager(&manager);
  InfoBar* infobar = manager.AddInfoBar(
      std::make_unique<TestInfoBar>(std::make_unique<TestDelegate>()));

  delegate.set_remove_on_next_change(true);
  static_cast<gfx::AnimationDelegate*>(infobar)->AnimationEnded(nullptr);

  EXPECT_TRUE(manager.infobars().empty());
}

}  // namespace
}  // namespace infobars
