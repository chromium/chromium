-- Copyright 2011 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script demonstrates common window operations.
tell application "Chromium"
  set aWindow to window 1

  -- Get the URL of the active tab.
  get URL of active tab of aWindow

  -- Minimize the window.
  set minimized of aWindow to true

  -- Unminimize the window.
  set minimized of aWindow to false

  -- Get whether the window is in "normal" or "incognito" mode.
  get mode of aWindow

  -- Hide the window.
  set visible of aWindow to false

  -- Show the window.
  set visible of aWindow to true
end tell
