// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTEXTUAL_SEARCH_INPUT_STATE_MODEL_H_
#define COMPONENTS_CONTEXTUAL_SEARCH_INPUT_STATE_MODEL_H_

#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ref.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/input_state_model_routing.h"
#include "components/omnibox/common/input_state.h"
#include "components/prefs/pref_change_registrar.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"

class GURL;
class PrefService;
namespace contextual_search {

using omnibox::InputState;
using omnibox::InputType;
using omnibox::SearchboxConfig;

// Enum values are persisted to preferences (as integers). Do not reorder,
// delete, or reuse values.
enum class DriveConsentState {
  kNotReady = 0,
  kRestricted = 1,
  kConsent = 2,
  kNotConsent = 3
};

// Manages the state of composebox inputs including tools, models, and
// multimodal inputs.
class InputStateModel {
 public:
  using Subscriber = base::RepeatingCallback<void(const InputState&)>;

  // Constructor takes in a `ContextualSearchSessionHandle` to get uploaded file
  // info.
  InputStateModel(
      contextual_search::ContextualSearchSessionHandle& session_handle,
      const SearchboxConfig& config,
      const GURL& active_url,
      bool is_off_the_record,
      bool is_signed_in,
      bool browser_identity_matches_aim_identity);
  InputStateModel(
      const InputStateModel& other,
      contextual_search::ContextualSearchSessionHandle& new_session_handle);
  virtual ~InputStateModel();

  base::WeakPtr<InputStateModel> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Returns true if this model was initialized with a valid, non-empty
  // searchbox config.
  bool has_valid_config() const { return has_valid_config_; }

  // Returns true if `config` is non-null and contains rules or configuration
  // entries for tools, models, or input types.
  static bool IsConfigPopulated(const omnibox::SearchboxConfig* config);

  // Returns the tools from `config` that should be offered to the user, i.e.
  // the tools that end up in `InputState::allowed_tools`. This is independent
  // of any session state, so it can be used by surfaces that need to know
  // which tools are available before a session is started. Expects `config`
  // to already have had `omnibox::FillMissingKeys()` applied.
  static std::vector<omnibox::ToolKey> GetAllowedTools(
      const omnibox::SearchboxConfig& config,
      bool is_off_the_record);

  // Returns the current input types from the session handle.
  static std::vector<InputType> GetCurrentInputTypes(
      const contextual_search::ContextualSearchSessionHandle* session_handle);

  // Add a subscriber to this model.
  base::CallbackListSubscription Subscribe(Subscriber callback);

  // Initializes the model and notifies subscribers of the initial state.
  void Initialize();

  // Updates the searchbox configuration. If `config` contains new or updated
  // configuration, or clears a previously populated configuration, repopulates
  // allowed tools, models, and inputs, and notifies subscribers. Returns true
  // if the configuration changed and subscribers were notified.
  bool UpdateConfig(const omnibox::SearchboxConfig& config);

  // Updates the identity state and re-evaluates allowed and disabled inputs
  // as well as the placeholder hint text.
  void SetIdentityState(bool is_signed_in,
                        bool browser_identity_matches_aim_identity);

  // Sets whether the embedder can show a Drive picker (true by default) and
  // re-evaluates allowed and disabled inputs.
  // TODO(crbug.com/594104452): See if Drive eligibility can be server-driven
  // so clients cannot override server-side eligibility.
  void SetDrivePickerAvailable(bool available);

  // Set a new tool.
  void SetActiveTool(omnibox::ToolKey tool);

  // Set a new model.
  void SetActiveModel(omnibox::ModelKey model);
  void UpdateStateFromUrl(const GURL& url);

  // Called when an input of type `InputType` is added or deleted.
  void OnContextChanged();

  // Set whether smart tab sharing is active.
  void SetSmartTabSharingActive(bool active);

  bool IsSmartTabSharingActive() const { return is_smart_tab_sharing_active_; }

  // Sets the tools that should be forced to be disabled.
  void SetPermanentlyDisabledTools(const std::vector<omnibox::ToolKey>& tools);

  // Sets the input types that should be forced to be disabled.
  void SetPermanentlyDisabledInputTypes(
      const std::vector<InputType>& input_types);

