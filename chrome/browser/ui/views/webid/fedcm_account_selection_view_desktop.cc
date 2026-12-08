// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/webid/fedcm_account_selection_view_desktop.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/tabs/inactive_window_mouse_event_controller.h"
#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/extensions/security_dialog_tracker.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/webid/account_selection_bubble_view.h"
#include "chrome/browser/ui/views/webid/account_selection_modal_view.h"
#include "chrome/browser/ui/views/webid/account_selection_view_base.h"
#include "chrome/browser/ui/views/webid/fedcm_modal_dialog_view.h"
#include "chrome/browser/ui/views/webid/webid_utils.h"
#include "chrome/browser/ui/webauthn/ambient/ambient_login_permission_controller.h"
#include "chrome/browser/ui/webauthn/ambient/ambient_login_permission_request.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/ui/webid/identity_ui_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/permissions/permission_decision.h"
#include "components/permissions/permission_prompt_decision.h"
#include "components/permissions/permission_request_data.h"
#include "components/permissions/permission_request_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/common/content_features.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

// We could have a situation where the WebContents with an actor task opens a
// popup which then triggers the dialog, so we need to check the opener.
tabs::TabInterface* InitiatingTaskTab(tabs::TabInterface* source_tab) {
  if (!base::FeatureList::IsEnabled(features::kFedCmEmbedderInitiatedLogin)) {
    return nullptr;
  }

  CHECK(source_tab);

  if (actor::HaveActiveTaskForContents(source_tab->GetContents())) {
    return source_tab;
  }
  content::WebContents* opener =
      source_tab->GetContents()->GetFirstWebContentsInLiveOriginalOpenerChain();
  if (actor::HaveActiveTaskForContents(opener)) {
    return tabs::TabInterface::GetFromContents(opener);
  }
  return nullptr;
}

// Returns whether the modal dialog can show its account chooser for
// `idp_count` identity providers. Back on the modal dialog shows it, also in
// passive mode, where the modal dialog shows the disclosure text after the
// bubble or the ambient bubble. With multiple identity providers, the chooser
// is only shown with `kFedCmActiveModeMultipleIdentityProviders`.
bool CanShowModalAccountChooser(size_t idp_count) {
  return idp_count == 1u ||
         base::FeatureList::IsEnabled(
             features::kFedCmActiveModeMultipleIdentityProviders);
}

// Hides any Autofill or <datalist> suggestions in `web_contents`.
void HideAutofillSuggestions(content::WebContents& web_contents) {
  if (auto* const autofill_client =
          autofill::ContentAutofillClient::FromWebContents(&web_contents)) {
    autofill_client->HideSuggestions(
        autofill::SuggestionHidingReason::kOverlappingWithAnotherPrompt,
        /*product=*/std::nullopt);
  }
}

}  // namespace

// static
int AccountSelectionView::GetBrandIconMinimumSize(
    blink::mojom::RpMode rp_mode) {
  // TODO(crbug.com/348673144): Decide whether to keep circle cropping IDP
  // icons.
  return (rp_mode == blink::mojom::RpMode::kActive
              ? webid::kModalIdpIconSize
              : webid::kBubbleIdpIconSize) /
         webid::kMaskableWebIconSafeZoneRatio;
}

// static
int AccountSelectionView::GetBrandIconIdealSize(blink::mojom::RpMode rp_mode) {
  // As only a single brand icon is selected and the user can have monitors with
  // different screen densities, make the ideal size be the size which works
  // with a high density display (if the OS supports high density displays).
  const float max_supported_scale =
      ui::GetScaleForMaxSupportedResourceScaleFactor();
  return round(GetBrandIconMinimumSize(rp_mode) * max_supported_scale);
}

