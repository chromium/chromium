// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/test/fake_test_browser.h"

#include <utility>

#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace browser_actuator {

FakeTestBrowser::FakeTestBrowser(Profile* profile,
                                 BrowserWindowInterface::Type type,
                                 bool delete_scheduled) {
  ON_CALL(browser_, GetProfile()).WillByDefault(testing::Return(profile));
  ON_CALL(std::as_const(browser_), GetProfile())
      .WillByDefault(testing::Return(profile));
  ON_CALL(browser_, GetType()).WillByDefault(testing::Return(type));
  ON_CALL(browser_, IsDeleteScheduled())
      .WillByDefault(testing::Return(delete_scheduled));
  ON_CALL(browser_, GetWindow()).WillByDefault(testing::Return(&window_));
  ON_CALL(std::as_const(browser_), GetWindow())
      .WillByDefault(testing::Return(&window_));
  ON_CALL(browser_, RegisterDidBecomeActive(testing::_))
      .WillByDefault(
          [this](BrowserWindowInterface::DidBecomeActiveCallback callback) {
            return did_become_active_callbacks_.Add(std::move(callback));
          });
  ON_CALL(browser_, RegisterBrowserDidClose(testing::_))
      .WillByDefault(
          [this](BrowserWindowInterface::BrowserDidCloseCallback callback) {
            return did_close_callbacks_.Add(std::move(callback));
          });
  BrowserManagerServiceFactory::GetForProfile(profile)->AddBrowserForTesting(
      &browser_);
}

FakeTestBrowser::~FakeTestBrowser() {
  did_close_callbacks_.Notify(&browser_);
}

void FakeTestBrowser::NotifyDidBecomeActive() {
  did_become_active_callbacks_.Notify(&browser_);
}

}  // namespace browser_actuator
