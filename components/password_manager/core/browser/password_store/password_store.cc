// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_store/password_store.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/barrier_callback.h"
#include "base/debug/dump_without_crashing.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/affiliation_service.h"
#include "components/autofill/core/common/form_data.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_backend.h"
#include "components/password_manager/core/browser/password_store/password_store_consumer.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/password_store/psl_matching_helper.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/sync/model/proxy_data_type_controller_delegate.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace password_manager {

namespace {

// Helper function which invokes |notifying_callback| with potential changes
// and |completion_callback| with success indication.
void InvokeCallbacksForSuspectedChanges(
    PasswordChangesOrErrorReply notifying_callback,
    base::OnceCallback<void(bool)> completion_callback,
    base::expected<std::optional<PasswordStoreChangeList>,
                   PasswordStoreBackendError> changes_or_error) {
  DCHECK(notifying_callback);
  bool success = changes_or_error.has_value();

  std::move(notifying_callback).Run(std::move(changes_or_error));
  if (completion_callback) {
    std::move(completion_callback).Run(success);
  }
}

void ConsumerReplyConverter(base::WeakPtr<PasswordStoreConsumer> consumer,
                            PasswordStoreInterface* store,
                            base::expected<std::vector<StoredCredential>,
                                           PasswordStoreBackendError> result) {
  if (!consumer) {
    return;
  }
  consumer->OnGetPasswordStoreResultsOrErrorFrom(store, std::move(result));
}

// Reports a call made to the store after `OnContextDestroyed()`. Such calls
// come from components that outlive the profile and would become use-after-free
// once the store is destroyed together with the profile.
// TODO(crbug.com/595110688): Remove once PasswordStore is a KeyedService.
// Callers check `PasswordStore::is_context_destroyed_` first, so that the
// common path doesn't evaluate `base::Location::Current()`.
void ReportUsedAfterContextDestroyed(
    const base::Location& location = base::Location::Current()) {
  base::UmaHistogramBoolean(
      "PasswordManager.PasswordStore.UsedAfterContextDestroyed", true);
  base::debug::DumpWithoutCrashing(location);
}

}  // namespace

PasswordStore::PasswordStore(std::unique_ptr<PasswordStoreBackend> backend)
    : backend_(std::move(backend)), construction_time_(base::Time::Now()) {}

void PasswordStore::Init() {
  main_task_runner_ = base::SequencedTaskRunner::GetCurrentDefault();
  DCHECK(main_task_runner_);

  DCHECK(backend_);
  TRACE_EVENT_INSTANT("passwords", "PasswordStore::InitOnBackgroundSequence",
                      perfetto::Flow::FromPointer(this));
  backend_->InitBackend(
      base::BindRepeating(&PasswordStore::NotifyLoginsChangedOnMainSequence,
                          this, LoginsChangedTrigger::ExternalUpdate),
      base::BindPostTask(
          main_task_runner_,
          base::BindRepeating(
              &PasswordStore::NotifySyncEnabledOrDisabledOnMainSequence, this)),
      metrics_util::TimeCallback(
          base::BindOnce(&PasswordStore::OnInitCompleted, this),
          "PasswordManager.PasswordStore.InitTime"));
}

void PasswordStore::AddLogin(StoredCredential form,
                             base::OnceClosure completion) {
  std::vector<StoredCredential> forms;
  forms.push_back(std::move(form));
  AddLogins(std::move(forms), std::move(completion));
}

void PasswordStore::AddLogins(std::vector<StoredCredential> forms,
                              base::OnceClosure completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }

  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::AddLogins, this,
                                 std::move(forms), std::move(completion)));
    return;
  }

  auto barrier_callback = base::BarrierCallback<base::expected<
      std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
      forms.size(), base::BindOnce(&JoinPasswordStoreChanges)
                        .Then(base::BindOnce(
                            &PasswordStore::NotifyLoginsChangedOnMainSequence,
                            this, LoginsChangedTrigger::Addition))
                        .Then(std::move(completion)));

  for (auto& form : forms) {
    CHECK(!form.blocked_by_user ||
          (form.username_value.empty() && form.password_value.empty()));
    backend_->AddLoginAsync(std::move(form), barrier_callback);
  }
}

