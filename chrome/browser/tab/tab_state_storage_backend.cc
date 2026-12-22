// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_backend.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_package.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"
#include "sql/database.h"

namespace tabs {

namespace {

// MayBlock - DB access may involve disk I/O.
// USER_VISIBLE - Increased priority since the result of tasks will be visible
//   to the user on start up.
// BLOCK_SHUTDOWN - Ensure all data is persisted to disk before shutdown. This
//   may not work reliably on Android due to the OS killing the process.
// MUST_USE_FOREGROUND - This reduces the benefit of the BEST_EFFORT, but is
//   required to ensure a priority inversion does not occur when boosting the
//   priority.
constexpr base::TaskTraits kDBTaskTraits = {
    base::MayBlock(), base::TaskPriority::USER_VISIBLE,
    base::TaskShutdownBehavior::BLOCK_SHUTDOWN,
    base::ThreadPolicy::MUST_USE_FOREGROUND};

}  // namespace

TabStateStorageBackend::TabStateStorageBackend(
    const base::FilePath& profile_path,
    bool support_off_the_record_data,
    std::optional<int> expected_client_version)
    : profile_path_(profile_path),
      support_off_the_record_data_(support_off_the_record_data),
      expected_client_version_(expected_client_version),
      db_task_runner_(base::ThreadPool::CreateUpdateableSequencedTaskRunner(
          kDBTaskTraits)) {}

TabStateStorageBackend::~TabStateStorageBackend() {
  if (database_) {
    db_task_runner_->DeleteSoon(FROM_HERE, std::move(database_));
  }
}

void TabStateStorageBackend::Initialize(
    StorageDatabaseConnection::OnRecoveryCallback on_recovery) {
  CHECK(!profile_path_.empty());
  auto connection = std::make_unique<StorageDatabaseConnection>(
      profile_path_.Append(FILE_PATH_LITERAL("Tabs"))
          .Append(FILE_PATH_LITERAL("TabDB")),
      sql::DatabaseOptions(), sql::Database::Tag("TabStateStorage"),
      on_recovery ? base::BindPostTaskToCurrentDefault(std::move(on_recovery))
                  : base::NullCallback());
  database_ = std::make_unique<TabStateStorageDatabase>(
      std::move(connection), support_off_the_record_data_,
      expected_client_version_);
  db_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&TabStateStorageDatabase::Initialize,
                     base::Unretained(database_.get())),
      base::BindOnce(&TabStateStorageBackend::OnDBReady,
                     weak_ptr_factory_.GetWeakPtr()));
}

void TabStateStorageBackend::BoostPriority() {
  IncrementBoostCounter();
  WaitForAllPendingOperations(
      base::BindOnce(&TabStateStorageBackend::DecrementBoostCounter,
                     weak_ptr_factory_.GetWeakPtr()));
}

void TabStateStorageBackend::WaitForAllPendingOperations(
    base::OnceClosure on_idle) {
  db_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                    std::move(on_idle));
}

void TabStateStorageBackend::Update(
    std::unique_ptr<TabStateStorageUpdater> updater,
    base::OnceCallback<void(bool)> on_write) {
  db_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&TabStateStorageUpdater::Execute, std::move(updater),
                     base::Unretained(database_.get())),
      base::BindOnce(&TabStateStorageBackend::OnWrite,
                     weak_ptr_factory_.GetWeakPtr(), std::move(on_write)));
}

void TabStateStorageBackend::LoadAllNodes(
    std::string_view window_tag,
    bool is_off_the_record,
    std::unique_ptr<StorageLoadedData::Builder> builder,
    OnStorageLoadedData on_storage_loaded_data) {
  IncrementBoostCounter();
  db_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&TabStateStorageDatabase::LoadAllNodes,
                     base::Unretained(database_.get()), std::string(window_tag),
                     is_off_the_record, std::move(builder))
          .Then(std::move(on_storage_loaded_data)),
      base::BindOnce(&TabStateStorageBackend::OnLoadDone,
                     weak_ptr_factory_.GetWeakPtr()));
}

void TabStateStorageBackend::CountTabsForWindow(
    std::string_view window_tag,
    bool is_off_the_record,
    OnCountTabsForWindow on_counted) {
  db_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&TabStateStorageDatabase::CountTabsForWindow,
                     base::Unretained(database_.get()), std::string(window_tag),
                     is_off_the_record),
      std::move(on_counted));
}

void TabStateStorageBackend::ClearAllNodes() {
  db_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&TabStateStorageDatabase::ClearAllNodes,
                                base::Unretained(database_.get())));
}

void TabStateStorageBackend::ClearAllDivergentNodes() {
  db_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&TabStateStorageDatabase::ClearAllDivergentNodes,
                     base::Unretained(database_.get())));
}

void TabStateStorageBackend::ClearWindow(std::string_view window_tag) {
  db_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&TabStateStorageDatabase::ClearWindow,
                                base::Unretained(database_.get()),
                                std::string(window_tag)));
}

void TabStateStorageBackend::ClearDivergenceWindow(
    std::string_view window_tag) {
  db_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&TabStateStorageDatabase::ClearDivergenceWindow,
                                base::Unretained(database_.get()),
                                std::string(window_tag)));
}

void TabStateStorageBackend::ClearAllWindowsExcept(
    std::vector<std::string> window_tags) {
  db_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          base::IgnoreResult(&TabStateStorageDatabase::ClearAllWindowsExcept),
          base::Unretained(database_.get()), std::move(window_tags)));
}

void TabStateStorageBackend::SetKey(std::string_view window_tag,
                                    std::vector<uint8_t> key) {
  db_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&TabStateStorageDatabase::SetKey,
                                base::Unretained(database_.get()),
                                std::string(window_tag), std::move(key)));
}

void TabStateStorageBackend::RemoveKey(std::string_view window_tag) {
  db_task_runner_->PostTask(FROM_HERE,
                            base::BindOnce(&TabStateStorageDatabase::RemoveKey,
                                           base::Unretained(database_.get()),
                                           std::string(window_tag)));
}

#if defined(NDEBUG)
void TabStateStorageBackend::PrintAll() {
  db_task_runner_->PostTask(FROM_HERE,
                            base::BindOnce(&TabStateStorageDatabase::PrintAll,
                                           base::Unretained(database_.get())));
}
#endif

void TabStateStorageBackend::OnDBReady(bool success) {}

void TabStateStorageBackend::OnWrite(base::OnceCallback<void(bool)> on_write,
                                     bool success) {
  if (on_write) {
    std::move(on_write).Run(success);
  }
}

void TabStateStorageBackend::IncrementBoostCounter() {
  boosted_priority_count_++;
  if (boosted_priority_count_ == 1) {
    db_task_runner_->UpdatePriority(base::TaskPriority::USER_BLOCKING);
  }
}

void TabStateStorageBackend::DecrementBoostCounter() {
  boosted_priority_count_--;
  if (boosted_priority_count_ == 0) {
    db_task_runner_->UpdatePriority(base::TaskPriority::USER_VISIBLE);
  }
}

void TabStateStorageBackend::OnLoadDone(base::OnceClosure on_load_done) {
  DecrementBoostCounter();
  if (on_load_done) {
    std::move(on_load_done).Run();
  }
}

}  // namespace tabs
