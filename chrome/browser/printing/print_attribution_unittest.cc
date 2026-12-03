// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/printing/print_attribution.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace printing {

namespace {

class PrintAttributionTest : public ChromeRenderViewHostTestHarness {
 protected:
  // A `MockTabInterface` with a `WeakPtrFactory` wired to `GetWeakPtr()`.
  struct FakeTab {
    FakeTab() : weak_factory(&mock_tab) {
      ON_CALL(mock_tab, GetWeakPtr()).WillByDefault([this]() {
        return weak_factory.GetWeakPtr();
      });
    }

    tabs::MockTabInterface mock_tab;
    base::WeakPtrFactory<tabs::TabInterface> weak_factory;
  };
};

TEST_F(PrintAttributionTest, UnassociatedContentsReturnsItself) {
  EXPECT_EQ(web_contents(), GetPrintAttributionContents(*web_contents()));
}

TEST_F(PrintAttributionTest, AssociatedContentsFollowsTabContents) {
  std::unique_ptr<content::WebContents> tab_contents = CreateTestWebContents();
  std::unique_ptr<content::WebContents> new_tab_contents =
      CreateTestWebContents();
  content::WebContents* current_tab_contents = tab_contents.get();
  FakeTab tab;
  ON_CALL(tab.mock_tab, GetContents())
      .WillByDefault(testing::ReturnPointee(&current_tab_contents));

  SetPrintAttributionTab(*web_contents(), tab.mock_tab);
  EXPECT_EQ(tab_contents.get(), GetPrintAttributionContents(*web_contents()));

  // The lookup asks the tab each time, so it follows the tab's contents when
  // they are replaced, e.g. by a discard.
  current_tab_contents = new_tab_contents.get();
  EXPECT_EQ(new_tab_contents.get(),
            GetPrintAttributionContents(*web_contents()));
}

TEST_F(PrintAttributionTest, NullTabContentsReturnsNull) {
  FakeTab tab;
  ON_CALL(tab.mock_tab, GetContents()).WillByDefault(testing::Return(nullptr));

  SetPrintAttributionTab(*web_contents(), tab.mock_tab);
  EXPECT_FALSE(GetPrintAttributionContents(*web_contents()));
}

TEST_F(PrintAttributionTest, DestroyedTabReturnsNull) {
  std::unique_ptr<content::WebContents> tab_contents = CreateTestWebContents();
  auto tab = std::make_unique<FakeTab>();
  ON_CALL(tab->mock_tab, GetContents())
      .WillByDefault(testing::Return(tab_contents.get()));

  SetPrintAttributionTab(*web_contents(), tab->mock_tab);
  EXPECT_EQ(tab_contents.get(), GetPrintAttributionContents(*web_contents()));

  tab.reset();
  EXPECT_FALSE(GetPrintAttributionContents(*web_contents()));
}

}  // namespace

}  // namespace printing
