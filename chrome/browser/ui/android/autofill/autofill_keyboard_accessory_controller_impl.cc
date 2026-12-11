// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_keyboard_accessory_controller_impl.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/android/device_info.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/android/preferences/autofill/settings_navigation_helper.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/autofill/ui/ui_util.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/android/autofill/autofill_keyboard_accessory_view.h"
#include "chrome/browser/ui/autofill/autofill_popup_view.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller_utils.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/next_idle_barrier.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/renderer_forms_from_browser_form.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_labels.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/personal_context_metrics.h"
#include "components/autofill/core/browser/metrics/autofill_metrics_util.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/suggestions/suggestion_util.h"
#include "components/autofill/core/browser/ui/autofill_suggestion_delegate.h"
#include "components/autofill/core/browser/ui/popup_open_enums.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/pointer/pointer_device.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

namespace autofill {

namespace {

using FillingSource = ManualFillingController::FillingSource;
using RemovalConfirmationText =
    AutofillKeyboardAccessoryController::RemovalConfirmationText;

bool HasPointerAndHoverSupport() {
  const auto [pointer_types, hover_types] =
      ui::GetAvailablePointerAndHoverTypes();
  return (pointer_types & ui::POINTER_TYPE_FINE) &&
         (hover_types & ui::HOVER_TYPE_HOVER);
}

constexpr std::u16string_view kPasswordLabelSeparator = u" ";
constexpr size_t kMaxBulletCount = 8;
constexpr size_t kMaxDisplayedSources = 5;

constexpr std::u16string_view kHomeAddressManagementUrl =
    u"https://myaccount.google.com/address/"
    u"home?utm_source=chrome&utm_campaign=manage_addresses";
constexpr std::u16string_view kWorkAddressManagementUrl =
    u"https://myaccount.google.com/address/"
    u"work?utm_source=chrome&utm_campaign=manage_addresses";
constexpr std::u16string_view kAccountNameAndEmailManagementUrl =
    u"https://myaccount.google.com/personal-info"
    u"?utm_source=chrome-settings&utm_medium=autofill";

std::u16string ExtractPassword(const std::u16string& label) {
  // `label` is never empty since `Suggestion::labels` must contain a password.
  return label.substr(0, kMaxBulletCount);
}

Suggestion::Text FormatLabelsByFillingProduct(
    const std::u16string& label,
    const std::u16string& additional_label,
    FillingProduct filling_product) {
  switch (filling_product) {
    case FillingProduct::kPassword:
      // The `Suggestion::additional_label` contains the signon_realm or is
      // empty.
      return Suggestion::Text(
          additional_label.empty()
              ? ExtractPassword(label)
              : base::StrCat({additional_label, kPasswordLabelSeparator,
                              ExtractPassword(label)}));
    case FillingProduct::kAddress:
    case FillingProduct::kCreditCard:
    case FillingProduct::kIban:
    case FillingProduct::kAutocomplete:
    case FillingProduct::kMerchantPromoCode:
    case FillingProduct::kCompose:
    case FillingProduct::kAutofillAi:
    case FillingProduct::kLoyaltyCard:
    case FillingProduct::kIdentityCredential:
    case FillingProduct::kDataList:
    case FillingProduct::kOneTimePassword:
    case FillingProduct::kPasskey:
    case FillingProduct::kAtMemory:
    case FillingProduct::kNone:
      return Suggestion::Text(label);
  }
}

// Creates a text label used by the keyboard accessory. For password
// suggestions, constructs the label from the password stored in
// `Suggestion::additional_label` and an optional signon realm stored in
// `Suggestion::labels`. For other suggestions, constructs the label from
// `Suggestion::labels`.
Suggestion::Text CreateLabel(const Suggestion& suggestion) {
  if (suggestion.labels.empty()) {
    return Suggestion::Text();
  }
  // TODO(crbug.com/40221039): Re-consider whether using CHECK is an appropriate
  // way to explicitly regulate what information should be populated for the
  // interface.
  CHECK_EQ(suggestion.labels.size(), 1U);
  CHECK_EQ(suggestion.labels[0].size(), 1U);
  return FormatLabelsByFillingProduct(
      suggestion.labels[0][0].value, suggestion.additional_label,
      GetFillingProductFromSuggestionType(suggestion.type));
}

std::u16string GetAccountEmail(content::WebContents* web_contents) {
  if (!web_contents) {
    return {};
  }
  const std::optional<AccountInfo> account =
      GetPrimaryAccountInfoFromBrowserContext(
          web_contents->GetBrowserContext());
  return account ? base::UTF8ToUTF16(account->GetEmail()) : std::u16string();
}

// Gets the text for a dialog to confirm removing an autocomplete suggestion.
// Returns `true` if the atucomplete entry can be deleted, `false` otherwise.
[[nodiscard]] bool GetAutocompleteRemovalText(
    const std::u16string& value,
    RemovalConfirmationText* removal_text) {
  if (removal_text) {
    removal_text->title = value;
    removal_text->body = l10n_util::GetStringUTF16(
        IDS_AUTOFILL_DELETE_AUTOCOMPLETE_SUGGESTION_CONFIRMATION_BODY);
    removal_text->confirm_button_text =
        l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON);
  }
  return true;
}

// Gets the text for a dialog to confirm removing a credit card suggestion.
// Returns `true` if the card can be deleted, `false` otherwise.
[[nodiscard]] bool GetCreditCardRemovalText(
    const Suggestion::Payload& payload,
    content::WebContents* web_contents,
    RemovalConfirmationText* removal_text) {
  if (!std::holds_alternative<Suggestion::Guid>(payload)) {
    return false;
  }
  PersonalDataManager* pdm = PersonalDataManagerFactory::GetForBrowserContext(
      web_contents->GetBrowserContext());
  const CreditCard* credit_card =
      pdm->payments_data_manager().GetCreditCardByGUID(
          std::get<Suggestion::Guid>(payload).value());
  if (!credit_card || !CreditCard::IsLocalCard(credit_card)) {
    return false;
  }

  if (removal_text) {
    removal_text->title = credit_card->CardNameAndLastFourDigits();
    removal_text->body = l10n_util::GetStringUTF16(
        IDS_AUTOFILL_DELETE_CREDIT_CARD_SUGGESTION_CONFIRMATION_BODY);
    removal_text->confirm_button_text =
        l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON);
  }
  return true;
}