void PasswordStore::UpdateLogin(StoredCredential form,
                                base::OnceClosure completion) {
  std::vector<StoredCredential> forms;
  forms.push_back(std::move(form));
  UpdateLogins(std::move(forms), std::move(completion));
}

void PasswordStore::UpdateLogins(std::vector<StoredCredential> forms,
                                 base::OnceClosure completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }

  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::UpdateLogins, this,
                                 std::move(forms), std::move(completion)));
    return;
  }

  auto barrier_callback = base::BarrierCallback<base::expected<
      std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
      forms.size(), base::BindOnce(&JoinPasswordStoreChanges)
                        .Then(base::BindOnce(
                            &PasswordStore::NotifyLoginsChangedOnMainSequence,
                            this, LoginsChangedTrigger::Update))
                        .Then(std::move(completion)));

  for (auto& form : forms) {
    CHECK(!form.blocked_by_user ||
          (form.username_value.empty() && form.password_value.empty()));
    backend_->UpdateLoginAsync(std::move(form), barrier_callback);
  }
}

void PasswordStore::UpdateLoginWithPrimaryKey(
    StoredCredential new_form,
    const StoredCredential& old_primary_key,
    base::OnceClosure completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::UpdateLoginWithPrimaryKey,
                                 this, std::move(new_form),
                                 CloneStoredCredential(old_primary_key),
                                 std::move(completion)));
    return;
  }
  StoredCredential new_form_with_correct_password_issues = std::move(new_form);
  // TODO(crbug.com/40774419): Re-evaluate this once all places that call
  // UpdateLoginWithPrimaryKey() have properly set the |password_issues|
  // field.
  if (new_form_with_correct_password_issues.password_value !=
      old_primary_key.password_value) {
    // If the password changes, the password issues aren't valid
    // any more. Make sure they are cleared before storing the new form.
    new_form_with_correct_password_issues.password_issues.clear();
  } else if (new_form_with_correct_password_issues.username_value !=
             old_primary_key.username_value) {
    // If the username changed then the phished and leaked issues aren't valid
    // any more. Make sure they are erased before storing the new form.
    new_form_with_correct_password_issues.password_issues.erase(
        InsecureType::kLeaked);
    new_form_with_correct_password_issues.password_issues.erase(
        InsecureType::kPhished);
  }

  auto barrier_callback = base::BarrierCallback<base::expected<
      std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
      2, base::BindOnce(&JoinPasswordStoreChanges)
             .Then(base::BindOnce(
                 &PasswordStore::NotifyLoginsChangedOnMainSequence, this,
                 LoginsChangedTrigger::Update))
             .Then(std::move(completion)));

  backend_->RemoveLoginAsync(FROM_HERE, CloneStoredCredential(old_primary_key),
                             barrier_callback);
  backend_->AddLoginAsync(std::move(new_form_with_correct_password_issues),
                          barrier_callback);
}

void PasswordStore::RemoveLogin(const base::Location& location,
                                const StoredCredential& form) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::RemoveLogin, this, location,
                                 CloneStoredCredential(form)));
    return;
  }

  backend_->RemoveLoginAsync(
      location, CloneStoredCredential(form),
      base::BindOnce(&PasswordStore::NotifyLoginsChangedOnMainSequence, this,
                     LoginsChangedTrigger::Deletion));
}

void PasswordStore::RemoveLoginsCreatedBetween(
    const base::Location& location,
    base::Time delete_begin,
    base::Time delete_end,
    base::OnceCallback<void(bool)> completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    std::move(completion).Run(false);
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::RemoveLoginsCreatedBetween,
                                 this, location, delete_begin, delete_end,
                                 std::move(completion)));
    return;
  }

  auto callback =
      base::BindOnce(&PasswordStore::NotifyLoginsChangedOnMainSequence, this,
                     LoginsChangedTrigger::BatchDeletion);
  backend_->RemoveLoginsCreatedBetweenAsync(
      location, delete_begin, delete_end,
      base::BindOnce(&InvokeCallbacksForSuspectedChanges, std::move(callback),
                     std::move(completion)));
}

