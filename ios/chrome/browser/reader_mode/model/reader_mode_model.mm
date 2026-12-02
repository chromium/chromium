// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_model.h"

#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_panel_item_configuration.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/web/public/web_state.h"

namespace {

// Calls `callback` with the appropriate ContextualPanelItemConfiguration object
// depending on the value of `current_page_supports_reader_mode`.
void HandleCurrentPageIsDistillableResult(
    base::WeakPtr<web::WebState> web_state,
    ReaderModeModel::FetchConfigurationForWebStateCallback callback,
    std::optional<bool> current_page_supports_reader_mode) {
  GeminiTabHelper* gemini_tab_helper =
      web_state ? GeminiTabHelper::FromWebState(web_state.get()) : nullptr;
  // Ensures that the Reader Mode omnibox large entrypoint impression isn't
  // counted.
  if (gemini_tab_helper &&
      gemini_tab_helper->ShouldPreventContextualPanelEntryPoint()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr));
    return;
  }

  std::unique_ptr<ContextualPanelItemConfiguration> configuration;
  if (web_state && current_page_supports_reader_mode &&
      *current_page_supports_reader_mode) {
    configuration =
        std::make_unique<ReaderModePanelItemConfiguration>(web_state.get());
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(configuration)));
}

}  // namespace

ReaderModeModel::ReaderModeModel(PrefService& pref_service)
    : pref_service_(pref_service) {}

ReaderModeModel::~ReaderModeModel() = default;

void ReaderModeModel::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void ReaderModeModel::FetchConfigurationForWebState(
    web::WebState* web_state,
    FetchConfigurationForWebStateCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // This is called on DidFinishNavigation. Reader mode is also doing tasks in
  // DidFinishNavigation so post the task to ensure Reader Mode is ready.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ReaderModeModel::DelayedFetchConfigurationForWebState,
                     weak_ptr_factory_.GetWeakPtr(), web_state->GetWeakPtr(),
                     std::move(callback)));
}

void ReaderModeModel::DelayedFetchConfigurationForWebState(
    base::WeakPtr<web::WebState> web_state,
    FetchConfigurationForWebStateCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_state || web_state->IsBeingDestroyed()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr));
    return;
  }
  ReaderModeTabHelper* reader_mode_tab_helper =
      ReaderModeTabHelper::FromWebState(web_state.get());
  if (!reader_mode_tab_helper ||
      !pref_service_->GetBoolean(prefs::kIosReaderModeShowAvailability)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), nullptr));
    return;
  }
  reader_mode_tab_helper->FetchLastCommittedUrlDistillabilityResult(
      base::BindOnce(&HandleCurrentPageIsDistillableResult, web_state,
                     std::move(callback)));
}
