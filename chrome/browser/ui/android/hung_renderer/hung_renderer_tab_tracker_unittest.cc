// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/hung_renderer/hung_renderer_tab_tracker.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection_platform_delegate.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

SkBitmap MakeTestBitmap() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  return bitmap;
}

class StubTabInterface : public tabs::MockTabInterface {
 public:
  explicit StubTabInterface(content::WebContents* contents) {
    ON_CALL(*this, GetContents()).WillByDefault(Return(contents));
    ON_CALL(*this, GetWeakPtr()).WillByDefault([this]() {
      return weak_factory_.GetWeakPtr();
    });
  }

 private:
  base::WeakPtrFactory<tabs::TabInterface> weak_factory_{this};
};

class ScopedTabListRegistration {
 public:
  explicit ScopedTabListRegistration(std::vector<tabs::TabInterface*> tabs)
      : tab_list_registration_(browser_window_.GetUnownedUserDataHost(),
                               tab_list_) {
    ON_CALL(tab_list_, GetAllTabs()).WillByDefault(Return(std::move(tabs)));
    auto* platform_delegate =
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate();
    platform_delegate->OnBrowserCreated(
        nullptr,
        static_cast<int64_t>(reinterpret_cast<uintptr_t>(&browser_window_)));
    unregister_runner_ = base::ScopedClosureRunner(base::BindOnce(
        [](GlobalBrowserCollectionPlatformDelegate* delegate,
           BrowserWindowInterface* browser) {
          delegate->OnBrowserClosed(
              nullptr,
              static_cast<int64_t>(reinterpret_cast<uintptr_t>(browser)));
        },
        platform_delegate, &browser_window_));
  }

 private:
  NiceMock<MockBrowserWindowInterface> browser_window_;
  NiceMock<MockTabListInterface> tab_list_;
  ui::ScopedUnownedUserData<TabListInterface> tab_list_registration_;
  base::ScopedClosureRunner unregister_runner_;
};

class HungRendererTabTrackerTest : public ChromeRenderViewHostTestHarness {
 public:
  // ChromeRenderViewHostTestHarness:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com"));
    tracker_ = std::make_unique<HungRendererTabTracker>(
        base::BindRepeating([](int* count) { ++(*count); },
                            base::Unretained(&no_longer_hung_count_)),
        base::BindRepeating([](int* count) { ++(*count); },
                            base::Unretained(&navigation_while_hung_count_)));
  }

  void TearDown() override {
    tracker_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  HungRendererTabTracker* tracker() { return tracker_.get(); }
  int no_longer_hung_count() const { return no_longer_hung_count_; }
  int navigation_while_hung_count() const {
    return navigation_while_hung_count_;
  }

  HungRendererTabTracker::HungPages ObservePrimary() {
    return tracker_->CollectAndObserve(web_contents(),
                                       main_rfh()->GetProcess());
  }

  std::unique_ptr<content::WebContents> CreateSameProcessTab() {
    std::unique_ptr<content::WebContents> secondary =
        content::WebContentsTester::CreateTestWebContents(
            browser_context(), main_rfh()->GetSiteInstance());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        secondary.get(), GURL("https://example.com/second"));
    return secondary;
  }

  void SetCommittedFavicon(bool valid, const SkBitmap& bitmap) {
    favicon::ContentFaviconDriver::CreateForWebContents(
        web_contents(), /*favicon_service=*/nullptr);
    content::FaviconStatus& favicon =
        web_contents()->GetController().GetLastCommittedEntry()->GetFavicon();
    favicon.valid = valid;
    favicon.image = gfx::Image::CreateFrom1xBitmap(bitmap);
  }

 private:
  std::unique_ptr<HungRendererTabTracker> tracker_;
  int no_longer_hung_count_ = 0;
  int navigation_while_hung_count_ = 0;
};

TEST_F(HungRendererTabTrackerTest,
       CollectAndObserveReturnsEmptyIconWithoutFaviconDriver) {
  HungRendererTabTracker::HungPages pages = ObservePrimary();
  ASSERT_EQ(1u, pages.titles.size());
  ASSERT_EQ(1u, pages.favicons.size());
  EXPECT_FALSE(pages.titles[0].empty());
  EXPECT_TRUE(pages.favicons[0].isNull());
}