void PasswordStore::DisableAutoSignInForOrigins(
    const base::RepeatingCallback<bool(const GURL&)>& origin_filter,
    base::OnceClosure completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::DisableAutoSignInForOrigins,
                                 this, origin_filter, std::move(completion)));
    return;
  }

  backend_->DisableAutoSignInForOriginsAsync(origin_filter,
                                             std::move(completion));
}

void PasswordStore::Unblocklist(const PasswordFormDigest& form_digest,
                                base::OnceClosure completion) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::Unblocklist, this, form_digest,
                                 std::move(completion)));
    return;
  }

  auto adapter = base::BindOnce(&GetLoginsOrEmptyListOnFailure)
                     .Then(base::BindOnce(&PasswordStore::UnblocklistInternal,
                                          this, std::move(completion)));

  backend_->FillMatchingLoginsAsync(std::move(adapter), /*include_psl=*/false,
                                    {form_digest});
}

void PasswordStore::GetLogins(const PasswordFormDigest& form,
                              base::WeakPtr<PasswordStoreConsumer> consumer) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ = std::move(post_init_callback_)
                              .Then(base::BindOnce(&PasswordStore::GetLogins,
                                                   this, form, consumer));
    return;
  }

  backend_->GetGroupedMatchingLoginsAsync(
      form, base::BindOnce(&PasswordStore::ForwardLoginsResultOrError, this,
                           consumer));
}

void PasswordStore::GetAutofillableLogins(
    base::WeakPtr<PasswordStoreConsumer> consumer) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::GetAutofillableLogins, this,
                                 consumer));
    return;
  }

  backend_->GetAutofillableLoginsAsync(base::BindOnce(
      &PasswordStore::ForwardLoginsResultOrError, this, consumer));
  UmaHistogramMediumTimes("PasswordManager.GetAutofillableLogins.TimeSinceInit",
                          base::Time::Now() - construction_time_);
}

void PasswordStore::GetAllLogins(
    base::WeakPtr<PasswordStoreConsumer> consumer) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(&PasswordStore::GetAllLogins, this, consumer));
    return;
  }

  backend_->GetAllLoginsAsync(base::BindOnce(
      &PasswordStore::ForwardLoginsResultOrError, this, consumer));
  UmaHistogramMediumTimes("PasswordManager.GetAllLogins.TimeSinceInit",
                          base::Time::Now() - construction_time_);
}

void PasswordStore::GetAllLoginsWithAffiliationAndBrandingInformation(
    base::WeakPtr<PasswordStoreConsumer> consumer) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }

  if (post_init_callback_) {
    post_init_callback_ =
        std::move(post_init_callback_)
            .Then(base::BindOnce(
                &PasswordStore::
                    GetAllLoginsWithAffiliationAndBrandingInformation,
                this, consumer));
    return;
  }

  backend_->GetAllLoginsWithAffiliationAndBrandingAsync(base::BindOnce(
      &PasswordStore::ForwardLoginsResultOrError, this, consumer));
  UmaHistogramMediumTimes(
      "PasswordManager.GetAllLoginsWithAffiliationAndBrandingInformation."
      "TimeSinceInit",
      base::Time::Now() - construction_time_);
}

SmartBubbleStatsStore* PasswordStore::GetSmartBubbleStatsStore() {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  return backend_ ? backend_->GetSmartBubbleStatsStore() : nullptr;
}

void PasswordStore::AddObserver(Observer* observer) {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  observers_.AddObserver(observer);
}

void PasswordStore::RemoveObserver(Observer* observer) {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  observers_.RemoveObserver(observer);
}

ActionableError PasswordStore::GetError() const {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  return backend_ ? backend_->GetError() : ActionableError::kInactionable;
}

void PasswordStore::ShutdownOnUIThread() {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());

  post_init_callback_.Reset();

  // Prevent in-flight tasks posted from the backend to invoke the callback
  // after shutdown.
  sync_enabled_or_disabled_cbs_.reset();

  if (backend_) {
    backend_->Shutdown(base::BindOnce(
        [](std::unique_ptr<PasswordStoreBackend> backend) { backend.reset(); },
        std::move(backend_)));
    // Now `backend_` is null, so this runs once. Keep the store alive while
    // observers drop their references to it.
    scoped_refptr<PasswordStore> self(this);
    observers_.Notify(&Observer::OnPasswordStoreShutdown, this);
  }
}

