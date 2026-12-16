-- Copyright 2010 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script demonstrates printing, saving, and viewing the source of a tab.
tell application "Chromium"
  tell tab 1 of window 1
    -- Print the tab and prompt the user for a location.
    print
  end tell

  tell tab 1 of window 1
    -- Note: Both the "in" and "as" parts of "save" are optional. Without them,
    -- the user is prompted for a file location.

    -- Save the contents of the tab without the accompanying resources.
    save in "/Users/Foo/Documents/Google" as "only html"

    -- Save the contents of the tab with the accompanying resources.
    save in "/Users/Foo/Documents/Google" as "complete html"

    -- Save the contents of the tab in a self-contained MHTML file.
    save in "/Users/Foo/Documents/Google" as "single file"
  end tell

  tell tab 1 of window 1
    -- View the HTML of the tab in a new tab.
    view source
  end tell
end tell
