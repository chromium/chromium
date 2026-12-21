// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_HANDLER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "components/tabs/public/tab_interface.h"

class Profile;

namespace glic {

class GlicInstanceImpl;

class SequentialTaskGroup;
enum class GlicTaskType;
struct ShowInstanceResult;

// Formats best-effort internal diagnostic context for invocation error
// callbacks (carries no stability guarantee).
std::string FormatInvokeDiagnosticInfo(
    std::optional<GlicTaskType> last_active_task,
    std::optional<ClientLoadState> client_load_state_at_start,
    std::optional<ClientLoadErrorReason> client_load_error_reason);

// Handles an invocation of Glic, parsing options and communicating with the
// instance's host.
class GlicInvokeHandler {
 public:
  using CompletionCallback =
      base::OnceCallback<void(GlicInstance*, GlicInvokeHandler*)>;

  struct TabSurface {
    raw_ptr<tabs::TabInterface> tab;
    bool is_new = false;
    bool activate = false;
  };

  using ResolvedTarget = std::variant<TabSurface, Floating>;

  // Returns whether the invocation described by `options` carries client
  // payload/prompt/actuation options that mutually exclude concurrent client
  // invocations on the same instance. Note that a turn-navigation-only
  // invocation (`ConversationId::turn_id` with no other client options)
  // returns false here: when the panel is already open it still sends
  // `InvokeOptions::navigate_to_turn`, without blocking or superseding an
  // in-progress client invoke (such as an active actuation).
  static bool RequiresClientInvoke(const GlicInvokeOptions& options,
                                   bool has_auto_submit_passkey);

  // Resolves the target surface to a specific tab.
  static ResolvedTarget ResolveTargetSurface(Profile* profile,
                                             const Target& target);

  // Returns the embedder type `resolved_target` will be shown in.
  static EmbedderType GetEmbedderType(const ResolvedTarget& resolved_target);

  // `tab` must be non-nullptr.
  // `completion_callback` should be called exactly once and results in
  // destruction of `this`.
  GlicInvokeHandler(
      GlicInstanceImpl& instance,
      ResolvedTarget resolved_target,
      GlicInvokeOptions options,
      GlicInvokeWithAutoSubmitOptions auto_submit_options,
      std::optional<InvokeWithAutoSubmitPasskey> auto_submit_passkey,
      std::unique_ptr<GlicInvokeMetrics> invoke_metrics,
      CompletionCallback completion_callback);
  ~GlicInvokeHandler();

  GlicInvokeHandler(const GlicInvokeHandler&) = delete;
  GlicInvokeHandler& operator=(const GlicInvokeHandler&) = delete;

  // Kicks off the invocation process.
  void Invoke();

  // Cancels the invocation, generating an error callback.
  void Cancel(GlicInvokeError error);

  // Cancels the invocation because its instance is being removed for `reason`.
  // Fails with the matching kInstanceDestroyed* error.
  void CancelForInstanceRemoval(InstanceRemovalReason reason);

  // Returns the task type of the last active task, if the invocation sequence
  // is currently running or failed. Returns std::nullopt if no tasks have been
  // started or if the `main_task_` is not present.
  std::optional<GlicTaskType> GetLastActiveTaskType() const;

  // Whether this invocation will send an invoke message to the web client.
  // See RequiresClientInvoke().
  bool requires_client_invoke() const { return requires_client_invoke_; }

  // Whether this invocation is waiting (or will wait) on the user completing
  // the FRE in the panel before it can finish.
  bool NeedsFreCompletion() const;

  // The metrics invocation ID for this invocation.
  uint64_t invocation_id() const { return metrics_->GetInvocationId(); }

  base::WeakPtr<GlicInvokeHandler> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  // Describes the actor surface in `options_.target.actuation_target`.
  struct ActuationSurface {
    // The handle is null when `options_.target.actuation_target` holds a
    // mojom::ActuationTarget.
    actor::ActorSurfaceHandle handle;
    // True when `handle` is a surface other than the invoked tab, such as a
    // headless surface. This is false for every mojom::ActuationTarget value,
    // including kNewTab.
    bool differs_from_invoked_tab = false;
  };

  bool IsFloatingTarget() const;
  bool IsTabTarget() const;
  tabs::TabInterface& GetTab() const;
  mojom::InvokeOptionsPtr CreateMojoOptions();
  bool IsActuatingFeatureMode() const;
  // Returns the actor surface in `options_.target.actuation_target` and
  // whether it is a surface other than the invoked tab.
  ActuationSurface GetActuationSurface() const;

  // Deletes `this`. Exactly one of these methods will be called.
  void OnSuccess();
  void OnError(GlicInvokeError error);
  // The timeout timer fired. Ends the invocation with kTimeout, or with
  // kSignInRequired if it spent the time waiting for the user to sign in.
  void OnTimeout();

  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  void OnTabDestroyed(tabs::TabInterface* tab);
  void OnConversationInfoChanged(const mojom::ConversationInfo& info);
  void OnActuatingChanged(bool actuating);
  void OnShowInstanceCompleted(ShowInstanceResult result);
  void OnHiddenClientTurnIdDelivered();
  bool ShouldSendClientInvoke() const;
  mojom::InvokeOptionsPtr PrepareClientInvokeOptions(
      mojom::InvokeOptionsPtr mojo_options);
  bool WasPanelOpened() const;
  // The coordinator cancels `this` before destroying the instance.
  const base::raw_ref<GlicInstanceImpl> instance_;
  ResolvedTarget resolved_target_;
  GlicInvokeOptions options_;
  std::optional<InvokeWithAutoSubmitPasskey> auto_submit_passkey_;
  // Calling this synchronously destroys `this`.
  GlicInvokeWithAutoSubmitOptions auto_submit_options_;
  CompletionCallback completion_callback_;
  const bool requires_client_invoke_;

  bool should_wait_for_load_ = false;
  bool panel_opened_by_show_ = false;
  bool turn_id_delivered_via_panel_open_ = false;
  std::optional<ClientLoadState> client_load_state_at_start_;
  base::CallbackListSubscription tab_destruction_subscription_;
  base::CallbackListSubscription helper_destruction_subscription_;
  base::CallbackListSubscription conversation_subscription_;
  base::CallbackListSubscription actuating_subscription_;
  base::OneShotTimer timeout_timer_;

  std::unique_ptr<SequentialTaskGroup> main_task_;
  std::unique_ptr<GlicInvokeMetrics> metrics_;

  base::WeakPtrFactory<GlicInvokeHandler> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_HANDLER_H_
