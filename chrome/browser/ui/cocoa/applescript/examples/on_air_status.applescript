-- Copyright 2026 The Chromium Authors
-- Use of this source code is governed by a BSD-style license that can be
-- found in the LICENSE file.

-- This script checks whether any tab across all open windows and profiles is
-- currently sharing audio (microphone), video (camera), or a screen, and
-- returns a short status string (e.g. "ON AIR (mic, camera)" or "OFF AIR"). It
-- is useful for driving an "on-air" desk light, Stream Deck button, or menu-bar
-- status indicator.
set isSharingAudio to false
set isSharingVideo to false
set isSharingScreen to false

if application "Chromium" is running then
  tell application "Chromium"
    repeat with w in windows
      if not isSharingAudio and (count of (every tab of w whose sharing audio is true)) > 0 then
        set isSharingAudio to true
      end if
      if not isSharingVideo and (count of (every tab of w whose sharing video is true)) > 0 then
        set isSharingVideo to true
      end if
      if not isSharingScreen and (count of (every tab of w whose sharing screen is true)) > 0 then
        set isSharingScreen to true
      end if
    end repeat
  end tell
end if

if isSharingAudio or isSharingVideo or isSharingScreen then
  set activeKinds to {}
  if isSharingAudio then set end of activeKinds to "mic"
  if isSharingVideo then set end of activeKinds to "camera"
  if isSharingScreen then set end of activeKinds to "screen"
  set previousDelimiters to AppleScript's text item delimiters
  set AppleScript's text item delimiters to ", "
  set summary to "ON AIR (" & (activeKinds as text) & ")"
  set AppleScript's text item delimiters to previousDelimiters
  return summary
else
  return "OFF AIR"
end if