namespace webid {

using DismissReason = content::IdentityRequestDialogController::DismissReason;

FedCmAccountSelectionView::WithheldPopupState::WithheldPopupState() = default;
FedCmAccountSelectionView::WithheldPopupState::WithheldPopupState(
    const GURL& url,
    base::OnceCallback<void(content::WebContents*)> on_shown)
    : url(url), on_shown(std::move(on_shown)) {}
FedCmAccountSelectionView::WithheldPopupState::~WithheldPopupState() = default;

FedCmAccountSelectionView::FedCmAccountSelectionView(
    AccountSelectionView::Delegate* delegate,
    tabs::TabInterface* tab)
    : AccountSelectionView(delegate),
      content::WebContentsObserver(tab->GetContents()),
      page_actions::PageActionObserver(kActionFederation),
      tab_(tab),
      scoped_user_data_(std::in_place, tab->GetUnownedUserDataHost(), *this) {
  tab_subscriptions_.push_back(tab_->RegisterDidActivate(
      base::BindRepeating(&FedCmAccountSelectionView::TabForegrounded,
                          weak_ptr_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterWillDiscardContents(
      base::BindRepeating(&FedCmAccountSelectionView::WillDiscardContents,
                          weak_ptr_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterWillDetach(base::BindRepeating(
      &FedCmAccountSelectionView::WillDetach, weak_ptr_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterModalUIChanged(
      base::BindRepeating(&FedCmAccountSelectionView::ModalUIChanged,
                          weak_ptr_factory_.GetWeakPtr())));
}

FedCmAccountSelectionView::~FedCmAccountSelectionView() {
  Close(/*notify_delegate=*/false, /*hide_widget=*/false);
}

void FedCmAccountSelectionView::OnPageActionClicked() {
  if (!delegate_ || idp_list_.empty() || accounts_.empty() || !rp_data_ ||
      !tab_) {
    return;
  }

  bool is_returning = accounts_.size() == 1u &&
                      accounts_[0]->idp_claimed_login_state.value_or(
                          accounts_[0]->browser_trusted_login_state) ==
                          content::IdentityRequestAccount::LoginState::kSignIn;

  auto* controller = page_actions::PageActionController::From(tab_);

  // Passing false to hide_dialog_widget_after_idp_login_popup_ to ensure the
  // widget is shown.
  hide_dialog_widget_after_idp_login_popup_ = false;

  if (is_returning) {
    // For sign-in users with only one account logged-in we show a chip by
    // default.
    // If the user doesn't interact with the chip, it gets collapsed after a
    // timeout into an icon in the omnibox.
    // If the user clicks on the icon, we open the anchored message.
    base::UmaHistogramEnumeration(
        "Blink.FedCm.Ambient.ClickSource",
        GetCurrentPageActionState().anchored_message_showing
            ? AmbientClick::kSignInAnchoredMessage
            : (GetCurrentPageActionState().chip_showing
                   ? AmbientClick::kSignInChip
                   : AmbientClick::kSignInIcon));

    // After clicking on the chip or the icon, we sign the user in and show the
    // "Signing in ..." text.
    state_ = State::VERIFYING;
    controller->OverrideText(
        kActionFederation,
        l10n_util::GetStringUTF16(IDS_FEDERATION_SIGNING_IN_TITLE));
    controller->ShowSuggestionChip(kActionFederation);
    controller->Show(kActionFederation);
    if (!RunAndCheckAlive([&]() {
          delegate_->OnAccountSelected(
              accounts_[0]->identity_provider->idp_metadata.config_url,
              accounts_[0]->id,
              accounts_[0]->idp_claimed_login_state.value_or(
                  accounts_[0]->browser_trusted_login_state));
        })) {
      return;
    }
  } else {
    // For sign-up users, we show a full modal dialog that gathers the necessary
    // permission from the user (e.g. privacy policies and terms of services).
    base::UmaHistogramEnumeration("Blink.FedCm.Ambient.ClickSource",
                                  AmbientClick::kSignUpChip);
    Show(*rp_data_, idp_list_, accounts_, blink::mojom::RpMode::kActive,
         new_accounts_);
  }
}

void FedCmAccountSelectionView::ShowDialogWidget() {
  // Initialize InputEventActivationProtector to handle potentially unintended
  // input events. Do not override `input_protector_` set by
  // SetInputEventActivationProtectorForTesting().
  if (!input_protector_) {
    input_protector_ = std::make_unique<views::InputEventActivationProtector>();
  }

  if (!tab_->CanShowModalUI()) {
    return;
  }

  auto params = std::make_unique<tabs::TabDialogManager::Params>();
  params->close_on_navigate = true;
  params->close_on_detach = true;
  params->block_new_modal = false;
  params->disable_input = true;
  params->should_show_callback = base::BindRepeating(
      &FedCmAccountSelectionView::ShouldShowDialog, base::Unretained(this));
  if (dialog_type_ == DialogType::BUBBLE) {
    params->disable_input = false;
    // Show the bubble without taking focus, so that it doesn't interrupt the
    // user, e.g. while they type in the page or the omnibox. Screen readers
    // still announce the bubble when it appears because it is an alert
    // dialog, and the description tells the user how to focus it.
    params->should_show_inactive = true;
    GetDialogWidget()->GetRootView()->GetViewAccessibility().SetDescription(
        l10n_util::GetStringUTF8(IDS_SHOW_BUBBLE_INACTIVE_DESCRIPTION));
    params->get_dialog_bounds = base::BindRepeating(
        &FedCmAccountSelectionView::GetDialogBounds, base::Unretained(this));
    // Features may not be available under some unit tests. Check first.
    if (auto* inactive_event_controller =
            tabs::InactiveWindowMouseEventController::From(tab_)) {
      tab_accept_mouse_events_ =
          inactive_event_controller->AcceptMouseEventsWhileWindowInactive();
    }
  }
  // Showing the dialog is not known to destroy `this`, but check as a
  // preventative measure.
  if (!RunAndCheckAlive(
          [&]() { ShowDialog(GetDialogWidget(), std::move(params)); })) {
    return;
  }

  if (accounts_widget_shown_callback_) {
    // `OnAccountsDisplayed()` is not known to destroy `this`, but as a
    // preventative measure, do not access members afterwards.
    std::move(accounts_widget_shown_callback_).Run();
  }
}

bool FedCmAccountSelectionView::Show(
    const content::RelyingPartyData& rp_data,
    const std::vector<IdentityProviderDataPtr>& idp_list,
    const std::vector<IdentityRequestAccountPtr>& accounts,
    blink::mojom::RpMode rp_mode,
    const std::vector<IdentityRequestAccountPtr>& new_accounts) {
  if (!tab_) {
    delegate_->OnDismiss(DismissReason::kOther);
    return false;
  }

  // If IDP sign-in pop-up is open, we delay the showing of the accounts dialog
  // until the pop-up is destroyed.
  if (IsIdpSigninPopupOpen()) {
    popup_window_state_ =
        PopupWindowResult::kAccountsReceivedAndPopupNotClosedByIdp;
    // We need to use ShowNoReturn() here because it is not allowed to bind
    // WeakPtrs to methods with return values.
    show_accounts_dialog_callback_ =
        base::BindOnce(base::IgnoreResult(&FedCmAccountSelectionView::Show),
                       weak_ptr_factory_.GetWeakPtr(), rp_data, idp_list,
                       accounts, rp_mode, new_accounts);
    // This is considered successful since we are intentionally delaying showing
    // the UI.
    return true;
  }

  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return false;
  }
  accounts_widget_shown_callback_ =
      base::BindOnce(&FedCmAccountSelectionView::OnAccountsDisplayed,
                     weak_ptr_factory_.GetWeakPtr());

  // TODO(crbug.com/41491333): Support modal dialogs for all types of FedCM
  // dialogs. This boolean is used to fall back to the bubble dialog where
  // modal is not yet implemented.
  bool has_modal_support = true;

  idp_list_ = idp_list;
  accounts_ = accounts;
  new_accounts_ = new_accounts;
  rp_data_ = rp_data;

  size_t accounts_or_mismatches_size = accounts.size();
  blink::mojom::RpContext rp_context = blink::mojom::RpContext::kSignIn;
  for (const auto& identity_provider : idp_list) {
    // If `identity_provider` has a login status mismatch, we show the login
    // button for it. In this case, there should be no accounts from that
    // provider.
    if (identity_provider->has_login_status_mismatch) {
      ++accounts_or_mismatches_size;
    }
    // TODO(crbug.com/40252518): Decide what we should display if the IdPs use
    // different contexts here.
    rp_context = identity_provider->rp_context;
  }

  // The ambient bubble takes precedence over the page action (omnibox chip)
  // ambient UI, which is controlled by a separate flag.
  if (IsAmbientBubbleEnabled() && rp_mode == blink::mojom::RpMode::kPassive) {
    bool ambient_bubble_shown = false;
    // Preventative check; not known to destroy `this`.
    if (!RunAndCheckAlive([&]() {
          ambient_bubble_shown =
              ShowAmbientBubble(idp_list, accounts, new_accounts);
        })) {
      return false;
    }
    if (ambient_bubble_shown) {
      return true;
    }
  }

  if (IsAmbientEnabled()) {
    if (rp_mode == blink::mojom::RpMode::kPassive) {
      if (ShowPageAction(idp_list, accounts)) {
        dialog_type_ = DialogType::AMBIENT;
        return true;
      }
      if (tab_) {
        if (auto* controller = page_actions::PageActionController::From(tab_)) {
          controller->Hide(kActionFederation);
        }
      }
    }
  }

  std::optional<std::u16string> idp_title =
      idp_list_.size() == 1u
          ? std::make_optional<std::u16string>(
                base::UTF8ToUTF16(idp_list_[0]->idp_for_display))
          : std::nullopt;

  MaybeResetViewAndWidget(has_modal_support);

  CreateOrUpdateViewAndWidget(rp_data, idp_title, rp_context, rp_mode,
                              has_modal_support);

  if (!new_accounts.empty()) {
    // When we just logged in to an account that   not a single returning
    // account: on the modal, we'd show all the accounts and on the bubble, we'd
    // show only the new accounts.
    const content::IdentityProviderData& new_idp_data =
        *new_accounts_[0]->identity_provider;

    if (dialog_type_ == DialogType::MODAL) {
      // The browser trusted login state controls whether we'd skip the next
      // dialog. One caveat: if a user was logged out of the IdP and they just
      // logged in with a returning account from the LOADING state, we do not
      // skip the next UI when mediation mode is `required` because there was
      // not user mediation acquired yet in this case.
      bool should_show_verifying_sheet =
          new_accounts_[0]->browser_trusted_login_state ==
              Account::LoginState::kSignIn &&
          state_ != State::LOADING;
      bool should_show_request_permission_dialog =
          !new_accounts_[0]->fields.empty();

      if (should_show_verifying_sheet) {
        // The verifying sheet is shown over the account chooser, not the IDP
        // picker: choosing an IDP is not the same as verifying a chosen
        // account. After logging in from the IDP picker, `accounts_` includes
        // the returning account, so show the account chooser first. The
        // verifying sheet then shows its spinner on the "use other account"
        // button, as it does after logging in from that button with one IDP.
        if (state_ == State::IDP_PICKER) {
          ShowMultiAccountPicker(accounts_, idp_list_, rp_data_->rp_icon,
                                 /*show_back_button=*/false);
        }
        state_ = State::VERIFYING;
        if (!RunAndCheckAlive([&]() {
              delegate_->OnAccountSelected(
                  new_idp_data.idp_metadata.config_url, new_accounts_[0]->id,
                  new_accounts_[0]->idp_claimed_login_state.value_or(
                      new_accounts_[0]->browser_trusted_login_state));
            })) {
          // `this` has been deleted.
          return false;
        }
        ShowVerifyingSheet(new_accounts_[0]);
      } else if (should_show_request_permission_dialog) {
        state_ = State::REQUEST_PERMISSION;
        account_selection_view_->ShowRequestPermissionDialog(new_accounts_[0]);
        // This is a placeholder assuming the tab containing the disclosure
        // dialog will be closed. This will be updated upon clicking on
        // continue, back or cancel button. If none of these buttons are clicked
        // by time the dialog is closed, it means our placeholder assumption is
        // true i.e. the user has closed the tab.
        modal_disclosure_dialog_state_ =
            webid::DisclosureDialogResult::kDestroy;
      } else {
        // Normally we'd show the request permission dialog but without the
        // disclosure text, there is no material difference between the account
        // picker and the request permission dialog. We show the account picker
        // with most recently signed in accounts at the top to reduce the
        // exposure of extra UI surfaces and to work around the account picker
        // not having a back button.
        ShowMultiAccountPicker(accounts_, idp_list_, rp_data_->rp_icon,
                               /*show_back_button=*/false);
      }
    } else {
      if (new_accounts_.size() == 1u) {
        state_ = State::SINGLE_ACCOUNT_PICKER;
        bool supports_add_account =
            rp_mode == blink::mojom::RpMode::kActive &&
            new_accounts_[0]
                ->identity_provider->idp_metadata.supports_add_account;
        account_selection_view_->ShowSingleAccountConfirmDialog(
            new_accounts_[0],
            /*show_back_button=*/accounts_or_mismatches_size > 1u ||
                supports_add_account);
      } else {
        ShowMultiAccountPicker(
            new_accounts_, {new_accounts_[0]->identity_provider},
            rp_data_->rp_icon,
            /*show_back_button=*/accounts_or_mismatches_size >
                new_accounts_.size());
        // Override the state to NEWLY_LOGGED_IN_ACCOUNT_PICKER so the back
        // button works correctly.
        state_ = State::NEWLY_LOGGED_IN_ACCOUNT_PICKER;
      }
    }
  } else if (dialog_type_ == DialogType::MODAL && idp_list_.size() > 1u &&
             std::ranges::all_of(accounts, &Account::is_filtered_out)) {
    // With multiple IDPs and no account to choose from, the account chooser
    // would be empty, so open the IDP picker directly. There is no account
    // chooser to go back to.
    state_ = State::IDP_PICKER;
    account_selection_view_->ShowIdpPicker(idp_list_, rp_data_->rp_icon,
                                           /*show_back_button=*/false);
  } else if (idp_list_.size() == 1u && accounts_or_mismatches_size == 1u) {
    if (dialog_type_ == DialogType::BUBBLE &&
        std::ranges::any_of(accounts, &Account::is_filtered_out)) {
      // The logic to support add account is in ShowMultiAccountPicker for the
      // bubble dialog.
      ShowMultiAccountPicker(accounts_, idp_list_, rp_data_->rp_icon,
                             /*show_back_button=*/false);
    } else {
      state_ = State::SINGLE_ACCOUNT_PICKER;
      account_selection_view_->ShowSingleAccountConfirmDialog(
          accounts_[0],
          /*show_back_button=*/false);
    }
  } else {
    ShowMultiAccountPicker(accounts_, idp_list_, rp_data_->rp_icon,
                           /*show_back_button=*/false);
  }
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return false;
  }

  if (!idp_close_popup_time_.is_null()) {
    popup_window_state_ =
        PopupWindowResult::kAccountsReceivedAndPopupClosedByIdp;
    DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES(
        "Blink.FedCm.IdpSigninStatus."
        "IdpClosePopupToBrowserShowAccountsDuration",
        base::TimeTicks::Now() - idp_close_popup_time_);
  }

  if (dialog_type_ == DialogType::MODAL &&
      (state_ == State::SINGLE_ACCOUNT_PICKER ||
       state_ == State::MULTI_ACCOUNT_PICKER)) {
    // This is a placeholder assuming the tab containing the account chooser
    // will be closed. This will be updated upon user action i.e. clicking on
    // account row, cancel button or use other account button. If we do not
    // receive any of these actions by time the dialog is closed, it means our
    // placeholder assumption is true i.e. the user has closed the tab.
    // TODO(crbug.com/581372729): Record the modal dialog metrics for passive
    // mode flows separately from the active mode flow.
    modal_account_chooser_state_ = webid::AccountChooserResult::kTabClosed;
  }

  if (modal_loading_dialog_state_ &&
      modal_loading_dialog_state_ !=
          webid::LoadingDialogResult::kProceedThroughPopup) {
    modal_loading_dialog_state_ = webid::LoadingDialogResult::kProceed;
  }

  return true;
}

bool FedCmAccountSelectionView::ShowFailureDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_etld_plus_one,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const content::IdentityProviderMetadata& idp_metadata) {
  if (!tab_) {
    delegate_->OnDismiss(DismissReason::kOther);
    return false;
  }

  state_ = State::IDP_SIGNIN_STATUS_MISMATCH;
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return false;
  }

  // TODO(crbug.com/41491333): Support modal dialogs for all types of FedCM
  // dialogs. This boolean is used to fall back to the bubble dialog where
  // modal is not yet implemented.
  bool has_modal_support = false;

  MaybeResetViewAndWidget(has_modal_support);

  CreateOrUpdateViewAndWidget(rp_data, base::UTF8ToUTF16(idp_etld_plus_one),
                              rp_context, rp_mode, has_modal_support);

  account_selection_view_->ShowFailureDialog(
      base::UTF8ToUTF16(idp_etld_plus_one), idp_metadata);
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return false;
  }
  return true;
}

bool FedCmAccountSelectionView::ShowErrorDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_etld_plus_one,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const content::IdentityProviderMetadata& idp_metadata,
    const std::optional<TokenError>& error) {
  if (!tab_) {
    delegate_->OnDismiss(DismissReason::kOther);
    return false;
  }

  state_ = State::SIGN_IN_ERROR;
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return false;
  }

  bool has_modal_support = true;

  MaybeResetViewAndWidget(has_modal_support);

  CreateOrUpdateViewAndWidget(rp_data, base::UTF8ToUTF16(idp_etld_plus_one),
                              rp_context, rp_mode, has_modal_support);

  account_selection_view_->ShowErrorDialog(base::UTF8ToUTF16(idp_etld_plus_one),
                                           idp_metadata, error);
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return false;
  }
  return true;
}

