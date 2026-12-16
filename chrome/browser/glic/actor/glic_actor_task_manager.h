// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_TASK_MANAGER_H_
#define CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_TASK_MANAGER_H_

#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_proto_wrapper.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/actor/glic_actor_flow_delegate.h"
#include "chrome/browser/glic/actor/glic_actor_metrics.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_perf_traits_tracker.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

namespace actor {
class ActorKeyedService;
class ActorTaskDelegate;
}  // namespace actor

namespace glic {

BASE_DECLARE_FEATURE(kGlicRestrictActorObservedSurfaces);

class GlicActorClientSession;
class GlicInstanceMetrics;
class GlicActorJournalHandler;
class GlicSharingManagerInternal;
class GlicInstanceMetrics;
class GlicActorClientSession;

class GlicActorClientSessionInterface : public mojom::ActorHandler,
                                        public actor::ActorTaskDelegate {
 public:
  ~GlicActorClientSessionInterface() override;
  virtual mojom::ActorClient* GetClient() = 0;
  virtual void CancelActiveTask() = 0;
};

// Manages actor-related tasks for GlicKeyedService.
class GlicActorTaskManager {
 public:
  class Delegate {
   public:
    virtual std::optional<std::string> conversation_id() const = 0;

    virtual void OnTabAddedToTask(
        actor::TaskId task_id,
        const tabs::TabInterface::Handle& tab_handle) = 0;

    virtual void OnTaskIdChanged(std::optional<int> task_id) = 0;
  };
  explicit GlicActorTaskManager(
      Profile* profile,
      actor::ActorKeyedService* actor_keyed_service,
      GlicActorPolicyChecker& actor_policy_checker,
      GlicInstanceMetrics* instance_metrics,
      glic::GlicSharingManagerInternal* sharing_manager,
      Delegate* delegate);
  GlicActorTaskManager(const GlicActorTaskManager&) = delete;
  GlicActorTaskManager& operator=(const GlicActorTaskManager&) = delete;
  ~GlicActorTaskManager();

  void MaybeShowDeactivationToastUi();

  void CancelTask();
  void PauseTask();
  bool IsActuating() const;

  // Returns the last acted tabs for the current task.
  std::vector<raw_ptr<tabs::TabInterface>> GetLastActedTabs() const;

  // Returns the ID of the current active task, if any.
  std::optional<int> current_task_id() const;

  // Adds a callback that is run when the actuating state changes.
  base::CallbackListSubscription AddActuatingChangedCallback(
      base::RepeatingCallback<void(bool)> callback);

  ObservableValueView<GlicActuationState>& actuation_state() {
    return actuation_state_;
  }

  void Bind(mojo::PendingReceiver<mojom::ActorHandler> receiver,
            mojo::PendingRemote<mojom::ActorClient> client);
  void UnbindSession();

  base::WeakPtr<GlicActorTaskManager> GetWeakPtr();
  Profile* profile() const { return profile_; }

  GlicActorClientSessionInterface* GetClientSessionForTesting();

  void NotifyActuatingChangedForTesting(bool is_actuating);

  // TODO(b/561944228): CriticalActionService needs conversation_id, this is a
  // temporary solution while b/494212836 is in place; remove once fixed.
  void OnConversationRegistered(const std::string& conversation_id);

 private:
  void MaybeNotifyActuatingChanged();
  void OnTaskTabsVisibilityChanged(bool has_visible_tab);
  void UpdateActuationState(bool is_actuating);
  friend class GlicActorClientSession;

  // TODO(b/561944228): CriticalActionService needs conversation_id, this is a
  // temporary solution while b/494212836 is in place; remove once fixed.
  std::vector<std::string> pending_conversation_task_ids_;

