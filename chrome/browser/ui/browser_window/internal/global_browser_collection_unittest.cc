// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"

#include "chrome/browser/ui/browser_window/test/fake_global_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/test/mock_base_window.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

TEST(GlobalBrowserCollectionTest, GetActiveBrowserReturnsNullWhenEmpty) {
  FakeGlobalBrowserCollection collection;
  EXPECT_EQ(collection.GetActiveBrowser(), nullptr);
}

TEST(GlobalBrowserCollectionTest, GetActiveBrowserReturnsNullWhenWindowIsNull) {
  FakeGlobalBrowserCollection collection;
  NiceMock<MockBrowserWindowInterface> browser;
  ON_CALL(browser, GetWindow()).WillByDefault(Return(nullptr));

  collection.SimulateBrowserCreated(&browser);
  EXPECT_EQ(collection.GetActiveBrowser(), nullptr);
  collection.SimulateBrowserClosed(&browser);
}

TEST(GlobalBrowserCollectionTest, GetActiveBrowserChecksWindowActiveState) {
  FakeGlobalBrowserCollection collection;
  NiceMock<ui::MockBaseWindow> window;
  NiceMock<MockBrowserWindowInterface> browser;
  ON_CALL(browser, GetWindow()).WillByDefault(Return(&window));

  collection.SimulateBrowserCreated(&browser);

  ON_CALL(window, IsActive()).WillByDefault(Return(false));
  EXPECT_EQ(collection.GetActiveBrowser(), nullptr);

  ON_CALL(window, IsActive()).WillByDefault(Return(true));
  EXPECT_EQ(collection.GetActiveBrowser(), &browser);

  collection.SimulateBrowserClosed(&browser);
}

}  // namespace