bool FedCmAccountSelectionView::ShowLoadingDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_etld_plus_one,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode) {
  if (!tab_) {
    delegate_->OnDismiss(DismissReason::kOther);
    return false;
  }

  CHECK(rp_mode == blink::mojom::RpMode::kActive);

  state_ = State::LOADING;
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return false;
  }

  std::optional<std::u16string> idp_title =
      idp_etld_plus_one.empty()
          ? std::nullopt
          : std::make_optional(base::UTF8ToUTF16(idp_etld_plus_one));

  CreateOrUpdateViewAndWidget(rp_data, idp_title, rp_context, rp_mode,
                              /*has_modal_support=*/true);

  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return false;
  }
  modal_loading_dialog_state_ = webid::LoadingDialogResult::kDestroy;
  return true;
}

void FedCmAccountSelectionView::SetCanShowUi(bool can_show_ui) {
  if (can_show_ui == can_show_ui_) {
    return;
  }
  can_show_ui_ = can_show_ui;
  if (!can_show_ui_ && ambient_bubble_request_pending_) {
    // The ambient bubble cannot be hidden temporarily. Replace it with the
    // regular UI, which stays hidden until FedCM UI can be shown again;
    // `Show()` does not use the ambient bubble while FedCM UI can't be shown.
    // The delegate was already notified when the bubble was shown, so do not
    // notify it again when the regular UI is shown.
    // Preventative check; not known to destroy `this`.
    if (!RunAndCheckAlive([&]() {
          Show(*rp_data_, idp_list_, accounts_, blink::mojom::RpMode::kPassive,
               new_accounts_);
        })) {
      return;
    }
    accounts_widget_shown_callback_.Reset();
    return;
  }
  UpdateDialogVisibilityAndPosition();
}

bool FedCmAccountSelectionView::ShowVerifyingDialog(
    const content::RelyingPartyData& rp_data,
    const IdentityProviderDataPtr& idp_data,
    const IdentityRequestAccountPtr& account,
    Account::SignInMode sign_in_mode,
    blink::mojom::RpMode rp_mode) {
  if (!tab_) {
    return false;
  }

  // If IDP sign-in pop-up is open, we delay the showing of the accounts dialog
  // until the pop-up is destroyed.
  // TODO(crbug.com/419535307): move the control logic to the backend.
  if (IsIdpSigninPopupOpen()) {
    popup_window_state_ =
        PopupWindowResult::kAccountsReceivedAndPopupNotClosedByIdp;
    // We need to use base::IgnoreResult here because it is not allowed to bind
    // WeakPtrs to methods with return values.
    show_accounts_dialog_callback_ = base::BindOnce(
        base::IgnoreResult(&FedCmAccountSelectionView::ShowVerifyingDialog),
        weak_ptr_factory_.GetWeakPtr(), rp_data, idp_data, account,
        sign_in_mode, rp_mode);
    // This is considered successful since we are intentionally delaying showing
    // the UI.
    return true;
  }

  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return false;
  }
  accounts_widget_shown_callback_ =
      base::BindOnce(&FedCmAccountSelectionView::OnAccountsDisplayed,
                     weak_ptr_factory_.GetWeakPtr());

  // While the verifying UI may not need to show RP and IdP data in case of
  // auto reauthn, we need them anyway to prepare for potential error UI
  // afterwards.
  CreateOrUpdateViewAndWidget(rp_data,
                              base::UTF8ToUTF16(idp_data->idp_for_display),
                              idp_data->rp_context, rp_mode,
                              /*has_modal_support=*/true);

  if (sign_in_mode == Account::SignInMode::kAuto) {
    state_ = State::AUTO_REAUTHN;
  }

  // Auto re-authn in active mode does not update the loading UI.
  if (dialog_type_ == DialogType::MODAL) {
    modal_loading_dialog_state_ = webid::LoadingDialogResult::kProceed;
    return false;
  }

  ShowVerifyingSheet(account);
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return false;
  }

  return true;
}

bool FedCmAccountSelectionView::ShowNativeAppUi(
    const content::NativeAppRequestOptions& request_options) {
  return false;
}

void FedCmAccountSelectionView::ShowUrl(LinkType link_type, const GURL& url) {
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          delegate_->GetWebContents());
  if (!browser) {
    return;
  }

  // Add a tab for the URL at the end of the tab strip, in the foreground.
  NavigateParams params(browser, url, ui::PAGE_TRANSITION_TYPED);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  // The URL comes from the identity provider (including the relying party's
  // privacy policy and terms of service URLs, which can be on any site), so
  // the navigation must not look as if the user typed it (`SameSite=Strict`
  // cookies, `Sec-Fetch-Site: none`). An opaque initiator matches Android's
  // Custom Tabs.
  if (base::FeatureList::IsEnabled(features::kFedCmOpaqueInitiatorOrigin)) {
    params.initiator_origin = url::Origin();
  }
  params.web_app_navigation_data.emplace();
  params.web_app_navigation_data->SetNavigationCapturingForceOff(true);
  Navigate(&params);

  switch (link_type) {
    case LinkType::TERMS_OF_SERVICE:
      UMA_HISTOGRAM_BOOLEAN("Blink.FedCm.SignUp.TermsOfServiceClicked", true);
      break;

    case LinkType::PRIVACY_POLICY:
      UMA_HISTOGRAM_BOOLEAN("Blink.FedCm.SignUp.PrivacyPolicyClicked", true);
      break;

    case LinkType::IDP_ACCOUNT_MANAGEMENT:
      UMA_HISTOGRAM_BOOLEAN("Blink.FedCm.SignUp.IdpAccountManagementClicked",
                            true);
      break;

    case LinkType::IDP_PRIVACY_POLICY:
      UMA_HISTOGRAM_BOOLEAN("Blink.FedCm.SignUp.IdpPrivacyPolicyClicked", true);
      break;

    case LinkType::IDP_TERMS_OF_SERVICE:
      UMA_HISTOGRAM_BOOLEAN("Blink.FedCm.SignUp.IdpTermsOfServiceClicked",
                            true);
      break;
  }
}

std::string FedCmAccountSelectionView::GetTitle() const {
  // There is no FedCM dialog when the accounts are shown in the ambient bubble
  // or the omnibox chip. This is still called in that case if DevTools' FedCm
  // domain is enabled (e.g. by automation): FedCmHandler queries the title
  // when Show() returns true for the bubble or chip, and when the domain is
  // enabled while one of them is shown.
  if (!account_selection_view_) {
    return std::string();
  }
  return account_selection_view_->GetDialogTitle();
}

std::optional<std::string> FedCmAccountSelectionView::GetSubtitle() const {
  // As in GetTitle(), there is no FedCM dialog when the accounts are shown in
  // the ambient bubble or the omnibox chip. FedCmHandler queries the subtitle
  // along with the title in that case if DevTools' FedCm domain is enabled.
  if (!account_selection_view_) {
    return std::nullopt;
  }
  return account_selection_view_->GetDialogSubtitle();
}

bool FedCmAccountSelectionView::IsAmbientBubbleUsed() const {
  return ambient_bubble_used_;
}

void FedCmAccountSelectionView::PrimaryPageChanged(content::Page& page) {
  // Close the dialog when the user navigates within the same tab.
  Close(/*notify_delegate=*/true, /*hide_widget=*/false);
}

void FedCmAccountSelectionView::SetInputEventActivationProtectorForTesting(
    std::unique_ptr<views::InputEventActivationProtector> input_protector) {
  input_protector_ = std::move(input_protector);
}

void FedCmAccountSelectionView::MaybeResetViewAndWidget(
    bool has_modal_support) {
  // If a modal dialog was created previously but there is no modal support for
  // this type of dialog, reset `account_selection_view_` to create a bubble
  // dialog instead. We also reset a multi-IDP bubble to recalculate the title
  // and other parts of the header. Check the dialog type rather than the mode,
  // since the modal dialog is also used in passive mode after the user accepts
  // the ambient bubble, or selects an account in the bubble when
  // `ShouldSwitchToModalForPermission()` is true.
  if ((dialog_type_ == DialogType::BUBBLE && idp_list_.size() > 1) ||
      (dialog_type_ == DialogType::MODAL && !has_modal_support)) {
    Close(/*notify_delegate=*/false, /*hide_widget=*/false);
  }
}

void FedCmAccountSelectionView::CreateOrUpdateViewAndWidget(
    const content::RelyingPartyData& rp_data,
    const std::optional<std::u16string>& idp_title,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    bool has_modal_support) {
  if (account_selection_view_ && dialog_widget_) {
    account_selection_view_->UpdateTitleAndSubtitle(rp_data);
    return;
  }

  CHECK(!dialog_widget_);
  CHECK(tab_);
  if (!account_selection_view_ || !parked_dialog_view_) {
    account_selection_view_ =
        CreateDialogView(has_modal_support, rp_data, idp_title, rp_context,
                         rp_mode, &dialog_type_);
  }
  dialog_widget_ = CreateDialogWidget();
  dialog_widget_observation_.Observe(dialog_widget_.get());
  dialog_widget_->MakeCloseSynchronous(base::BindOnce(
      &FedCmAccountSelectionView::OnUserClosedDialog, base::Unretained(this)));
}

void FedCmAccountSelectionView::OnAccountsDisplayed() {
  if (!RunAndCheckAlive([&]() { delegate_->OnAccountsDisplayed(); })) {
    return;
  }
}

bool FedCmAccountSelectionView::OnAccountSelected(
    const IdentityRequestAccountPtr& account,
    const ui::Event& event) {
  CHECK(state_ != State::IDP_SIGNIN_STATUS_MISMATCH, base::NotFatalUntil::M162);
  CHECK(state_ != State::AUTO_REAUTHN, base::NotFatalUntil::M162);

  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return false;
  }

  if (modal_account_chooser_state_) {
    modal_account_chooser_state_ = webid::AccountChooserResult::kAccountRow;
  }

  if (modal_disclosure_dialog_state_) {
    modal_disclosure_dialog_state_ = webid::DisclosureDialogResult::kContinue;
  }

  const content::IdentityProviderData& idp_data = *account->identity_provider;
  const bool switch_to_modal = ShouldSwitchToModalForPermission(*account);
  // If the account dialog doesn't need to ask for the user's permission to
  // share their id/email/name/picture or if the account is selected from UI
  // which shows the disclosure text, show the verifying sheet.
  if (account->fields.empty() || state_ == State::REQUEST_PERMISSION ||
      (state_ == State::SINGLE_ACCOUNT_PICKER &&
       dialog_type_ == DialogType::BUBBLE && !switch_to_modal)) {
    state_ = State::VERIFYING;
    if (!RunAndCheckAlive([&]() {
          delegate_->OnAccountSelected(
              idp_data.idp_metadata.config_url, account->id,
              account->idp_claimed_login_state.value_or(
                  account->browser_trusted_login_state));
        })) {
      // `this` was deleted.
      return false;
    }
    // TODO(crbug.com/418214600): hand the control to show verifying UI over to
    // the backend.
    ShowVerifyingSheet(account);
    UpdateDialogPosition();
    return true;
  }

  // At this point, the account is a non-returning user. If
  // `ShouldSwitchToModalForPermission()` is true, replace the bubble with the
  // modal dialog's request permission sheet.
  if (switch_to_modal) {
    // The flow continues in the modal dialog, so don't notify the delegate.
    Close(/*notify_delegate=*/false, /*hide_widget=*/false);
    ShowRequestPermissionModal(account);
    return true;
  }

  // If the dialog is modal, show the request permission dialog.
  if (dialog_type_ == DialogType::MODAL) {
    state_ = State::REQUEST_PERMISSION;
    account_selection_view_->ShowRequestPermissionDialog(account);
    // This is a placeholder assuming the tab containing the disclosure dialog
    // will be closed. This will be updated upon proceeding to the verifying
    // sheet, clicking the back button or clicking the cancel button. If none of
    // these happen by time the dialog is closed, it means our placeholder
    // assumption is true i.e. the user has closed the tab.
    modal_disclosure_dialog_state_ = webid::DisclosureDialogResult::kDestroy;
    UpdateDialogPosition();
    return true;
  }

  // At this point, the account is a non-returning user, the dialog is a bubble
  // and it is a multi account picker, there is no disclosure text on the dialog
  // so we'd request permission through a single account dialog. This is only
  // reached when `ShouldSwitchToModalForPermission()` is false.
  state_ = State::SINGLE_ACCOUNT_PICKER;
  account_selection_view_->ShowSingleAccountConfirmDialog(
      account, /*show_back_button=*/true);
  UpdateDialogPosition();
  return true;
}

