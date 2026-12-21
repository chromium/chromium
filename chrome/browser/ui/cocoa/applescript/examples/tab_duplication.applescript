-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script contains examples of duplicating tabs.
tell application "Chromium"
  -- Duplicate a tab in place (inserted immediately after the source tab,
  -- preserving navigation history, sessionStorage, pinned state, muted state,
  -- and tab group membership without changing the active tab).
  set dupTab to duplicate active tab of window 1
  set active tab of window 1 to dupTab

  -- Duplicate a tab to a specific location within the same window or into
  -- another window in the same profile and mode.
  duplicate tab 1 of window 1 to before tab 1 of window 1
  duplicate tab 1 of window 1 to end of tabs of window 2
  duplicate tab 1 of window 1 to window 2

  -- Duplicate a tab while overriding properties on the new copy.
  duplicate tab 1 of window 1 with properties {muted:true, pinned:false}
  duplicate tab 1 of window 1 to end of tabs of window 2 with properties {URL:"https://example.com", muted:true}

  -- Duplicate ranges, explicit lists (including repeated tabs), and `whose`
  -- queries. Omitting `to` duplicates each matched tab in place in its own
  -- window (even across windows of different profiles or modes).
  duplicate (tabs 1 thru 2 of window 1)
  duplicate (tabs 1 thru 2 of window 1) to end of tabs of window 2
  duplicate {tab 3 of window 1, tab 1 of window 1} to beginning of tabs of window 2
  duplicate {tab 1 of window 1, tab 1 of window 1}
  set matchingTabs to every tab of window 1 whose URL contains "example.com"
  duplicate matchingTabs to end of tabs of window 2
  duplicate (every tab of every window whose URL contains "example.com")

  -- Duplicating across different profiles or normal/incognito boundaries with
  -- an explicit `to`, or passing a read-only property in `with properties`,
  -- fails atomically with an error.
  try
    set sourceWindow to window 1
    set incogWindow to make new window with properties {mode:"incognito"}
    duplicate tab 1 of sourceWindow to end of tabs of incogWindow
  on error errMsg number errNum
    -- Duplicating between normal and incognito windows is not allowed.
  end try
end tell