// Gets the text for a dialog to confirm removing an address suggestion.
// The text varies based on the profile type (e.g., local vs. Home/Work).
// Returns `true` if the address profile can be deleted, `false` otherwise.
[[nodiscard]] bool GetAddressRemovalText(
    const Suggestion::Payload& payload,
    const std::u16string& value,
    content::WebContents* web_contents,
    RemovalConfirmationText* removal_text) {
  if (!std::holds_alternative<Suggestion::AutofillProfilePayload>(payload)) {
    return false;
  }
  PersonalDataManager* pdm = PersonalDataManagerFactory::GetForBrowserContext(
      web_contents->GetBrowserContext());
  const AutofillProfile* profile = pdm->address_data_manager().GetProfileByGUID(
      std::get<Suggestion::AutofillProfilePayload>(payload).guid.value());
  if (!profile) {
    return false;
  }

  if (removal_text) {
    switch (profile->record_type()) {
      case AutofillProfile::RecordType::kLocalOrSyncable:
      case AutofillProfile::RecordType::kAccount:
        if (std::u16string street_address =
                profile->GetRawInfo(ADDRESS_HOME_CITY);
            !street_address.empty()) {
          removal_text->title = std::move(street_address);
        } else {
          removal_text->title = value;
        }
        removal_text->body = l10n_util::GetStringUTF16(
            IDS_AUTOFILL_DELETE_PROFILE_SUGGESTION_CONFIRMATION_BODY);
        removal_text->confirm_button_text =
            l10n_util::GetStringUTF16(IDS_AUTOFILL_DELETE_SUGGESTION_BUTTON);
        break;
      case AutofillProfile::RecordType::kAccountHome:
        removal_text->title = l10n_util::GetStringUTF16(
            IDS_AUTOFILL_REMOVE_HOME_PROFILE_SUGGESTION_CONFIRMATION_TITLE);
        removal_text->body = l10n_util::GetStringFUTF16(
            IDS_AUTOFILL_REMOVE_HOME_PROFILE_SUGGESTION_CONFIRMATION_BODY,
            GetAccountEmail(web_contents));
        removal_text->body_link = kHomeAddressManagementUrl;
        removal_text->confirm_button_text =
            l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON);
        break;
      case AutofillProfile::RecordType::kAccountWork:
        removal_text->title = l10n_util::GetStringUTF16(
            IDS_AUTOFILL_REMOVE_WORK_PROFILE_SUGGESTION_CONFIRMATION_TITLE);
        removal_text->body = l10n_util::GetStringFUTF16(
            IDS_AUTOFILL_REMOVE_WORK_PROFILE_SUGGESTION_CONFIRMATION_BODY,
            GetAccountEmail(web_contents));
        removal_text->body_link = kWorkAddressManagementUrl;
        removal_text->confirm_button_text =
            l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON);
        break;
      case AutofillProfile::RecordType::kAccountNameEmail:
        removal_text->title = l10n_util::GetStringUTF16(
            IDS_AUTOFILL_REMOVE_ACCOUNT_NAME_AND_EMAIL_PROFILE_SUGGESTION_CONFIRMATION_TITLE);
        removal_text->body = l10n_util::GetStringFUTF16(
            IDS_AUTOFILL_REMOVE_ACCOUNT_NAME_AND_EMAIL_PROFILE_SUGGESTION_CONFIRMATION_BODY,
            GetAccountEmail(web_contents));
        removal_text->body_link = kAccountNameAndEmailManagementUrl;
        removal_text->confirm_button_text =
            l10n_util::GetStringUTF16(IDS_AUTOFILL_REMOVE_SUGGESTION_BUTTON);
    }
  }
  return true;
}

struct AutofillAiSuggestionDetailsText {
  std::u16string title;
  std::u16string body;
  std::u16string confirm_button_text;
  std::u16string primary_button_text;
};

std::u16string GetAutofillAiSuggestionTitle(
    const EntityInstance& entity,
    const base::i18n::LanguageTag& app_locale) {
  const std::vector<EntityLabel> labels =
      GetLabelsForEntities({&entity},
                           /*attribute_types_to_ignore=*/{},
                           /*only_disambiguating_types=*/true,
                           /*obfuscate_sensitive_types=*/false, app_locale);
  const std::u16string first_disambiguating_label =
      (!labels.empty() && !labels[0].empty()) ? labels[0][0] : std::u16string();

  if (first_disambiguating_label.empty()) {
    return entity.type().GetNameForI18n();
  }
  if (base::i18n::IsRTL()) {
    return base::StrCat({first_disambiguating_label, autofill::kLabelSeparator,
                         entity.type().GetNameForI18n()});
  }
  return base::StrCat({entity.type().GetNameForI18n(),
                       autofill::kLabelSeparator, first_disambiguating_label});
}

// Gets the text for a dialog to confirm suppressing an Autofill AI suggestion.
[[nodiscard]] AutofillAiSuggestionDetailsText
GetAutofillAiSuggestionDetailsText(
    const EntityInstance& entity,
    const base::i18n::LanguageTag& app_locale,
    const std::vector<EntityInstance::PersonalContextRecordTypePayload::Source>&
        sources) {
  CHECK(!sources.empty());
  return AutofillAiSuggestionDetailsText{
      .title = GetAutofillAiSuggestionTitle(entity, app_locale),
      .body =
          l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_BODY),
      .confirm_button_text = l10n_util::GetStringUTF16(
          IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_SECONDARY_BUTTON),
      .primary_button_text = l10n_util::GetStringUTF16(
          IDS_AUTOFILL_AI_SUPPRESSION_DIALOG_PRIMARY_BUTTON),
  };
}

