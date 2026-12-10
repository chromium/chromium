// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"

#include <memory>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/views/widget/widget.h"

OmniboxPopupViewWebUI::OmniboxPopupViewWebUI(
    OmniboxView* omnibox_view,
    OmniboxController* controller,
    LocationBar* location_bar,
    std::unique_ptr<OmniboxPopupHost> popup_host)
    : OmniboxPopupView(controller),
      omnibox_view_(omnibox_view),
      location_bar_(location_bar),
      popup_host_(std::move(popup_host)) {
  CHECK(popup_host_);
  controller->edit_model()->set_popup_view(this);
  edit_model_observation_.Observe(controller->edit_model());
}

OmniboxPopupViewWebUI::~OmniboxPopupViewWebUI() {
  controller()->edit_model()->set_popup_view(nullptr);
}

bool OmniboxPopupViewWebUI::IsOpen() const {
  return popup_host_->IsShown();
}

OmniboxPopupHost* OmniboxPopupViewWebUI::popup_host() const {
  return popup_host_.get();
}

void OmniboxPopupViewWebUI::InvalidateLine(size_t line) {}

void OmniboxPopupViewWebUI::UpdatePopupAppearance() {
  const AutocompleteResult& result =
      controller()->autocomplete_controller()->result();
  // Without matches, the popup can still show AskG chips or the "+" button,
  // e.g. in Incognito, where there are no zero-prefix suggestions. The "Show AI
  // Mode button" setting also controls the "+" button.
  // TODO(crbug.com/498556249): WebUI decides whether chips and the "+" button
  // actually show, so the popup can be empty if none show (e.g. if the "+"
  // button has no allowed inputs).
  // TODO(crbug.com/555355466): Refactor the chip handling here after the
  // omnibox simplification code paths are removed.
  const bool shows_chips_or_context_button =
      result.show_popup_without_matches() &&
      (omnibox::kAskGShowChip.Get() ||
       location_bar_->GetProfile()->GetPrefs()->GetBoolean(
           omnibox::kShowAiModeOmniboxButton));
  const bool should_be_visible =
      controller()->popup_state_manager()->popup_state() !=
          OmniboxPopupState::kAim &&
      (!result.empty() || shows_chips_or_context_button) &&
      !omnibox_view_->IsImeShowingPopup();

  if (!should_be_visible) {
    popup_host_->Hide();
    // Update the popup state manager that the classic popup is closing.
    // Do this AFTER widget operations. LocationBarView is subscribed to state
    // changes and attempts to call `UpdatePopupAppearance()` again if the
    // widget is open.
    // Only update the state if it's currently kClassic. If it's already
    // transitioning to another state (e.g., kAim), don't override it.
    if (controller()->popup_state_manager()->popup_state() ==
        OmniboxPopupState::kClassic) {
      controller()->popup_state_manager()->SetPopupState(
          OmniboxPopupState::kNone);
    }
  } else {
    const bool was_visible = IsOpen();

    popup_host_->Show();
    if (!was_visible) {
      // Set the request time to now when the popup is first shown. This ensures
      // that latency is measured from the user interaction to show, even if the
      // WebUI was preloaded at startup.
      WebUIContentsPreloadManager::GetInstance()->SetRequestTime(
          popup_host_->GetWebUIContent()->GetWebContents(),
          base::TimeTicks::Now());
    }
    // Update the popup state manager to reflect the appropriate "opened" state.
    controller()->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kClassic);

    if (!was_visible) {
      if (!logged_first_shown_metric_) {
        const base::TimeDelta delta =
            base::TimeTicks::Now() - construction_time();
        logged_first_shown_metric_ = true;
        base::UmaHistogramTimes(
            "Omnibox.Popup.WebUI.ConstructionToFirstShownDuration", delta);
      }
    }

    auto* controller = popup_host_->GetWebUIContent()
                           ->contents_wrapper()
                           ->GetWebUIController();
    if (auto* handler = controller ? controller->omnibox_handler() : nullptr) {
      handler->SetAimButtonVisible(omnibox_view_->AimButtonVisible());
    }
  }
}

void OmniboxPopupViewWebUI::OnContentsChanged() {
  UpdatePopupAppearance();
}

void OmniboxPopupViewWebUI::ProvideButtonFocusHint(size_t line) {
  // TODO(crbug.com/40062053): Not implemented for WebUI omnibox popup yet.
}

void OmniboxPopupViewWebUI::OnDragCanceled() {}

void OmniboxPopupViewWebUI::GetPopupAccessibleNodeData(
    ui::AXNodeData* node_data) const {}

void OmniboxPopupViewWebUI::StepSelection(
    OmniboxPopupSelection::Direction direction,
    OmniboxPopupSelection::Step step) {
  auto* controller =
      popup_host_->GetWebUIContent()->contents_wrapper()->GetWebUIController();
  if (auto* handler = controller ? controller->omnibox_handler() : nullptr) {
    handler->SetAimButtonVisible(omnibox_view_->AimButtonVisible());
    if (!omnibox::ShouldUseWebUIOmniboxFullHandler()) {
      // Full webui omnibox avoids this code path by intentionally excluding
      // the edit model. Use of downcast here seems better than complicating
      // base classes with methods only relevant to the classic omnibox.
      static_cast<WebuiOmniboxHandler*>(handler)->StepSelection(direction,
                                                                step);
    }
  }
}

void OmniboxPopupViewWebUI::OpenCurrentSelection(
    ui::mojom::WindowOpenDisposition disposition) {
  auto* controller =
      popup_host_->GetWebUIContent()->contents_wrapper()->GetWebUIController();
  if (auto* handler = controller ? controller->omnibox_handler() : nullptr) {
    if (!omnibox::ShouldUseWebUIOmniboxFullHandler()) {
      // Full webui omnibox avoids this code path by intentionally excluding
      // the edit model. Use of downcast here seems better than complicating
      // base classes with methods only relevant to the classic omnibox.
      static_cast<WebuiOmniboxHandler*>(handler)->OpenCurrentSelection(
          disposition);
    }
  }
}

bool OmniboxPopupViewWebUI::IsSelectionPopupControlled() const {
  return base::FeatureList::IsEnabled(
             omnibox::kWebUIOmniboxPopupSelectionControl) &&
         IsOpen();
}
