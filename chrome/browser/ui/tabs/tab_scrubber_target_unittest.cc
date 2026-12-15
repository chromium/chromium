// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_scrubber_target.h"

#include <optional>
#include <utility>
#include <vector>

#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

namespace {

class FakeTabScrubberTarget : public TabScrubberTarget {
 public:
  explicit FakeTabScrubberTarget(BrowserWindowInterface& browser)
      : TabScrubberTarget(browser) {}
  ~FakeTabScrubberTarget() override = default;

  bool CanScrub() const override { return can_scrub_; }
  bool IsAnimating() const override { return is_animating_; }
  int GetTabCount() const override { return static_cast<int>(bounds_.size()); }
  gfx::Rect GetTabBoundsInStrip(int index) const override {
    if (index < 0 || index >= GetTabCount()) {
      return gfx::Rect();
    }
    return bounds_[index];
  }
  gfx::Insets GetTabContentsInsets(int index) const override {
    return gfx::Insets::VH(0, 12);
  }
  int GetTabOverlap(int index) const override { return 18; }
  std::optional<int> GetTabIndexAtPoint(
      const gfx::Point& point) const override {
    for (int i = 0; i < GetTabCount(); ++i) {
      if (bounds_[i].Contains(point)) {
        return i;
      }
    }
    return std::nullopt;
  }
  void ShowTabHover(int index) override { hovered_index_ = index; }
  void HideTabHover(int index) override {
    if (hovered_index_ == index) {
      hovered_index_.reset();
    }
  }
  void ScrollTabToVisible(int index) override { scrolled_index_ = index; }

  void set_bounds(std::vector<gfx::Rect> bounds) {
    bounds_ = std::move(bounds);
  }
  std::optional<int> hovered_index() const { return hovered_index_; }
  std::optional<int> scrolled_index() const { return scrolled_index_; }

 private:
  bool can_scrub_ = true;
  bool is_animating_ = false;
  std::vector<gfx::Rect> bounds_;
  std::optional<int> hovered_index_;
  std::optional<int> scrolled_index_;
};

TEST(TabScrubberTargetTest, RegistersAndUnregistersOnBrowserWindowInterface) {
  EXPECT_EQ(nullptr, TabScrubberTarget::From(nullptr));

  ui::UnownedUserDataHost host;
  testing::NiceMock<MockBrowserWindowInterface> browser;
  ON_CALL(browser, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(host));

  EXPECT_EQ(nullptr, TabScrubberTarget::From(&browser));

  {
    FakeTabScrubberTarget target(browser);
    target.set_bounds({gfx::Rect(0, 0, 100, 34), gfx::Rect(82, 0, 100, 34)});

    TabScrubberTarget* resolved = TabScrubberTarget::From(&browser);
    ASSERT_EQ(&target, resolved);
    EXPECT_TRUE(resolved->CanScrub());
    EXPECT_FALSE(resolved->IsAnimating());
    EXPECT_EQ(2, resolved->GetTabCount());
    EXPECT_EQ(gfx::Rect(82, 0, 100, 34), resolved->GetTabBoundsInStrip(1));
    EXPECT_EQ(1, resolved->GetTabIndexAtPoint(gfx::Point(120, 17)));
    EXPECT_EQ(std::nullopt, resolved->GetTabIndexAtPoint(gfx::Point(500, 17)));

    resolved->ShowTabHover(1);
    EXPECT_EQ(1, target.hovered_index());
    resolved->ScrollTabToVisible(1);
    EXPECT_EQ(1, target.scrolled_index());
    resolved->HideTabHover(1);
    EXPECT_EQ(std::nullopt, target.hovered_index());
  }

  EXPECT_EQ(nullptr, TabScrubberTarget::From(&browser));
}

}  // namespace
