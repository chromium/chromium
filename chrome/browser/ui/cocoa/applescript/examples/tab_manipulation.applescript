-- Copyright 2010 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script demonstrates common tab manipulation commands.
tell application "Chromium"
  -- Create a new tab and navigate to a particular URL.
  tell window 1 to make new tab with properties {URL:"http://google.com"}

  -- Select the previous tab.
  set activeIndex to active tab index of window 1
  set active tab index of window 1 to (activeIndex - 1)

  -- Select the next tab.
  set activeIndex to active tab index of window 1
  set active tab index of window 1 to (activeIndex + 1)

  -- Get the tab's title.
  get name of tab 1 of window 1

  -- Get the tab's URL.
  get URL of tab 1 of window 1

  -- Get the tab's index and containing window.
  get index of tab 1 of window 1
  get window of tab 1 of window 1

  -- Check if a tab is loading.
  get loading of tab 1 of window 1

  -- Check if a tab is playing audio.
  get playing audio of tab 1 of window 1

  -- Check if a tab is muted, and mute/unmute it.
  get muted of tab 1 of window 1
  set muted of tab 1 of window 1 to true
  set muted of tab 1 of window 1 to false

  -- Check if a tab is pinned, and pin/unpin it.
  get pinned of tab 1 of window 1
  set pinned of tab 1 of window 1 to true
  set pinned of tab 1 of window 1 to false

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

  -- Move a range of tabs (preserving their relative order).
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

  -- Check if a tab is sharing audio (microphone), video (camera), or a screen,
  -- window, or tab.
  get sharing audio of tab 1 of window 1
  get sharing video of tab 1 of window 1
  get sharing screen of tab 1 of window 1

  -- Perform common edit and manipulation commands.
  tell tab 1 of window 1
    undo

    redo

    -- Cut a piece of text and place it on the system clipboard.
    cut selection

    -- Copy a piece of text and place it on the system clipboard.
    copy selection

    -- Paste text from the system clipboard.
    paste selection

    select all
  end tell

  -- Perform common navigation commands.
  tell tab 1 of window 1
    go back

    go forward

    reload

    reload with ignoring cache

    stop
  end tell
end tell