  // Enables or disables an input type based on parameters.
  void TogglePermanentlyDisabledInputType(InputType input_type, bool disabled);

  // Gets additional query params for the current state.
  std::map<std::string, std::string> GetAdditionalQueryParams();

  // Returns where to send the current query (AIM or the Search results page)
  // and its URL params. Without dynamic AIM fulfillment, that's always AIM
  // with `GetAdditionalQueryParams()`.
  FulfillmentDecision GetFulfillmentDecision();

  // Turns on dynamic AIM fulfillment: `InputState::will_fulfill_in_aim` is
  // computed instead of always true. One-way, since the model can be shared by
  // handlers that didn't opt in, and safe to call more than once.
  void EnableDynamicAimFulfillment();
  bool dynamic_aim_fulfillment_enabled() const {
    return dynamic_aim_fulfillment_enabled_;
  }

  // Sets the server-provided SRP input mode. If present and
  // `kDynamicAimFulfillmentUseServerInputRules` is enabled, this is used
  // instead of the Finch `srp_input_mode` param.
  void SetServerSrpInputMode(std::optional<SrpInputMode> server_srp_input_mode);
  std::optional<SrpInputMode> server_srp_input_mode() const {
    return server_srp_input_mode_;
  }

  // Returns whether the current attachments may go to SRP under the SRP input
  // mode in effect, regardless of AI Mode, tools and models. Always false
  // without dynamic AIM fulfillment.
  bool CanAttachmentsGoToSrp() const;

  // Enters AI Mode without picking a model, e.g. for the Omnibox AI Mode
  // button. With dynamic AIM fulfillment, routing then shows the default model,
  // including once the models arrive or the model opts in later.
  void EnterAimMode();

  // Returns the current state.
  const InputState& GetInputState() const;

  contextual_search::ContextualSearchSessionHandle* session_handle() const {
    return session_handle_.get();
  }

  // Methods for testing.
  void set_state_for_testing(const InputState& state) { state_ = state; }
  const InputState& get_state_for_testing() { return state_; }
  bool is_signed_in_for_testing() const { return is_signed_in_; }
  bool browser_identity_matches_aim_identity_for_testing() const {
    return browser_identity_matches_aim_identity_;
  }

  struct LensCrop {
    std::string data_uri;
    bool operator==(const LensCrop&) const = default;
  };

  // Lens region crop storage.
  // There is only ever one region crop; setting a crop clears any existing
  // crop.
  void SetLensCrop(const std::string& data_uri);
  std::optional<std::string> GetLensCrop() const;
  void RemoveLensCrop();
  const std::optional<LensCrop>& lens_crop() const { return lens_crop_; }
  uint64_t lens_crop_sequence() const { return lens_crop_sequence_; }

  // Sets the `PrefService`.
  void SetPrefService(PrefService* pref_service);

  // Returns the effective input types. This includes explicitly uploaded
  // inputs from the session, and the implicit browser tab input if Smart Tab
  // Sharing is active and allowed by the current tool/model rules.
  std::vector<InputType> GetEffectiveInputTypes() const;

 private:
  // Notify all subscribers of the current `state_`.
  void NotifySubscribers();

  // Update the current value of `state_` based on new tool or model.
  void UpdateSelectedState(omnibox::ToolKey tool, omnibox::ModelKey model);

  // Recomputes routing (`state_.will_fulfill_in_aim` and the shown model), then
  // the allowed input types and the disabled tools, models, and inputs.
  void UpdateDisabledState();

  // Updates `state_.will_fulfill_in_aim`, `aim_mode_active_` and the shown
  // model. Called by `UpdateDisabledState()`.
  void RecomputeRouting();

  // Returns the session's attachments counted by kind.
  AttachmentCounts GetAttachmentCounts() const;

  // Returns the server's SRP input mode if it's used, otherwise the
  // `srp_input_mode` param.
  SrpInputMode GetSrpInputMode() const;

  //  Helper method to update `disabled_tools` based on `rule_set_`.
  void UpdateDisabledTools();

  // Helper method to update `disabled_models` based on `rule_set_`.
  void UpdateDisabledModels();

