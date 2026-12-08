// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_worklog_display_mode.h"

#import "base/notreached.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"

ActuationWorklogDisplayMode ActuationWorklogDisplayModeForDetent(
    AssistantContainerDetent detent) {
  switch (detent) {
    case AssistantContainerDetent::kMinimized:
      return ActuationWorklogDisplayModeMinimized;
    case AssistantContainerDetent::kMedium:
      return ActuationWorklogDisplayModeCompact;
    case AssistantContainerDetent::kLarge:
      return ActuationWorklogDisplayModeExpanded;
  }
  NOTREACHED();
}
