-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

tell application "Chromium"
  -- look up your profile by email
  set p to the first profile whose email is "[EMAIL_ADDRESS]"
  -- or by name
  --   set p to profile "Person 1"

  make new window with properties {profile:p}
  -- or
  --   tell p to make new window
  -- or
  --   make new window at beginning of p
end tell