  // Helper method to update `disabled_input_types` based on `rule_set_`.
  void UpdateDisabledInputTypes();

  // Helper to check if search content sharing is enabled based on the
  // user preference from enterprise policy.
  bool IsSearchContentSharingEnabled() const;

  // Helper to check if the Drive input type is supported.
  bool IsDriveSupported() const;

  // Invoked as a callback by the PrefChangeRegistrar when the observed
  // user preferences change. Re-reads the current preference values, updates
  // the model's internal allowed input state, and notifies all subscribers.
  void OnPrefChanged();

  // Rebuilds allowed input types based on config, sharing, and drive status.
  void RebuildAllowedInputTypes();

  // Sets `state_.hint_text` to `personalized_hint_text_` when the browser
  // identity matches the AIM identity, or to `default_hint_text_` otherwise.
  void UpdateHintText();

  // Returns the rule for a given `model`.
  const omnibox::ModelRule* GetModelRule(omnibox::ModelKey model) const;

  // Returns the model whose rule limits tools and inputs. With dynamic AIM
  // fulfillment and no model shown (headed to SRP), that's the default model,
  // since routing picks it when the query switches to AI Mode.
  omnibox::ModelKey GetModelForRules() const;

  // Returns a rule for a given `tool`.
  const omnibox::ToolRule* GetToolRule(omnibox::ToolKey tool) const;

  // Repopulates rules, tools, and models from `config`.
  void PopulateConfig(const omnibox::SearchboxConfig& config);

  InputState state_;
  omnibox::RuleSet rule_set_;
  std::string serialized_config_;
  base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
      session_handle_;
  base::RepeatingCallbackList<void(const InputState&)> subscribers_;

  raw_ptr<PrefService> pref_service_ = nullptr;
  PrefChangeRegistrar pref_change_registrar_;
  const bool is_off_the_record_;
  bool is_signed_in_;
  bool browser_identity_matches_aim_identity_;
  // Default and personalized hint texts from the `SearchboxConfig`.
  std::string default_hint_text_;
  std::string personalized_hint_text_;

  bool is_drive_picker_available_ = true;
  bool has_valid_config_ = false;
  GURL current_url_;

  // Configured input types from the searchbox configuration.
  std::vector<omnibox::InputType> configured_input_types_;

  // Stores tools that are permanently disabled by an external trigger and must
  // persist through state updates. Persists after Initialize() is called.
  std::vector<omnibox::ToolKey> permanently_disabled_tools_;
  // Stores input_types that are permanently disabled by an external trigger and
  // must persist through state updates. Persists after Initialize() is called.
  std::vector<InputType> permanently_disabled_input_types_;

  bool is_smart_tab_sharing_active_ = false;

  // Each URL change causes `UpdateStateFromUrl()` to run.
  // Only changing threads requires reading tool param from URL to initialize
  // tool state. Once the user modifies the tool, the initial tool state is
  // invalid, and therefore, this flag is set to `true` so Chrome knows to no
  // longer read and set the initial tool from the URL. Cannot just read tool
  // from URL when thread URL is changed (to change threads), since tool URL
  // param is added a few URL changes AFTER the thread URL is changed (to change
  // threads).
  bool user_modified_tool_in_thread_ = false;

  // Stores the active region crop preview, if any.
  std::optional<LensCrop> lens_crop_;
  uint64_t lens_crop_sequence_ = 0;

  // Set by `EnableDynamicAimFulfillment()`; never cleared.
  bool dynamic_aim_fulfillment_enabled_ = false;
  // Whether the query is in AI Mode: set when routing goes to AIM or a model is
  // set; cleared when the model is cleared.
  bool aim_mode_active_ = false;
  // URL params of the last routing result, for submit.
  UrlParams fulfillment_url_params_;

  // Server-provided SRP input mode from `AimEligibilityResponse`.
  std::optional<SrpInputMode> server_srp_input_mode_;

  base::WeakPtrFactory<InputStateModel> weak_ptr_factory_{this};
};

}  // namespace contextual_search

#endif  // COMPONENTS_CONTEXTUAL_SEARCH_INPUT_STATE_MODEL_H_
