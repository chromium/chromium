// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_COMMON_GLIC_LOCKED_FULLSCREEN_H_
#define CHROME_BROWSER_GLIC_COMMON_GLIC_LOCKED_FULLSCREEN_H_

namespace glic {

// Returns whether any browser window is currently in ChromeOS locked
// fullscreen mode. Always returns false on non-ChromeOS platforms.
bool IsAnyBrowserLockedFullscreen();

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_COMMON_GLIC_LOCKED_FULLSCREEN_H_
