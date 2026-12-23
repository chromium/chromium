// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows_page_handler.h"

#include <cstddef>
#include <vector>

#include "base/scoped_observation.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows.mojom.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/test/base/platform_browser_test.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/command_line.h"
#endif

namespace {

class FakePage : public ntp::open_windows::mojom::Page {
 public:
  mojo::PendingRemote<ntp::open_windows::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // ntp::open_windows::mojom::Page:
  void SetOpenWindows(
      std::vector<ntp::open_windows::mojom::OpenWindowPtr> windows) override {}

 private:
  mojo::Receiver<ntp::open_windows::mojom::Page> receiver_{this};
};

class BrowserCreatedWaiter : public BrowserCollectionObserver {
 public:
  BrowserCreatedWaiter() {
    observation_.Observe(GlobalBrowserCollection::GetInstance());
  }

  BrowserWindowInterface* Wait() { return future_.Get(); }

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    if (!future_.IsReady()) {
      future_.SetValue(browser);
    }
  }

 private:
  base::test::TestFuture<BrowserWindowInterface*> future_;
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      observation_{this};
};

}  // namespace

class OpenWindowPageHandlerBrowserTest : public PlatformBrowserTest {
#if BUILDFLAG(IS_ANDROID)
 public:
  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    PlatformBrowserTest::SetUpDefaultCommandLine(command_line);
    // Disable FRE so launching a new ChromeTabbedActivity isn't intercepted by
    // FirstRunActivity.
    command_line->AppendSwitch("disable-fre");
  }
#endif
};

IN_PROC_BROWSER_TEST_F(OpenWindowPageHandlerBrowserTest, OpenNewWindow) {
  const size_t initial_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  BrowserCreatedWaiter waiter;

  FakePage page;
  mojo::Remote<ntp::open_windows::mojom::PageHandler> remote;
  OpenWindowPageHandler handler(
      remote.BindNewPipeAndPassReceiver(), page.BindAndGetRemote(),
      /*browser_collection=*/nullptr,
      OpenWindowPageHandler::BrowserWindowGetter(), GetProfile(),
      /*web_contents=*/nullptr);

  remote->OpenNewWindow();
  BrowserWindowInterface* new_browser = waiter.Wait();

  ASSERT_NE(nullptr, new_browser);
  EXPECT_EQ(GetProfile(), new_browser->GetProfile());
  EXPECT_EQ(initial_count + 1,
            GlobalBrowserCollection::GetInstance()->GetSize());
}
