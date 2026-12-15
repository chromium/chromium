// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/chrome_task_favicon_watcher.h"

#include <memory>

#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/favicon/core/favicon_driver_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace task_manager {

namespace {

using NotificationIconType =
    favicon::FaviconDriverObserver::NotificationIconType;

constexpr char kPageUrl[] = "https://a.test/";
constexpr char kIconUrl[] = "https://a.test/favicon.ico";

class ChromeTaskFaviconWatcherTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // A driver without a FaviconService: the tests report favicons directly.
    favicon::ContentFaviconDriver::CreateForWebContents(web_contents(),
                                                        nullptr);
    NavigateAndCommit(GURL(kPageUrl));
    watcher_ = std::make_unique<ChromeTaskFaviconWatcher>(
        *web_contents(), base::BindLambdaForTesting([this] { ++changes_; }));
  }

  void TearDown() override {
    watcher_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void ReportFavicon(NotificationIconType type, const gfx::Image& image) {
    watcher_->OnFaviconUpdated(
        favicon::ContentFaviconDriver::FromWebContents(web_contents()), type,
        GURL(kIconUrl), /*icon_url_changed=*/true, image);
  }

  std::unique_ptr<ChromeTaskFaviconWatcher> watcher_;
  int changes_ = 0;
};

}  // namespace

TEST_F(ChromeTaskFaviconWatcherTest, SmallFaviconNotifies) {
  ReportFavicon(NotificationIconType::NON_TOUCH_16_DIP,
                gfx::test::CreateImage(16));
  EXPECT_EQ(1, changes_);
}

#if BUILDFLAG(IS_ANDROID)
// Android has no 16 DIP favicon, so the watcher keeps the largest one for the
// navigation entry it was reported for.
TEST_F(ChromeTaskFaviconWatcherTest, LargestFaviconFollowsItsEntry) {
  const gfx::Image image = gfx::test::CreateImage(48, SK_ColorRED);
  ReportFavicon(NotificationIconType::NON_TOUCH_LARGEST, image);
  EXPECT_EQ(1, changes_);
  EXPECT_TRUE(gfx::test::AreImagesEqual(
      image, gfx::Image(watcher_->GetFavicon().image)));

  ReportFavicon(NotificationIconType::TOUCH_LARGEST,
                gfx::test::CreateImage(64, SK_ColorBLUE));
  EXPECT_EQ(2, changes_);

  // After a navigation to a new entry the watcher no longer uses the reported
  // image and falls back to TabFavicon, which has no image here because the
  // WebContents has no TabAndroid.
  NavigateAndCommit(GURL("https://b.test/"));
  EXPECT_TRUE(watcher_->GetFavicon().image.isNull());
}
#else
TEST_F(ChromeTaskFaviconWatcherTest, LargestFaviconDoesNotNotify) {
  ReportFavicon(NotificationIconType::NON_TOUCH_LARGEST,
                gfx::test::CreateImage(48));
  ReportFavicon(NotificationIconType::TOUCH_LARGEST,
                gfx::test::CreateImage(64));
  EXPECT_EQ(0, changes_);
}

TEST_F(ChromeTaskFaviconWatcherTest, ReturnsTheDriverFavicon) {
  const gfx::Image image = gfx::test::CreateImage(16, SK_ColorRED);
  content::FaviconStatus& status =
      web_contents()->GetController().GetLastCommittedEntry()->GetFavicon();
  status.image = image;
  status.valid = true;

  const TaskFaviconWatcher::Favicon favicon = watcher_->GetFavicon();
  EXPECT_TRUE(gfx::test::AreImagesEqual(image, gfx::Image(favicon.image)));
  EXPECT_FALSE(favicon.themify);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace task_manager
