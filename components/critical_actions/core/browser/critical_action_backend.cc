// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_backend.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/time/time.h"
#include "components/critical_actions/core/browser/critical_action_database.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace critical_actions {

namespace {

constexpr base::TimeDelta kInitialInitRetryDelay = base::Seconds(1);
constexpr int kMaxInitRetries = 5;
static_assert(kMaxInitRetries < 30, "1 << init_retry_count_ must not overflow");

}  // namespace

CriticalActionBackend::CriticalActionBackend(const base::FilePath& db_path,
                                             size_t max_pending_deletions,
                                             size_t max_pending_visit_ids)
    : db_path_(db_path),
      max_pending_deletions_(max_pending_deletions),
      max_pending_visit_ids_(max_pending_visit_ids),
      busy_timeout_(CriticalActionDatabase::kDefaultBusyTimeout) {
  // Detach from the construction sequence since the backend is designed to run
  // on a separate background task runner sequence.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

CriticalActionBackend::~CriticalActionBackend() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // E.g. the service shuts down while a busy lock retry is pending.
  DropPendingDeletions();
}

void CriticalActionBackend::SetBusyTimeoutForTesting(
    base::TimeDelta busy_timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  busy_timeout_ = busy_timeout;
}

void CriticalActionBackend::TryInit(bool advance_backoff) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!db_);
  auto db = std::make_unique<CriticalActionDatabase>(db_path_);
  switch (db->Init(busy_timeout_)) {
    case CriticalActionDatabase::InitStatus::kOk:
      init_retry_timer_.Stop();
      db_ = std::move(db);
      init_retry_count_ = 0;
      early_retry_used_ = false;
      // Run deletions that arrived while opening was blocked before returning
      // to the operation (if any) that opened the database.
      ReplayPendingDeletions();
      return;
    case CriticalActionDatabase::InitStatus::kBusyTimeout:
      if (!advance_backoff) {
        return;
      }
      if (init_retry_count_ < kMaxInitRetries) {
        const base::TimeDelta delay =
            kInitialInitRetryDelay * (1 << init_retry_count_);
        ++init_retry_count_;
        early_retry_used_ = false;
        last_busy_failure_ticks_ = base::TimeTicks::Now();
        init_retry_timer_.Start(FROM_HERE, delay,
                                base::BindOnce(&CriticalActionBackend::TryInit,
                                               base::Unretained(this),
                                               /*advance_backoff=*/true));
        return;
      }
      LOG(ERROR) << "Failed to initialize CriticalActionDatabase after "
                 << init_retry_count_ << " busy retries";
      DropPendingDeletions();
      return;
    case CriticalActionDatabase::InitStatus::kError:
      init_retry_timer_.Stop();
      LOG(ERROR) << "Failed to initialize CriticalActionDatabase";
      DropPendingDeletions();
      return;
  }
}

bool CriticalActionBackend::EnsureInitialized(
    CreateIfMissing create_if_missing) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (db_) {
    return true;
  }
  if (!init_attempted_) {
    // Don't create an empty database just to read from or delete from it.
    if (create_if_missing == CreateIfMissing::kNo) {
      if (db_file_missing_ || !base::PathExists(db_path_)) {
        db_file_missing_ = true;
        return false;
      }
    }
    db_file_missing_ = false;
    init_attempted_ = true;
    TryInit(/*advance_backoff=*/true);
    return db_ != nullptr;
  }
  if (!init_retry_timer_.IsRunning()) {
    return false;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (now >= init_retry_timer_.desired_run_time()) {
    init_retry_timer_.Stop();
    TryInit(/*advance_backoff=*/true);
    return db_ != nullptr;
  }
  if (early_retry_used_ ||
      now - last_busy_failure_ticks_ < kInitialInitRetryDelay) {
    return false;
  }
  early_retry_used_ = true;
  last_busy_failure_ticks_ = now;
  TryInit(/*advance_backoff=*/false);
  return db_ != nullptr;
}

void CriticalActionBackend::DeleteOrQueue(DeletionRequest request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (EnsureInitialized(CreateIfMissing::kNo)) {
    RunDeletion(request);
    return;
  }
  // Without a pending busy lock retry, either there is no database file (so
  // there is nothing to delete) or opening failed for good this session.
  if (!init_retry_timer_.IsRunning()) {
    return;
  }

  if (std::holds_alternative<DeleteAll>(request)) {
    if (max_pending_deletions_ == 0) {
      DVLOG(1) << "Dropping critical action deletion: too many pending "
                  "deletions";
      return;
    }
    // Deleting everything supersedes all earlier queued deletions and frees
    // their slots.
    pending_deletions_.clear();
    pending_deletions_.push_back(std::move(request));
    return;
  }

  const DeleteByVisitIds* visits = std::get_if<DeleteByVisitIds>(&request);
  const size_t visit_id_count = visits ? visits->visit_ids.size() : 0;
  // `PendingVisitIdCount()` never exceeds `max_pending_visit_ids_`, so the
  // subtraction cannot wrap around.
  if (visit_id_count > max_pending_visit_ids_ - PendingVisitIdCount()) {
    DVLOG(1) << "Dropping critical action deletion: too many pending visit "
                "IDs";
    return;
  }
  // A visit ID deletion is merged into an immediately preceding visit ID
  // deletion, which keeps the order of all queued deletions and does not add a
  // request. This happens e.g. when several entries are removed from
  // chrome://history at once, which deletes their visits one entry at a time.
  if (visits && !pending_deletions_.empty()) {
    if (auto* last_visits =
            std::get_if<DeleteByVisitIds>(&pending_deletions_.back())) {
      last_visits->visit_ids.insert(last_visits->visit_ids.end(),
                                    visits->visit_ids.begin(),
                                    visits->visit_ids.end());
      return;
    }
  }
  if (pending_deletions_.size() >= max_pending_deletions_) {
    DVLOG(1) << "Dropping critical action deletion: too many pending "
                "deletions";
    return;
  }
  pending_deletions_.push_back(std::move(request));
}