base::optional_ref<const EntityInstance> GetPersonalContextEntityForSuggestion(
    const Suggestion& suggestion,
    const ContentAutofillClient& client) {
  const EntityDataManager* edm = client.GetEntityDataManager();
  if (!edm) {
    return std::nullopt;
  }
  const auto* ai_payload =
      std::get_if<Suggestion::AutofillAiPayload>(&suggestion.payload);
  if (!ai_payload) {
    return std::nullopt;
  }
  base::optional_ref<const EntityInstance> entity =
      edm->GetEntityInstance(ai_payload->guid);
  if (!entity.has_value()) {
    return std::nullopt;
  }
  switch (entity->record_type()) {
    case EntityInstance::RecordType::kPersonalContext:
      return entity;
    case EntityInstance::RecordType::kLocal:
    case EntityInstance::RecordType::kServerWallet:
      // Suppression confirmation is only supported for ambient Personal
      // Context entities suggested by Gemini. Local entities and Wallet
      // passes are managed through settings/Wallet and do not support
      // suppression.
      return std::nullopt;
  }
  NOTREACHED();
}

}  // namespace

bool AutofillKeyboardAccessoryControllerImpl::MayRecycle(
    base::WeakPtr<AutofillSuggestionDelegate> delegate,
    content::WebContents* web_contents,
    const LocalFrameToken& anchor_frame_token,
    AutofillSuggestionTriggerSource trigger_source) const {
  return delegate_ && delegate_.get() == delegate.get() &&
         container_view() == web_contents->GetNativeView() &&
         GetAnchorFrameToken() == anchor_frame_token &&
         GetSuggestionTriggerSource() == trigger_source;
}

void AutofillKeyboardAccessoryControllerImpl::Recycle(
    PopupControllerCommon controller_common,
    int32_t form_control_ax_id) {
  if (self_deletion_weak_ptr_factory_.HasWeakPtrs()) {
    self_deletion_weak_ptr_factory_.InvalidateWeakPtrs();
  }
  controller_common_ = std::move(controller_common);
  suggestions_.clear();
  key_press_registration_.Unregister();
  mouse_metrics_recorder_.reset();
}

AutofillKeyboardAccessoryControllerImpl::
    AutofillKeyboardAccessoryControllerImpl(
        base::WeakPtr<AutofillSuggestionDelegate> delegate,
        content::WebContents* web_contents,
        PopupControllerCommon controller_common)
    : delegate_(delegate),
      web_contents_(web_contents->GetWeakPtr()),
      controller_common_(std::move(controller_common)) {}

AutofillKeyboardAccessoryControllerImpl::
    ~AutofillKeyboardAccessoryControllerImpl() = default;

void AutofillKeyboardAccessoryControllerImpl::Hide(
    SuggestionHidingReason reason) {
  // For tests, keep open when hiding is due to external stimuli.
  if (keep_popup_open_for_testing_ &&
      (reason == SuggestionHidingReason::kWidgetChanged ||
       reason == SuggestionHidingReason::kEndEditing)) {
    // Don't close the popup because the browser window is resized or because
    // too many fields get focus one after each other (this can happen on
    // Desktop, if multiple password forms are present, and they are all
    // autofilled by default).
    return;
  }

  if (delegate_ && was_shown_) {
    delegate_->ClearPreviewedForm();
    delegate_->OnSuggestionsHidden(reason);
  }
  key_press_registration_.Unregister();
  popup_hide_helper_.reset();
  AutofillMetrics::LogAutofillSuggestionHidingReason(
      suggestions_filling_product_, reason);
  HideViewAndDie();
}

void AutofillKeyboardAccessoryControllerImpl::HideViewAndDie() {
  mouse_metrics_recorder_.reset();

  // Invalidates in particular ChromeAutofillClient's WeakPtr to `this`, which
  // prevents recursive calls triggered by `view_->Hide()`
  // (crbug.com/40204318).
  weak_ptr_factory_.InvalidateWeakPtrs();

  // Mark the popup-like filling sources as unavailable.
  // Note: We don't invoke ManualFillingController::Hide() here, as we might
  // switch between text input fields.
  if (base::WeakPtr<ManualFillingController> manual_filling_controller =
          GetManualFillingController()) {
    manual_filling_controller->UpdateSourceAvailability(
        FillingSource::AUTOFILL,
        /*has_suggestions=*/false);
  }

  // TODO(crbug.com/40230669, crbug.com/40207703): Move this into the
  // asynchronous call?
  if (view_) {
    view_->Hide();
    view_.reset();
  }

  if (self_deletion_weak_ptr_factory_.HasWeakPtrs()) {
    return;
  }

  // TODO: Examine whether this is really enough or revert to the one from
  // the popup controller.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<AutofillKeyboardAccessoryControllerImpl> weak_this) {
            delete weak_this.get();
          },
          self_deletion_weak_ptr_factory_.GetWeakPtr()));
}

void AutofillKeyboardAccessoryWithMouseMetricsRecorder::RecordShown(
    FillingProduct filling_product) {
  if (has_logged_shown_) {
    return;
  }
  has_logged_shown_ = true;
  AutofillMetrics::LogKeyboardAccessoryInteractionWithMouse(
      filling_product,
      AutofillMetrics::AutofillKeyboardAccessoryInteraction::kAccessoryShown);
}

void AutofillKeyboardAccessoryWithMouseMetricsRecorder::RecordSelected(
    FillingProduct filling_product) {
  if (has_logged_selected_) {
    return;
  }
  has_logged_selected_ = true;
  AutofillMetrics::LogKeyboardAccessoryInteractionWithMouse(
      filling_product, AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                           kSuggestionSelected);
}

