// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_DISPLAY_MAC_EXTERNAL_DISPLAY_LINK_MAC_H_
#define UI_DISPLAY_MAC_EXTERNAL_DISPLAY_LINK_MAC_H_

#import <CoreGraphics/CGDirectDisplay.h>

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "ui/display/mac/display_link_mac.h"
#include "ui/display/mac/vsync_provider_mac.h"

namespace ui {

// Unlike CADisplayLinkMac and CVDisplayLinkMac, ExternalDisplayLinkMac itself
// does not register a CADisplayLink directly from CoreAnimation. Instead,
// ExternalDisplayLinkMac creates a DisplayLinkMac object and receives VSync
// ticks from VSyncProviderMac.
class ExternalDisplayLinkMac : public DisplayLinkMac {
 public:
  // Return a new ExternalDisplayLinkMac for each call.
  static scoped_refptr<DisplayLinkMac> GetForDisplay(
      CGDirectDisplayID display_id);

  // DisplayLinkMac implementation
  bool HasPostVSyncLatchWindow() const override;

  base::TimeTicks ComputeDisplayTime(
      base::TimeTicks latch_time,
      base::TimeTicks current_display_time,
      base::TimeTicks next_display_time,
      base::TimeDelta frame_interval) const override;

  std::unique_ptr<VSyncCallbackMac> RegisterCallback(
      VSyncCallbackMac::Callback callback) override;

  base::TimeDelta GetRefreshInterval() const override;
  void GetRefreshIntervalRange(base::TimeDelta& min_interval,
                               base::TimeDelta& max_interval,
                               base::TimeDelta& granularity) const override;

  void SetPreferredInterval(base::TimeDelta interval) override {}

  // Retrieves the current (“now”) time of a given display link.
  base::TimeTicks GetCurrentTime() const override;

  void OnSuspend() override;

 private:
  explicit ExternalDisplayLinkMac(CGDirectDisplayID display_id);
  ~ExternalDisplayLinkMac() override;

  // This is called by VSyncCallbackMac's destructor.
  void UnregisterCallback(VSyncCallbackMac* callback);

  // Record Viz.ExternalBeginFrameSourceMac.DisplayLink.Create2 per display
  // within GetForDisplay().
  static void TryRecordDisplayLinkCreation(CGDirectDisplayID display_id,
                                           bool success);

  // The display this display link is attached to.
  const CGDirectDisplayID display_id_;

  raw_ptr<VSyncProviderMac> vsync_provider_;

  const bool post_callback_to_ctor_thread_ = false;

  VSyncCallbackMac::Callback callback_for_providers_thread_;

  base::WeakPtrFactory<ExternalDisplayLinkMac> weak_factory_{this};
};

}  // namespace ui

#endif  // UI_DISPLAY_MAC_EXTERNAL_DISPLAY_LINK_MAC_H_
