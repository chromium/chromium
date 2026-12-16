-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script creates a new window for a specific profile.
tell application "Chromium"
  -- Look up your profile by email. You can also look it up by name:
  --   set p to profile "Person 1"
  set p to the first profile whose email is "[EMAIL_ADDRESS]"

  -- Create a new window in that profile. You can also create it using:
  --   tell p to make new window
  --   make new window at beginning of p
  make new window with properties {profile:p}
end tell