std::unique_ptr<syncer::DataTypeControllerDelegate>
PasswordStore::CreateSyncControllerDelegate() {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  return backend_ ? backend_->CreateSyncControllerDelegate() : nullptr;
}

void PasswordStore::OnSyncServiceInitialized(
    syncer::SyncService* sync_service) {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  if (backend_) {
    backend_->OnSyncServiceInitialized(sync_service);
  }
}

base::CallbackListSubscription PasswordStore::AddSyncEnabledOrDisabledCallback(
    base::RepeatingClosure sync_enabled_or_disabled_cb) {
  if (is_context_destroyed_) {
    ReportUsedAfterContextDestroyed();
  }
  DCHECK(sync_enabled_or_disabled_cbs_);
  return sync_enabled_or_disabled_cbs_->Add(
      std::move(sync_enabled_or_disabled_cb));
}

PasswordStoreBackend* PasswordStore::GetBackendForTesting() {
  return backend_.get();
}

void PasswordStore::OnContextDestroyed() {
  DCHECK(!main_task_runner_ || main_task_runner_->RunsTasksInCurrentSequence());
  is_context_destroyed_ = true;
  base::UmaHistogramBoolean(
      "PasswordManager.PasswordStore.HasObserversOnContextDestroyed",
      !observers_.empty());
}

PasswordStore::~PasswordStore() {
  DCHECK(!backend_) << "Shutdown() needs to be called before destruction!";
}

void PasswordStore::OnInitCompleted(bool success) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());

  if (post_init_callback_) {
    std::move(post_init_callback_).Run();
  }

  TRACE_EVENT_INSTANT("passwords", "PasswordStore::OnInitCompleted",
                      perfetto::TerminatingFlow::FromPointer(this));
}

void PasswordStore::NotifyLoginsChangedOnMainSequence(
    LoginsChangedTrigger logins_changed_trigger,
    base::expected<std::optional<PasswordStoreChangeList>,
                   PasswordStoreBackendError> changes_or_error) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());

  // Don't propagate reference to this store after its shutdown. No caller
  // should expect any notifications from a shut down store in any case.
  if (!backend_) {
    return;
  }

  std::optional<PasswordStoreChangeList> changes = std::nullopt;
  std::optional<ActionableError> error;
  if (!changes_or_error.has_value()) {
    const PasswordStoreBackendError& backend_error = changes_or_error.error();
    error = BackendErrorToActionableError(backend_error.type);
  } else {
    changes = std::move(*changes_or_error);
    // On Android a successful result containing `nullopt` is interpreted
    // as not knowing the actual error state yet. On other platforms it means
    // that there are no actionable errors.
    // TODO(crbug.com/535288574): Interpret the `nullopt` value consistently
    // across platforms (or avoid using `nullopt`).
#if BUILDFLAG(IS_ANDROID)
    // If `changes` is std::nullopt, a refresh is starting (e.g. when Chrome
    // comes to foreground). We don't know the actual error state yet, so we
    // leave `error` as std::nullopt to defer propagation. The error state
    // will be determined and propagated when the subsequent `GetAllLoginsAsync`
    // call completes in `NotifyLoginsRetainedOnMainSequence`.
    if (changes) {
      error = ActionableError::kNoError;
    }
#else
    // On platforms other than Android we know that in this case there are no
    // errors.
    error = ActionableError::kNoError;
#endif
  }
  if (error.has_value()) {
    NotifyObserversIfErrorStateChanged(error.value());
  }

#if BUILDFLAG(IS_ANDROID)
  // Record that an OnLoginsRetained call may be required here already since
  // issuing the list call seems to be the most relevant and expensive step.
  base::UmaHistogramEnumeration(
      "PasswordManager.PasswordStore.OnLoginsRetained", logins_changed_trigger);
  if (!changes) {
    TRACE_EVENT_INSTANT("passwords", "LoginsRetrievedForOnLoginsRetained",
                        perfetto::Flow::FromPointer(this));
    // If the changes aren't provided, the store propagates the latest logins.
    backend_->GetAllLoginsAsync(base::BindOnce(
        &PasswordStore::NotifyLoginsRetainedOnMainSequence, this));
    return;
  }