bool FedCmAccountSelectionView::ShouldSwitchToModalForPermission(
    const content::IdentityRequestAccount& account) const {
  // Back on the modal dialog shows its account chooser, see
  // `CanShowModalAccountChooser()`.
  return base::FeatureList::IsEnabled(features::kFedCmIdpLinks) &&
         dialog_type_ == DialogType::BUBBLE && !account.fields.empty() &&
         CanShowModalAccountChooser(idp_list_.size());
}

void FedCmAccountSelectionView::OnLinkClicked(LinkType link_type,
                                              const GURL& url,
                                              const ui::Event& event) {
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return;
  }
  ShowUrl(link_type, url);
}

void FedCmAccountSelectionView::OnBackButtonClicked() {
  // No need to protect input here since back cannot be the first event.
  if (state_ == State::REQUEST_PERMISSION) {
    modal_disclosure_dialog_state_ = webid::DisclosureDialogResult::kBack;
  }

  // If the dialog type is modal and there is only one IDP and one account, show
  // the single account picker.
  if (dialog_type_ == DialogType::MODAL && idp_list_.size() == 1u &&
      accounts_.size() == 1u) {
    state_ = State::SINGLE_ACCOUNT_PICKER;
    account_selection_view_->ShowSingleAccountConfirmDialog(
        accounts_[0], /*show_back_button=*/false);
    UpdateDialogPosition();
    return;
  }
  ShowMultiAccountPicker(accounts_, idp_list_, rp_data_->rp_icon,
                         /*show_back_button=*/false);
  UpdateDialogPosition();
}

void FedCmAccountSelectionView::OnCloseButtonClicked(const ui::Event& event) {
  // Because the close button is a safe button to click and may be visible
  // even when the widget is (partially) occluded, we do not check
  // `is_occluded_by_pip_` here.
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false)) {
    return;
  }

  if (dialog_type_ == DialogType::BUBBLE) {
    // Record the sheet type that the user was closing.
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.ClosedSheetType.Desktop",
                              GetSheetType());
  }

  // Check that state_ at the time of closing is an account chooser, otherwise,
  // closing other dialogs can override the modal_account_chooser_state_.
  if (modal_account_chooser_state_ && (state_ == State::SINGLE_ACCOUNT_PICKER ||
                                       state_ == State::MULTI_ACCOUNT_PICKER)) {
    modal_account_chooser_state_ = webid::AccountChooserResult::kCancelButton;
  }

  if (modal_disclosure_dialog_state_ && state_ == State::REQUEST_PERMISSION) {
    modal_disclosure_dialog_state_ = webid::DisclosureDialogResult::kCancel;
  }

  if (state_ == State::LOADING) {
    modal_loading_dialog_state_ = webid::LoadingDialogResult::kCancel;
  }

  views::Widget* widget = GetDialogWidget();
  if (!widget) {
    OnUserClosedDialog(views::Widget::ClosedReason::kCloseButtonClicked);
    return;
  }

  // Close the dialog in a separate task. The button can be pressed while a
  // dialog view is still running, and closing synchronously would destroy
  // that view while it runs.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FedCmAccountSelectionView::CloseDialogForCloseButton,
                     weak_ptr_factory_.GetWeakPtr(), widget->GetWeakPtr()));
}

void FedCmAccountSelectionView::CloseDialogForCloseButton(
    base::WeakPtr<views::Widget> closing_widget) {
  // Do nothing if the dialog was closed or replaced since the click.
  if (!closing_widget || closing_widget.get() != GetDialogWidget()) {
    return;
  }
  OnUserClosedDialog(views::Widget::ClosedReason::kCloseButtonClicked);
}

void FedCmAccountSelectionView::OnLoginToIdP(const GURL& idp_config_url,
                                             const GURL& idp_login_url,
                                             const ui::Event& event) {
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return;
  }

  if (state_ == State::IDP_SIGNIN_STATUS_MISMATCH) {
    is_mismatch_continue_clicked_ = true;
    popup_window_state_ =
        PopupWindowResult::kAccountsNotReceivedAndPopupNotClosedByIdp;
    UMA_HISTOGRAM_ENUMERATION(
        "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
        MismatchDialogResult::kContinued);
  }

  if (modal_account_chooser_state_) {
    modal_account_chooser_state_ =
        webid::AccountChooserResult::kUseOtherAccountButton;
  }

  if (!RunAndCheckAlive(
          [&]() { delegate_->OnLoginToIdP(idp_config_url, idp_login_url); })) {
    return;
  }
}

void FedCmAccountSelectionView::OnIdpPickerRowClicked(
    const GURL& idp_config_url,
    const GURL& idp_login_url,
    const ui::Event& event) {
  // The modal stays clickable while a pop-up is open. If the user clicks
  // another IDP row, starting a second login would point the request at the
  // new IDP while the pop-up still shows the first IDP's login page. Bringing
  // that pop-up back would not be safe either: the user could enter the
  // credentials of the IDP they just clicked on the other IDP's login page.
  // So ignore the click.
  // TODO(crbug.com/575549004): Decide on the UX for this case, e.g. closing
  // the open pop-up or disabling the modal while a pop-up is open.
  if (popup_window_) {
    return;
  }

  OnLoginToIdP(idp_config_url, idp_login_url, event);
}

void FedCmAccountSelectionView::OnShowIdpPickerClicked(const ui::Event& event) {
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return;
  }

  // The user left the account chooser to use a different account.
  if (modal_account_chooser_state_) {
    modal_account_chooser_state_ =
        webid::AccountChooserResult::kUseOtherAccountButton;
  }

  state_ = State::IDP_PICKER;
  account_selection_view_->ShowIdpPicker(idp_list_, rp_data_->rp_icon,
                                         /*show_back_button=*/true);
  UpdateDialogPosition();
}

void FedCmAccountSelectionView::OnGotIt(const ui::Event& event) {
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return;
  }

  if (!RunAndCheckAlive(
          [&]() { delegate_->OnDismiss(DismissReason::kGotItButton); })) {
    return;
  }
}

void FedCmAccountSelectionView::OnMoreDetails(const ui::Event& event) {
  if (input_protector_->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      is_occluded_by_pip_) {
    return;
  }

  if (!RunAndCheckAlive([&]() { delegate_->OnMoreDetails(); })) {
    return;
  }
  if (!RunAndCheckAlive(
          [&]() { delegate_->OnDismiss(DismissReason::kMoreDetailsButton); })) {
    return;
  }
}

content::WebContents* FedCmAccountSelectionView::ShowModalDialog(
    const GURL& url,
    blink::mojom::RpMode rp_mode,
    content::IdentityRequestDialogController::ShownModalAsyncCallback
        on_shown_async) {
  if (popup_window_) {
    // TODO(crbug.com/324052630): Support add account with multi IDP API. An add
    // account pop-up of a different IDP might be open, so this might need to
    // load the new IDP's login URL.
    //
    // Resizing and focusing the pop-up can synchronously destroy `this`.
    if (!RunAndCheckAlive(
            [&]() { popup_window_->ResizeAndFocusPopupWindow(); })) {
      return nullptr;
    }
    // `ResizeAndFocusPopupWindow()` is not known to close the pop-up, but as a
    // preventative measure, check for null/UAF.
    if (!popup_window_) {
      return nullptr;
    }
  } else {
    popup_window_ = CreatePopupWindow();
  }

  // Position the pop-up window such that the top of the pop-up window lines up
  // with the top of the active mode loading modal. This helps cover the loading
  // modal and direct user attention to the pop-up window. Note that this change
  // does not apply to other pop-up windows such as use other account, instead
  // they will be shown centred.
  if (rp_mode == blink::mojom::RpMode::kActive) {
    popup_window_->SetActiveModeSheetType(GetSheetType());
    if (state_ == State::LOADING) {
      popup_window_->SetCustomYPosition(web_contents()->GetViewBounds().y());
    }
  }

  // The modal should not be hidden when the pop-up window is displayed for
  // better UX.
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
    return nullptr;
  }

  if (tabs::TabInterface* initiating_task_tab = InitiatingTaskTab(tab_)) {
    content::WebContents* initiating_contents =
        initiating_task_tab->GetContents();
    // We check `GetDisplayMode` to track both tab and browser fullscreen.
    bool in_fullscreen =
        initiating_contents->GetDelegate() &&
        initiating_contents->GetDelegate()->GetDisplayMode(
            initiating_contents) == blink::mojom::DisplayMode::kFullscreen;
    // If the tab is running a background actor task and is not in fullscreen,
    // withhold the pop-up until the tab is foregrounded. Fullscreen tabs are
    // not withheld because in that case we'd open a new tab instead of a pop-up
    // window, so there's no need to withhold.
    if (actor::IsRunningBackgroundActorTask(*initiating_contents) &&
        !in_fullscreen) {
      tab_subscriptions_.push_back(
          initiating_task_tab->RegisterDidActivate(base::BindRepeating(
              &FedCmAccountSelectionView::BackgroundTaskTabForegrounded,
              weak_ptr_factory_.GetWeakPtr())));
      withheld_popup_state_.emplace(url, std::move(on_shown_async));
      return nullptr;
    }
  }

  return ShowPopupWindow(url);
}

