// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/update_client.h"

#include <algorithm>
#include <optional>
#include <queue>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/circular_deque.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/configurator.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/ping_manager.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/task.h"
#include "components/update_client/task_check_for_update.h"
#include "components/update_client/task_send_ping.h"
#include "components/update_client/task_traits.h"
#include "components/update_client/task_update.h"
#include "components/update_client/update_checker.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_client_internal.h"
#include "components/update_client/update_engine.h"
#include "components/update_client/utils.h"
#include "url/gurl.h"

namespace update_client {

namespace {

bool ContainsId(const std::vector<std::string>& ids, const std::string& id) {
  return std::ranges::any_of(ids, [&id](const std::string& candidate) {
    return base::EqualsCaseInsensitiveASCII(candidate, id);
  });
}

bool HasOverlappingId(const std::vector<std::string>& lhs,
                      const std::vector<std::string>& rhs) {
  return std::ranges::any_of(
      lhs, [&rhs](const std::string& id) { return ContainsId(rhs, id); });
}

}  // namespace

// It is important that an instance of the UpdateClient binds an unretained
// pointer to itself. Otherwise, a life time circular dependency between this
// instance and its inner members prevents the destruction of this instance.
// Using unretained references is allowed in this case since the life time of
// the UpdateClient instance exceeds the life time of its inner members,
// including any sequences that might execute callbacks bound to it.
UpdateClientImpl::UpdateClientImpl(
    scoped_refptr<Configurator> config,
    scoped_refptr<PingManager> ping_manager,
    UpdateChecker::Factory update_checker_factory)
    : config_(config), ping_manager_(ping_manager) {
  update_engine_ = base::MakeRefCounted<UpdateEngine>(
      config, update_checker_factory, ping_manager_.get(),
      base::BindRepeating(&UpdateClientImpl::NotifyObservers,
                          weak_ptr_factory_.GetWeakPtr()));
}

UpdateClientImpl::~UpdateClientImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  CHECK(task_queue_.empty());
  CHECK(deferred_install_tasks_.empty());

  if (!tasks_.empty()) {
    VLOG(2) << __func__ << ": found tasks running";
    for (const scoped_refptr<Task>& t : tasks_) {
      VLOG(2) << "task: " << t->name()
              << ", id: " << base::JoinString(t->ids(), ",");
    }
  }

  config_ = nullptr;
}

base::RepeatingClosure UpdateClientImpl::Install(
    const std::string& id,
    CrxDataCallback crx_data_callback,
    CrxStateChangeCallback crx_state_change_callback,
    Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (is_stopped_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), Error::UPDATE_CANCELED));
    return base::DoNothing();
  }

  if (IsUpdating(id)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), Error::UPDATE_IN_PROGRESS));
    return base::DoNothing();
  }

  // Install tasks run concurrently in the foreground. They wait only for a
  // running cleanup, never for other tasks.
  auto task = base::MakeRefCounted<TaskUpdate>(
      update_engine_.get(), /*is_foreground=*/true, /*is_install=*/true,
      std::vector<std::string>{id}, std::move(crx_data_callback),
      crx_state_change_callback,
      base::BindOnce(&UpdateClientImpl::OnTaskComplete, this,
                     std::move(callback)));
  if (cleanup_in_progress_) {
    deferred_install_tasks_.push_back(task);
  } else {
    RunTask(task);
  }
  return base::BindRepeating(&Task::Cancel, task);
}

// Foreground update tasks run concurrently with non-overlapping tasks;
// background update tasks are serialized behind active and pending tasks.
void UpdateClientImpl::Update(const std::vector<std::string>& ids,
                              CrxDataCallback crx_data_callback,
                              CrxStateChangeCallback crx_state_change_callback,
                              bool is_foreground,
                              Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), Error::UPDATE_CANCELED));
    return;
  }
  RunOrEnqueueTask(base::MakeRefCounted<TaskUpdate>(
      update_engine_.get(), is_foreground, /*is_install=*/false, ids,
      std::move(crx_data_callback), crx_state_change_callback,
      base::BindOnce(&UpdateClientImpl::OnTaskComplete, this,
                     std::move(callback))));
}

// Foreground update check tasks run concurrently with non-overlapping tasks;
// background update check tasks are serialized behind active and pending tasks.
void UpdateClientImpl::CheckForUpdate(
    const std::string& id,
    CrxDataCallback crx_data_callback,
    CrxStateChangeCallback crx_state_change_callback,
    bool is_foreground,
    Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), Error::UPDATE_CANCELED));
    return;
  }
  RunOrEnqueueTask(base::MakeRefCounted<TaskCheckForUpdate>(
      update_engine_.get(), id, std::move(crx_data_callback),
      crx_state_change_callback, is_foreground,
      base::BindOnce(&UpdateClientImpl::OnTaskComplete, this,
                     std::move(callback))));
}

