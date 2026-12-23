// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_AUTOFILL_BOTTOM_SHEET_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_AUTOFILL_BOTTOM_SHEET_TAB_HELPER_H_

#import <map>
#import <memory>
#import <set>
#import <string>

#import "base/callback_list.h"
#import "base/gtest_prod_util.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_multi_source_observation.h"
#import "components/autofill/core/browser/field_types.h"
#import "components/autofill/core/browser/foundations/autofill_manager.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/password_manager/ios/password_generation_provider.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/save_card_bottom_sheet_model.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/virtual_card_enrollment_callbacks.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "url/origin.h"

class AutofillAiSaveEntityPromptModel;
class AutofillPendingPromptManager;

namespace actor {
enum class ActorControlState;
}  // namespace actor

namespace autofill {
class AutofillBottomSheetObserver;
class CardUnmaskAuthenticationSelectionDialogControllerImpl;
struct FormActivityParams;
class VirtualCardEnrollUiModel;
}  // namespace autofill

namespace web {
class ScriptMessage;
}  // namespace web

@protocol AutofillCommands;
@class CommandDispatcher;
@protocol FormInputSuggestionsProvider;
@class FormSuggestion;

// Status of the user gesture check when attempting to show the payments bottom
// sheet.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PaymentsBottomSheetUserGestureStatus)
enum class PaymentsBottomSheetUserGestureStatus {
  kValidGesture = 0,
  kNoUserGesture = 1,
  kUserNotInteracting = 2,
  kMaxValue = kUserNotInteracting,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:PaymentsBottomSheetUserGestureStatus)

// Histogram name for recording the user gesture status when attempting to show
// the payments bottom sheet.
inline constexpr std::string_view
    kPaymentsBottomSheetUserGestureStatusHistogram =
        "IOS.PaymentsBottomSheet.UserGestureStatus";

