// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_PUBLIC_COMPOSEBOX_ENTRYPOINT_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_PUBLIC_COMPOSEBOX_ENTRYPOINT_H_

// LINT.IfChange(ComposeboxEntrypoint)
/// Enum defining invocation points for the composebox.
enum class ComposeboxEntrypoint {
  /// The AIM button on NTP.
  kNTPAIMButton,
  /// The attach image button on NTP.
  kNTPAttachImageButton,
  /// The image generation button on NTP.
  kNTPImageGenerationButton,
  /// The fakebox on NTP.
  kNTPFakebox,
  /// The plus button on NTP.
  kNTPPlusButton,
  /// The cobrowse experience.
  kCobrowse,
  /// Voice search plate stop-to-edit entrypoint.
  kVoiceSearch,
  /// Other, commands from OmniboxCommand.
  kOther,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/histograms.xml:ComposeboxEntrypoint)

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_PUBLIC_COMPOSEBOX_ENTRYPOINT_H_
