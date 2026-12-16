// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_TEST_FAKE_TEST_BROWSER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_TEST_FAKE_TEST_BROWSER_H_

#include "base/callback_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/test/mock_base_window.h"

class Profile;

namespace browser_actuator {

// Registers a mocked `BrowserWindowInterface` and `ui::BaseWindow` with
// `BrowserManagerService` for `profile` and unregisters it on destruction.
// `profile` must be non-null and outlive this object.
class FakeTestBrowser {
 public:
  explicit FakeTestBrowser(
      Profile* profile,
      BrowserWindowInterface::Type type = BrowserWindowInterface::TYPE_NORMAL,
      bool delete_scheduled = false);

  FakeTestBrowser(const FakeTestBrowser&) = delete;
  FakeTestBrowser& operator=(const FakeTestBrowser&) = delete;

  ~FakeTestBrowser();

  void NotifyDidBecomeActive();

  ui::MockBaseWindow& window() { return window_; }

 private:
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      did_become_active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)>
      did_close_callbacks_;
  testing::NiceMock<ui::MockBaseWindow> window_;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_TEST_FAKE_TEST_BROWSER_H_