void CriticalActionBackend::RunDeletion(const DeletionRequest& request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(db_);
  // Thread-safety analysis cannot see that `sequence_checker_` is held inside
  // the lambdas, so they use `db` rather than `db_`.
  CriticalActionDatabase& db = *db_;
  std::visit(absl::Overload{
                 [&db](const DeleteById& by_id) {
                   if (!db.DeleteCriticalAction(by_id.critical_action_id)) {
                     LOG(WARNING) << "Failed to delete critical action: id="
                                  << by_id.critical_action_id;
                   }
                 },
                 [&db](const DeleteInTimeRange& range) {
                   if (!db.DeleteCriticalActionsInTimeRange(range.start_time,
                                                            range.end_time)) {
                     LOG(WARNING)
                         << "Failed to delete critical actions in time "
                            "range: start_time="
                         << range.start_time << ", end_time=" << range.end_time;
                   }
                 },
                 [&db](const DeleteByVisitIds& visits) {
                   if (!db.DeleteCriticalActionsByVisitIds(visits.visit_ids)) {
                     LOG(WARNING)
                         << "Failed to delete critical actions by visit IDs";
                   }
                 },
                 [&db](const DeleteAll&) {
                   if (!db.DeleteAllCriticalActions()) {
                     LOG(WARNING) << "Failed to delete all critical actions";
                   }
                 },
             },
             request);
}

void CriticalActionBackend::ReplayPendingDeletions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(db_);
  std::vector<DeletionRequest> pending = std::exchange(pending_deletions_, {});
  for (const DeletionRequest& request : pending) {
    RunDeletion(request);
  }
}

void CriticalActionBackend::DropPendingDeletions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG_IF(1, !pending_deletions_.empty())
      << "Dropping " << pending_deletions_.size()
      << " pending critical action deletions";
  pending_deletions_.clear();
}

size_t CriticalActionBackend::PendingVisitIdCount() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  size_t count = 0;
  for (const DeletionRequest& request : pending_deletions_) {
    if (const auto* visits = std::get_if<DeleteByVisitIds>(&request)) {
      count += visits->visit_ids.size();
    }
  }
  return count;
}

size_t CriticalActionBackend::GetPendingDeletionCountForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pending_deletions_.size();
}

void CriticalActionBackend::AddCriticalAction(
    const CriticalActionEntry& entry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::AddCriticalAction: id="
          << entry.critical_action_id
          << ", type=" << static_cast<int>(entry.action_type);
  if (!EnsureInitialized(CreateIfMissing::kYes)) {
    return;
  }
  if (!db_->AddCriticalAction(entry)) {
    LOG(WARNING) << "Failed to add critical action: id="
                 << entry.critical_action_id;
  }
}

void CriticalActionBackend::SetCriticalActionsConversationId(
    const std::vector<std::string>& critical_action_ids,
    std::string_view conversation_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::SetCriticalActionsConversationId: "
             "critical_action_ids="
          << critical_action_ids.size() << ", conv_id=" << conversation_id;
  if (!EnsureInitialized(CreateIfMissing::kNo)) {
    return;
  }
  if (!db_->SetCriticalActionsConversationId(critical_action_ids,
                                             conversation_id)) {
    LOG(WARNING) << "Failed to set critical actions conversation ID";
  }
}

std::optional<CriticalActionEntry> CriticalActionBackend::GetCriticalAction(
    std::string_view critical_action_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::GetCriticalAction: id="
          << critical_action_id;
  if (!EnsureInitialized(CreateIfMissing::kNo)) {
    return std::nullopt;
  }
  return db_->GetCriticalAction(critical_action_id);
}

std::vector<CriticalActionEntry> CriticalActionBackend::GetCriticalActions(
    const CriticalActionQueryOptions& options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::GetCriticalActions";
  if (!EnsureInitialized(CreateIfMissing::kNo)) {
    return {};
  }
  return db_->GetCriticalActions(options);
}

void CriticalActionBackend::DeleteCriticalAction(
    std::string critical_action_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::DeleteCriticalAction: id="
          << critical_action_id;
  DeleteOrQueue(DeleteById{std::move(critical_action_id)});
}

void CriticalActionBackend::DeleteCriticalActionsInTimeRange(
    base::Time start_time,
    base::Time end_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::DeleteCriticalActionsInTimeRange: "
          << "start_time=" << start_time << ", end_time=" << end_time;
  DeleteOrQueue(DeleteInTimeRange{start_time, end_time});
}

void CriticalActionBackend::DeleteCriticalActionsByVisitIds(
    std::vector<int64_t> visit_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::DeleteCriticalActionsByVisitIds: "
          << "count=" << visit_ids.size();
  // Nothing to delete, so don't open the database or queue a request.
  if (visit_ids.empty()) {
    return;
  }
  DeleteOrQueue(DeleteByVisitIds{std::move(visit_ids)});
}

void CriticalActionBackend::DeleteAllCriticalActions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "CriticalActionBackend::DeleteAllCriticalActions";
  DeleteOrQueue(DeleteAll{});
}

}  // namespace critical_actions
