// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/editor_mediator.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "ash/constants/ash_pref_names.h"
#include "ash/shell.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_offset_string_conversions.h"
#include "chrome/browser/ash/input_method/editor_consent_enums.h"
#include "chrome/browser/ash/input_method/editor_geolocation_provider.h"
#include "chrome/browser/ash/input_method/editor_metrics_enums.h"
#include "chrome/browser/ash/input_method/editor_metrics_recorder.h"
#include "chrome/browser/ash/input_method/editor_query_context.h"
#include "chrome/browser/ash/input_method/editor_text_query_from_manta.h"
#include "chrome/browser/ash/input_method/editor_text_query_from_memory.h"
#include "chrome/browser/ash/input_method/editor_text_query_provider.h"
#include "chrome/browser/ash/input_method/editor_transition_enums.h"
#include "chrome/browser/ash/magic_boost/magic_boost_controller.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ui/webui/ash/mako/mako_bubble_coordinator.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/editor_menu/public/cpp/editor_consent_status.h"
#include "chromeos/ash/components/editor_menu/public/cpp/editor_helpers.h"
#include "chromeos/ash/components/editor_menu/public/cpp/editor_mode.h"
#include "chromeos/ash/components/editor_menu/public/cpp/editor_text_selection_mode.h"
#include "chromeos/components/magic_boost/public/cpp/magic_boost_state.h"
#include "ui/base/ime/ash/ime_bridge.h"
#include "ui/base/ime/ash/text_input_target.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/display/screen.h"
#include "ui/display/tablet_state.h"