// This class manages state and events relating to the showing of various bottom
// sheets for Autofill/Password Manager.
//
// Some bottom sheets show in response to browser-layer interactions. These can
// be instantiated directly using public Show... methods.
//
// Others show in response to JS-layer interactions. In these cases, this class
// attaches/detaches listeners in the document, and shows the appropriate bottom
// sheet when these listeners are triggered.
class AutofillBottomSheetTabHelper
    : public web::WebFramesManager::Observer,
      public web::WebStateObserver,
      public web::WebStateUserData<AutofillBottomSheetTabHelper>,
      public autofill::AutofillManager::Observer {
 public:
  // Maximum number of times the credential bottom sheet can be
  // dismissed before it gets disabled.
  static constexpr int kCredentialBottomSheetMaxDismissCount = 3;

  // Maximum number of times the password generation bottom sheet can be
  // dismissed before it gets disabled.
  static constexpr int kPasswordGenerationBottomSheetMaxDismissCount = 3;

  AutofillBottomSheetTabHelper(const AutofillBottomSheetTabHelper&) = delete;
  AutofillBottomSheetTabHelper& operator=(const AutofillBottomSheetTabHelper&) =
      delete;

  ~AutofillBottomSheetTabHelper() override;

  // Observer registration methods.
  void AddObserver(autofill::AutofillBottomSheetObserver* observer);
  void RemoveObserver(autofill::AutofillBottomSheetObserver* observer);

  // Returns a weak pointer to this tab helper.
  base::WeakPtr<AutofillBottomSheetTabHelper> GetWeakPtr();

  // Shows the card unmask authentication selection bottom sheet. The
  // `model_controller` are stored and retrieved later by the appropriate
  // coordinator.
  void ShowCardUnmaskAuthenticationSelection(
      std::unique_ptr<
          autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>
          model_controller);

  // Shows the Autofill AI Save Entity bottom sheet prompt.
  void ShowAutofillAiSaveEntityBottomSheet(
      std::unique_ptr<AutofillAiSaveEntityPromptModel> model);

  // Returns a non-owning pointer to the pending Autofill AI Save Entity prompt
  // model, if one exists on this tab. Used by the coordinator and mediator to
  // inspect parameters and bind to the active prompt without consuming it.
  const AutofillAiSaveEntityPromptModel* GetAutofillAiSaveEntityPromptModel()
      const;
  AutofillAiSaveEntityPromptModel* GetAutofillAiSaveEntityPromptModel();

  // Takes and transfers ownership of the pending Autofill AI Save Entity
  // prompt model from the tab helper. Used by the mediator when the user
  // makes a terminal decision (accept, cancel, dismiss) to report the outcome
  // and clear the pending state.
  std::unique_ptr<AutofillAiSaveEntityPromptModel>
  TakeAutofillAiSaveEntityPromptModel();
  // Send a command to show save card bottomsheet.
  void ShowSaveCardBottomSheet(
      std::unique_ptr<autofill::SaveCardBottomSheetModel> model);

  // Send a command to show the VCN enrollment Bottom Sheet.
  void ShowVirtualCardEnrollmentBottomSheet(
      std::unique_ptr<autofill::VirtualCardEnrollUiModel> model,
      autofill::VirtualCardEnrollmentCallbacks callbacks);

  // Send a command to show the bottom sheet to edit an address.
  // The address to be shown/worked upon in this bottom sheet is fetched via the
  // `AutofillSaveUpdateAddressProfileDelegateIOS` delegate.
  void ShowEditAddressBottomSheet();

  // Handler for JavaScript messages. Dispatch to more specific handler.
  void OnFormMessageReceived(const web::ScriptMessage& message);

  // Sets the bottom sheet AutofillCommands handler.
  void SetAutofillBottomSheetHandler(id<AutofillCommands> commands_handler);

  // Sets the password generation provider used for proactive password
  // generation.
  void SetPasswordGenerationProvider(
      id<PasswordGenerationProvider> generation_provider);

  // Prepare bottom sheet using data from the password form prediction.
  void AttachPasswordListeners(
      const std::vector<autofill::FieldRendererId>& renderer_ids,
      const std::string& frame_id);

  // Prepare proactive password generation bottom sheet using data from the
  // password form prediction.
  void AttachPasswordGenerationListeners(
      const std::vector<autofill::FieldRendererId>& renderer_ids,
      const std::string& frame_id);

  // Detach the password listeners, which will deactivate the credential bottom
  // sheet on the provided frame.
  void DetachPasswordListeners(const std::string& frame_id, bool refocus);

  // Detaches the password listeners, which will deactivate the credential
  // bottom sheet on all frames. Refocuses on the last field that triggered a
  // bottom sheet if `refocus` is true, which can be a login field or any other
  // field associated with a bottom sheet. The last element is reset after
  // focusing, meaning that refocusing multiple times will be no op until a new
  // sheet is presented.
  void DetachPasswordListenersForAllFrames(bool refocus);

  // Detach the password generation listeners, which will deactivate the
  // proactive password generation bottom sheet on all frames.
  void DetachPasswordGenerationListenersForAllFrames();

  // Detach the payments listeners, which will deactivate the payments bottom
  // sheet on all frames.
  void DetachPaymentsListenersForAllFrames();

  // Detach the Ambient Autofill notice listeners, which will deactivate the
  // Ambient Autofill notice bottom sheet on all frames.
  void DetachAmbientAutofillNoticeListenersForAllFrames(bool refocus);

  // Refocuses on the last field that triggered a bottom sheet (which can be a
  // login field or any other field associated with a bottom sheet) and restores
  // first responder focus to the web view once JavaScript refocusing completes.
  void RefocusElementIfNeeded(const std::string& frame_id);

  // WebStateObserver:
  void WasShown(web::WebState* web_state) override;
  void WasHidden(web::WebState* web_state) override;
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void RenderProcessGone(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // web::WebFramesManager::Observer:
  void WebFrameBecameAvailable(web::WebFramesManager* web_frames_manager,
                               web::WebFrame* web_frame) override;
  void WebFrameBecameUnavailable(web::WebFramesManager* web_frames_manager,
                                 const std::string& frame_id,
                                 bool removing_all_frames) override;

  // autofill::AutofillManager::Observer:
  void OnAutofillManagerStateChanged(
      autofill::AutofillManager& manager,
      autofill::AutofillManager::LifecycleState old_state,
      autofill::AutofillManager::LifecycleState new_state) override;
  void OnFieldTypesDetermined(autofill::AutofillManager& manager,
                              autofill::FormGlobalId form_id,
                              FieldTypeSource source) override;

  // Returns the controller for authentication selection.
  // The caller takes ownership and subsequent calls will return nullptr until
  // another instance of the dialog is shown again by calling
  // ShowCardUnmaskAuthenticationSelection().
  std::unique_ptr<
      autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>
  GetCardUnmaskAuthenticationSelectionDialogController();

  // Returns a non-owning pointer to the model for save card bottomsheet.
  const autofill::SaveCardBottomSheetModel* GetSaveCardBottomSheetModel() const;
  autofill::SaveCardBottomSheetModel* GetSaveCardBottomSheetModel();

  // Takes and transfers ownership of the pending Save Card bottom sheet model.
  // Used by the coordinator on `didAccept` to manage in-flight upload.
  std::unique_ptr<autofill::SaveCardBottomSheetModel>
  TakeSaveCardBottomSheetModel();

  // Used to get the callbacks to be run on completion of the VCN enrollment UI.
  // This value is moved and should only be retrieved once per bottom sheet.
  autofill::VirtualCardEnrollmentCallbacks GetVirtualCardEnrollmentCallbacks();

  // Updates the listeners for the payments form corresponding to `form_id`.
  // Only attaches the listeners on newly discovered payment fields when
  // `only_new` is true, or attaches the listeners on all payment fields
  // otherwise. When listeners invalidation is enabled, it also detaches the
  // listeners for the fields that are no longer related to payments (from later
  // discovery).
  void UpdateListenersForPaymentsForm(autofill::AutofillManager& manager,
                                      autofill::FormGlobalId form_id,
                                      bool only_new);

  // Updates the page listeners for the Ambient Autofill notice. If the user is
  // eligible to see the notice, this method scans the fields of the form
  // specified by `form_id` and attaches focus event listeners to the fields
  // that have Autofill AI types. Tapping or focusing on these fields will
  // trigger the notice bottom sheet.
  void UpdateListenersForAmbientAutofillForm(autofill::AutofillManager& manager,
                                             autofill::FormGlobalId form_id,
                                             bool only_new);

 private:
  friend class web::WebStateUserData<AutofillBottomSheetTabHelper>;
  FRIEND_TEST_ALL_PREFIXES(AutofillBottomSheetTabHelperTest,
                           DidStartNavigationCancelsPendingCallbacks);
  FRIEND_TEST_ALL_PREFIXES(AutofillBottomSheetTabHelperTest,
                           RenderProcessGoneClearsState);
  FRIEND_TEST_ALL_PREFIXES(
      AutofillBottomSheetTabHelperTest,
      UpdateListenersForPaymentsForm_ListenersInvalidation_SkipsEmptyDetaches);

  explicit AutofillBottomSheetTabHelper(web::WebState* web_state);

  // Check whether the credential bottom sheet has been dismissed too many times
  // by the user.
  bool HasReachedCredentialBottomSheetDismissLimit();

  // Check whether the password generation bottom sheet has been dismissed
  // too many times by the user.
  bool HasReachedPasswordGenerationDismissLimit();

  // Prepares the bottom sheet using data from the form prediction. Does nothing
  // if `renderer_ids` is empty or `frame_id` does not resolve to a live frame.
  void AttachListeners(
      const std::vector<autofill::FieldRendererId>& renderer_ids,
      std::map<std::string, std::set<autofill::FieldRendererId>>&
          registered_renderer_ids_by_frame,
      const std::string& frame_id,
      bool allow_autofocus,
      bool only_new);

  // Attaches focus listeners for `renderer_ids` in `frame_id` in JavaScript
  // without modifying registration maps or
  // `active_listener_renderer_ids_by_frame_`. Does nothing if `web_state_` is
  // null, `renderer_ids` is empty, or `frame_id` does not resolve to a live
  // frame.
  void AttachListenersInJavaScript(
      const std::string& frame_id,
      const std::vector<autofill::FieldRendererId>& renderer_ids,
      bool allow_autofocus);

  // Detaches focus listeners for `renderer_ids` in `frame_id`, deactivating the
  // associated bottom sheet and removing them from
  // `active_listener_renderer_ids_by_frame_`. Does nothing if `frame_id` does
  // not resolve to a live frame, or if `renderer_ids` is empty and `refocus` is
  // false.
  void DetachListenersForFrame(
      const std::string& frame_id,
      const std::set<autofill::FieldRendererId>& renderer_ids,
      bool refocus);

  // Detaches focus listeners for `renderer_ids` in `frame_id` in JavaScript
  // without modifying `active_listener_renderer_ids_by_frame_`.
  void DetachListenersInJavaScript(
      const std::string& frame_id,
      const std::set<autofill::FieldRendererId>& renderer_ids,
      bool refocus);

  // Handles `ActorTabHelper` control state changes by suspending active JS
  // listeners while `kActorControlled` and re-attaching them once actor
  // control ends.
  void OnActorControlStateChanged(actor::ActorControlState previous_state,
                                  actor::ActorControlState new_state);

  // Send command to show the Credential Bottom Sheet.
  void ShowCredentialBottomSheet(const autofill::FormActivityParams& params);

  // Send command to show the Ambient Autofill notice bottom sheet.
  void ShowAmbientAutofillNotice(const autofill::FormActivityParams& params);

  // Conditionally show the payments bottom sheet based on the Autofill
  // suggestions that can be retrieved for the form that corresponds to
  // `params`.
  void MaybeShowPaymentsBottomSheet(const autofill::FormActivityParams& params);

  // Send command to show the Payments Bottom Sheet.
  void ShowPaymentsBottomSheet(const autofill::FormActivityParams& params);

  // Sends command to show the scan save and fill Bottom Sheet for the bound
  // `suggestion`.
  void ShowScanCardSaveAndFillBottomSheet(
      const autofill::FormActivityParams& params,
      FormSuggestion* suggestion);

  // Called when the suggestions are retrieved for the payments bottom sheet.
  void OnSuggestionsRetrievedForPaymentsBottomSheet(
      const autofill::FormActivityParams& params,
      base::TimeTicks start_timestamp,
      NSArray<FormSuggestion*>* suggestions,
      id<FormInputSuggestionsProvider> provider);

  // Shows the password generation suggestion view controller.
  void ShowProactivePasswordGenerationBottomSheet(
      const autofill::FormActivityParams& params);

  // Cancels any pending asynchronous suggestion queries (e.g. for payments
  // bottom sheet) associated with a previous page or document.
  void CancelPendingSuggestionRequests();

  // Password generation provider used to trigger proactive password generation
  id<PasswordGenerationProvider> generation_provider_;

  // Handler used to request showing the Autofill bottom sheet.
  __weak id<AutofillCommands> commands_handler_;

  // The WebState with which this object is associated.
  raw_ptr<web::WebState> web_state_;

  // TODO(crbug.com/585077444): Remove once this class uses FormGlobalIds.
  base::ScopedObservation<web::WebFramesManager,
                          web::WebFramesManager::Observer>
      frames_manager_observation_{this};

  base::ScopedMultiSourceObservation<autofill::AutofillManager,
                                     autofill::AutofillManager::Observer>
      autofill_manager_observations_{this};

  // List of credential bottom sheet related renderer ids, mapped to a frame id.
  // TODO(crbug.com/585077444): Maybe migrate to FieldGlobalIds.
  std::map<std::string, std::set<autofill::FieldRendererId>>
      registered_password_renderer_ids_;

  // List of payments bottom sheet related renderer ids, mapped to a frame id.
  // TODO(crbug.com/585077444): Migrate to FieldGlobalIds.
  std::map<std::string, std::set<autofill::FieldRendererId>>
      registered_payments_renderer_ids_;

  // List of Ambient Autofill notice bottom sheet related renderer ids, mapped
  // to a frame id.
  std::map<std::string, std::set<autofill::FieldRendererId>>
      registered_ambient_renderer_ids_;

  // Set of proactive password generation bottom sheet related renderer ids,
  // mapped to their frame id.
  // TODO(crbug.com/585077444): Migrate to FieldGlobalIds.
  std::map<std::string, std::set<autofill::FieldRendererId>>
      registered_password_generation_renderer_ids_;

  // Renderer IDs per frame whose listeners are currently active (or suspended
  // solely because the tab is `kActorControlled`). Unlike the
  // `registered_*_renderer_ids_` maps, IDs are removed here when explicitly
  // detached so already-shown or dismissed bottom sheets are not re-armed when
  // actor control ends.
  std::map<std::string, std::set<autofill::FieldRendererId>>
      active_listener_renderer_ids_by_frame_;

  // Subscription to `ActorTabHelper` control state changes for `web_state_`.
  base::CallbackListSubscription actor_control_state_subscription_;

  base::ObserverList<autofill::AutofillBottomSheetObserver>::Unchecked
      observers_;

  // A controller for the authentication selection. This will be reset once
  // GetCardUnmaskAuthenticationSelectionDialogController is called.
  std::unique_ptr<
      autofill::CardUnmaskAuthenticationSelectionDialogControllerImpl>
      card_unmask_authentication_selection_controller_;

  // Callbacks to be run when the virtual card enrollment bottom sheet UI has
  // completed.
  autofill::VirtualCardEnrollmentCallbacks virtual_card_enrollment_callbacks_;

  // Coordinates lifecycle of staged pending prompts across tab switches.
  std::unique_ptr<AutofillPendingPromptManager> pending_prompt_manager_;

  // Weak pointers handed out to pending suggestion retrieval callbacks. Kept
  // separate from `weak_factory_` because `CancelPendingSuggestionRequests()`
  // invalidates the whole factory, and only suggestion requests may be
  // cancelled that way.
  base::WeakPtrFactory<AutofillBottomSheetTabHelper>
      suggestion_request_weak_factory_{this};

  // Must remain the last member so weak pointers are invalidated before
  // `pending_prompt_manager_` and other members are destroyed.
  base::WeakPtrFactory<AutofillBottomSheetTabHelper> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MODEL_BOTTOM_SHEET_AUTOFILL_BOTTOM_SHEET_TAB_HELPER_H_
