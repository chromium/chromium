// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_H_

#include "extensions/browser/extension_function.h"

namespace extensions {

// Resolves a tab ID to the WebDriver BiDi ID of the top-level navigable in that
// tab. `chrome.driver.connect()` is handled via `MessageService` instead.
class DriverGetNavigableIdFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("driver.getNavigableId", DRIVER_GETNAVIGABLEID)

 protected:
  ~DriverGetNavigableIdFunction() override = default;

  // ExtensionFunction:
  ResponseAction Run() override;
};

// Resolves a WebDriver BiDi navigable ID to the ID of the tab that contains the
// navigable.
class DriverGetTabIdFunction : public ExtensionFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("driver.getTabId", DRIVER_GETTABID)

 protected:
  ~DriverGetTabIdFunction() override = default;

  // ExtensionFunction:
  ResponseAction Run() override;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_API_H_
