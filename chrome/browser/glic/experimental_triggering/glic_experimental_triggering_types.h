// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_EXPERIMENTAL_TRIGGERING_GLIC_EXPERIMENTAL_TRIGGERING_TYPES_H_
#define CHROME_BROWSER_GLIC_EXPERIMENTAL_TRIGGERING_GLIC_EXPERIMENTAL_TRIGGERING_TYPES_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/functional/callback.h"
#include "build/build_config.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"

namespace glic {

// Capabilities supported for experimental triggering.
inline constexpr char kGlicCapabilityScreenshot[] = "screenshot";
// Supports structured yields, i.e. receiving `SubmitConfirmation` requests to
// resolve pending confirmation dialogs.
inline constexpr char kGlicCapabilityStructuredYields[] = "structured_yields";
// Supports payment metadata, i.e. passing the opaque `payment_metadata` of a
// `TriggerActuationRequest` through to the Glic web client in the invocation
// payload.
inline constexpr char kGlicCapabilityPaymentMetadata[] = "payment_metadata";
#if BUILDFLAG(IS_ANDROID)
// Android only. The device can run a triggered task in the background:
// background actuation is enabled and Actor notifications are allowed, so the
// task can start without the user bringing Chrome to the foreground.
inline constexpr char kGlicCapabilityBackgroundActuation[] =
    "background_actuation";
// Android only. When an opt-in request arrives while Chrome is in the
// background, Chrome can ask for the opt-in from a notification instead of
// failing the request. Only reported with `kGlicCapabilityBackgroundActuation`,
// because the notification needs Actor notifications to be allowed.
inline constexpr char kGlicCapabilityBackgroundOptIn[] = "background_opt_in";
#endif  // BUILDFLAG(IS_ANDROID)

// Outcome of a device opt-in request for experimental triggering.
enum class DeviceOptInResult {
  kUnknown,
  kAccepted,
  kDeclined,
  kFailed,
};

// Parent conversation metadata attached to triggering requests.
struct ParentConversationMetadata {
  std::string conversation_id;
  std::string conversation_title;
};

// Metadata for tracking conversation and message sequence ordering.
struct TaskMetadata {
  std::string conversation_id;
  std::string task_id;
  std::optional<int64_t> sender_sequence_number;
  std::optional<int64_t> last_seen_sequence_number;
  std::optional<ParentConversationMetadata> parent_conversation_metadata;
};

// Streaming update payload representing current task status.
struct TaskUpdate {
  // Task execution state.
  enum class State {
    kUnknown,
    kStarting,
    kRunning,
    kComplete,
    kStopped,
    kFailed,
    kPaused,
    kYield,
    kResumed,
  };

  // Type of data accompanying the status update.
  enum class DataType {
    kUnknown,
    kWorklog,
    kPartialResponse,
    kErrorMessage,
    kFinalResponse,
  };

  State state = State::kUnknown;
  std::optional<DataType> data_type;
  std::string data;
  std::map<std::string, std::string> metadata;

  // Returns true if `state` ends the task: COMPLETE, STOPPED or FAILED. The
  // server stops waiting for a task once it gets one of these.
  static bool IsTerminalState(State state) {
    switch (state) {
      case State::kComplete:
      case State::kStopped:
      case State::kFailed:
        return true;
      case State::kUnknown:
      case State::kStarting:
      case State::kRunning:
      case State::kPaused:
      case State::kYield:
      case State::kResumed:
        return false;
    }
  }

