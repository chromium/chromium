// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_wayfinding_controller.h"

#include <utility>

#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "components/prefs/pref_service.h"

#if !BUILDFLAG(IS_ANDROID)
#include <string>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/browser_ui/glic_button_controller.h"
#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "components/user_education/common/user_education_features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace glic {

namespace {

// At most one cue a day, and three per profile.
constexpr base::TimeDelta kMinTimeBetweenCues = base::Days(1);
constexpr int kMaxCuesPerProfile = 3;

// Right-click opens, the entry points version 1 of Wayfinding teaches.
bool IsRightClickOpen(mojom::InvocationSource source) {
  switch (source) {
    case mojom::InvocationSource::kWebContentsContextMenuLink:
    case mojom::InvocationSource::kWebContentsContextMenuPage:
    case mojom::InvocationSource::kWebContentsContextMenuTextSelection:
      return true;
    default:
      return false;
  }
}

// Whether `source` matches the entry points configured in
// `kGlicAskGeminiWayfindingEntryPoints`.
bool IsEligibleEntryPoint(mojom::InvocationSource source) {
  switch (features::kGlicAskGeminiWayfindingEntryPoints.Get()) {
    case features::GlicWayfindingEntryPoints::kRightClick:
      return IsRightClickOpen(source);
    case features::GlicWayfindingEntryPoints::kPromotionPage:
      return source == mojom::InvocationSource::kPromotionPage;
    case features::GlicWayfindingEntryPoints::kRightClickAndPromotionPage:
      return IsRightClickOpen(source) ||
             source == mojom::InvocationSource::kPromotionPage;
  }
}

// Opens that show the user already knows how to reach Glic on their own.
bool IsSelfStartedOpen(mojom::InvocationSource source) {
  switch (source) {
    case mojom::InvocationSource::kTopChromeButton:
    case mojom::InvocationSource::kToolbarButton:
    case mojom::InvocationSource::kNudge:
    case mojom::InvocationSource::kOsHotkey:
      return true;
    default:
      return false;
  }
}

#if !BUILDFLAG(IS_ANDROID)
// Max User Education polling intervals to wait for a queued tip before
// dropping it (~2s at the current 500ms polling interval), so a close never
// cues long after the user left Glic (e.g. if the window lost focus).
constexpr int kMaxQueuedTipPolls = 4;

// Whether `window`'s active tab is a fresh new tab page, with no navigation
// history.
bool IsOnNewlyOpenedNewTabPage(BrowserWindowInterface& window) {
  TabListInterface* tab_list = TabListInterface::From(&window);
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  return contents && contents->GetController().GetEntryCount() <= 1 &&
         contents->GetVisibleURL() == chrome::ChromeUINewTabURLAsGURL();
}

// Fills `params` with the configured Wayfinding tip copy for `window`.
void SetWayfindingTipText(BrowserWindowInterface& window,
                          user_education::FeaturePromoParams& params) {
  switch (features::kGlicAskGeminiWayfindingTipVariant.Get()) {
    case features::GlicWayfindingTipVariant::kOneClickAway:
      params.body_params =
          l10n_util::GetStringUTF16(IDS_GLIC_WAYFINDING_TIP_ONE_CLICK_AWAY);
      params.screen_reader_params = l10n_util::GetStringUTF16(
          IDS_GLIC_WAYFINDING_TIP_ONE_CLICK_AWAY_SCREENREADER);
      return;
    case features::GlicWayfindingTipVariant::kClickOrShortcut:
      // Empty when the hotkey isn't registered or was cleared.
      if (const std::u16string hotkey_text = GetLongFormShortcutText(
              InstanceIndependentHotkeyManager::GetActiveToggleHotkey(
                  window.GetProfile()));
          !hotkey_text.empty()) {
        params.body_params = l10n_util::GetStringFUTF16(
            IDS_GLIC_WAYFINDING_TIP_CLICK_OR_SHORTCUT, hotkey_text);
        params.screen_reader_params = l10n_util::GetStringFUTF16(
            IDS_GLIC_WAYFINDING_TIP_CLICK_OR_SHORTCUT_SCREENREADER,
            hotkey_text);
        return;
      }
      params.body_params =
          l10n_util::GetStringUTF16(IDS_GLIC_WAYFINDING_TIP_CLICK_HERE);
      params.screen_reader_params = l10n_util::GetStringUTF16(
          IDS_GLIC_WAYFINDING_TIP_CLICK_HERE_SCREENREADER);
      return;
  }
}

// Asks User Education to show the Ask Gemini Wayfinding tip in `window`. It
// decides whether the tip shows, and calls `on_result` once the tip shows or
// won't.
void MaybeShowWayfindingTip(
    BrowserUserEducationInterface& user_education,
    BrowserWindowInterface& window,
    user_education::FeaturePromoController::ShowPromoResultCallback on_result) {
  user_education::FeaturePromoParams params(
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
  SetWayfindingTipText(window, params);
  params.show_promo_result_callback = std::move(on_result);
  user_education.MaybeShowFeaturePromo(std::move(params));
}

// Whether to still play the cue given User Education's decision for the tip.
// Plays the cue if the tip showed or won't show for this user (e.g. it was
// dismissed, its IPH flag is off, Feature Engagement's config blocks it, or the
// profile is in User Education's new-profile grace period). Only holds back the
// cue on blockers that pass, e.g. another promo.
bool ShouldPlayCueForTipResult(user_education::FeaturePromoResult result) {
  return result || result.is_permanently_blocked() ||
         result == user_education::FeaturePromoResult::kFeatureDisabled ||
         result == user_education::FeaturePromoResult::kBlockedByConfig ||
         result == user_education::FeaturePromoResult::kBlockedByNewProfile;
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

struct GlicWayfindingController::SkipState {
  bool promotions_disabled = false;
  bool button_shown = false;
  bool button_can_cue = false;
  bool promo_showing = false;
};

GlicWayfindingController::GlicWayfindingController(PrefService* pref_service,
                                                   bool was_opened_before)
    : pref_service_(pref_service), was_opened_before_(was_opened_before) {
#if !BUILDFLAG(IS_ANDROID)
  // Cues the user never saw shouldn't use up the caps once the UI is on.
  if (features::kGlicAskGeminiWayfindingShowUi.Get() &&
      pref_service_->GetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi)) {
    pref_service_->ClearPref(prefs::kGlicWayfindingCueCount);
    pref_service_->ClearPref(prefs::kGlicWayfindingLastCueTime);
    pref_service_->ClearPref(prefs::kGlicWayfindingCuesCountedWithoutUi);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

GlicWayfindingController::~GlicWayfindingController() = default;

void GlicWayfindingController::OnInvoke(const GlicMetricReporter& reporter,
                                        mojom::InvocationSource source) {
#if !BUILDFLAG(IS_ANDROID)
  CancelPendingTip();
#endif  // !BUILDFLAG(IS_ANDROID)
  if (!was_opened_before_ &&
      pref_service_->GetInteger(prefs::kGlicWayfindingFirstInvocationSource) ==
          std::to_underlying(mojom::InvocationSource::kUnsupported)) {
    pref_service_->SetInteger(prefs::kGlicWayfindingFirstInvocationSource,
                              std::to_underlying(source));
  }
  if (IsSelfStartedOpen(source)) {
    // Opens within 10 minutes of the cue, and any from a clock that moved
    // back, fall into the underflow bucket. 24 days is the most a millisecond
    // time histogram allows; later opens fall into the overflow bucket.
    if (!pref_service_->GetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen) &&
        pref_service_->GetInteger(prefs::kGlicWayfindingCueCount) > 0) {
      reporter.RecordCustomTimes(
          source == mojom::InvocationSource::kOsHotkey
              ? "Wayfinding.FirstSelfStartedOpen.TimeSinceCue.Hotkey"
              : "Wayfinding.FirstSelfStartedOpen.TimeSinceCue.Button",
          base::Time::Now() -
              pref_service_->GetTime(prefs::kGlicWayfindingLastCueTime),
          base::Minutes(10), base::Days(24), 100);
    }
    pref_service_->SetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen, true);
  }
}

void GlicWayfindingController::OnToggleWhileShowing(
    mojom::InvocationSource source) {
  if (IsSelfStartedOpen(source)) {
    pref_service_->SetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen, true);
#if !BUILDFLAG(IS_ANDROID)
    CancelPendingTip();
    AbortTip();
#endif  // !BUILDFLAG(IS_ANDROID)
  }
}

void GlicWayfindingController::OnUserLeftPanel(
    const GlicMetricReporter& reporter,
    BrowserWindowInterface& window,
    bool closed_by_user) {
  // Wayfinding isn't created on Android.
#if !BUILDFLAG(IS_ANDROID)
  const SkipState skip = GetSkipState(window);
  GlicButtonController* button_controller = GlicButtonController::From(&window);
  const bool show_ui = features::kGlicAskGeminiWayfindingShowUi.Get();
  const bool would_cue =
      CheckCue(skip.promotions_disabled, skip.button_shown, skip.button_can_cue,
               skip.promo_showing) == WayfindingCueResult::kWouldCue;
  if (would_cue) {
    CancelPendingTip();
  }
  // The tip is only for closing the panel or its tab, or opening a new tab
  // page, once the user has sent a prompt. Wait for User Education to decide,
  // so the cue and tip appear together and the cue isn't counted if a
  // transient blocker holds the tip back.
  auto* user_education = BrowserUserEducationInterface::From(&window);
  if (show_ui && user_education &&
      (closed_by_user || IsOnNewlyOpenedNewTabPage(window)) &&
      pref_service_->HasPrefPath(prefs::kGlicLastPromptTime) && would_cue) {
    // `kWouldCue` means the button can cue, so `button_controller` is set.
    HoldOpenLook(*button_controller);
    pending_tip_ = true;
    tip_window_ = window.GetWeakPtr();
    MaybeShowWayfindingTip(
        *user_education, window,
        base::BindOnce(&GlicWayfindingController::OnTipResult,
                       tip_result_weak_ptr_factory_.GetWeakPtr(), reporter,
                       window.GetWeakPtr()));
    // User Education may already have answered.
    if (pending_tip_) {
      // TODO(crbug.com/598299193): Add a way to subscribe to other promos
      // showing and use that instead of polling.
      tip_poll_timer_.Start(
          FROM_HERE,
          user_education::features::GetPromoControllerPollingInterval(),
          base::BindOnce(&GlicWayfindingController::DropTipIfAnotherPromoShows,
                         base::Unretained(this), kMaxQueuedTipPolls - 1));
    }
    return;
  }
  if (!RecordCueResult(reporter, skip.promotions_disabled, skip.button_shown,
                       skip.button_can_cue, skip.promo_showing)) {
    return;
  }
  if (!show_ui) {
    pref_service_->SetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi, true);
    return;
  }
  button_controller->PlayWayfindingCue();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void GlicWayfindingController::OnPanelShown() {
#if !BUILDFLAG(IS_ANDROID)
  CancelPendingTip();
  // Don't report the feature as used: that would stop the tip from ever
  // showing, since every Wayfinding user opens Glic before the tip.
  AbortTip();
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool GlicWayfindingController::RecordCueResult(
    const GlicMetricReporter& reporter, bool promotions_disabled,
    bool button_shown, bool button_can_cue, bool promo_showing) {
  WayfindingCueResult result = MaybeCountCue(promotions_disabled, button_shown,
                                             button_can_cue, promo_showing);
  reporter.RecordEnumeration("Wayfinding.CueResult", result);
  return result == WayfindingCueResult::kWouldCue;
}

bool GlicWayfindingController::IsEligible() const {
  if (pref_service_->GetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen)) {
    return false;
  }
  return IsEligibleEntryPoint(static_cast<mojom::InvocationSource>(
      pref_service_->GetInteger(prefs::kGlicWayfindingFirstInvocationSource)));
}

WayfindingCueResult GlicWayfindingController::CheckCue(
    bool promotions_disabled,
    bool button_shown,
    bool button_can_cue,
    bool promo_showing) const {
  if (!IsEligible()) {
    return WayfindingCueResult::kNotEligible;
  }
  if (pref_service_->GetInteger(prefs::kGlicWayfindingCueCount) >=
      kMaxCuesPerProfile) {
    return WayfindingCueResult::kProfileCapReached;
  }
  if (base::Time::Now() -
          pref_service_->GetTime(prefs::kGlicWayfindingLastCueTime) <
      kMinTimeBetweenCues) {
    return WayfindingCueResult::kNotEnoughTimeBetweenCues;
  }
  // Checked after the caps, so these only count closes that would have cued.
  if (promotions_disabled) {
    return WayfindingCueResult::kPromotionsDisabled;
  }
  if (!button_shown) {
    return WayfindingCueResult::kButtonHidden;
  }
  if (!button_can_cue) {
    return WayfindingCueResult::kButtonCantCue;
  }
  if (promo_showing) {
    return WayfindingCueResult::kPromoShowing;
  }
  return WayfindingCueResult::kWouldCue;
}

WayfindingCueResult GlicWayfindingController::MaybeCountCue(
    bool promotions_disabled,
    bool button_shown,
    bool button_can_cue,
    bool promo_showing) {
  WayfindingCueResult result = CheckCue(promotions_disabled, button_shown,
                                        button_can_cue, promo_showing);
  if (result == WayfindingCueResult::kWouldCue) {
    pref_service_->SetInteger(
        prefs::kGlicWayfindingCueCount,
        pref_service_->GetInteger(prefs::kGlicWayfindingCueCount) + 1);
    pref_service_->SetTime(prefs::kGlicWayfindingLastCueTime,
                           base::Time::Now());
  }
  return result;
}

GlicWayfindingController::SkipState GlicWayfindingController::GetSkipState(
    BrowserWindowInterface& window) const {
  SkipState skip;
#if !BUILDFLAG(IS_ANDROID)
  // The same enterprise policy check User Education makes before any promo.
  PrefService* local_state = g_browser_process->local_state();
  skip.promotions_disabled =
      local_state && !local_state->GetBoolean(::prefs::kPromotionsEnabled);
  // Whether the button is visible in `window`, the same lookup User Education
  // uses to anchor a promo to it.
  BrowserElements* elements = BrowserElements::From(&window);
  skip.button_shown =
      elements && elements->GetElement(kGlicButtonElementId) != nullptr;
  // The WebUI toolbar button can't play the cue.
  GlicButtonController* button_controller = GlicButtonController::From(&window);
  skip.button_can_cue =
      button_controller && button_controller->CanPlayWayfindingCue();
  auto* user_education = BrowserUserEducationInterface::From(&window);
  skip.promo_showing =
      user_education && user_education->IsAnyFeaturePromoActive();
#endif  // !BUILDFLAG(IS_ANDROID)
  return skip;
}

#if !BUILDFLAG(IS_ANDROID)
void GlicWayfindingController::OnTipResult(
    GlicMetricReporter reporter,
    base::WeakPtr<BrowserWindowInterface> window,
    user_education::FeaturePromoResult result) {
  CHECK(std::exchange(pending_tip_, false));
  tip_poll_timer_.Stop();
  base::ScopedClosureRunner release_hold = std::move(open_look_hold_);
  const bool tip_shown = static_cast<bool>(result);
  // Only keep `tip_window_` while a tip is actually showing so later events
  // (like reopening Glic) can abort it; when User Education didn't show a tip,
  // clear the pointer once up front so it doesn't linger.
  if (!tip_shown) {
    tip_window_.reset();
  }

  // Decide whether to play the cue. If the window closed, has no active tab, or
  // Glic is already showing on the active tab, skip recording a cue result; if
  // the tip just showed, it is aborted below.
  TabListInterface* tab_list =
      window ? TabListInterface::From(window.get()) : nullptr;
  tabs::TabInterface* tab = tab_list ? tab_list->GetActiveTab() : nullptr;
  const bool can_record = tab && !GlicSidePanelCoordinator::IsShowing(tab);
  bool cue_allowed = false;
  if (can_record && !ShouldPlayCueForTipResult(result)) {
    reporter.RecordEnumeration("Wayfinding.CueResult",
                               WayfindingCueResult::kTipNotShown);
  } else if (can_record) {
    SkipState skip = GetSkipState(*window);
    // If the tip showed and is still active, the promo showing is the tip
    // itself.
    auto* user_education =
        tip_shown ? BrowserUserEducationInterface::From(window.get()) : nullptr;
    if (user_education &&
        user_education->IsFeaturePromoActive(
            feature_engagement::kIPHGlicAskGeminiWayfindingFeature)) {
      skip.promo_showing = false;
    }
    cue_allowed =
        RecordCueResult(reporter, skip.promotions_disabled, skip.button_shown,
                        skip.button_can_cue, skip.promo_showing);
  }

  if (cue_allowed) {
    if (auto* button_controller = GlicButtonController::From(window.get())) {
      button_controller->PlayWayfindingCue();
    }
  } else if (tip_shown) {
    // Abort the tip when no cue plays (the window closed or has no active tab,
    // Glic is showing, or a cap/skip blocked it) so a tip is never left showing
    // on its own. `AbortTip()` also resets `tip_window_` (and skips aborting if
    // the window already closed).
    AbortTip();
  }
}

void GlicWayfindingController::HoldOpenLook(
    GlicButtonController& button_controller) {
  open_look_hold_.RunAndReset();
  button_controller.SetHoldingWayfindingOpenLook(true);
  open_look_hold_.ReplaceClosure(base::BindOnce(
      [](base::WeakPtr<GlicButtonController> controller) {
        if (controller) {
          controller->SetHoldingWayfindingOpenLook(false);
        }
      },
      button_controller.GetWeakPtr()));
}

void GlicWayfindingController::DropTipIfAnotherPromoShows(int remaining_polls) {
  auto* user_education =
      tip_window_ ? BrowserUserEducationInterface::From(tip_window_.get())
                  : nullptr;
  const base::Feature& tip =
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature;
  if (!user_education || !user_education->IsFeaturePromoQueued(tip)) {
    return;
  }
  if (user_education->IsAnyFeaturePromoActive() || remaining_polls <= 0) {
    // Runs `OnTipResult()`, which records `kTipNotShown`.
    user_education->AbortFeaturePromo(tip);
    return;
  }
  tip_poll_timer_.Start(
      FROM_HERE, user_education::features::GetPromoControllerPollingInterval(),
      base::BindOnce(&GlicWayfindingController::DropTipIfAnotherPromoShows,
                     base::Unretained(this), remaining_polls - 1));
}

void GlicWayfindingController::CancelPendingTip() {
  const bool was_pending = std::exchange(pending_tip_, false);
  tip_poll_timer_.Stop();
  // User Education posts a dropped tip's result, which must not resolve a
  // newer tip.
  tip_result_weak_ptr_factory_.InvalidateWeakPtrs();
  // Drop the tip if it's still queued or just showed before its callback ran,
  // so it can't stay up after the close it was for no longer applies.
  if (was_pending) {
    AbortTip();
  }
  open_look_hold_.RunAndReset();
}

void GlicWayfindingController::AbortTip() {
  if (auto window = std::exchange(tip_window_, nullptr)) {
    if (auto* user_education =
            BrowserUserEducationInterface::From(window.get())) {
      user_education->AbortFeaturePromo(
          feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
    }
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
