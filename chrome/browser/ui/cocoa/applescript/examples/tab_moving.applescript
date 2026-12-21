-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script contains examples of moving tabs.
tell application "Chromium"
  -- Move a single tab within a window without reloading it.
  move active tab of window 1 to before tab 1 of window 1
  move tab 1 of window 1 to after tab 3 of window 1
  move tab 1 of window 1 to before active tab of window 1
  move tab 1 of window 1 to after active tab of window 1
  move tab 1 of window 1 to end of tabs of window 1
  move tab 1 of window 1 to beginning of tabs of window 1
  move tab 1 of window 1 to end of window 1
  move tab 1 of window 1 to beginning of window 1

  -- Move a tab to another window in the same profile and mode (normal or
  -- incognito). The returned specifier points to the tab in its new window.
  set movedTab to move tab 1 of window 1 to end of tabs of window 2
  set active tab of window 2 to movedTab

  -- Moving to a bare window appends the tab to the end of that window.
  move tab 1 of window 1 to window 2

  -- Pop the active tab out into a new window and close the default new tab.
  -- Save `window 1` first because `make new window` brings the new window to
  -- the front as the new `window 1`.
  set sourceWindow to window 1
  set newWindow to make new window
  move active tab of sourceWindow to before tab 1 of newWindow
  close last tab of newWindow

  move (tabs 1 thru 3 of window 1) to end of tabs of window 1
  move (tabs 1 thru 2 of window 1) to beginning of tabs of window 2

  -- Move an explicit list of tabs, including non-contiguous tabs, lists that
  -- straddle the target position, or lists in custom order. Duplicate entries
  -- are deduplicated; an empty list is a no-op returning {}.
  move {tab 1 of window 1, tab 3 of window 1} to before tab 2 of window 1
  move {tab 3 of window 1, tab 1 of window 1} to end of tabs of window 2
  move {tab 1 of window 1, tab 1 of window 1} to end of tabs of window 2
  move {} to end of tabs of window 2

  -- Move tabs matched by a `whose` filter (within one window or across all
  -- windows in the same profile). Always returns a list of moved tab
  -- specifiers (including {} when nothing matches, or a 1-item list when one
  -- tab matches).
  set movedTabs to move (every tab of window 1 whose URL contains "example.com") to end of tabs of window 2
  move (every tab of every window whose URL contains "mail.google.com") to end of tabs of window 2

  -- Move a pre-evaluated list stored in a variable.
  set pinnedTabs to every tab of window 1 whose pinned is true
  move pinnedTabs to beginning of tabs of window 2

  -- Pinned tabs stay pinned and remain constrained to the pinned section;
  -- unpinned tabs remain constrained to the unpinned section.
  set pinned of tab 1 of window 1 to true
  move tab 1 of window 1 to end of tabs of window 2

  -- Merge all tabs of one window into another. Moving the last tab out of a
  -- window closes the empty source window.
  move every tab of window 1 to end of tabs of window 2

  -- Moving across different profiles, across normal/incognito boundaries,
  -- to/from non-normal windows (e.g. popups), or replacing another tab fails
  -- with an error without mutating either window.
  try
    set sourceWindow to window 1
    set incogWindow to make new window with properties {mode:"incognito"}
    move tab 1 of sourceWindow to end of tabs of incogWindow
  on error errMsg number errNum
    -- Moving between normal and incognito windows is not allowed.
  end try

  try
    move tab 1 of window 1 to tab 2 of window 2
  on error errMsg number errNum
    -- Replacing an existing tab is not supported.
  end try
end tell
