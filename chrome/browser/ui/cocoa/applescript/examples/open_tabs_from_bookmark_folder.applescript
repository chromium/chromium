-- Copyright 2010 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script opens all bookmark items from a bookmark folder in new tabs.
tell application "Chromium"
  -- Change the folder to whichever you want.
  set var to bookmark folder "New" of bookmarks bar
  repeat with i in (bookmark items of var)
    set theLocation to URL of i
    tell window 1 to make new tab with properties {URL:theLocation}
  end repeat
end tell