  raw_ptr<Profile> profile_;
  raw_ptr<actor::ActorKeyedService> actor_keyed_service_;
  const raw_ref<GlicActorPolicyChecker> actor_policy_checker_;
  GlicActorFlowDelegate actor_flow_delegate_;
  raw_ptr<GlicInstanceMetrics> instance_metrics_;
  raw_ptr<GlicSharingManagerInternal> sharing_manager_;
  bool last_notified_actuating_state_ = false;
  bool has_visible_task_tab_ = false;
  ObservableValue<GlicActuationState> actuation_state_{
      GlicActuationState::kNone};
  base::RepeatingCallbackList<void(bool)> actuating_changed_callbacks_;
  raw_ptr<Delegate> delegate_;
  std::unique_ptr<GlicActorClientSession> session_;
  base::WeakPtrFactory<GlicActorTaskManager> weak_ptr_factory_{this};
};

class GlicActorClientSession : public GlicActorClientSessionInterface {
 public:
  GlicActorClientSession(GlicActorTaskManager* manager,
                         mojo::PendingReceiver<mojom::ActorHandler> receiver,
                         mojo::PendingRemote<mojom::ActorClient> client);
  ~GlicActorClientSession() override;

  // Unbinds this session from GlicActorTaskManager. Deletes this.
  void Unbind();
  void CancelActiveTask() override;

  // GlicActorClientSessionInterface:
  mojom::ActorClient* GetClient() override;

  actor::TaskId current_task_id() const { return current_task_id_; }

  // mojom::ActorHandler:
  void GetContextForActorFromTab(
      int32_t tab_id,
      mojom::TabContextOptionsPtr options,
      GetContextForActorFromTabCallback callback) override;

  // actor::mojom::ActorHandler:
  bool IsActuating() const;
  void CanActOnWebChanged(bool can_act_on_web);
  void CreateTask(actor::webui::mojom::TaskOptionsPtr options,
                  CreateTaskCallback callback) override;
  void PerformActions(const std::vector<uint8_t>& actions_proto,
                      mojom::PerformActionsOptionsPtr options,
                      PerformActionsCallback callback) override;
  void CancelActions(int32_t task_id, CancelActionsCallback callback) override;
  void StopActorTask(int32_t task_id,
                     mojom::ActorTaskStopReason stop_reason) override;
  void PauseActorTask(int32_t task_id,
                      mojom::ActorTaskPauseReason pause_reason,
                      std::optional<int32_t> tab_handle) override;
  void ResumeActorTask(int32_t task_id,
                       mojom::TabContextOptionsPtr context_options,
                       ResumeActorTaskCallback callback) override;
  void InterruptActorTask(
      int32_t task_id,
      std::optional<mojom::ActorTaskInterruptReason> interrupt_reason) override;
  void UninterruptActorTask(int32_t task_id) override;
  void UpdateActorTaskStepProgress(int32_t task_id,
                                   const std::string& step_progress) override;
  void CreateActorTab(int32_t task_id,
                      mojom::CreateActorTabOptionsPtr options,
                      CreateActorTabCallback callback) override;

  void LogBeginAsyncEvent(uint64_t event_async_id,
                          int32_t task_id,
                          const std::string& event,
                          const std::string& details) override;
  void LogEndAsyncEvent(uint64_t event_async_id,
                        const std::string& details) override;
  void LogInstantEvent(int32_t task_id,
                       const std::string& event,
                       const std::string& details) override;
  void JournalClear() override;
  void JournalSnapshot(bool clear_journal,
                       JournalSnapshotCallback callback) override;
  void JournalStart(uint64_t max_bytes, bool capture_screenshots) override;
  void JournalStop() override;
  void JournalRecordFeedback(bool positive, const std::string& reason) override;

  base::WeakPtr<GlicActorClientSession> GetWeakPtr();

