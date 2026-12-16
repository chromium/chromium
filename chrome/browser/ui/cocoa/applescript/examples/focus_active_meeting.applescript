-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script finds the first tab across all open windows and profiles that is
-- currently sharing audio (microphone), video (camera), or a screen, and
-- focuses it. It is useful as a launcher shortcut to jump back to an active
-- video call.
if application "Chromium" is not running then
  return
end if

tell application "Chromium"
  repeat with w in windows
    set activeTabs to (every tab of w whose sharing audio is true or sharing video is true or sharing screen is true)
    if (count of activeTabs) > 0 then
      set active tab of w to item 1 of activeTabs
      if minimized of w then
        set minimized of w to false
      end if
      set index of w to 1
      activate
      return
    end if
  end repeat
end tell