void FedCmAccountSelectionView::CloseModalDialog() {
  auto show_accounts_callback = std::move(show_accounts_dialog_callback_);
  if (popup_window_) {
    // If the pop-up window is for IDP sign-in (as triggered from the mismatch
    // dialog or the add account button from the account chooser), we do not
    // destroy the bubble widget and wait for the accounts fetch before
    // displaying a dialog.
    // Otherwise if the pop-up window is for AuthZ or error, we destroy the
    // bubble widget and any incoming accounts fetches would not display any
    // dialog.
    // TODO(crbug.com/40281136): Verify if the current behaviour is what we want
    // for AuthZ/error.
    if (IsIdpSigninPopupOpen()) {
      idp_close_popup_time_ = base::TimeTicks::Now();
      hide_dialog_widget_after_idp_login_popup_ = true;
      popup_window_state_ =
          PopupWindowResult::kAccountsNotReceivedAndPopupClosedByIdp;
    }

    // By resetting the observer we prevent a call to OnPopupWindowDestroyed.
    // This ensures that OnPopupWindowDestroyed is only called when the user
    // closes the popup.
    popup_window_->ResetObserver();

    // Closing the pop-up can synchronously destroy `this`, e.g. if it activates
    // another tab.
    if (!RunAndCheckAlive([&]() { popup_window_->ClosePopupWindow(); })) {
      return;
    }
    popup_window_.reset();

    // Preventative check; not known to destroy `this`.
    if (!RunAndCheckAlive([&]() { UpdateDialogVisibilityAndPosition(); })) {
      return;
    }
  }

  if (state_ == State::LOADING) {
    modal_loading_dialog_state_ =
        webid::LoadingDialogResult::kProceedThroughPopup;
  }

  if (show_accounts_callback) {
    std::move(show_accounts_callback).Run();
    // `this` might be deleted now, do not access member variables
    // after this point.
  }
}

content::WebContents* FedCmAccountSelectionView::GetRpWebContents() {
  // This function is only used on Android.
  NOTREACHED();
}

bool FedCmAccountSelectionView::CanFitInWebContents() {
  CHECK(web_contents());
  CHECK(dialog_widget_ || parked_dialog_view_);

  gfx::Size web_contents_size = web_contents()->GetSize();
  gfx::Size preferred_bubble_size =
      dialog_widget_ ? dialog_widget_->GetContentsView()->GetPreferredSize()
                     : parked_dialog_view_->GetPreferredSize();

  // TODO(crbug.com/340368623): Figure out what to do when button flow modal
  // cannot fit in web contents. The offsets kRightMargin and kTopMargin pertain
  // to the bubble widget.
  return preferred_bubble_size.width() <
             (web_contents_size.width() - kRightMargin) &&
         preferred_bubble_size.height() <
             (web_contents_size.height() - kTopMargin);
}

void FedCmAccountSelectionView::UpdateDialogPosition() {
  // Features may not be available under some unit tests. Check first.
  if (auto* tab_dialog_manager = tabs::TabDialogManager::From(tab_)) {
    tab_dialog_manager->UpdateModalDialogBounds();
  }
}

void FedCmAccountSelectionView::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  // The lifetime of FedCmAccountSelectionView is (indirectly) scoped to the
  // lifetime of the WebContents. If the WebContents will be destroyed, then
  // FedCmAccountSelectionView will eventually be destroyed as well. Clear the
  // tab and subscription to avoid doing unnecessary work.
  tab_ = nullptr;
  tab_subscriptions_.clear();
  Close(/*notify_delegate=*/true, /*hide_widget=*/false);
}

void FedCmAccountSelectionView::WillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  // Whether we clear tab_ depends on whether the tab is going to be destroyed,
  // or re-inserted into another window.
  switch (reason) {
    case tabs::TabInterface::DetachReason::kDelete:
      tab_ = nullptr;
      tab_subscriptions_.clear();
      break;
    case tabs::TabInterface::DetachReason::kInsertIntoOtherWindow:
      break;
  }
  // If the tab is going to be detached from the window then we must clear all
  // window-scoped UI.
  Close(/*notify_delegate=*/true, /*hide_widget=*/false);
}

void FedCmAccountSelectionView::ModalUIChanged(tabs::TabInterface* tab) {
  if (tab == tab_.get()) {
    UpdateDialogVisibilityAndPosition();
  }
}

void FedCmAccountSelectionView::BackgroundTaskTabForegrounded(
    tabs::TabInterface* tab) {
  if (withheld_popup_state_) {
    GURL url = withheld_popup_state_->url;
    auto on_shown = std::move(withheld_popup_state_->on_shown);
    withheld_popup_state_.reset();
    if (popup_window_) {
      std::move(on_shown).Run(ShowPopupWindow(url));
    }
  }
}

FedCmModalDialogView* FedCmAccountSelectionView::GetPopupWindowForTesting() {
  return popup_window_.get();
}

void FedCmAccountSelectionView::OnPopupWindowDestroyed() {
  bool user_close_cancels_flow = popup_window_->UserCloseCancelsFlow();
  popup_window_.reset();
  if (!user_close_cancels_flow) {
    // TODO(https://crbug.com/377803489): Delete this code.
    UpdateDialogVisibilityAndPosition();
    return;
  }
  Close(/*notify_delegate=*/true, /*hide_widget=*/false);
}

bool FedCmAccountSelectionView::RunAndCheckAlive(
    base::FunctionRef<void()> callback) {
  base::WeakPtr<FedCmAccountSelectionView> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  callback();
  return weak_this != nullptr;
}

void FedCmAccountSelectionView::ShowVerifyingSheet(
    const IdentityRequestAccountPtr& account) {
  const std::u16string title =
      state_ == State::AUTO_REAUTHN
          ? l10n_util::GetStringUTF16(IDS_VERIFY_SHEET_TITLE_AUTO_REAUTHN)
          : l10n_util::GetStringUTF16(IDS_VERIFY_SHEET_TITLE);
  account_selection_view_->ShowVerifyingSheet(account, title);
}

SheetType FedCmAccountSelectionView::GetSheetType() {
  switch (state_) {
    case State::IDP_SIGNIN_STATUS_MISMATCH:
      return webid::SheetType::kSignInToIdpStatic;

    case State::SINGLE_ACCOUNT_PICKER:
    case State::MULTI_ACCOUNT_PICKER:
    case State::REQUEST_PERMISSION:
    case State::NEWLY_LOGGED_IN_ACCOUNT_PICKER:
    // The IDP picker is part of account selection: closing the IDP login
    // pop-up opened from it must not cancel the flow.
    case State::IDP_PICKER:
      return webid::SheetType::kAccountSelection;

    case State::VERIFYING:
      return webid::SheetType::kVerifying;

    case State::AUTO_REAUTHN:
      return webid::SheetType::kAutoReauthn;

    case State::SIGN_IN_ERROR:
      return webid::SheetType::kSignInError;

    case State::LOADING:
      return webid::SheetType::kLoading;
  }
}

void FedCmAccountSelectionView::Close(bool notify_delegate, bool hide_widget) {
  scoped_user_data_.reset();
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { CancelAmbientBubble(); })) {
    return;
  }
  if (IsAmbientEnabled() && tab_) {
    if (auto* controller = page_actions::PageActionController::From(tab_)) {
      controller->Hide(kActionFederation);
      controller->HideSuggestionChip(kActionFederation);
      controller->HideAnchoredMessage(kActionFederation);
    }
  }

  if (!GetDialogWidget()) {
    CHECK(!account_selection_view_);
    // When the UI is in the AMBIENT state (omnibox chip) or the AMBIENT_BUBBLE
    // state, there is no widget to trigger the standard destruction sequence.
    // We must notify the delegate here to ensure the request is properly
    // terminated.
    if ((dialog_type_ == DialogType::AMBIENT ||
         dialog_type_ == DialogType::AMBIENT_BUBBLE) &&
        notify_delegate) {
      delegate_->OnDismiss(DismissReason::kOther);
    }
    return;
  }

  // The widget is synchronously destroyed.
  CloseWidget(notify_delegate, views::Widget::ClosedReason::kUnspecified,
              hide_widget);
}

views::Widget* FedCmAccountSelectionView::GetDialogWidget() {
  return dialog_widget_.get();
}

bool FedCmAccountSelectionView::IsDialogWidgetVisible() const {
  return dialog_widget_ && dialog_widget_->IsVisible();
}

bool FedCmAccountSelectionView::HasDialogContentsViewForTesting() const {
  return account_selection_view_ || parked_dialog_view_;
}

std::unique_ptr<views::Widget> FedCmAccountSelectionView::CreateDialogWidget() {
  std::unique_ptr<views::Widget> dialog_widget;
  CHECK(account_selection_view_);
  if (dialog_type_ == DialogType::BUBBLE) {
    widget_delegate_ = std::make_unique<AccountSelectionBubbleDelegate>(
        base::WrapUnique(views::AsViewClass<AccountSelectionBubbleView>(
            parked_dialog_view_.release())),
        GetAnchorView());
    dialog_widget =
        base::WrapUnique(views::BubbleDialogDelegate::CreateBubbleDeprecated(
            widget_delegate_.get()->AsBubbleDialogDelegate(),
            views::Widget::InitParams::CLIENT_OWNS_WIDGET));
  } else {
    // Create and show the dialog widget. This is functionally a tab-modal
    // dialog.
    widget_delegate_ = std::make_unique<AccountSelectionModalDelegate>(
        base::WrapUnique(views::AsViewClass<AccountSelectionModalView>(
            parked_dialog_view_.release())));
    gfx::NativeWindow top_level_native_window =
        web_contents()->GetTopLevelNativeWindow();
    views::Widget* top_level_widget =
        views::Widget::GetWidgetForNativeWindow(top_level_native_window);
    dialog_widget = base::WrapUnique(views::DialogDelegate::CreateDialogWidget(
        widget_delegate_.get()->AsDialogDelegate(),
        /*context=*/gfx::NativeWindow(),
        /*parent=*/top_level_widget->GetNativeView()));
  }

  extensions::SecurityDialogTracker::GetInstance()->AddSecurityDialog(
      dialog_widget.get());
  pip_occlusion_observation_ =
      std::make_unique<ScopedPictureInPictureOcclusionObservation>(this);
  pip_occlusion_observation_->Observe(dialog_widget.get());
  return dialog_widget;
}

std::unique_ptr<views::View>
FedCmAccountSelectionView::ExtractDialogContentsView() {
  if (dialog_type_ == DialogType::BUBBLE) {
    return dialog_widget_
        ->RemoveClientContentsView<AccountSelectionBubbleView>();
  }
  return dialog_widget_->RemoveClientContentsView<AccountSelectionModalView>();
}

std::unique_ptr<FedCmModalDialogView>
FedCmAccountSelectionView::CreatePopupWindow() {
  return std::make_unique<FedCmModalDialogView>(delegate_->GetWebContents(),
                                                this);
}

void FedCmAccountSelectionView::ShowDialog(
    views::Widget* widget,
    std::unique_ptr<tabs::TabDialogManager::Params> params) {
  tabs::TabDialogManager::From(tab_)->ShowDialog(widget, std::move(params));
}

void FedCmAccountSelectionView::UpdateDialogVisibility(
    bool requested_visibility) {
  if (auto* tab_dialog_manager = tabs::TabDialogManager::From(tab_)) {
    tab_dialog_manager->UpdateDialogVisibility(requested_visibility);
  }
}