void AutofillKeyboardAccessoryWithMouseMetricsRecorder::RecordAccepted(
    FillingProduct filling_product) {
  if (has_logged_accepted_) {
    return;
  }
  has_logged_accepted_ = true;
  AutofillMetrics::LogKeyboardAccessoryInteractionWithMouse(
      filling_product, AutofillMetrics::AutofillKeyboardAccessoryInteraction::
                           kSuggestionAccepted);
}

void AutofillKeyboardAccessoryControllerImpl::ViewDestroyed() {
  Hide(SuggestionHidingReason::kViewDestroyed);
}

gfx::NativeView AutofillKeyboardAccessoryControllerImpl::container_view()
    const {
  return web_contents_ ? web_contents_->GetNativeView() : gfx::NativeView();
}

content::WebContents* AutofillKeyboardAccessoryControllerImpl::GetWebContents()
    const {
  return web_contents_.get();
}

const gfx::RectF& AutofillKeyboardAccessoryControllerImpl::element_bounds()
    const {
  return controller_common_.element_bounds;
}

PopupAnchorType AutofillKeyboardAccessoryControllerImpl::anchor_type() const {
  return controller_common_.anchor_type;
}

base::i18n::TextDirection
AutofillKeyboardAccessoryControllerImpl::GetElementTextDirection() const {
  return controller_common_.text_direction;
}

void AutofillKeyboardAccessoryControllerImpl::OnSuggestionsChanged() {
  SetSelectedSuggestionIndex(std::nullopt);

  // Assume that suggestions are (still) available. If this is wrong, the method
  // `HideViewAndDie` will be called soon after and will hide all suggestions.
  if (base::WeakPtr<ManualFillingController> manual_filling_controller =
          GetManualFillingController()) {
    manual_filling_controller->UpdateSourceAvailability(
        FillingSource::AUTOFILL,
        /*has_suggestions=*/true);
  }

  // If any suggestion is in a loading state, we skip updating the view.
  // This prevents C++ from pushing a new list of suggestions across JNI and
  // overwriting the Java side's loading indicator state, allowing the Java UI
  // to maintain the ViewState.LOADING state while the server fetch takes place.
  bool is_loading = std::ranges::any_of(suggestions_, [](const Suggestion& s) {
    return s.is_loading == Suggestion::IsLoading(true);
  });
  if (view_ && !is_loading) {
    view_->Show();
  }
}

void AutofillKeyboardAccessoryControllerImpl::AcceptSuggestion(
    int index,
    AutofillMetrics::SuggestionAcceptedMethod accept_method,
    bool was_obscured) {
  // Ignore clicks immediately after the popup was shown. This is to prevent
  // users accidentally accepting suggestions (crbug.com/40058217).
  if ((!barrier_for_accepting_ || !barrier_for_accepting_->value()) &&
      !disable_threshold_for_testing_) {
    return;
  }

  if (base::checked_cast<size_t>(index) >= suggestions_.size() ||
      !suggestions_[index].IsAcceptable()) {
    // Prevents crashes from crbug.com/41195069. It seems that in rare cases or
    // races the suggestions_ and the user-selected index may be out of sync.
    // If the index points out of bounds, Chrome will crash. Prevent this by
    // ignoring the selection and wait for another signal from the user.
    return;
  }
  if (IsPointerLocked(web_contents_.get())) {
    Hide(SuggestionHidingReason::kMouseLocked);
    return;
  }

  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }

  // Use a copy instead of a reference here. Under certain circumstances,
  // `DidAcceptSuggestion()` invalidate the reference.
  Suggestion suggestion = suggestions_[index];
  if (!suggestion.IsAcceptable()) {
    return;
  }

  SetSelectedSuggestionIndex(std::nullopt);

  if (base::WeakPtr<ManualFillingController> manual_filling_controller =
          GetManualFillingController()) {
    bool is_loading = false;
    if (const auto* ai_payload =
            std::get_if<Suggestion::AutofillAiPayload>(&suggestion.payload)) {
      is_loading = ai_payload->requires_server_fetch;
    }
    // If the suggestion requires a server fetch, we do not hide the manual
    // filling controller here. Instead, we let the Java side display a loading
    // UI and keep the soft keyboard open. The controller will be torn down
    // properly via `HideViewAndDie()` when the fetch eventually completes (or
    // times out) in
    // `AutofillExternalDelegate::FillAutofillAiFormAndHidePopup()`.
    if (!is_loading) {
      // Accepting a suggestion should hide all suggestions. To prevent them
      // from coming up in Multi-Window mode, mark the source as unavailable.
      manual_filling_controller->UpdateSourceAvailability(
          FillingSource::AUTOFILL,
          /*has_suggestions=*/false);
      manual_filling_controller->Hide();
    }
  }

  NotifyUserEducationAboutAcceptedSuggestion(web_contents_.get(), suggestion);

  base::UmaHistogramEnumeration("Autofill.SuggestionAccepted.Method",
                                accept_method);
  if (mouse_metrics_recorder_) {
    mouse_metrics_recorder_->RecordAccepted(suggestions_filling_product_);
  }
  delegate_->DidAcceptSuggestion(
      suggestion,
      AutofillSuggestionDelegate::SuggestionMetadata{
          .multi_index = {static_cast<size_t>(index)},
          .was_obscured = was_obscured},
      controller_common_.form_id, controller_common_.field_id);
}