void UpdateClientImpl::RunTask(scoped_refptr<Task> task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(2) << __func__;

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&UpdateClientImpl::StartTask, this, task));
  tasks_.insert(task);
}

void UpdateClientImpl::StartTask(scoped_refptr<Task> task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  task->Run();

  // Running the task registers its CRXs with the update engine, so the
  // cancellations requested while the task was pending can be applied now.
  const auto it = pending_cancellations_.find(task);
  if (it == pending_cancellations_.end()) {
    return;
  }
  for (const auto& [id, mode] : it->second) {
    update_engine_->Cancel(id, mode);
  }
  pending_cancellations_.erase(it);
}

bool UpdateClientImpl::HasConflictingTask(
    const std::vector<std::string>& ids,
    base::circular_deque<scoped_refptr<Task>>::const_iterator queued_end)
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& task : tasks_) {
    if (HasOverlappingId(task->ids(), ids)) {
      return true;
    }
  }
  for (const auto& task :
       std::ranges::subrange(task_queue_.begin(), queued_end)) {
    if (task->IsForeground() && HasOverlappingId(task->ids(), ids)) {
      return true;
    }
  }
  return false;
}

void UpdateClientImpl::RunOrEnqueueTask(scoped_refptr<Task> task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task->IsForeground()) {
    const auto first_background = std::ranges::find_if_not(
        task_queue_,
        [](const scoped_refptr<Task>& t) { return t->IsForeground(); });
    if (!cleanup_in_progress_ &&
        !HasConflictingTask(task->ids(), first_background)) {
      RunTask(std::move(task));
    } else {
      task_queue_.insert(first_background, std::move(task));
    }
    return;
  }
  if (tasks_.empty() && !cleanup_in_progress_) {
    RunTask(std::move(task));
  } else {
    task_queue_.push_back(std::move(task));
  }
}

void UpdateClientImpl::StartPendingTasks() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_stopped_ || cleanup_in_progress_) {
    return;
  }
  auto it = task_queue_.begin();
  while (it != task_queue_.end() && (*it)->IsForeground()) {
    if (!HasConflictingTask((*it)->ids(), it)) {
      auto task = std::move(*it);
      it = task_queue_.erase(it);
      RunTask(std::move(task));
    } else {
      ++it;
    }
  }
  if (tasks_.empty() && !task_queue_.empty()) {
    auto queued_task = std::move(task_queue_.front());
    task_queue_.pop_front();
    RunTask(std::move(queued_task));
  }
}

void UpdateClientImpl::OnTaskComplete(Callback callback,
                                      scoped_refptr<Task> task,
                                      Error error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(task);

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), error));

  tasks_.erase(task);
  pending_cancellations_.erase(task);
  VLOG(2) << __func__ << ": tasks_.empty(): " << tasks_.empty()
          << ", task_queue_.empty(): " << task_queue_.empty()
          << ", error: " << static_cast<int>(error);

  StartPendingTasks();
}

void UpdateClientImpl::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observer_list_.AddObserver(observer);
}

void UpdateClientImpl::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observer_list_.RemoveObserver(observer);
}

void UpdateClientImpl::NotifyObservers(const CrxUpdateItem& item) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (auto& observer : observer_list_) {
    observer.OnEvent(item);
  }
}

bool UpdateClientImpl::GetCrxUpdateState(const std::string& id,
                                         CrxUpdateItem* update_item) const {
  return update_engine_->GetUpdateState(id, update_item);
}

bool UpdateClientImpl::IsUpdating(const std::string& id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (const auto& task : tasks_) {
    if (ContainsId(task->ids(), id)) {
      return true;
    }
  }

  for (const auto& task : deferred_install_tasks_) {
    if (ContainsId(task->ids(), id)) {
      return true;
    }
  }

  for (const auto& task : task_queue_) {
    if (ContainsId(task->ids(), id)) {
      return true;
    }
  }

  return false;
}

void UpdateClientImpl::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  is_stopped_ = true;

  // Cancel the pending tasks. These tasks are safe to cancel and delete since
  // they have not picked up by the update engine, and not shared with any
  // task runner yet.
  while (!task_queue_.empty()) {
    auto task = task_queue_.front();
    task_queue_.pop_front();
    task->Cancel();
  }

  // Cancel active tasks with `kKeepPartialDownload` so partial downloads
  // survive browser shutdown for resumption on restart, while still
  // triggering downloader teardown before TaskScheduler/ThreadPool shutdown.
  for (auto& task : tasks_) {
    for (const std::string& id : task->ids()) {
      update_engine_->Cancel(id, CancelMode::kKeepPartialDownload);
    }
    task->Cancel();
  }

  // Cancels the deferred installs and then starts them, so that they complete
  // with `UPDATE_CANCELED` and run their callbacks.
  while (!deferred_install_tasks_.empty()) {
    auto task = deferred_install_tasks_.front();
    deferred_install_tasks_.pop_front();
    task->Cancel();
    RunTask(std::move(task));
  }
}