bool FedCmAccountSelectionView::IsDialogManaged(views::Widget* widget) {
  if (auto* tab_dialog_manager = tabs::TabDialogManager::From(tab_)) {
    return tab_dialog_manager->IsDialogManaged(widget);
  }
  return false;
}

scoped_refptr<network::SharedURLLoaderFactory>
FedCmAccountSelectionView::GetURLLoaderFactory() {
  return SystemNetworkContextManager::GetInstance()
      ->GetSharedURLLoaderFactory();
}

views::View* FedCmAccountSelectionView::GetAnchorView() {
  return BrowserElementsViews::From(tab_->GetBrowserWindowInterface())
      ->RetrieveView(kActiveContentsWebViewRetrievalId);
}

AccountSelectionViewBase* FedCmAccountSelectionView::CreateDialogView(
    bool has_modal_support,
    const content::RelyingPartyData& rp_data,
    const std::optional<std::u16string>& idp_title,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    DialogType* out_dialog_type) {
  scoped_refptr<network::SharedURLLoaderFactory> factory =
      GetURLLoaderFactory();

  if (rp_mode == blink::mojom::RpMode::kActive && has_modal_support) {
    *out_dialog_type = DialogType::MODAL;
    parked_dialog_view_ = std::make_unique<AccountSelectionModalView>(
        rp_data, idp_title, rp_context, GetURLLoaderFactory(), this);
  } else {
    *out_dialog_type = DialogType::BUBBLE;
    parked_dialog_view_ = std::make_unique<AccountSelectionBubbleView>(
        rp_data, idp_title, rp_context, GetURLLoaderFactory(), this);
  }
  AccountSelectionViewBase* account_selection_view =
      (*out_dialog_type == DialogType::MODAL)
          ? static_cast<AccountSelectionViewBase*>(
                views::AsViewClass<AccountSelectionModalView>(
                    parked_dialog_view_.get()))
          : static_cast<AccountSelectionViewBase*>(
                views::AsViewClass<AccountSelectionBubbleView>(
                    parked_dialog_view_.get()));
  return account_selection_view;
}

bool FedCmAccountSelectionView::IsIdpSigninPopupOpen() {
  // The IDP sign-in pop-up can be triggered either from the user triggering a
  // active flow with no accounts while the loading dialog is shown, the
  // "Continue" button on the mismatch dialog, the "Add Account" button from
  // an account picker or an IDP row on the IDP picker.
  return popup_window_ && (state_ == State::LOADING ||
                           state_ == State::IDP_SIGNIN_STATUS_MISMATCH ||
                           state_ == State::SINGLE_ACCOUNT_PICKER ||
                           state_ == State::MULTI_ACCOUNT_PICKER ||
                           state_ == State::NEWLY_LOGGED_IN_ACCOUNT_PICKER ||
                           state_ == State::IDP_PICKER);
}

void FedCmAccountSelectionView::PrimaryMainFrameWasResized(bool width_changed) {
  UpdateDialogVisibilityAndPosition();
}

void FedCmAccountSelectionView::HideDialogWidget() {
  UpdateDialogVisibility(false);
  scoped_ignore_input_events_.reset();
  tab_accept_mouse_events_.reset();
}

base::WeakPtr<FedCmAccountSelectionView>
FedCmAccountSelectionView::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void FedCmAccountSelectionView::TabForegrounded(tabs::TabInterface* tab) {
  if (tab == tab_) {
    UpdateDialogVisibilityAndPosition();
  }
}

void FedCmAccountSelectionView::OnWidgetVisibilityChanged(views::Widget* widget,
                                                          bool visible) {
  if (widget != dialog_widget_.get()) {
    return;
  }
  // The bubble doesn't take focus, so Autofill or <datalist> suggestions that
  // are open when it is shown stay open. Hide them, since they render above the
  // bubble and could cover it. The modal takes focus, which hides them.
  if (visible && dialog_type_ == DialogType::BUBBLE && web_contents()) {
    HideAutofillSuggestions(*web_contents());
  }
  // TODO(crbug.com/331166928): This is only null in one test. Fix the test to
  // match production.
  if (input_protector_) {
    input_protector_->VisibilityChanged(visible);
  }
}

void FedCmAccountSelectionView::ShowMultiAccountPicker(
    const std::vector<IdentityRequestAccountPtr>& accounts,
    const std::vector<IdentityProviderDataPtr>& idp_list,
    const gfx::Image& rp_icon,
    bool show_back_button) {
  state_ = State::MULTI_ACCOUNT_PICKER;
  account_selection_view_->ShowMultiAccountPicker(accounts, idp_list, rp_icon,
                                                  show_back_button);
}

void FedCmAccountSelectionView::OnOcclusionStateChanged(bool occluded) {
  if (GetDialogWidget()) {
    GetDialogWidget()->GetContentsView()->SetEnabled(!occluded);
  }
  // Restart the input protection when the dialog is no longer occluded, as
  // other dialogs that observe picture-in-picture occlusion do. Otherwise, the
  // protection still counts from when the dialog was shown, so a click that
  // lands right after the picture-in-picture window goes away is accepted.
  // `input_protector_` is null until the dialog widget is first shown.
  if (is_occluded_by_pip_ && !occluded && input_protector_) {
    input_protector_->MaybeUpdateViewProtectedTimeStamp();
  }
  // SetEnabled does not always seem sufficient for unknown reasons, so we
  // also set this boolean to ignore input. But we still call SetEnabled
  // to visually indicate that input is disabled where possible.
  is_occluded_by_pip_ = occluded;
}

void FedCmAccountSelectionView::LogDialogDismissal(
    DismissReason dismiss_reason) {
  // Check is_mismatch_continue_clicked_ to ensure we don't record this metric
  // after MismatchDialogResult::kContinued has been recorded.
  if (state_ == State::IDP_SIGNIN_STATUS_MISMATCH &&
      !is_mismatch_continue_clicked_ && dialog_widget_) {
    UMA_HISTOGRAM_ENUMERATION(
        "Blink.FedCm.IdpSigninStatus.MismatchDialogResult",
        dismiss_reason == DismissReason::kCloseButton
            ? MismatchDialogResult::kDismissedByCloseIcon
            : MismatchDialogResult::kDismissedForOtherReasons);
  }

  // Pop-up window can only be opened through clicking the "Continue" button on
  // the mismatch dialog. Hence, we record the outcome only after the dialog is
  // closed.
  if (is_mismatch_continue_clicked_ && popup_window_state_) {
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.IdpSigninStatus.PopupWindowResult",
                              *popup_window_state_);
    popup_window_state_ = std::nullopt;
  }

  ukm::SourceId source_id =
      (web_contents() && web_contents()->GetPrimaryMainFrame())
          ? web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId()
          : ukm::kInvalidSourceId;

  // If a modal account chooser was open, record the outcome.
  if (modal_account_chooser_state_) {
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.Button.AccountChooserResult",
                              *modal_account_chooser_state_);
    if (source_id != ukm::kInvalidSourceId) {
      ukm::builders::Blink_FedCm(source_id)
          .SetButton_AccountChooserResult(
              static_cast<int>(*modal_account_chooser_state_))
          .Record(ukm::UkmRecorder::Get());
    }
    modal_account_chooser_state_ = std::nullopt;
  }

  // If a modal loading dialog was open, record the outcome.
  if (modal_loading_dialog_state_) {
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.Button.LoadingDialogResult",
                              *modal_loading_dialog_state_);
    if (source_id != ukm::kInvalidSourceId) {
      ukm::builders::Blink_FedCm(source_id)
          .SetButton_LoadingDialogResult(
              static_cast<int>(*modal_loading_dialog_state_))
          .Record(ukm::UkmRecorder::Get());
    }
    modal_loading_dialog_state_ = std::nullopt;
  }

  // If a modal disclosure dialog was open, record the outcome.
  if (modal_disclosure_dialog_state_) {
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.Button.DisclosureDialogResult",
                              *modal_disclosure_dialog_state_);
    if (source_id != ukm::kInvalidSourceId) {
      ukm::builders::Blink_FedCm(source_id)
          .SetButton_DisclosureDialogResult(
              static_cast<int>(*modal_disclosure_dialog_state_))
          .Record(ukm::UkmRecorder::Get());
    }
    modal_disclosure_dialog_state_ = std::nullopt;
  }
}

void FedCmAccountSelectionView::CloseWidget(bool notify_delegate,
                                            views::Widget::ClosedReason reason,
                                            bool hide_widget) {
  DismissReason dismiss_reason =
      reason == views::Widget::ClosedReason::kCloseButtonClicked
          ? DismissReason::kCloseButton
          : DismissReason::kOther;
  if (!hide_widget) {
    LogDialogDismissal(dismiss_reason);
    input_protector_.reset();
  }

  pip_occlusion_observation_.reset();

  if (hide_widget) {
    // Remove the view contents first which contains all the state information.
    parked_dialog_view_ = ExtractDialogContentsView();
  } else {
    // Otherwise, set this to null to avoid a UaF since it is owned by the
    // dialog widget.
    account_selection_view_ = nullptr;
    parked_dialog_view_.reset();
  }
  scoped_ignore_input_events_.reset();
  tab_accept_mouse_events_.reset();
  dialog_widget_observation_.Reset();
  dialog_widget_.reset();
  widget_delegate_.reset();

  // This delegate call can result in synchronous destruction of `this`. Avoid
  // referencing any members after this call.
  if (notify_delegate) {
    delegate_->OnDismiss(dismiss_reason);
  }
}

void FedCmAccountSelectionView::OnUserClosedDialog(
    views::Widget::ClosedReason reason) {
  // The user closing the dialog will not cancel out of the fedCM flow if the
  // dialog is in the AUTO_REAUTHN or VERIFYING states, since at that point the
  // dialog is just informative.
  bool notify_delegate =
      state_ != State::AUTO_REAUTHN && state_ != State::VERIFYING;
  CloseWidget(notify_delegate, reason, false);
}

void FedCmAccountSelectionView::UpdateDialogVisibilityAndPosition() {
  if (!dialog_widget_ && !account_selection_view_) {
    return;
  }

  bool should_show_dialog = tab_->IsActivated();

  ShouldShowDialog(should_show_dialog);

  if (should_show_dialog) {
    if (!dialog_widget_) {
      dialog_widget_ = CreateDialogWidget();
      dialog_widget_observation_.Observe(dialog_widget_.get());
      dialog_widget_->MakeCloseSynchronous(
          base::BindOnce(&FedCmAccountSelectionView::OnUserClosedDialog,
                         base::Unretained(this)));
    }
    UpdateDialogPosition();
    if (!dialog_widget_->IsVisible() &&
        !IsDialogManaged(dialog_widget_.get())) {
      // Preventative check; not known to destroy `this`.
      if (!RunAndCheckAlive([&]() { ShowDialogWidget(); })) {
        return;
      }
    }
    UpdateDialogVisibility(true);
    return;
  }

  HideDialogWidget();
}