bool AutofillKeyboardAccessoryControllerImpl::RemoveSuggestion(int index) {
  if (base::checked_cast<size_t>(index) >= suggestions_.size()) {
    return false;
  }
  RemovalConfirmationText removal_text;
  if (!GetRemovalConfirmationText(index, &removal_text)) {
    return false;
  }
  if (selected_suggestion_index_) {
    UnselectSuggestion();
  }

  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return false;
  }
  if (!view_) {
    return false;
  }

  view_->ConfirmDeletion(
      removal_text.title, removal_text.body, removal_text.body_link,
      removal_text.confirm_button_text,
      base::BindOnce(
          &AutofillKeyboardAccessoryControllerImpl::OnDeletionDialogClosed,
          GetWeakPtr(), suggestions_[index]));
  return true;
}

void AutofillKeyboardAccessoryControllerImpl::OnDeletionDialogClosed(
    const Suggestion& suggestion,
    bool confirmed) {
  auto it = std::ranges::find(suggestions_, suggestion);
  if (it == suggestions_.end()) {
    return;
  }
  CHECK_EQ(suggestions_.size(), labels_.size());

  const FillingProduct filling_product =
      GetFillingProductFromSuggestionType(suggestion.type);

  if (filling_product == FillingProduct::kAddress && web_contents_) {
    PersonalDataManager* pdm = PersonalDataManagerFactory::GetForBrowserContext(
        web_contents_->GetBrowserContext());

    const auto* payload =
        std::get_if<Suggestion::AutofillProfilePayload>(&suggestion.payload);
    if (pdm && payload) {
      const AutofillProfile* profile =
          pdm->address_data_manager().GetProfileByGUID(payload->guid.value());
      if (profile) {
        AutofillMetrics::LogDeleteAddressProfileFromKeyboardAccessory(
            confirmed, profile->record_type());
      }
    }
  }

  if (!confirmed) {
    return;
  }

  // The dialog reports back asynchronously, so the delegate may be gone.
  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }

  if (!delegate_->RemoveSuggestion(suggestion)) {
    return;
  }
  switch (filling_product) {
    case FillingProduct::kAddress:
      // Address metrics are recorded earlier in this function because they are
      // recorded even if user canceled the dialog.
      break;
    case FillingProduct::kAutocomplete:
      AutofillMetrics::LogAutocompleteEvent(
          AutofillMetrics::AutocompleteEvent::AUTOCOMPLETE_SUGGESTION_DELETED,
          suggestion);
      break;
    case FillingProduct::kCreditCard:
      // TODO(crbug.com/41482065): Add metrics for credit cards.
      break;
    case FillingProduct::kNone:
    case FillingProduct::kMerchantPromoCode:
    case FillingProduct::kIban:
    case FillingProduct::kPassword:
    case FillingProduct::kPasskey:
    case FillingProduct::kCompose:
    case FillingProduct::kAutofillAi:
    case FillingProduct::kLoyaltyCard:
    case FillingProduct::kIdentityCredential:
    case FillingProduct::kDataList:
    case FillingProduct::kOneTimePassword:
    case FillingProduct::kAtMemory:
      break;
  }

  // Remove the deleted element.
  const size_t index = std::distance(suggestions_.begin(), it);
  suggestions_.erase(it);
  labels_.erase(labels_.begin() + index);

  if (!HasSuggestions()) {
    Hide(SuggestionHidingReason::kNoSuggestions);
  } else if (!delegate_) {
    // Removing the suggestion may have destroyed the delegate.
    Hide(SuggestionHidingReason::kStaleData);
  } else {
    delegate_->ClearPreviewedForm();
    OnSuggestionsChanged();
  }
}

int AutofillKeyboardAccessoryControllerImpl::GetLineCount() const {
  return suggestions_.size();
}

const std::vector<Suggestion>&
AutofillKeyboardAccessoryControllerImpl::GetSuggestions() const {
  return suggestions_;
}

const Suggestion& AutofillKeyboardAccessoryControllerImpl::GetSuggestionAt(
    int row) const {
  return suggestions_[row];
}

FillingProduct AutofillKeyboardAccessoryControllerImpl::GetMainFillingProduct()
    const {
  return suggestions_filling_product_;
}

AutofillSuggestionTriggerSource
AutofillKeyboardAccessoryControllerImpl::GetSuggestionTriggerSource() const {
  return trigger_source_;
}