  // ActorTaskDelegate:
  void OnTabAddedToTask(actor::TaskId task_id,
                        const tabs::TabInterface::Handle& tab_handle) override;
  void OnTaskTabsVisibilityChanged(actor::TaskId task_id,
                                   bool has_visible_tab) override;
  void RequestToShowCredentialSelectionDialog(
      actor::TaskId task_id,
      const base::flat_map<std::string, gfx::Image>& icons,
      const std::vector<actor_login::Credential>& credentials,
      actor::ActorTaskDelegate::CredentialSelectedCallback callback) override;
  void RequestToShowUserConfirmationDialog(
      actor::TaskId task_id,
      const url::Origin& navigation_origin,
      bool for_blocklisted_origin,
      actor::ActorTaskDelegate::UserConfirmationDialogCallback callback)
      override;
  void RequestToConfirmNavigation(
      actor::TaskId task_id,
      const url::Origin& navigation_origin,
      actor::ActorTaskDelegate::NavigationConfirmationCallback callback)
      override;
  void RequestToShowAutofillSuggestionsDialog(
      actor::TaskId task_id,
      std::vector<autofill::ActorFormFillingRequest> requests,
      base::WeakPtr<actor::AutofillSelectionDialogEventHandler> event_handler,
      AutofillSuggestionSelectedCallback callback) override;
  void RequestToShowGmailOtpOptInDialog(
      actor::TaskId task_id,
      actor::ActorTaskDelegate::GmailOtpOptInCallback callback) override;
  void RequestToShowGmailOtpConfirmationDialog(
      actor::TaskId task_id,
      const std::string& verification_code,
      const std::string& sender_address,
      actor::ActorTaskDelegate::GmailOtpConfirmationCallback callback) override;
  void DidToolValidation(
      actor::TaskId task_id,
      const actor::ToolRequest& request,
      actor::ActorTaskDelegate::ToolValidationCallback callback) override;
  bool CanObserveActorSurface(
      actor::TaskId task_id,
      actor::ActorSurfaceHandle actor_surface_handle) const override;
  void AutofillSuggestionDialogOnFormPresented(
      int32_t task_id,
      actor::webui::mojom::AutofillSuggestionDialogOnFormPresentedParamsPtr
          params) override;
  void AutofillSuggestionDialogOnFormPreviewChanged(
      int32_t task_id,
      actor::webui::mojom::AutofillSuggestionDialogOnFormPreviewChangedParamsPtr
          params) override;
  void AutofillSuggestionDialogOnFormConfirmed(
      int32_t task_id,
      actor::webui::mojom::AutofillSuggestionDialogOnFormConfirmedParamsPtr
          params) override;

 private:
  void CreateActorTabFinished(CreateActorTabCallback callback,
                              tabs::TabInterface* new_tab);
  void NotifyActorTaskStateChanged(actor::ActorTask& task);
  // Runs when the actor accepts the actions of a `PerformActions()` call for
  // `task_id`, right before the first of them starts. Makes `turn_id` the
  // conversation anchor of the critical actions those actions cause.
  void SetConversationAnchorForAcceptedActions(actor::TaskId task_id,
                                               std::string turn_id);
  void StopTaskImpl(actor::TaskId task_id,
                    actor::ActorTask::StoppedReason reason);
  bool ValidateTaskIdMatchesCurrent(actor::TaskId task_id,
                                    GlicActorTaskIdMismatchMethod method);
  actor::ActorKeyedService& actor_keyed_service() const;
  GlicActorPolicyChecker& actor_policy_checker() const;
  GlicInstanceMetrics& instance_metrics() const;
  Profile& profile() const;

  mojo::Remote<mojom::ActorClient> actor_client_;
  mojo::Receiver<mojom::ActorHandler> receiver_{this};

  base::WeakPtr<actor::AutofillSelectionDialogEventHandler>
      autofill_selection_event_handler_;

  actor::TaskId current_task_id_;
  std::optional<base::CallbackListSubscription>
      actor_task_state_changed_subscription_;
  base::CallbackListSubscription can_act_on_web_changed_subscription_;
  raw_ref<GlicActorTaskManager> manager_;
  actor::ActorKeyedServiceProtoWrapper actor_keyed_service_proto_wrapper_;
  std::unique_ptr<GlicActorJournalHandler> journal_handler_;
  base::WeakPtrFactory<GlicActorClientSession> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_ACTOR_GLIC_ACTOR_TASK_MANAGER_H_