void FedCmAccountSelectionView::ResetDialogWidgetStateOnAnyShow() {
  accounts_widget_shown_callback_.Reset();
  hide_dialog_widget_after_idp_login_popup_ = false;
  chip_impression_recorded_ = false;
  icon_impression_recorded_ = false;
  chip_requested_for_flow_ = false;
  // Any new UI replaces the ambient bubble. `CancelAmbientBubble()` is not
  // known to destroy `this`, but as a preventative measure, call it last.
  CancelAmbientBubble();
}

gfx::Rect FedCmAccountSelectionView::GetDialogBounds() {
  if (auto* bubble = widget_delegate_.get()->AsBubbleDialogDelegate()) {
    return bubble->GetBubbleBounds();
  }
  NOTREACHED();
}

void FedCmAccountSelectionView::ShouldShowDialog(bool& should_show) {
  if (!can_show_ui_) {
    should_show = false;
    return;
  }

  if (dialog_type_ == DialogType::BUBBLE) {
    // Hide the bubble dialog if it can't fit.
    if (!CanFitInWebContents()) {
      should_show = false;
    }

    // Or if a popup is showing.
    if (popup_window_) {
      should_show = false;
    }

    // Or if we want to hide until Show*() is called.
    if (hide_dialog_widget_after_idp_login_popup_) {
      should_show = false;
    }

    if (!tab_->CanShowModalUI()) {
      should_show = false;
    }
  }
}

content::WebContents* FedCmAccountSelectionView::ShowPopupWindow(
    const GURL& url) {
  CHECK(popup_window_);
  // The FedCM dialog should not be dismissed if the use other account pop-up
  // is closed, which can only be triggered from account selection. On the
  // other hand, if the popup is from another flow, then closing the popup
  // should also exit out of the entire FedCM flow.
  bool user_close_cancels_flow =
      GetSheetType() != webid::SheetType::kAccountSelection;
  return popup_window_->ShowPopupWindow(url, user_close_cancels_flow);
}

bool FedCmAccountSelectionView::ShowPageAction(
    const std::vector<IdentityProviderDataPtr>& idp_list,
    const std::vector<IdentityRequestAccountPtr>& accounts) {
  if (!tab_) {
    return false;
  }

  auto* controller = page_actions::PageActionController::From(tab_);
  if (!controller) {
    return false;
  }

  // We currently only support showing the page action when there is exactly one
  // IDP and one account. If there are multiple IDPs or accounts, we fall back
  // to the standard UI. Note that idp_list.size() != 1u is not redundant with
  // accounts.size() != 1u because an IDP can be in a mismatch state (and thus
  // contribute 0 accounts).
  if (idp_list.size() != 1u || accounts.size() != 1u) {
    return false;
  }

  // If the account picture hasn't been decoded yet, we can't show the page
  // action icon.
  if (accounts[0]->decoded_picture.IsEmpty()) {
    return false;
  }

  bool is_returning = accounts[0]->idp_claimed_login_state.value_or(
                          accounts[0]->browser_trusted_login_state) ==
                      content::IdentityRequestAccount::LoginState::kSignIn;

  std::u16string idp_name =
      base::UTF8ToUTF16(accounts[0]->identity_provider->idp_for_display);
  if (is_returning) {
    controller->SetAnchoredMessageText(kActionFederation,
                                       base::UTF8ToUTF16(accounts[0]->email));
    controller->SetAnchoredMessageAction(
        kActionFederation, page_actions::AnchoredMessageActionIconType::kClose,
        /*model=*/nullptr);
    controller->OverrideText(
        kActionFederation,
        l10n_util::GetStringFUTF16(IDS_FEDERATION_SIGN_IN_TITLE, idp_name));
  } else {
    controller->OverrideText(
        kActionFederation,
        l10n_util::GetStringFUTF16(IDS_FEDERATION_SIGN_UP_TITLE, idp_name));
  }

  gfx::ImageSkia avatar = webid::ComputeAccountCircleCroppedPicture(
      *accounts[0], ui::SimpleMenuModel::kDefaultIconSize,
      /*idp_image=*/std::nullopt, 1.0f);
  controller->OverrideImage(kActionFederation,
                            ui::ImageModel::FromImageSkia(avatar));

  // Registers this class as an observer of the page action, so that we can
  // determine the state of the page action when the user clicks on it.
  RegisterAsPageActionObserver(*controller);
  chip_requested_for_flow_ = true;
  controller->Show(kActionFederation);
  controller->ShowSuggestionChip(kActionFederation);
  return true;
}

bool FedCmAccountSelectionView::IsAmbientEnabled() const {
  return base::FeatureList::IsEnabled(features::kFedCmAmbientUI) ||
         (delegate_ && delegate_->GetPassiveDialogVolume() ==
                           content::IdentityRequestDialogController::
                               PassiveDialogVolume::kAmbient);
}

bool FedCmAccountSelectionView::IsAmbientBubbleEnabled() const {
  return base::FeatureList::IsEnabled(features::kFedCmAmbientBubble);
}

bool FedCmAccountSelectionView::ShowAmbientBubble(
    const std::vector<IdentityProviderDataPtr>& idp_list,
    const std::vector<IdentityRequestAccountPtr>& accounts,
    const std::vector<IdentityRequestAccountPtr>& new_accounts) {
  // If the selected account requires disclosure text (e.g. a new account), the
  // user reviews it in the modal dialog after accepting the bubble. See
  // HandleAmbientBubbleDecision().
  // TODO(crbug.com/567563304): Support IdP login status mismatch and the "use
  // other account" flow, which the regular UI offers when accounts are filtered
  // out.
  if (accounts.empty() || !new_accounts.empty() ||
      std::ranges::any_of(
          idp_list,
          &content::IdentityProviderData::has_login_status_mismatch) ||
      std::ranges::any_of(accounts, &Account::is_filtered_out)) {
    return false;
  }
  // An account that needs the disclosure text shows it in the modal dialog,
  // whose Back button shows its account chooser. So if the chooser can't be
  // shown for these identity providers, use the regular UI if any account would
  // show the disclosure text in the modal dialog.
  if (!CanShowModalAccountChooser(idp_list.size()) &&
      std::ranges::any_of(accounts,
                          [](const IdentityRequestAccountPtr& account) {
                            return !account->fields.empty();
                          })) {
    return false;
  }

  // Keep using the existing FedCM UI, including a dialog that is temporarily
  // hidden (parked), if there is one.
  if (GetDialogWidget() || account_selection_view_) {
    return false;
  }

  // While FedCM UI can't be shown, e.g. while an actor task is acting on the
  // tab, use the regular UI, which stays hidden until it can be shown.
  if (!can_show_ui_) {
    return false;
  }

  content::WebContents* contents = web_contents();
  if (!contents ||
      !permissions::PermissionRequestManager::FromWebContents(contents)) {
    return false;
  }

  content::RenderFrameHost* main_frame = contents->GetPrimaryMainFrame();
  auto* controller =
      ambient_signin::AmbientLoginPermissionController::GetOrCreateForPage(
          main_frame->GetPage());
  // Another ambient login request is outstanding, so the controller would
  // reject this one. Fall back to the regular UI.
  if (controller->state() !=
      ambient_signin::AmbientLoginPermissionController::State::kIdle) {
    return false;
  }

  // The credentials are in the same order as the accounts, so the index of the
  // selected credential is also the index of the account in `accounts_`.
  std::vector<ambient_signin::FederatedCredential> federated_credentials;
  federated_credentials.reserve(accounts.size());
  for (const IdentityRequestAccountPtr& account : accounts) {
    ambient_signin::FederatedCredential& federated_credential =
        federated_credentials.emplace_back();
    federated_credential.idp_name =
        base::UTF8ToUTF16(account->identity_provider->idp_for_display);
    // The bubble shows the account name (e.g. "John Doe") in the first row and
    // falls back to the identifier, which may be an email address.
    federated_credential.account_name =
        base::UTF8ToUTF16(account->display_name);
    federated_credential.email = base::UTF8ToUTF16(account->display_identifier);
    federated_credential.idp_origin =
        url::Origin::Create(account->identity_provider->idp_metadata.config_url)
            .GetURL();
    federated_credential.icon =
        ui::ImageModel::FromImageSkia(webid::ComputeAccountCircleCroppedPicture(
            *account, ambient_signin::kAccountPictureSize,
            /*idp_image=*/std::nullopt,
            /*device_scale_factor=*/1.0f));
    // Like in the regular FedCM UI with multiple IdPs, the IdP's icon is a
    // badge on the account picture. There is no badge if the icon is missing,
    // isn't square, or is so small that its safe zone would be scaled up.
    const gfx::ImageSkia idp_icon = account->identity_provider->idp_metadata
                                        .brand_decoded_icon.AsImageSkia();
    if (idp_icon.width() == idp_icon.height() &&
        idp_icon.width() >= ambient_signin::kBadgeImageSize /
                                webid::kMaskableWebIconSafeZoneRatio) {
      federated_credential.badge =
          ui::ImageModel::FromImageSkia(webid::CreateCircleCroppedImage(
              idp_icon, ambient_signin::kBadgeImageSize));
    }
    // Accounts with fields to share show the disclosure text in the modal
    // dialog after the bubble. Other accounts are signed in right away, which
    // the chip shows. These include all sign-in accounts, whose fields content
    // always clears. See HandleAmbientBubbleDecision().
    federated_credential.signs_in_directly = account->fields.empty();
  }

  // TODO(crbug.com/567563304): Use the RP's frame as the requesting frame when
  // FedCM is invoked from an iframe.
  const GURL origin = main_frame->GetLastCommittedOrigin().GetURL();
  // If all accounts would sign up rather than sign in, only the chip is shown,
  // and the bubble opens when the user clicks it. Its button then says
  // "Continue" rather than "Sign in". Otherwise, the collapsed bubble shows an
  // account that signs in, since those are sorted first.
  const bool bubble_starts_open = std::ranges::any_of(
      accounts, [](const IdentityRequestAccountPtr& account) {
        return account->idp_claimed_login_state.value_or(
                   account->browser_trusted_login_state) ==
               Account::LoginState::kSignIn;
      });
  auto request =
      std::make_unique<ambient_signin::AmbientLoginPermissionRequest>(
          origin, std::vector<ambient_signin::PasskeyOrPasswordCredential>(),
          /*credential_selected_callback=*/base::NullCallback(),
          std::move(federated_credentials),
          base::BindOnce(
              &FedCmAccountSelectionView::OnAmbientBubbleAccountSelected,
              ambient_bubble_weak_ptr_factory_.GetWeakPtr()),
          ambient_signin::AmbientLoginPermissionRequest::Options{
              .permission_decided_callback = base::BindRepeating(
                  &FedCmAccountSelectionView::OnAmbientBubbleDecided,
                  ambient_bubble_weak_ptr_factory_.GetWeakPtr()),
              .bubble_starts_open = bubble_starts_open,
              // Like the regular FedCM UI, the bubble shows the iframe's origin
              // only if an identity provider asks for it.
              .title_origin_for_display =
                  rp_data_->iframe_for_display.empty()
                      ? std::nullopt
                      : std::make_optional(rp_data_->iframe_for_display),
              .button_label =
                  bubble_starts_open
                      ? ambient_signin::AmbientLoginPermissionRequest::
                            ButtonLabel::kSignIn
                      : ambient_signin::AmbientLoginPermissionRequest::
                            ButtonLabel::kContinue});

  // Set before adding the request, since the decided callback runs
  // synchronously if the request is rejected right away.
  ambient_bubble_request_pending_ = true;
  ambient_login_permission_controller_ = controller->GetWeakPtr();
  // `RequestPermission()` is not known to destroy `this`, but check as a
  // preventative measure.
  if (!RunAndCheckAlive([&]() {
        controller->RequestPermission(main_frame, std::move(request));
      })) {
    return false;
  }
  if (!ambient_bubble_request_pending_) {
    // The request was rejected right away, e.g. because permission prompts are
    // disabled. Drop the decision posted for it and fall back to the regular
    // UI.
    ambient_bubble_weak_ptr_factory_.InvalidateWeakPtrs();
    return false;
  }
  dialog_type_ = DialogType::AMBIENT_BUBBLE;
  state_ = accounts.size() == 1u ? State::SINGLE_ACCOUNT_PICKER
                                 : State::MULTI_ACCOUNT_PICKER;
  ambient_bubble_used_ = true;

  // TODO(crbug.com/567563304): Notify the delegate when the bubble is actually
  // shown, since PermissionRequestManager may defer showing it.
  if (accounts_widget_shown_callback_) {
    // `OnAccountsDisplayed()` is not known to destroy `this`, but as a
    // preventative measure, do not access members afterwards.
    std::move(accounts_widget_shown_callback_).Run();
  }
  return true;
}