void AutofillKeyboardAccessoryControllerImpl::Show(
    UiSessionId ui_session_id,
    std::vector<Suggestion> suggestions,
    AutofillSuggestionTriggerSource trigger_source,
    AutoselectFirstSuggestion autoselect_first_suggestion,
    AutofillSuggestionsIgnoreFocusLoss ignore_focus_loss) {
  if (!mouse_metrics_recorder_ && HasPointerAndHoverSupport()) {
    mouse_metrics_recorder_.emplace();
  }
  SetSelectedSuggestionIndex(std::nullopt);
  ui_session_id_ = ui_session_id;
  suggestions_filling_product_ = GetFillingProductFromSuggestionTypes(
      base::ToVector(suggestions, &Suggestion::type));
  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }
  if (!web_contents_) {
    Hide(SuggestionHidingReason::kTabGone);
    return;
  }
  if (auto* rwhv = web_contents_->GetRenderWidgetHostView();
      !rwhv || !rwhv->HasFocus()) {
    Hide(SuggestionHidingReason::kNoFrameHasFocus);
    return;
  }

  // Showing suggestions can be posted asynchronously after the caller checked
  // `CanShowAutofillUi()`, and `FindRenderFrameHostByToken()` resolves inactive
  // (e.g. BFCached) or non-live (e.g. crashed) frames via
  // `ForEachRenderFrameHost()`. Enforce `rfh->IsActive()` and
  // `rfh->IsRenderFrameLive()` so keyboard accessory UI from an inactive or
  // dead frame cannot appear over the active page.
  content::RenderFrameHost* rfh = FindRenderFrameHostByToken(
      *web_contents_, controller_common_.field_id.frame_token);
  if (!rfh || !rfh->IsActive() || !rfh->IsRenderFrameLive()) {
    Hide(SuggestionHidingReason::kNoFrameHasFocus);
    return;
  }
  if (rfh != web_contents_->GetFocusedFrame() &&
      base::FeatureList::IsEnabled(
          features::kAutofillRequireFocusInFrameForSuggestions)) {
    base::UmaHistogramEnumeration("Autofill.SuggestionSuppressionDueToNoFocus",
                                  trigger_source);
    Hide(SuggestionHidingReason::kNoFrameHasFocus);
    return;
  }
  const content::GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();

  if (IsPointerLocked(web_contents_.get())) {
    Hide(SuggestionHidingReason::kMouseLocked);
    return;
  }

  AutofillPopupHideHelper::HidingParams hiding_params = {
      .hide_on_web_contents_lost_focus = true};
  AutofillPopupHideHelper::HidingCallback hiding_callback = base::BindRepeating(
      &AutofillKeyboardAccessoryControllerImpl::Hide, base::Unretained(this));
  // TODO(crbug.com/40280362): Implement PIP hiding for Android.
  popup_hide_helper_.emplace(
      web_contents_.get(), rfh_id, std::move(hiding_params),
      std::move(hiding_callback),
      /*pip_detection_callback=*/base::BindRepeating([] { return false; }));

  suggestions_ = std::move(suggestions);
  OrderSuggestionsAndCreateLabels();
  trigger_source_ = trigger_source;

  if (view_) {
    OnSuggestionsChanged();
  } else {
    view_ = AutofillKeyboardAccessoryView::Create(GetWeakPtr());
    // It is possible to fail to create the accessory view.
    if (!view_) {
      Hide(SuggestionHidingReason::kViewDestroyed);
      return;
    }

    // Dynamic positioning requires calling the keyboard accessory view's Show()
    // method before the ManualFillingController updates visibility. This
    // ensures the bar's screen position is updated before the controller makes
    // it visible.
    bool should_show_before_mf =
        base::android::device_info::is_desktop() &&
        base::FeatureList::IsEnabled(
            features::kAutofillAndroidKeyboardAccessoryDynamicPositioning);

    if (should_show_before_mf) {
      view_->Show();
      // Showing the view may have hidden the accessory.
      if (!view_) {
        return;
      }
    }
    if (base::WeakPtr<ManualFillingController> manual_filling_controller =
            GetManualFillingController()) {
      manual_filling_controller->UpdateSourceAvailability(
          FillingSource::AUTOFILL, !suggestions_.empty());
      // Updating the availability may have hidden the accessory.
      if (!view_) {
        return;
      }
    }
    if (!should_show_before_mf) {
      view_->Show();
    }
  }

  // Updating or showing the view may have hidden the accessory or destroyed
  // the delegate. Either way, the delegate must not be told about shown
  // suggestions.
  if (!view_) {
    return;
  }
  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kAutofillAndroidKeyboardAccessoryHoverPreview)) {
    key_press_registration_.Register(
        rfh_id,
        base::BindRepeating(
            // Cannot bind HandleKeyPressEvent() directly because of its
            // return value.
            [](base::WeakPtr<AutofillKeyboardAccessoryControllerImpl> weak_this,
               const input::NativeWebKeyboardEvent& event) {
              return weak_this && weak_this->HandleKeyPressEvent(event);
            },
            weak_ptr_factory_.GetWeakPtr()));
  }

  barrier_for_accepting_ = NextIdleBarrier::CreateNextIdleBarrierWithDelay(
      kIgnoreEarlyClicksOnSuggestionsDuration);
  was_shown_ = true;
  // TODO(crbug.com/364165357): Use actually shown suggestions.
  delegate_->OnSuggestionsShown(suggestions_, /*metadata=*/{});

  if (mouse_metrics_recorder_ && view_ && HasSuggestions() &&
      autofill_metrics::ShouldLogAutofillSuggestionShown(trigger_source_)) {
    mouse_metrics_recorder_->RecordShown(suggestions_filling_product_);
  }
}

std::optional<AutofillSuggestionController::UiSessionId>
AutofillKeyboardAccessoryControllerImpl::GetUiSessionId() const {
  return view_ ? std::make_optional(ui_session_id_) : std::nullopt;
}

void AutofillKeyboardAccessoryControllerImpl::SetKeepPopupOpenForTesting(
    bool keep_popup_open_for_testing) {
  keep_popup_open_for_testing_ = keep_popup_open_for_testing;
}

void AutofillKeyboardAccessoryControllerImpl::UpdateDataListValues(
    base::span<const SelectOption> options) {
  suggestions_ =
      UpdateSuggestionsFromDataList(options, std::move(suggestions_));
  OrderSuggestionsAndCreateLabels();
  if (HasSuggestions()) {
    if (base::FeatureList::IsEnabled(
            features::kAutofillResetAcceptanceBarrierOnDataListUpdate)) {
      barrier_for_accepting_ = NextIdleBarrier::CreateNextIdleBarrierWithDelay(
          kIgnoreEarlyClicksOnSuggestionsDuration);
    }
    OnSuggestionsChanged();
  } else {
    Hide(SuggestionHidingReason::kNoSuggestions);
  }
}

const LocalFrameToken&
AutofillKeyboardAccessoryControllerImpl::GetAnchorFrameToken() const {
  return controller_common_.field_id.frame_token;
}

bool AutofillKeyboardAccessoryControllerImpl::HasSuggestions() const {
  return std::ranges::any_of(suggestions_, &IsStandaloneSuggestionType,
                             &Suggestion::type);
}

// AutofillKeyboardAccessoryController implementation:

std::vector<std::vector<Suggestion::Text>>
AutofillKeyboardAccessoryControllerImpl::GetSuggestionLabelsAt(int row) const {
  CHECK_LT(base::checked_cast<size_t>(row), labels_.size());
  return {{labels_[row]}};
}