TEST_F(HungRendererTabTrackerTest, CollectAndObserveSkipsInvalidFavicon) {
  SetCommittedFavicon(/*valid=*/false, MakeTestBitmap());
  HungRendererTabTracker::HungPages pages = ObservePrimary();
  ASSERT_EQ(1u, pages.favicons.size());
  EXPECT_TRUE(pages.favicons[0].isNull());
}

TEST_F(HungRendererTabTrackerTest, CollectAndObserveReturnsValidFavicon) {
  SetCommittedFavicon(/*valid=*/true, MakeTestBitmap());
  HungRendererTabTracker::HungPages pages = ObservePrimary();
  ASSERT_EQ(1u, pages.favicons.size());
  EXPECT_FALSE(pages.favicons[0].isNull());
  EXPECT_EQ(16, pages.favicons[0].width());
  EXPECT_EQ(16, pages.favicons[0].height());
}

TEST_F(HungRendererTabTrackerTest, PrimaryDestroyedTriggersNoLongerHung) {
  ObservePrimary();
  DeleteContents();
  EXPECT_EQ(1, no_longer_hung_count());
  EXPECT_EQ(0, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest, PrimaryNavigationToResponsiveTriggersClose) {
  ObservePrimary();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.example"));
  EXPECT_EQ(1, no_longer_hung_count());
  EXPECT_EQ(0, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest,
       PrimaryNavigationToUnresponsiveTriggersNavigationWhileHung) {
  ObservePrimary();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://other.example"), web_contents());
  navigation->ReadyToCommit();
  content::SimulateUnresponsiveRenderer(
      web_contents(),
      navigation->GetFinalRenderFrameHost()->GetRenderWidgetHost());
  navigation->Commit();
  EXPECT_EQ(0, no_longer_hung_count());
  EXPECT_EQ(1, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest, SubframeNavigationDoesNotTriggerCallbacks) {
  ObservePrimary();
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("child");
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example"), subframe);
  EXPECT_EQ(0, no_longer_hung_count());
  EXPECT_EQ(0, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest, ResetStopsObservingBeforeDestruction) {
  ObservePrimary();
  tracker()->Reset();
  DeleteContents();
  EXPECT_EQ(0, no_longer_hung_count());
  EXPECT_EQ(0, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest,
       SecondaryTabNavigationTriggersNavigationWhileHung) {
  std::unique_ptr<content::WebContents> secondary = CreateSameProcessTab();
  ASSERT_EQ(main_rfh()->GetProcess(),
            secondary->GetPrimaryMainFrame()->GetProcess());
  StubTabInterface primary_tab(web_contents());
  StubTabInterface secondary_tab(secondary.get());
  ScopedTabListRegistration registration({&primary_tab, &secondary_tab});

  HungRendererTabTracker::HungPages pages = ObservePrimary();
  ASSERT_EQ(2u, pages.titles.size());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      secondary.get(), GURL("https://other.example"));
  EXPECT_EQ(0, no_longer_hung_count());
  EXPECT_EQ(1, navigation_while_hung_count());
}

TEST_F(HungRendererTabTrackerTest,
       SecondaryTabDestroyedTriggersNavigationWhileHung) {
  std::unique_ptr<content::WebContents> secondary = CreateSameProcessTab();
  ASSERT_EQ(main_rfh()->GetProcess(),
            secondary->GetPrimaryMainFrame()->GetProcess());
  StubTabInterface primary_tab(web_contents());
  StubTabInterface secondary_tab(secondary.get());
  ScopedTabListRegistration registration({&primary_tab, &secondary_tab});

  HungRendererTabTracker::HungPages pages = ObservePrimary();
  ASSERT_EQ(2u, pages.titles.size());

  secondary.reset();
  EXPECT_EQ(0, no_longer_hung_count());
  EXPECT_EQ(1, navigation_while_hung_count());
}

}  // namespace