#else
  if (!changes) {
    // The error has already been propagated. A changelist doesn't exist.
    return;
  }
#endif

  if (changes->empty()) {
    return;
  }

  for (auto& observer : observers_) {
    observer.OnLoginsChanged(this, *changes);
  }
}

void PasswordStore::NotifyLoginsRetainedOnMainSequence(
    base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
        result) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  // Don't propagate reference to this store after its shutdown. No caller
  // should expect any notifications from a shut down store in any case.
  if (!backend_) {
    return;
  }

  // During a read call to the store, we deferred propagating the error state
  // because it was unknown. Now that the get call has completed, we
  // must propagate the actual error state (either kNoError or the backend
  // error). This does not cause duplicate signals because the propagation
  // was skipped in `NotifyLoginsChangedOnMainSequence`.
  ActionableError error = ActionableError::kNoError;
  if (!result) {
    const PasswordStoreBackendError& backend_error = result.error();
    error = BackendErrorToActionableError(backend_error.type);
  }

  NotifyObserversIfErrorStateChanged(error);

  // Clients don't expect errors yet, so just wait for the next notification.
  if (!result) {
    return;
  }

  const std::vector<StoredCredential>& retained_credentials = *result;
  for (auto& observer : observers_) {
    observer.OnLoginsRetained(this, retained_credentials);
  }

#if BUILDFLAG(IS_ANDROID)
  TRACE_EVENT_INSTANT("passwords",
                      "PasswordStore::NotifyLoginsRetainedOnMainSequence",
                      perfetto::TerminatingFlow::FromPointer(this));
#endif
}

void PasswordStore::NotifySyncEnabledOrDisabledOnMainSequence() {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (sync_enabled_or_disabled_cbs_) {
    sync_enabled_or_disabled_cbs_->Notify();
  }
}

void PasswordStore::NotifyObserversIfErrorStateChanged(ActionableError error) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (last_reported_actionable_error_ == error) {
    return;
  }
  last_reported_actionable_error_ = error;
  for (auto& observer : observers_) {
    observer.OnErrorStateChanged(this, error);
  }
}

void PasswordStore::ForwardLoginsResultOrError(
    base::WeakPtr<PasswordStoreConsumer> consumer,
    base::expected<std::vector<StoredCredential>, PasswordStoreBackendError>
        result) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (!result) {
    const PasswordStoreBackendError& backend_error = result.error();
    NotifyObserversIfErrorStateChanged(
        BackendErrorToActionableError(backend_error.type));
  }
  ConsumerReplyConverter(std::move(consumer), this, std::move(result));
}

void PasswordStore::UnblocklistInternal(base::OnceClosure completion,
                                        std::vector<StoredCredential> forms) {
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  if (!backend_) {
    return;  // Once the shutdown started, ignore new requests.
  }
  TRACE_EVENT0("passwords", "PasswordStore::UnblocklistInternal");

  std::vector<StoredCredential> forms_to_remove;
  for (auto& form : forms) {
    if (form.blocked_by_user) {
      forms_to_remove.push_back(std::move(form));
    }
  }

  if (forms_to_remove.empty()) {
    if (completion) {
      std::move(completion).Run();
    }
    return;
  }

  auto notify_callback =
      base::BindOnce(&PasswordStore::NotifyLoginsChangedOnMainSequence, this,
                     LoginsChangedTrigger::Unblocklisting);
  if (completion) {
    notify_callback = std::move(notify_callback).Then(std::move(completion));
  }

  auto barrier_callback = base::BarrierCallback<base::expected<
      std::optional<PasswordStoreChangeList>, PasswordStoreBackendError>>(
      forms_to_remove.size(), base::BindOnce(&JoinPasswordStoreChanges)
                                  .Then(std::move(notify_callback)));

  for (auto& form : forms_to_remove) {
    backend_->RemoveLoginAsync(FROM_HERE, std::move(form), barrier_callback);
  }
}

}  // namespace password_manager
