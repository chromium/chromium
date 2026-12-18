// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_WAYFINDING_CONTROLLER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_WAYFINDING_CONTROLLER_H_

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#endif  // !BUILDFLAG(IS_ANDROID)

class BrowserWindowInterface;
class PrefService;

namespace user_education {
class FeaturePromoResult;
}  // namespace user_education

namespace glic {

class GlicButtonController;
class GlicMetricReporter;

// Outcome of a user leaving a Glic panel, for Glic.Wayfinding.CueResult.
// These values are persisted to logs. Do not renumber or reuse values.
// LINT.IfChange(GlicWayfindingCueResult)
enum class WayfindingCueResult {
  kWouldCue = 0,
  kNotEligible = 1,
  kNotEnoughTimeBetweenCues = 2,
  kProfileCapReached = 3,
  kButtonHidden = 4,
  kPromoShowing = 5,
  kPromotionsDisabled = 6,
  kButtonCantCue = 7,
  kTipNotShown = 8,
  kMaxValue = kTipNotShown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicWayfindingCueResult)

// Tracks how a profile opens Glic, for the Ask Gemini Wayfinding cue, which
// teaches users who started from a secondary entry point (e.g. right-click)
// where the Ask Gemini button is. Only created when kGlicAskGeminiWayfinding
// is enabled.
class GlicWayfindingController {
 public:
  // `was_opened_before` is whether this profile had opened Glic before this
  // controller was created. Such profiles have no first invocation source.
  GlicWayfindingController(PrefService* pref_service, bool was_opened_before);
  GlicWayfindingController(const GlicWayfindingController&) = delete;
  GlicWayfindingController& operator=(const GlicWayfindingController&) = delete;
  ~GlicWayfindingController();

  // Called on every Glic open. The first time a cued profile opens Glic from
  // the button or hotkey, `reporter` records how long after the last cue that
  // was.
  void OnInvoke(const GlicMetricReporter& reporter,
                mojom::InvocationSource source);

  // Called when the user toggles Glic from `source` while it's showing, which
  // closes it, or keeps it open if closing isn't allowed. A toggle from the
  // button or hotkey still shows the user knows where Glic lives, ending
  // eligibility and dropping any pending or showing tip.
  void OnToggleWhileShowing(mojom::InvocationSource source);

  // Called when the user closes a Glic panel in `window` or switches away from
  // it. `reporter` records the result for the profile's provider. A cue that
  // the caps would allow is skipped, without counting it, if enterprise policy
  // turns off promotions, the Ask Gemini button isn't shown in `window` or
  // can't play the cue, or another in-product help promo is showing.
  // `closed_by_user` is true for the close button, Esc or closing the tab. If
  // it's true, or the user opened a new tab page, and the user has sent a
  // prompt, also asks User Education to show the Wayfinding tip.
  void OnUserLeftPanel(const GlicMetricReporter& reporter,
                       BrowserWindowInterface& window,
                       bool closed_by_user);

  // Called when a Glic panel shows, including on a tab where it was already
  // open. Closes the Wayfinding tip, or drops it if it's still pending.
  void OnPanelShown();

 private:
  friend class GlicWayfindingControllerTest;

  // Records the result of leaving a panel, given the skip conditions.
  // Returns whether the cue should show.
  bool RecordCueResult(const GlicMetricReporter& reporter,
                       bool promotions_disabled, bool button_shown,
                       bool button_can_cue, bool promo_showing);

  // Whether the profile's first open came from an eligible entry point
  // configured by `kGlicAskGeminiWayfindingEntryPoints`, and it hasn't
  // opened Glic from the button or hotkey since.
  bool IsEligible() const;

  // Returns whether the profile may be cued now, or why not.
  WayfindingCueResult CheckCue(bool promotions_disabled,
                               bool button_shown,
                               bool button_can_cue,
                               bool promo_showing) const;

  // Counts a cue against the caps if the profile may be cued now.
  WayfindingCueResult MaybeCountCue(bool promotions_disabled, bool button_shown,
                                    bool button_can_cue, bool promo_showing);

  // The conditions in `window` that skip a cue the caps would allow.
  struct SkipState;
  SkipState GetSkipState(BrowserWindowInterface& window) const;

#if !BUILDFLAG(IS_ANDROID)
  // Counts and plays the cue once its tip resolves, or records `kTipNotShown`
  // when a transient blocker holds the tip back. The skip conditions are
  // checked again, since they may have changed while the tip was pending.
  void OnTipResult(GlicMetricReporter reporter,
                   base::WeakPtr<BrowserWindowInterface> window,
                   user_education::FeaturePromoResult result);

  // Drops the pending tip if another promo shows while it's queued, or if it's
  // still queued after `remaining_polls` more polls, so the tip never appears
  // after a different promo or long after the close.
  void DropTipIfAnotherPromoShows(int remaining_polls);

  // Keeps the button in its Gemini-open look until the pending tip resolves or
  // is cancelled.
  void HoldOpenLook(GlicButtonController& button_controller);

  // Drops any pending tip (queued or already shown before its callback ran),
  // ignoring any result User Education already sent for it, and releases the
  // button's Gemini-open look.
  void CancelPendingTip();

  // Aborts the Wayfinding tip in `tip_window_` if present and clears
  // `tip_window_`.
  void AbortTip();
#endif  // !BUILDFLAG(IS_ANDROID)

  raw_ptr<PrefService> pref_service_;
  const bool was_opened_before_;

#if !BUILDFLAG(IS_ANDROID)
  // The window the tip was last requested in.
  base::WeakPtr<BrowserWindowInterface> tip_window_;
  // Holds the button's Gemini-open look until the tip decision resolves.
  base::ScopedClosureRunner open_look_hold_;
  bool pending_tip_ = false;
  // Checks the queued tip at User Education's polling interval. Stopped when
  // the tip resolves or is cancelled, so an old check can't drop a newer tip.
  base::OneShotTimer tip_poll_timer_;
  // Only for tip results, so `CancelPendingTip()` can drop them all.
  base::WeakPtrFactory<GlicWayfindingController> tip_result_weak_ptr_factory_{
      this};
#endif  // !BUILDFLAG(IS_ANDROID)
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_WAYFINDING_CONTROLLER_H_