bool AutofillKeyboardAccessoryControllerImpl::GetRemovalConfirmationText(
    int index,
    RemovalConfirmationText* removal_text) {
  CHECK_LT(base::checked_cast<size_t>(index), suggestions_.size());
  const std::u16string& value = suggestions_[index].main_text.value;
  const SuggestionType type = suggestions_[index].type;
  const Suggestion::Payload& payload = suggestions_[index].payload;

  if (type == SuggestionType::kAutocompleteEntry) {
    return GetAutocompleteRemovalText(value, removal_text);
  }

  if (type == SuggestionType::kCreditCardEntry) {
    return GetCreditCardRemovalText(payload, web_contents_.get(), removal_text);
  }

  if (type == SuggestionType::kAddressEntry) {
    return GetAddressRemovalText(payload, value, web_contents_.get(),
                                 removal_text);
  }

  return false;
}

bool AutofillKeyboardAccessoryControllerImpl::ShowAutofillAiSuggestionDetails(
    size_t index) {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillAmbientAutofillSuppression)) {
    return false;
  }
  if (index >= suggestions_.size()) {
    return false;
  }
  if (!std::holds_alternative<Suggestion::AutofillAiPayload>(
          suggestions_[index].payload)) {
    return false;
  }
  ContentAutofillClient* client =
      ContentAutofillClient::FromWebContents(web_contents_.get());
  if (!client) {
    return false;
  }
  if (base::optional_ref<const EntityInstance> entity =
          GetPersonalContextEntityForSuggestion(suggestions_[index], *client)) {
    SetSelectedSuggestionIndex(std::nullopt);
    const EntityInstance::PersonalContextRecordTypePayload& payload =
        std::get<EntityInstance::PersonalContextRecordTypePayload>(
            entity->record_type_data());
    CHECK(std::ranges::all_of(
        payload.sources, &GURL::is_valid,
        &EntityInstance::PersonalContextRecordTypePayload::Source::url));
    const size_t count = std::min(payload.sources.size(), kMaxDisplayedSources);
    std::vector<EntityInstance::PersonalContextRecordTypePayload::Source>
        sources(payload.sources.begin(), payload.sources.begin() + count);
    AutofillAiSuggestionDetailsText details_text =
        GetAutofillAiSuggestionDetailsText(*entity, client->GetAppLocale(),
                                           sources);
    view_->ShowAutofillAiSuggestionDetails(
        details_text.title, details_text.body, details_text.confirm_button_text,
        details_text.primary_button_text, std::move(sources),
        base::BindOnce(&AutofillKeyboardAccessoryControllerImpl::
                           OnAutofillAiSuppressionDialogClosed,
                       GetWeakPtr(), suggestions_[index]));
    return true;
  }
  return false;
}

void AutofillKeyboardAccessoryControllerImpl::
    OnAutofillAiSuppressionDialogClosed(const Suggestion& suggestion,
                                        bool confirmed) {
  LogEntitySuppressionConfirmationDialogResult(confirmed);
  if (!confirmed) {
    return;
  }
  auto it = std::ranges::find(suggestions_, suggestion);
  if (it == suggestions_.end()) {
    return;
  }
  CHECK_EQ(suggestions_.size(), labels_.size());

  // The dialog reports back asynchronously, so the delegate may be gone.
  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }

  // Suppress suggestion in data model.
  if (!delegate_->RemoveSuggestion(suggestion)) {
    return;
  }

  // Remove the suppressed element visually.
  const size_t index = std::distance(suggestions_.begin(), it);
  suggestions_.erase(it);
  labels_.erase(labels_.begin() + index);

  // Update the accessory to remove the item from the view or hide it if nothing
  // worth showing is left.
  if (!HasSuggestions()) {
    Hide(SuggestionHidingReason::kNoSuggestions);
  } else if (!delegate_) {
    // Removing the suggestion may have destroyed the delegate.
    Hide(SuggestionHidingReason::kStaleData);
  } else {
    // Clear the preview in case the suppressed suggestion was previewed.
    delegate_->ClearPreviewedForm();
    OnSuggestionsChanged();
  }
}

void AutofillKeyboardAccessoryControllerImpl::OpenSettingsForEntityType(
    int32_t entity_type) {
  if (!web_contents_) {
    return;
  }
  std::optional<EntityTypeName> safe_type = ToSafeEntityTypeName(entity_type);
  if (!safe_type) {
    return;
  }
  switch (*safe_type) {
    case EntityTypeName::kPassport:
    case EntityTypeName::kDriversLicense:
    case EntityTypeName::kNationalIdCard:
      ShowAutofillIdentityDocsSettings(web_contents_.get());
      break;
    case EntityTypeName::kFlightReservation:
    case EntityTypeName::kKnownTravelerNumber:
    case EntityTypeName::kRedressNumber:
    case EntityTypeName::kVehicle:
      ShowAutofillTravelSettings(web_contents_.get());
      break;
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
      ShowAutofillShoppingSettings(web_contents_.get());
      break;
    default:
      break;
  }
}

void AutofillKeyboardAccessoryControllerImpl::SelectSuggestion(int index) {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kAutofillAndroidKeyboardAccessoryHoverPreview)) {
    return;
  }

  if (!delegate_) {
    Hide(SuggestionHidingReason::kStaleData);
    return;
  }

  if (base::checked_cast<size_t>(index) >= suggestions_.size()) {
    return;
  }

  if (selected_suggestion_index_ == index) {
    return;
  }

  // If the mouse pointer is locked by the webpage, hide the suggestions to
  // prevent unexpected or untrusted interactions.
  if (IsPointerLocked(web_contents_.get())) {
    Hide(SuggestionHidingReason::kMouseLocked);
    return;
  }

  SetSelectedSuggestionIndex(index);

  const Suggestion& suggestion = GetSuggestionAt(index);

  if (suggestion.IsSelectable()) {
    if (mouse_metrics_recorder_) {
      mouse_metrics_recorder_->RecordSelected(suggestions_filling_product_);
    }
    delegate_->DidSelectSuggestion(suggestion, controller_common_.form_id,
                                   controller_common_.field_id);
  } else {
    delegate_->ClearPreviewedForm();
  }
}