bool UpdateClientImpl::Cancel(const std::string& id, CancelMode mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Tasks are never cancelled as a whole here: a task may carry other CRXs,
  // and the task types differ in how `Task::Cancel()` completes them. Instead,
  // the cancellation is recorded for every task that carries `id` and applied
  // to the update engine, which cancels the component for `id` only. A task
  // that has not started yet is not known to the engine, so the cancellation
  // is applied when the task starts, in `StartTask()`.
  bool found = false;
  auto record_cancellations = [this, &found, &id, mode](const auto& container) {
    for (const auto& task : container) {
      for (const auto& task_id : task->ids()) {
        if (base::EqualsCaseInsensitiveASCII(task_id, id)) {
          pending_cancellations_[task].try_emplace(task_id, mode);
          found = true;
        }
      }
    }
  };
  record_cancellations(deferred_install_tasks_);
  record_cancellations(task_queue_);
  record_cancellations(tasks_);
  if (found) {
    update_engine_->Cancel(id, mode);
  }
  return found;
}

void UpdateClientImpl::CleanupStaleDownloads(base::Time older_than,
                                             base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (cleanup_in_progress_ || !task_queue_.empty() || !tasks_.empty()) {
    VLOG(2) << __func__ << ": skipping cleanup, cleanup_in_progress_: "
            << cleanup_in_progress_ << ", tasks_: " << tasks_.size()
            << ", task_queue_: " << task_queue_.size();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
    return;
  }

  cleanup_in_progress_ = true;
  // Clean up stale downloads in the temp directory and partial download cache.
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, kTaskTraits,
      base::BindOnce(
          [](const base::FilePath::StringType& prod_id,
             std::optional<base::FilePath> cache_root, base::Time older_than) {
            const base::Time now = base::Time::Now();
            if (std::optional<base::FilePath> temp_dir = GetTempDirectory()) {
              CleanupDirectoriesOlderThan(
                  *temp_dir,
                  base::StrCat(
                      {prod_id, FILE_PATH_LITERAL("_chrome_url_fetcher_*")}),
                  now - older_than);
            }
            if (cache_root && !cache_root->empty()) {
              // Unlike the temp-dir age (`now - older_than` vs
              // `creation_time`), partial downloads compare `last_modified`
              // directly against the cutoff and enforce at least
              // `kPartialDownloadTtl` retention across all callers.
              CleanupStalePartialDownloads(
                  *cache_root, std::min(older_than, now - kPartialDownloadTtl));
            }
          },
          update_client::UTF8ToStringType(config_->GetProdId()),
          config_->GetDownloadCacheRoot(), older_than),
      base::BindOnce(
          [](base::WeakPtr<UpdateClientImpl> self, base::OnceClosure callback) {
            if (self) {
              self->OnCleanupStaleDownloadsComplete();
            }
            std::move(callback).Run();
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void UpdateClientImpl::OnCleanupStaleDownloadsComplete() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  cleanup_in_progress_ = false;
  while (!deferred_install_tasks_.empty()) {
    auto task = deferred_install_tasks_.front();
    deferred_install_tasks_.pop_front();
    RunTask(std::move(task));
  }
  StartPendingTasks();
}

void UpdateClientImpl::SendPing(const CrxComponent& crx_component,
                                PingParams ping_params,
                                Callback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(2) << __func__;

  RunTask(base::MakeRefCounted<TaskSendPing>(
      update_engine_.get(), crx_component, ping_params,
      base::BindOnce(&UpdateClientImpl::OnTaskComplete, this,
                     std::move(callback))));
}

scoped_refptr<UpdateClient> UpdateClientFactory(
    scoped_refptr<Configurator> config) {
  return base::MakeRefCounted<UpdateClientImpl>(
      config, base::MakeRefCounted<PingManager>(config),
      base::BindRepeating(&UpdateChecker::Create));
}

void RegisterPrefs(PrefRegistrySimple* registry) {
  RegisterPersistedDataPrefs(registry);
}

// This function has the exact same implementation as RegisterPrefs. We have
// this implementation here to make the intention more clear that is local user
// profile access is needed.
void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  RegisterPersistedDataPrefs(registry);
}

}  // namespace update_client
