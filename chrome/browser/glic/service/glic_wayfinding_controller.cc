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

#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/browser_ui/glic_button_controller.h"
#include "chrome/browser/glic/common/instance_independent_hotkey_manager.h"
#include "chrome/browser/glic/glic_hotkey.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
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

// Asks User Education to show the Ask Gemini Wayfinding tip in `window`. User
// Education decides whether the tip shows.
void MaybeShowWayfindingTip(BrowserWindowInterface& window) {
  auto* user_education = BrowserUserEducationInterface::From(&window);
  if (!user_education) {
    return;
  }
  user_education::FeaturePromoParams params(
      feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
  SetWayfindingTipText(window, params);
  user_education->MaybeShowFeaturePromo(std::move(params));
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

void GlicWayfindingController::OnInvoke(mojom::InvocationSource source) {
  if (!was_opened_before_ &&
      pref_service_->GetInteger(prefs::kGlicWayfindingFirstInvocationSource) ==
          std::to_underlying(mojom::InvocationSource::kUnsupported)) {
    pref_service_->SetInteger(prefs::kGlicWayfindingFirstInvocationSource,
                              std::to_underlying(source));
  }
  if (IsSelfStartedOpen(source)) {
    pref_service_->SetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen, true);
  }
}

void GlicWayfindingController::OnToggleWhileShowing(
    mojom::InvocationSource source) {
  if (IsSelfStartedOpen(source)) {
    pref_service_->SetBoolean(prefs::kGlicWayfindingUsedSelfStartedOpen, true);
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
  if (!RecordCueResult(reporter, skip.promotions_disabled, skip.button_shown,
                       skip.button_can_cue, skip.promo_showing)) {
    return;
  }
  if (!features::kGlicAskGeminiWayfindingShowUi.Get()) {
    pref_service_->SetBoolean(prefs::kGlicWayfindingCuesCountedWithoutUi, true);
    return;
  }
  button_controller->PlayWayfindingCue();
  // The tip is for closing the panel or its tab, or opening a new tab page,
  // once the user has sent a prompt.
  if ((closed_by_user || IsOnNewlyOpenedNewTabPage(window)) &&
      pref_service_->HasPrefPath(prefs::kGlicLastPromptTime)) {
    tip_window_ = window.GetWeakPtr();
    MaybeShowWayfindingTip(window);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void GlicWayfindingController::OnPanelShown() {
#if !BUILDFLAG(IS_ANDROID)
  // Don't report the feature as used: that would stop the tip from ever
  // showing, since every Wayfinding user opens Glic before the tip.
  if (auto window = std::exchange(tip_window_, nullptr)) {
    if (auto* user_education =
            BrowserUserEducationInterface::From(window.get())) {
      user_education->AbortFeaturePromo(
          feature_engagement::kIPHGlicAskGeminiWayfindingFeature);
    }
  }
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

WayfindingCueResult GlicWayfindingController::MaybeCountCue(
    bool promotions_disabled, bool button_shown, bool button_can_cue,
    bool promo_showing) {
  if (!IsEligible()) {
    return WayfindingCueResult::kNotEligible;
  }
  int cue_count = pref_service_->GetInteger(prefs::kGlicWayfindingCueCount);
  if (cue_count >= kMaxCuesPerProfile) {
    return WayfindingCueResult::kProfileCapReached;
  }
  const base::Time now = base::Time::Now();
  if (now - pref_service_->GetTime(prefs::kGlicWayfindingLastCueTime) <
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
  pref_service_->SetInteger(prefs::kGlicWayfindingCueCount, cue_count + 1);
  pref_service_->SetTime(prefs::kGlicWayfindingLastCueTime, now);
  return WayfindingCueResult::kWouldCue;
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

}  // namespace glic