void AutofillKeyboardAccessoryControllerImpl::UnselectSuggestion() {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kAutofillAndroidKeyboardAccessoryHoverPreview)) {
    return;
  }

  SetSelectedSuggestionIndex(std::nullopt);

  if (delegate_) {
    delegate_->ClearPreviewedForm();
  }
}

void AutofillKeyboardAccessoryControllerImpl::UnselectSuggestionIfSelected(
    int index) {
  if (selected_suggestion_index_ != index) {
    return;
  }
  UnselectSuggestion();
}

void AutofillKeyboardAccessoryControllerImpl::SetSelectedSuggestionIndex(
    std::optional<int> index) {
  is_suggestion_navigation_active_ = index.has_value();
  if (selected_suggestion_index_ == index) {
    return;
  }
  selected_suggestion_index_ = index;
  if (base::WeakPtr<ManualFillingController> manual_filling_controller =
          GetManualFillingController()) {
    manual_filling_controller->SetSelectedSuggestion(index);
  }
}

base::WeakPtr<ManualFillingController>
AutofillKeyboardAccessoryControllerImpl::GetManualFillingController() {
  if (!web_contents_) {
    return nullptr;
  }
  return ManualFillingController::GetOrCreate(web_contents_.get());
}

bool AutofillKeyboardAccessoryControllerImpl::TryNavigate(
    NavigationAction action) {
  base::WeakPtr<ManualFillingController> manual_filling_controller =
      GetManualFillingController();
  return manual_filling_controller &&
         manual_filling_controller->Navigate(action);
}

void AutofillKeyboardAccessoryControllerImpl::
    OrderSuggestionsAndCreateLabels() {
  // If there is an Undo suggestion, move it to the front.
  if (auto it = std::ranges::find(suggestions_, SuggestionType::kUndo,
                                  &Suggestion::type);
      it != suggestions_.end()) {
    std::rotate(suggestions_.begin(), it, it + 1);
  }

  labels_ = base::ToVector(suggestions_, &CreateLabel);
}

bool AutofillKeyboardAccessoryControllerImpl::HandleKeyPressEvent(
    const input::NativeWebKeyboardEvent& event) {
  if (!base::FeatureList::IsEnabled(
          autofill::features::kAutofillAndroidKeyboardAccessoryHoverPreview)) {
    return false;
  }

  const std::optional<int> selected_index =
      selected_suggestion_index_.has_value() &&
              base::checked_cast<size_t>(*selected_suggestion_index_) <
                  suggestions_.size()
          ? selected_suggestion_index_
          : std::nullopt;

  switch (event.windows_key_code) {
    case ui::VKEY_UP:
    case ui::VKEY_DOWN: {
      // Arrow Up/Down toggles the suggestion navigation mode. This way arrow
      // Left/Right keep their default behavior (moving the text caret between
      // the characters of the typed text) until the user explicitly asks to
      // navigate the suggestions.
      if (event.GetModifiers() & blink::WebInputEvent::kKeyModifiers) {
        return false;
      }
      if (suggestions_.empty()) {
        return false;
      }
      if (is_suggestion_navigation_active_) {
        // Leave the navigation mode and restore the caret movement behavior.
        UnselectSuggestion();
        return true;
      }
      // Enter the navigation mode and select the first suggestion. If the
      // accessory bar has nothing to navigate, the mode is not entered and the
      // event is propagated so that it keeps its default behavior.
      is_suggestion_navigation_active_ =
          TryNavigate(NavigationAction::kForward);
      return is_suggestion_navigation_active_;
    }
    case ui::VKEY_LEFT:
    case ui::VKEY_RIGHT: {
      // Outside of the navigation mode, arrow Left/Right must move the text
      // caret instead of the suggestion selection.
      if (!is_suggestion_navigation_active_) {
        return false;
      }
      return TryNavigate(event.windows_key_code == ui::VKEY_RIGHT
                             ? NavigationAction::kForward
                             : NavigationAction::kBackward);
    }
    case ui::VKEY_TAB: {
      // We want TAB or Shift+TAB press to cause the selected suggestion to be
      // accepted, but still return false so the tab key press propagates and
      // changes the cursor location.
      // We do not want to handle Mod+TAB for other modifiers because this may
      // have other purposes (e.g., change the tab).
      const bool has_non_shift_modifier =
          (event.GetModifiers() & blink::WebInputEvent::kKeyModifiers &
           ~blink::WebInputEvent::kShiftKey);
      if (!has_non_shift_modifier && selected_index) {
        // TODO(crbug.com/561395976): Pass `was_obscured` from Java.
        AcceptSuggestion(*selected_index,
                         AutofillMetrics::SuggestionAcceptedMethod::kKeyboard,
                         /*was_obscured=*/false);
      }
      return false;
    }
    case ui::VKEY_RETURN: {
      const bool has_modifier =
          event.GetModifiers() & blink::WebInputEvent::kKeyModifiers;
      if (!has_modifier && selected_index) {
        // TODO(crbug.com/561395976): Pass `was_obscured` from Java.
        AcceptSuggestion(*selected_index,
                         AutofillMetrics::SuggestionAcceptedMethod::kKeyboard,
                         /*was_obscured=*/false);
        return true;
      }
      return false;
    }
    case ui::VKEY_ESCAPE: {
      base::WeakPtr<ManualFillingController> manual_filling_controller =
          GetManualFillingController();
      Hide(SuggestionHidingReason::kUserAborted);
      if (manual_filling_controller) {
        manual_filling_controller->Hide();
      }
      return true;
    }
    default:
      return false;
  }
}

}  // namespace autofill
