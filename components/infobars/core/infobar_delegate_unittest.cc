// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_delegate.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/animation/slide_animation.h"
#include "url/gurl.h"

namespace infobars {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pair;

class TestLinkDelegate : public InfoBarDelegate {
 public:
  explicit TestLinkDelegate(GURL link_url) : link_url_(std::move(link_url)) {}

  ~TestLinkDelegate() override = default;

  InfoBarIdentifier GetIdentifier() const override { return TEST_INFOBAR; }

  GURL GetLinkURL() const override { return link_url_; }

 private:
  GURL link_url_;
};

class TestInfoBarManager : public InfoBarManager {
 public:
  TestInfoBarManager() { set_animations_enabled(false); }

  ~TestInfoBarManager() override = default;

  const std::vector<std::pair<GURL, ui::mojom::WindowOpenDisposition>>&
  opened_urls() const {
    return opened_urls_;
  }

  int GetActiveEntryID() override { return 0; }

  void OpenURL(const GURL& url,
               ui::mojom::WindowOpenDisposition disposition,
               const std::string& text_fragment) override {
    opened_urls_.emplace_back(url, disposition);
  }

 private:
  std::vector<std::pair<GURL, ui::mojom::WindowOpenDisposition>> opened_urls_;
};

TEST(InfoBarDelegateTest, LinkClickedOpensUrlWhenOwned) {
  TestInfoBarManager manager;
  const GURL url("https://example.com/");
  InfoBar* infobar = manager.AddInfoBar(
      std::make_unique<InfoBar>(std::make_unique<TestLinkDelegate>(url)));

  EXPECT_FALSE(infobar->delegate()->LinkClicked(
      ui::mojom::WindowOpenDisposition::kNewForegroundTab));

  EXPECT_THAT(manager.opened_urls(),
              ElementsAre(Pair(
                  url, ui::mojom::WindowOpenDisposition::kNewForegroundTab)));
}

TEST(InfoBarDelegateTest, LinkClickedIsNoOpWithoutInfoBar) {
  TestLinkDelegate delegate(GURL("https://example.com/"));

  EXPECT_FALSE(
      delegate.LinkClicked(ui::mojom::WindowOpenDisposition::kCurrentTab));
}

TEST(InfoBarDelegateTest, LinkClickedIsNoOpWhileClosingWithoutOwner) {
  TestInfoBarManager manager;
  InfoBar* infobar = manager.AddInfoBar(std::make_unique<InfoBar>(
      std::make_unique<TestLinkDelegate>(GURL("https://example.com/"))));

  // Keep the animation non-zero so `RemoveInfoBar` detaches `owner` without
  // deleting the infobar yet, matching a click during close animation.
  infobar->animation_for_testing()->Reset(0.5);
  manager.RemoveInfoBar(infobar);
  ASSERT_EQ(nullptr, infobar->owner());

  EXPECT_FALSE(infobar->delegate()->LinkClicked(
      ui::mojom::WindowOpenDisposition::kCurrentTab));
  EXPECT_THAT(manager.opened_urls(), IsEmpty());

  // Finish the close animation so the detached infobar deletes itself cleanly.
  infobar->animation_for_testing()->Reset(0.0);
  infobar->CloseSoon();
}

}  // namespace
}  // namespace infobars
