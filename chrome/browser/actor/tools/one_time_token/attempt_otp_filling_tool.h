// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ATTEMPT_OTP_FILLING_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ATTEMPT_OTP_FILLING_TOOL_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/tools/one_time_token/actor_login_flow_verifier.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_metrics.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/autofill/actor/one_time_tokens/actor_one_time_token_filling_service.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/one_time_tokens/core/browser/one_time_token_retrieval_error.h"
#include "components/one_time_tokens/core/browser/user_data_processing_consent_states.h"

namespace base {
class TimeTicks;
}

namespace actor {

class ActorSurface;

// A tool that attempts to retrieve a one-time password (OTP) and fill it into
// the specified fields on the page. (One field or many smaller ones.)
// If this is part of a sign-in flow, set `for_signin` to true.
class AttemptOtpFillingTool : public Tool {
 public:
  AttemptOtpFillingTool(
      TaskId task_id,
      ToolDelegate& tool_delegate,
      ActorSurface& actor_surface,
      std::vector<PageTarget> trigger_fields,
      bool for_signin,
      AttemptOtpFillingToolRequest::OtpType predicted_otp_type,
      std::unique_ptr<ActorLoginFlowVerifier> actor_login_flow_verifier);
  ~AttemptOtpFillingTool() override;

  // Tool:
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  void Invoke(ToolResultCallback callback) override;

  std::string DebugString() const override;
  std::string JournalEvent() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

 private:
  void OnUserDataProcessingConsentFetched(
      DeprecatedToolCallback callback,
      base::TimeTicks start_time,
      bool gmail_otp_filling_enabled,
      bool within_cool_off_period,
      std::optional<one_time_tokens::UserDataProcessingConsentStates>
          consent_states);
  void OnGmailOtpOptInResponse(DeprecatedToolCallback callback,
                               webui::mojom::GmailOtpOptInResultPtr response);
  void OnGmailOtpConfirmationResponse(
      ToolResultCallback callback,
      std::string otp,
      webui::mojom::GmailOtpConfirmationResultPtr response);
  void OnOtpRetrieved(
      ToolResultCallback callback,
      base::expected<autofill::ActorOneTimeTokenFillingService::RetrievedOtp,
                     one_time_tokens::OneTimeTokenRetrievalError> result);
  void OnOtpFilled(ToolResultCallback callback, bool success);
  void OnActorLoginFlowChecked(ToolResultCallback callback,
                               ActorLoginFlowVerifier::Result result);

  void LogJournalEvent(std::string_view event_name,
                       std::vector<mojom::JournalDetailsPtr> journal_details);

  void RecordEvent(AttemptOtpFillingToolEvent event);

  ActorSurfaceHandle actor_surface_handle_;
  std::vector<PageTarget> trigger_fields_;
  std::vector<autofill::FieldGlobalId> trigger_field_ids_;
  bool for_signin_;
  AttemptOtpFillingToolRequest::OtpType predicted_otp_type_;

  bool requires_confirmation_ = false;
  std::unique_ptr<ActorLoginFlowVerifier> actor_login_flow_verifier_;

  // Set right before each asynchronous step and reset at the start of its
  // callback: once the step has finished, destroying the tool is no longer a
  // cancellation during it. If set when the tool is destroyed, it is recorded
  // as the stage at which the tool was cancelled.
  std::optional<AttemptOtpFillingToolEvent> pending_cancellation_event_;

  // Tracks the user's Gmail OTP opt-in state to select the
  // `ToolInvocation.{OptInState}` patterned histogram suffix. It remains
  // `std::nullopt` for mock OTP runs or before `Validate()` checks the
  // opt-in pref.
  std::optional<AttemptOtpFillingOptInState> opt_in_state_;

  base::WeakPtrFactory<AttemptOtpFillingTool> weak_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_ONE_TIME_TOKEN_ATTEMPT_OTP_FILLING_TOOL_H_