namespace ash::input_method {
namespace {

constexpr std::u16string_view kAnnouncementViewName = u"Orca";

std::optional<orca::mojom::ContextPtr> CreateContext(const std::u16string& text,
                                                     gfx::Range range) {
  std::vector<size_t> offsets = {range.start(), range.end()};

  const std::string text_utf8 =
      base::UTF16ToUTF8AndAdjustOffsets(text, &offsets);

  // In some rare cases such as crbug.com/425874277, the utf16 to utf8 conversion is not
  // successful.
  if (offsets[0] == std::u16string::npos ||
      offsets[1] == std::u16string::npos) {
    LOG(ERROR) << "The selection range is not valid";
    return std::nullopt;
  }

  auto context = orca::mojom::Context::New();

  context->surrounding_text = orca::mojom::SurroundingText::New(
      text_utf8, gfx::Range(offsets[0], offsets[1]));

  return context;
}

magic_boost::TransitionAction ConvertToMagicBoostTransitionAction(
    EditorNoticeTransitionAction action) {
  switch (action) {
    case EditorNoticeTransitionAction::kDoNothing:
      return magic_boost::TransitionAction::kDoNothing;
    case EditorNoticeTransitionAction::kShowEditorPanel:
      return magic_boost::TransitionAction::kShowEditorPanel;
  }
}

}  // namespace

EditorMediator::EditorMediator(
    const ApplicationLocaleStorage* application_locale_storage,
    Profile* profile,
    manta::MantaService* manta_service,
    std::unique_ptr<EditorGeolocationProvider> editor_geolocation_provider)
    : application_locale_storage_(CHECK_DEREF(application_locale_storage)),
      profile_(profile),
      manta_service_(CHECK_DEREF(manta_service)),
      panel_manager_(this),
      mako_bubble_coordinator_(
          &application_locale_storage_.get(),
          // Unretained is safe: `mako_bubble_coordinator_` is owned by `this`
          // and does not run the callback after it is destroyed.
          base::BindRepeating(&EditorMediator::OnMakoUIClosed,
                              base::Unretained(this))),
      editor_context_(this, this, std::move(editor_geolocation_provider)),
      editor_switch_(std::make_unique<EditorSwitch>(this,
                                                    profile,
                                                    manta_service,
                                                    &editor_context_)),
      metrics_recorder_(
          std::make_unique<EditorMetricsRecorder>(&editor_context_,
                                                  GetEditorOpportunityMode())),
      consent_store_(
          std::make_unique<EditorConsentStore>(profile->GetPrefs(),
                                               metrics_recorder_.get())),
      announcer_(kAnnouncementViewName) {
  editor_context_.OnTabletModeUpdated(display::Screen::Get()->InTabletMode());
}

EditorMediator::~EditorMediator() = default;

void EditorMediator::BindEditorClient(
    mojo::PendingReceiver<orca::mojom::EditorClient> pending_receiver) {
  if (IsServiceConnected()) {
    service_connection_->editor_client_connector()->BindEditorClient(
        std::move(pending_receiver));
  }
}

void EditorMediator::OnEditorServiceConnected(bool is_connection_successful) {}

bool EditorMediator::IsServiceConnected() {
  return editor_service_connector_ && editor_service_connector_->IsBound() &&
         service_connection_;
}

void EditorMediator::ResetEditorConnections() {
  if (editor_service_connector_) {
    service_connection_ = std::make_unique<ServiceConnection>(
        CHECK_DEREF(ash::AnnotatedAccountId::Get(profile_)), this,
        metrics_recorder_.get(), editor_service_connector_.get());
    panel_manager_.BindEditorClient();
  }
}

void EditorMediator::OnContextUpdated() {
  editor_switch_->OnContextUpdated();
}

void EditorMediator::OnImeChange(std::string_view engine_id) {
  if (service_connection_) {
    ResetEditorConnections();
  }
}

std::optional<ukm::SourceId> EditorMediator::GetUkmSourceId() {
  TextInputTarget* text_input = IMEBridge::Get()->GetInputContextHandler();
  if (!text_input) {
    return std::nullopt;
  }

  ukm::SourceId source_id = text_input->GetClientSourceForMetrics();
  if (source_id == ukm::kInvalidSourceId) {
    return std::nullopt;
  }
  return source_id;
}

void EditorMediator::OnFocus(int context_id) {
  if (mako_bubble_coordinator_.IsShowingUI() ||
      panel_manager_.IsEditorMenuVisible()) {
    return;
  }

  if (IsAllowedForUse() && !editor_service_connector_) {
    editor_service_connector_ = std::make_unique<EditorServiceConnector>(
        &application_locale_storage_.get(), &editor_context_);
    ResetEditorConnections();
  }

  if (IsServiceConnected()) {
    service_connection_->system_actuator()->OnFocus(context_id);
  }
}

void EditorMediator::OnBlur() {
  if (mako_bubble_coordinator_.IsShowingUI() ||
      panel_manager_.IsEditorMenuVisible()) {
    return;
  }
}

void EditorMediator::OnActivateIme(std::string_view engine_id) {
  editor_context_.OnActivateIme(engine_id);

  if (IsServiceConnected()) {
    ResetEditorConnections();
  }
}

void EditorMediator::OnDisplayTabletStateChanged(display::TabletState state) {
  switch (state) {
    case display::TabletState::kInClamshellMode:
      editor_context_.OnTabletModeUpdated(/*tablet_mode_enabled=*/false);
      break;
    case display::TabletState::kEnteringTabletMode:
      editor_context_.OnTabletModeUpdated(/*tablet_mode_enabled=*/true);
      if (mako_bubble_coordinator_.IsShowingUI()) {
        mako_bubble_coordinator_.CloseUI();
      }
      break;
    case display::TabletState::kInTabletMode:
    case display::TabletState::kExitingTabletMode:
      break;
  }
}

void EditorMediator::OnSurroundingTextChanged(const std::u16string& text,
                                              gfx::Range selection_range) {
  if (mako_bubble_coordinator_.IsShowingUI() ||
      panel_manager_.IsEditorMenuVisible()) {
    return;
  }

  surrounding_text_ = {.text = text, .selection_range = selection_range};
}

void EditorMediator::Announce(const std::u16string& message) {
  announcer_.Announce(message);
}

void EditorMediator::ProcessConsentAction(ConsentAction consent_action) {
  consent_store_->ProcessConsentAction(consent_action);
}

void EditorMediator::ShowUI() {
  mako_bubble_coordinator_.ShowUI();
}

void EditorMediator::CloseUI() {
  mako_bubble_coordinator_.CloseUI();
}

void EditorMediator::ContinueEditingAfterConsent() {
  // Requested by the editor service, not by browser UI. Do not treat this as
  // the user starting the editing flow.
  HandleTriggerInternal(/*preset_query_id=*/std::nullopt,
                        /*freeform_text=*/std::nullopt,
                        /*user_initiated=*/false);
}

size_t EditorMediator::GetSelectedTextLength() {
  return surrounding_text_.selection_range.length();
}

base::WeakPtr<ui::TextInputClient> EditorMediator::TakeInsertionTarget() {
  // Text is accepted only after the user opened the editor UI for the current
  // request. The target may already be captured before that, e.g. while the
  // context menu or QuickInsert is shown.
  if (!insertion_armed_) {
    return nullptr;
  }
  return std::exchange(insertion_target_, nullptr);
}

void EditorMediator::OnEditorModeChanged(
    chromeos::editor_menu::EditorMode mode) {
  panel_manager_.NotifyEditorModeChanged(mode);
}

void EditorMediator::OnPromoCardDeclined() {
  consent_store_->ProcessPromoCardAction(PromoCardAction::kDecline);
}

void EditorMediator::HandleTrigger(
    std::optional<std::string_view> preset_query_id,
    std::optional<std::string_view> freeform_text) {
  HandleTriggerInternal(preset_query_id, freeform_text,
                        /*user_initiated=*/true);
}

void EditorMediator::ShowNotice(
    EditorNoticeTransitionAction transition_action) {
  if (chromeos::MagicBoostState::Get()->IsUserEligibleForGenAIFeatures()) {
    ash::MagicBoostController::Get()->ShowDisclaimerUi(
        display::Screen::Get()->GetPrimaryDisplay().id(),
        ConvertToMagicBoostTransitionAction(transition_action),
        magic_boost::OptInFeatures::kOrcaAndHmr);
    return;
  }

  if (IsServiceConnected()) {
    service_connection_->system_actuator()->SetNoticeTransitionAction(
        transition_action);
  }

  mako_ui_request_id_ = request_id_;
  consent_ui_shown_for_request_ = true;
  mako_bubble_coordinator_.LoadConsentUI(profile_);
}

void EditorMediator::CacheContext() {
  OnTextFieldContextualInfoChanged(GetTextFieldContextualInfo());

  // A new user request starts. Forget anything left from a previous one.
  CancelRequest();
  ++request_id_;
  if (TextInputTarget* input = IMEBridge::Get()->GetInputContextHandler()) {
    ui::InputMethod* input_method = input->GetInputMethod();
    ui::TextInputClient* client =
        input_method ? input_method->GetTextInputClient() : nullptr;
    if (client) {
      insertion_target_ = client->AsWeakPtr();
    }
  }

  mako_bubble_coordinator_.CacheContextCaretBounds();

  size_t non_whitespace_selected_text_length =
      chromeos::editor_helpers::NonWhitespaceAndSymbolsLength(
          surrounding_text_.text, surrounding_text_.selection_range);

  auto context =
      CreateContext(surrounding_text_.text, surrounding_text_.selection_range);

  EditorTextSelection text_selection = {
      .is_valid_selection = (context != std::nullopt),
      .non_whitespace_selected_text_length =
          non_whitespace_selected_text_length,
  };

  editor_context_.OnTextSelectionChanged(text_selection);

  if (IsServiceConnected() && context.has_value()) {
    service_connection_->editor_event_proxy()->OnSurroundingTextChanged(
        std::move(context.value()));
  }
}

void EditorMediator::FetchAndUpdateInputContextForTesting() {
  OnTextFieldContextualInfoChanged(GetTextFieldContextualInfo());
}

EditorMediator::ServiceConnection::ServiceConnection(
    const AccountId& account_id,
    EditorMediator* mediator,
    EditorMetricsRecorder* metrics_recorder,
    EditorServiceConnector* service_connector) {
  mojo::PendingAssociatedRemote<orca::mojom::SystemActuator>
      system_actuator_remote;
  mojo::PendingAssociatedRemote<orca::mojom::TextQueryProvider>
      text_query_provider_remote;
  mojo::PendingAssociatedReceiver<orca::mojom::EditorClientConnector>
      editor_client_connector_receiver;
  mojo::PendingAssociatedReceiver<orca::mojom::EditorEventSink>
      editor_event_sink_receiver;

  system_actuator_ = std::make_unique<EditorSystemActuator>(
      account_id, system_actuator_remote.InitWithNewEndpointAndPassReceiver(),
      mediator);
  text_query_provider_ = std::make_unique<EditorTextQueryProvider>(
      text_query_provider_remote.InitWithNewEndpointAndPassReceiver(),
      metrics_recorder,
      std::make_unique<EditorTextQueryFromManta>(
          &mediator->manta_service_.get()));
  editor_client_connector_ = std::make_unique<EditorClientConnector>(
      editor_client_connector_receiver.InitWithNewEndpointAndPassRemote());
  editor_event_proxy_ = std::make_unique<EditorEventProxy>(
      editor_event_sink_receiver.InitWithNewEndpointAndPassRemote());

  service_connector->BindEditor(std::move(editor_client_connector_receiver),
                                std::move(editor_event_sink_receiver),
                                std::move(system_actuator_remote),
                                std::move(text_query_provider_remote));
}

EditorMediator::ServiceConnection::~ServiceConnection() = default;

EditorEventProxy* EditorMediator::ServiceConnection::editor_event_proxy() {
  return editor_event_proxy_.get();
}

EditorClientConnector*
EditorMediator::ServiceConnection::editor_client_connector() {
  return editor_client_connector_.get();
}

EditorTextQueryProvider*
EditorMediator::ServiceConnection::text_query_provider() {
  return text_query_provider_.get();
}

EditorSystemActuator* EditorMediator::ServiceConnection::system_actuator() {
  return system_actuator_.get();
}

void EditorMediator::OnTextFieldContextualInfoChanged(
    const TextFieldContextualInfo& info) {
  editor_context_.OnInputContextUpdated(
      IMEBridge::Get()->GetCurrentInputContext(), info);

  if (IsServiceConnected()) {
    service_connection_->system_actuator()->OnInputContextUpdated(info.tab_url);
  }
}

void EditorMediator::OnMakoUIClosed() {
  // The UI for the request has gone away. If the user inserted a result, the
  // target was already taken. Otherwise the user cancelled the request. Ignore
  // UIs of a previous request, which may be closed after a new request
  // started.
  CancelRequestIfCurrent(mako_ui_request_id_);
}

void EditorMediator::CancelRequest() {
  insertion_target_ = nullptr;
  insertion_armed_ = false;
  request_handed_off_ = false;
  consent_ui_shown_for_request_ = false;
}

void EditorMediator::CancelRequestIfCurrent(uint64_t request_id) {
  if (request_id == request_id_) {
    CancelRequest();
  }
}

void EditorMediator::HandleTriggerInternal(
    std::optional<std::string_view> preset_query_id,
    std::optional<std::string_view> freeform_text,
    bool user_initiated) {
  metrics_recorder_->SetTone(preset_query_id, freeform_text);

  EditorQueryContext active_query_context =
      query_context_.has_value()
          ? EditorQueryContext{query_context_->preset_query_id,
                               query_context_->freeform_text}
          : EditorQueryContext{preset_query_id, freeform_text};

  const chromeos::editor_menu::EditorMode mode = GetEditorMode();
  if (user_initiated &&
      mode != chromeos::editor_menu::EditorMode::kHardBlocked &&
      mode != chromeos::editor_menu::EditorMode::kSoftBlocked) {
    // The user started the editing flow for the current request in browser
    // UI. It is now handled by the editor UI or the consent UI.
    request_handed_off_ = true;
  }

  switch (mode) {
    case chromeos::editor_menu::EditorMode::kRewrite:
      mako_ui_request_id_ = request_id_;
      mako_bubble_coordinator_.LoadEditorUI(
          profile_, MakoEditorMode::kRewrite,
          /*can_fallback_to_center_position=*/true,
          /*feedback_enabled=*/CanAccessFeedback(),
          active_query_context.preset_query_id,
          active_query_context.freeform_text);
      query_context_.reset();
      metrics_recorder_->LogEditorState(EditorStates::kNativeRequest);
      // Accept an insertion only if the user started this request. If the
      // editor service opens the editor UI, the consent UI must have been
      // shown for this request as well.
      insertion_armed_ = request_handed_off_ &&
                         (user_initiated || consent_ui_shown_for_request_);
      break;
    case chromeos::editor_menu::EditorMode::kWrite:
      mako_ui_request_id_ = request_id_;
      mako_bubble_coordinator_.LoadEditorUI(
          profile_, MakoEditorMode::kWrite,
          /*can_fallback_to_center_position=*/true,
          /*feedback_enabled=*/CanAccessFeedback(),
          active_query_context.preset_query_id,
          active_query_context.freeform_text);
      query_context_.reset();
      metrics_recorder_->LogEditorState(EditorStates::kNativeRequest);
      // Accept an insertion only if the user started this request. If the
      // editor service opens the editor UI, the consent UI must have been
      // shown for this request as well.
      insertion_armed_ = request_handed_off_ &&
                         (user_initiated || consent_ui_shown_for_request_);
      break;
    case chromeos::editor_menu::EditorMode::kConsentNeeded:
      query_context_ = EditorQueryContext(/*preset_query_id=*/preset_query_id,
                                          /*freeform_text=*/freeform_text);
      ShowNotice(EditorNoticeTransitionAction::kShowEditorPanel);
      metrics_recorder_->LogEditorState(EditorStates::kConsentScreenImpression);
      break;
    case chromeos::editor_menu::EditorMode::kHardBlocked:
    case chromeos::editor_menu::EditorMode::kSoftBlocked:
      mako_bubble_coordinator_.CloseUI();
  }
}

bool EditorMediator::IsAllowedForUse() {
  return editor_switch_->IsAllowedForUse();
}

bool EditorMediator::CanAccessFeedback() {
  return editor_switch_->IsFeedbackEnabled();
}

bool EditorMediator::CanShowNoticeBanner() const {
  return editor_switch_->CanShowNoticeBanner();
}

chromeos::editor_menu::EditorMode EditorMediator::GetEditorMode() const {
  if (editor_mode_override_for_testing_.has_value()) {
    return *editor_mode_override_for_testing_;
  }
  return editor_switch_->GetEditorMode();
}

chromeos::editor_menu::EditorTextSelectionMode
EditorMediator::GetEditorTextSelectionMode() const {
  return editor_switch_->GetEditorTextSelectionMode();
}

chromeos::editor_menu::EditorConsentStatus EditorMediator::GetConsentStatus()
    const {
  return consent_store_->GetConsentStatus();
}

EditorMetricsRecorder* EditorMediator::GetMetricsRecorder() {
  return metrics_recorder_.get();
}

EditorOpportunityMode EditorMediator::GetEditorOpportunityMode() const {
  return editor_switch_->GetEditorOpportunityMode();
}

std::vector<EditorBlockedReason> EditorMediator::GetBlockedReasons() const {
  return editor_switch_->GetBlockedReasons();
}

void EditorMediator::Shutdown() {
  // Note that this method is part of the two-phase shutdown completed by a
  // KeyedService. This method is invoked as the first phase, and is called
  // prior to the destruction of the keyed profile (this allows us to cleanup
  // any resources that depend on a valid profile instance - ie WebUI). The
  // second phase is the destruction of the eKeyedService itself.
  mako_bubble_coordinator_.CloseUI();
  profile_ = nullptr;
  consent_store_ = nullptr;
  editor_switch_ = nullptr;
}

bool EditorMediator::SetTextQueryProviderResponseForTesting(
    const std::vector<std::string>& mock_results) {
  if (!IsServiceConnected()) {
    return false;
  }
  service_connection_->text_query_provider()->SetProvider(
      std::make_unique<EditorTextQueryFromMemory>(mock_results));  // IN-TEST
  return true;
}

void EditorMediator::OverrideEditorModeForTesting(
    chromeos::editor_menu::EditorMode editor_mode) {
  editor_mode_override_for_testing_ = editor_mode;
}

}  // namespace ash::input_method
