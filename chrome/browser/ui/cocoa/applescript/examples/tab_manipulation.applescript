-- Copyright 2010 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script contains examples of tab creation, of accessing their properties,
-- and performing common tab manipulation and navigation commands.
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