void FedCmAccountSelectionView::OnAmbientBubbleAccountSelected(size_t index) {
  // The decision is handled in OnAmbientBubbleDecided(), which runs right after
  // this.
  ambient_bubble_selected_account_index_ = index;
}

void FedCmAccountSelectionView::OnAmbientBubbleDecided(
    const permissions::PermissionPromptDecision& decision,
    const permissions::PermissionRequestData& request_data) {
  // Only handle the decision on the outstanding request.
  if (!ambient_bubble_request_pending_) {
    return;
  }
  ambient_bubble_request_pending_ = false;
  ambient_login_permission_controller_.reset();

  // Set right before this if the user accepted the bubble. See
  // OnAmbientBubbleAccountSelected().
  std::optional<size_t> selected_account_index =
      std::exchange(ambient_bubble_selected_account_index_, std::nullopt);

  bool accepted = false;
  switch (decision.overall_decision) {
    case PermissionDecision::kAllow:
    case PermissionDecision::kAllowThisTime:
      accepted = true;
      break;
    case PermissionDecision::kDeny:
    case PermissionDecision::kNone:
      accepted = false;
      break;
  }

  // This callback runs synchronously from within
  // PermissionRequestManager::Accept()/Deny()/Dismiss(), which continues to
  // use its internal state (and the prompt view) after the callback returns.
  // Notifying the FedCM backend here can re-enter or tear down UI that the
  // manager is still using, so defer the handling.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FedCmAccountSelectionView::HandleAmbientBubbleDecision,
                     ambient_bubble_weak_ptr_factory_.GetWeakPtr(),
                     accepted ? selected_account_index : std::nullopt));
}

void FedCmAccountSelectionView::HandleAmbientBubbleDecision(
    std::optional<size_t> selected_account_index) {
  // Bail out if the request was closed or replaced in the meantime.
  if (!delegate_ || dialog_type_ != DialogType::AMBIENT_BUBBLE ||
      (state_ != State::SINGLE_ACCOUNT_PICKER &&
       state_ != State::MULTI_ACCOUNT_PICKER) ||
      ambient_bubble_request_pending_) {
    return;
  }

  if (!selected_account_index) {
    // The request was dismissed or ignored, e.g. because the chip expired or
    // the tab navigated away. Closing the bubble keeps the chip, and the
    // request pending.
    // TODO(crbug.com/567563304): Tell apart requests whose bubble the user
    // closed so that the appropriate `DismissReason` can be recorded. The
    // backend doesn't embargo after the ambient bubble either way, see
    // `IsAmbientBubbleUsed()`.
    // `this` may be deleted after this call.
    std::ignore = RunAndCheckAlive(
        [&]() { delegate_->OnDismiss(DismissReason::kOther); });
    return;
  }

  // Showing other UI would have cancelled the bubble, so `accounts_` still has
  // the accounts that the bubble showed.
  IdentityRequestAccountPtr account = accounts_[*selected_account_index];
  if (!account->fields.empty()) {
    // The ambient bubble does not show the disclosure text, so let the user
    // review it in the modal dialog before continuing.
    ShowRequestPermissionModal(account);
    return;
  }

  state_ = State::VERIFYING;
  // `this` may be deleted after this call.
  std::ignore = RunAndCheckAlive([&]() {
    delegate_->OnAccountSelected(
        account->identity_provider->idp_metadata.config_url, account->id,
        account->idp_claimed_login_state.value_or(
            account->browser_trusted_login_state));
  });
}

void FedCmAccountSelectionView::ShowRequestPermissionModal(
    const IdentityRequestAccountPtr& account) {
  CHECK(rp_data_);
  CHECK(!GetDialogWidget());
  if (!tab_) {
    // `this` may be deleted after this call.
    std::ignore = RunAndCheckAlive(
        [&]() { delegate_->OnDismiss(DismissReason::kOther); });
    return;
  }

  // Reset the state like other methods that show UI. Unlike `Show()`, the
  // delegate is not notified that the accounts were displayed, since it was
  // notified when the ambient bubble or the bubble was shown.
  // Preventative check; not known to destroy `this`.
  if (!RunAndCheckAlive([&]() { ResetDialogWidgetStateOnAnyShow(); })) {
    return;
  }

  // Pass kActive so that the modal dialog is used even though the request is
  // in passive mode. Title the dialog with the identity provider of `account`,
  // since the request may have several.
  const content::IdentityProviderData& idp_data = *account->identity_provider;
  CreateOrUpdateViewAndWidget(
      *rp_data_, base::UTF8ToUTF16(idp_data.idp_for_display),
      idp_data.rp_context, blink::mojom::RpMode::kActive,
      /*has_modal_support=*/true);
  CHECK(dialog_type_ == DialogType::MODAL);

  state_ = State::REQUEST_PERMISSION;
  account_selection_view_->ShowRequestPermissionDialog(account);
  // This is a placeholder assuming the tab containing the disclosure dialog
  // will be closed. This will be updated upon clicking the continue, back or
  // cancel button.
  // TODO(crbug.com/581372729): Record the modal dialog metrics for passive mode
  // flows separately from the active mode flow.
  modal_disclosure_dialog_state_ = webid::DisclosureDialogResult::kDestroy;
  UpdateDialogVisibilityAndPosition();
}

void FedCmAccountSelectionView::CancelAmbientBubble() {
  // Drop the callbacks of the request, including the decision reported when
  // the request is cancelled below, and a decision that was already made but
  // has not been handled yet.
  ambient_bubble_weak_ptr_factory_.InvalidateWeakPtrs();
  if (!ambient_bubble_request_pending_) {
    return;
  }
  ambient_bubble_request_pending_ = false;
  // The user didn't accept the bubble. The UI that replaces it, if any, works
  // as without the bubble, e.g. closing it can embargo the RP.
  ambient_bubble_used_ = false;
  base::WeakPtr<ambient_signin::AmbientLoginPermissionController> controller =
      ambient_login_permission_controller_;
  ambient_login_permission_controller_.reset();
  if (controller) {
    // This cancels the request whether `PermissionRequestManager` is showing it
    // or has queued it. `Reset()` is not known to destroy `this`, but as a
    // preventative measure, do not access members afterwards.
    controller->Reset();
  }
}

void FedCmAccountSelectionView::RecordPageActionImpression(
    const page_actions::PageActionState& page_action,
    AmbientImpression signin,
    AmbientImpression signup) {
  bool is_returning = accounts_.size() == 1u &&
                      accounts_[0]->idp_claimed_login_state.value_or(
                          accounts_[0]->browser_trusted_login_state) ==
                          content::IdentityRequestAccount::LoginState::kSignIn;
  base::UmaHistogramEnumeration("Blink.FedCm.Ambient.Impression",
                                is_returning ? signin : signup);
}

void FedCmAccountSelectionView::OnPageActionIconShown(
    const page_actions::PageActionState& next) {
  // When the user clicks on the UI, the state transitions to `VERIFYING` and
  // the page action is updated to show a "Signing in..." chip. This is part of
  // the authentication process and should not be recorded as a new impression.
  if (state_ == State::VERIFYING || icon_impression_recorded_) {
    return;
  }
  // If we requested the page action to be shown as a chip, we ignore this
  // initial icon shown notification because the UI is supposed to show a
  // suggestion chip. We will log the icon impression later if and when the chip
  // collapses.
  if (chip_requested_for_flow_) {
    return;
  }
  icon_impression_recorded_ = true;
  RecordPageActionImpression(next, AmbientImpression::kSignInIcon,
                             AmbientImpression::kSignUpIcon);
}

void FedCmAccountSelectionView::OnPageActionChipShown(
    const page_actions::PageActionState& next) {
  // When the user clicks on the UI, the state transitions to `VERIFYING` and
  // the page action is updated to show a "Signing in..." chip. This is part of
  // the authentication process and should not be recorded as a new impression.
  if (state_ == State::VERIFYING || chip_impression_recorded_) {
    return;
  }
  chip_impression_recorded_ = true;
  RecordPageActionImpression(next, AmbientImpression::kSignInChip,
                             AmbientImpression::kSignUpChip);
}

void FedCmAccountSelectionView::OnPageActionChipHidden(
    const page_actions::PageActionState& next) {
  // When the user clicks on the UI, the state transitions to `VERIFYING` and
  // the page action is updated to show a "Signing in..." chip. This is part of
  // the authentication process and should not be recorded as a new impression.
  if (state_ == State::VERIFYING) {
    return;
  }
  // If the chip is hidden, but the icon is still showing, then it has collapsed
  // to a static icon. This is when the user actually sees it as an icon.
  if (next.showing && !icon_impression_recorded_) {
    icon_impression_recorded_ = true;
    RecordPageActionImpression(next, AmbientImpression::kSignInIcon,
                               AmbientImpression::kSignUpIcon);
  }
}

void FedCmAccountSelectionView::OnPageActionAnchoredMessageShown(
    const page_actions::PageActionState& next) {
  RecordPageActionImpression(next, AmbientImpression::kSignInAnchoredMessage,
                             AmbientImpression::kSignUpAnchoredMessage);
}

}  // namespace webid
