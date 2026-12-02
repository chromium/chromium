// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/common/glic_locked_fullscreen.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/platform_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#endif

namespace glic {

bool IsAnyBrowserLockedFullscreen() {
#if BUILDFLAG(IS_CHROMEOS)
  bool locked = false;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* browser) {
        if (platform_util::IsBrowserLockedFullscreen(browser)) {
          locked = true;
          return false;  // stop iterating
        }
        return true;  // continue iterating
      });
  return locked;
#else
  return false;
#endif
}

}  // namespace glic