  // Returns true if this update ends the task. See IsTerminalState().
  bool IsTerminal() const { return IsTerminalState(state); }
};

// Payload for triggering a new actuation session.
struct TriggerActuationRequest {
  std::string initial_prompt;
  // Opaque payment metadata, passed through verbatim to the invocation
  // payload. May be empty.
  std::vector<uint8_t> payment_metadata;
};

// Payload for continuing an active actuation session.
struct ContinueActuationRequest {
  std::string continuation_prompt;
};

// Payload for stopping an active actuation session.
struct StopActuationRequest {
  std::string stop_reason;
};

// Payload for updating device opt-in status.
struct DeviceOptInRequest {
  std::string triggering_source;
};

// Payload notification for parent metadata updates.
struct TaskMetadataUpdated {};

// Payload indicating request proto was set but inner payload variant was not
// set.
struct RequestPayloadNotSet {};

// Payload for requesting an encrypted page screenshot.
struct GetScreenshotRequest {
  std::vector<uint8_t> public_key;
  std::vector<uint8_t> auth_secret;
  std::vector<uint8_t> request_token;
};

// Payload for directly executing actions.
struct ExecuteActionsRequest {
  optimization_guide::proto::Actions actions;
};

// Payload delivering a confirmation decision made by the user on a remote
// surface. `confirmation_response` is opaque to the browser and is forwarded
// verbatim to the web client.
struct SubmitConfirmation {
  std::vector<uint8_t> confirmation_response;
};

// Incoming request payload container for experimental triggering.
struct ExperimentalTriggeringRequest {
  std::optional<int32_t> version;
  std::string context_id;
  std::optional<TaskMetadata> task_metadata;

  using Payload = std::variant<std::monostate,
                               RequestPayloadNotSet,
                               TriggerActuationRequest,
                               ContinueActuationRequest,
                               StopActuationRequest,
                               DeviceOptInRequest,
                               TaskMetadataUpdated,
                               GetScreenshotRequest,
                               ExecuteActionsRequest,
                               SubmitConfirmation>;
  Payload payload;
};

// Result payload for directly executed actions.
struct ExecuteActionsResponse {
  optimization_guide::proto::ActionsResult actions_result;
};

// Result payload for encrypted screenshot capture operations.
struct ScreenshotResult {
  // Status of the screenshot capture operation.
  enum class Status {
    kUnspecified,
    kSuccess,
    kErrorCapture,
    kErrorServer,
    kErrorDisabled,
    kErrorInvalidRequest,
  };
  Status status = Status::kUnspecified;
  std::string file_token;
  std::vector<uint8_t> request_token;
};

// Result payload reporting whether a confirmation decision was applied by the
// web client.
struct ConfirmationResult {
  // Status of the confirmation response delivery.
  enum class Status {
    kUnspecified,
    // The web client matched the response to a pending confirmation dialog
    // and applied it.
    kApplied,
    // The web client received the response but did not apply it.
    kNotApplied,
    // The request payload was malformed or invalid.
    kErrorInvalidRequest,
    // The browser could not deliver the response to the web client.
    kErrorUnavailable,
  };
  Status status = Status::kUnspecified;
  std::string error_message;
};

// Result payload reporting live device readiness and capabilities for
// experimental triggering.
struct DeviceCapabilities {
  enum class State {
    kUnspecified,
    kNotEligible,
    kNeedsOptIn,
    kReady,
  };
  State state = State::kUnspecified;
  std::vector<std::string> capabilities;
  std::optional<bool> browser_window_available;
  std::optional<bool> can_show_opt_in_ui;
};

// Outgoing response container for experimental triggering.
struct ExperimentalTriggeringResponse {
  std::optional<int32_t> version;
  std::string context_id;
  std::optional<TaskMetadata> task_metadata;
  std::optional<DeviceCapabilities> device_capabilities;

  // At most one of the following payload fields should be populated;
  // they map to a protobuf `oneof response` payload on the wire.
  std::optional<TaskUpdate> task_update;
  std::optional<DeviceOptInResult> device_opt_in_result;
  std::optional<ScreenshotResult> screenshot_result;
  std::optional<ExecuteActionsResponse> execute_actions_response;
  std::optional<ConfirmationResult> confirmation_result;
};

using GlicExperimentalTriggeringResponseCallback =
    base::OnceCallback<void(std::optional<ExperimentalTriggeringResponse>)>;
using GlicExperimentalTriggeringUpdateCallback =
    base::RepeatingCallback<void(ExperimentalTriggeringResponse)>;

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_EXPERIMENTAL_TRIGGERING_GLIC_EXPERIMENTAL_TRIGGERING_TYPES_H_
