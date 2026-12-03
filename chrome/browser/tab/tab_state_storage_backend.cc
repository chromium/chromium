// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_backend.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/tab/storage_package.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"

namespace tabs {

using OpenTransaction = TabStateStorageDatabase::OpenTransaction;
using TransactionCallback = base::OnceCallback<bool(OpenTransaction*)>;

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

void RunInTransaction(TabStateStorageDatabase* db,
                      TransactionCallback callback) {
  OpenTransaction* transaction = db->CreateTransaction();
  if (!transaction->HasFailed() && !std::move(callback).Run(transaction)) {
    transaction->MarkFailed();
  }
  db->CloseTransaction(transaction);
}

}  // namespace

TabStateStorageBackend::TabStateStorageBackend(
    const base::FilePath& profile_path,
    bool support_off_the_record_data)
    : profile_path_(profile_path),
      support_off_the_record_data_(support_off_the_record_data),
      db_task_runner_(base::ThreadPool::CreateUpdateableSequencedTaskRunner(
          kDBTaskTraits)) {}

TabStateStorageBackend::~TabStateStorageBackend() {
  if (database_) {
    db_task_runner_->DeleteSoon(FROM_HERE, std::move(database_));
  }
}

void TabStateStorageBackend::Initialize() {
  database_ = std::make_unique<TabStateStorageDatabase>(
      profile_path_, support_off_the_record_data_);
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
    std::unique_ptr<TabStateStorageUpdater> updater) {
  db_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&TabStateStorageUpdater::Execute, std::move(updater),
                     base::Unretained(database_.get())),
      base::BindOnce(&TabStateStorageBackend::OnWrite,
                     weak_ptr_factory_.GetWeakPtr()));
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

void TabStateStorageBackend::ClearDivergentNodesForWindow(
    std::string_view window_tag,
    bool is_off_the_record) {
  db_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          &RunInTransaction, base::Unretained(database_.get()),
          base::BindOnce(
              [](TabStateStorageDatabase* db, std::string window_tag,
                 bool is_off_the_record, OpenTransaction* transaction) {
                return db->ClearDivergentNodesForWindow(transaction, window_tag,
                                                        is_off_the_record);
              },
              base::Unretained(database_.get()), std::string(window_tag),
              is_off_the_record)));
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

void TabStateStorageBackend::ClearNodesForWindowExcept(
    std::string_view window_tag,
    bool is_off_the_record,
    std::vector<StorageId> ids) {
  db_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          &RunInTransaction, base::Unretained(database_.get()),
          base::BindOnce(
              [](TabStateStorageDatabase* db, std::string window_tag,
                 bool is_off_the_record, std::vector<StorageId> ids,
                 OpenTransaction* transaction) {
                return db->ClearNodesForWindowExcept(transaction, window_tag,
                                                     is_off_the_record, ids);
              },
              base::Unretained(database_.get()), std::string(window_tag),
              is_off_the_record, std::move(ids))));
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

void TabStateStorageBackend::OnWrite(bool success) {}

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
