// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/ash/mako/mako_bubble_coordinator.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/strings/grit/ash_strings.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/string_util.h"
#include "base/strings/to_string.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/ash/mako/mako_consent_view.h"
#include "chrome/browser/ui/webui/ash/mako/mako_rewrite_view.h"
#include "chrome/browser/ui/webui/ash/mako/mako_ui.h"
#include "chrome/browser/ui/webui/ash/mako/url_constants.h"
#include "chrome/grit/orca_resources.h"
#include "chrome/grit/orca_resources_map.h"
#include "chromeos/components/magic_boost/public/cpp/magic_boost_state.h"
#include "chromeos/constants/chromeos_features.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "content/public/common/url_constants.h"
#include "net/base/url_util.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view_utils.h"

namespace ash {

namespace {

std::string_view ToOrcaModeParamValue(MakoEditorMode mode) {
  return mode == MakoEditorMode::kWrite ? kOrcaWriteMode : kOrcaRewriteMode;
}

}  // namespace

MakoBubbleCoordinator::MakoBubbleCoordinator(
    const ApplicationLocaleStorage* application_locale_storage,
    base::RepeatingClosure on_ui_closed)
    : application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      on_ui_closed_(std::move(on_ui_closed)) {}

MakoBubbleCoordinator::~MakoBubbleCoordinator() {
  // Do not notify about UIs closing while `this` is being destroyed.
  weak_ptr_factory_.InvalidateWeakPtrs();
  CloseUI();
}

void MakoBubbleCoordinator::LoadConsentUI(Profile* profile) {
  const uint64_t ui_id = ++current_ui_id_;

  GURL url = net::AppendOrReplaceQueryParameter(
      GURL(kChromeUIMakoPrivacyURL), kOrcaHostLanguageParamKey,
      application_locale_storage_->GetTag().tag_string());

  contents_wrapper_ = std::make_unique<WebUIContentsWrapperT<MakoUntrustedUI>>(
      url, profile, IDS_ACCNAME_ORCA);
  auto view = std::make_unique<MakoConsentView>(contents_wrapper_.get(),
                                                context_caret_bounds_);
  view->RegisterWindowClosingCallback(
      base::BindOnce(&MakoBubbleCoordinator::OnUIClosing,
                     weak_ptr_factory_.GetWeakPtr(), ui_id));
  views::BubbleDialogDelegateView::CreateBubble(std::move(view));
}

void MakoBubbleCoordinator::LoadEditorUI(
    Profile* profile,
    MakoEditorMode mode,
    bool can_fallback_to_center_position,
    bool feedback_enabled,
    std::optional<std::string_view> preset_query_id,
    std::optional<std::string_view> freeform_text) {
  // Update the ID before closing the previous UI, so that the previous UI
  // closing is not reported as the new UI closing.
  const uint64_t ui_id = ++current_ui_id_;

  if (IsShowingUI()) {
    contents_wrapper_->CloseUI();
  }

  GURL url = net::AppendOrReplaceQueryParameter(GURL(kChromeUIMakoOrcaURL),
                                                kOrcaModeParamKey,
                                                ToOrcaModeParamValue(mode));
  url = net::AppendOrReplaceQueryParameter(url, kOrcaPresetParamKey,
                                           preset_query_id);
  url = net::AppendOrReplaceQueryParameter(url, kOrcaFreeformParamKey,
                                           freeform_text);
  url = net::AppendOrReplaceQueryParameter(
      url, kOrcaHostLanguageParamKey,
      application_locale_storage_->GetTag().tag_string());
  url = net::AppendOrReplaceQueryParameter(url, kOrcaFeedbackEnabledParamKey,
                                           base::ToString(feedback_enabled));
  auto* magic_boost_state = chromeos::MagicBoostState::Get();
  url = net::AppendOrReplaceQueryParameter(
      url, kOrcaMagicBoostParamKey,
      magic_boost_state && magic_boost_state->IsUserEligibleForGenAIFeatures()
          ? "true"
          : "false");

  if (base::FeatureList::IsEnabled(ash::features::kOrcaResizingSupport)) {
    url = net::AppendOrReplaceQueryParameter(url, kOrcaResizingEnabledParamKey,
                                             "true");
  }

  contents_wrapper_ = std::make_unique<WebUIContentsWrapperT<MakoUntrustedUI>>(
      url, profile, IDS_ACCNAME_ORCA,
      /*esc_closes_ui=*/false);
  auto view = std::make_unique<MakoRewriteView>(
      contents_wrapper_.get(), context_caret_bounds_,
      can_fallback_to_center_position);
  // The editor UI may be closed in various ways: by the UI itself, by the
  // system, or by the bubble losing activation. Get notified in all cases.
  view->RegisterWindowClosingCallback(
      base::BindOnce(&MakoBubbleCoordinator::OnUIClosing,
                     weak_ptr_factory_.GetWeakPtr(), ui_id));
  views::BubbleDialogDelegateView::CreateBubble(std::move(view));
}

void MakoBubbleCoordinator::ShowUI() {
  if (contents_wrapper_) {
    contents_wrapper_->ShowUI();
  }
}

void MakoBubbleCoordinator::CloseUI() {
  if (contents_wrapper_) {
    contents_wrapper_->CloseUI();
    contents_wrapper_ = nullptr;
  }
}

bool MakoBubbleCoordinator::IsShowingUI() const {
  // TODO(b/301518440): To accurately check if the bubble is open, detect when
  // the JS has finished loading instead of checking this pointer.
  return contents_wrapper_ != nullptr &&
         contents_wrapper_->GetHost() != nullptr;
}

void MakoBubbleCoordinator::CacheContextCaretBounds() {
  const ui::InputMethod* input_method =
      IMEBridge::Get()->GetInputContextHandler()->GetInputMethod();
  if (input_method && input_method->GetTextInputClient()) {
    context_caret_bounds_ =
        input_method->GetTextInputClient()->GetCaretBounds();
  }
}

void MakoBubbleCoordinator::OnUIClosing(uint64_t ui_id) {
  // Ignore UIs that were already replaced by another UI.
  if (ui_id != current_ui_id_) {
    return;
  }
  on_ui_closed_.Run();
}

}  // namespace ash
