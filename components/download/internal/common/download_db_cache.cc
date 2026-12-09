// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/common/download_db_cache.h"

#include <algorithm>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/download/database/download_db.h"
#include "components/download/database/download_db_conversions.h"
#include "components/download/database/download_db_entry.h"
#include "components/download/database/in_progress/in_progress_info.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item_impl.h"
#include "components/download/public/common/download_stats.h"
#include "components/download/public/common/download_utils.h"
#include "url/gurl.h"

namespace download {

namespace {

// Interval between download DB updates.
// TODO(qinmin): make this finch configurable.
constexpr base::TimeDelta kUpdateDBInterval = base::Seconds(10);
constexpr int kMaxWriteRetries = 2;

enum class ShouldUpdateDownloadDBResult {
  NO_UPDATE,
  UPDATE,
  UPDATE_IMMEDIATELY,
};

bool IsTerminalDownload(const std::optional<InProgressInfo>& info) {
  if (!info) {
    return false;
  }
  const GURL& url =
      info->url_chain.empty() ? GURL::EmptyGURL() : info->url_chain.back();
  return IsDownloadDone(url, info->state, info->interrupt_reason);
}

ShouldUpdateDownloadDBResult ShouldUpdateDownloadDB(
    std::optional<DownloadDBEntry> previous,
    const DownloadDBEntry& current) {
  if (!previous)
    return ShouldUpdateDownloadDBResult::UPDATE_IMMEDIATELY;

  std::optional<InProgressInfo> previous_info;
  if (previous->download_info)
    previous_info = previous->download_info->in_progress_info;
  base::FilePath previous_path =
      previous_info ? previous_info->current_path : base::FilePath();

  bool previous_paused = previous_info && previous_info->paused;
  DownloadDangerType previous_danger_type =
      previous_info ? previous_info->danger_type
                    : DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS;

  std::optional<InProgressInfo> current_info;
  if (current.download_info)
    current_info = current.download_info->in_progress_info;

  base::FilePath current_path;
  bool paused = false;
  DownloadDangerType danger_type = DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS;
  if (current_info) {
    current_path = current_info->current_path;
    paused = current_info->paused;
    danger_type = current_info->danger_type;
  }

  // When download path is determined, paused state changes, or the danger
  // type changes, Chrome should commit the history immediately so that the state
  // is not lost if Chrome crashes or is killed right away.
  if (current_path != previous_path || paused != previous_paused ||
      danger_type != previous_danger_type) {
    return ShouldUpdateDownloadDBResult::UPDATE_IMMEDIATELY;
  }

  if (previous.value() == current)
    return ShouldUpdateDownloadDBResult::NO_UPDATE;

  if (IsTerminalDownload(current_info)) {
    return ShouldUpdateDownloadDBResult::UPDATE_IMMEDIATELY;
  }

  return ShouldUpdateDownloadDBResult::UPDATE;
}

void CleanUpInProgressEntry(DownloadDBEntry* entry) {
  if (!entry->download_info)
    return;

  std::optional<InProgressInfo>& in_progress_info =
      entry->download_info->in_progress_info;
  if (!in_progress_info)
    return;

  if (in_progress_info->state == DownloadItem::DownloadState::IN_PROGRESS) {
    in_progress_info->state = DownloadItem::DownloadState::INTERRUPTED;
    in_progress_info->interrupt_reason =
        download::DOWNLOAD_INTERRUPT_REASON_CRASH;
    // We should not trust the hash value for crashed in-progress download, as
    // hash is not calculated for when download is in progress.
    in_progress_info->hash = std::string();
  }
}

}  // namespace

DownloadDBCache::DownloadDBCache(std::unique_ptr<DownloadDB> download_db)
    : download_db_(std::move(download_db)) {
  DCHECK(download_db_);
}

DownloadDBCache::~DownloadDBCache() = default;

void DownloadDBCache::Initialize(InitializeCallback callback) {
  DCHECK_EQ(state_, InitializationState::kInitializing);
  download_db_->Initialize(
      base::BindOnce(&DownloadDBCache::OnDownloadDBInitialized,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

std::optional<DownloadDBEntry> DownloadDBCache::RetrieveEntry(
    const std::string& guid) {
  auto iter = cached_entries_.find(guid);
  if (iter != cached_entries_.end())
    return iter->second;
  return std::nullopt;
}

void DownloadDBCache::AddOrReplaceEntry(const DownloadDBEntry& entry) {
  if (!entry.download_info || state_ == InitializationState::kUnavailable) {
    return;
  }
  const std::string& guid = entry.download_info->guid;
  ShouldUpdateDownloadDBResult result =
      ShouldUpdateDownloadDB(RetrieveEntry(guid), entry);
  if (result == ShouldUpdateDownloadDBResult::NO_UPDATE) {
    return;
  }
  cached_entries_[guid] = entry;
  pending_writes_[guid] = {};
  if (state_ == InitializationState::kInitializing) {
    return;
  }
  if (result == ShouldUpdateDownloadDBResult::UPDATE_IMMEDIATELY) {
    UpdateDownloadDB();
  } else {
    ScheduleUpdateAt(base::TimeTicks::Now() + kUpdateDBInterval);
  }
}

void DownloadDBCache::RemoveEntry(const std::string& guid) {
  cached_entries_.erase(guid);
  pending_writes_.erase(guid);
  if (state_ == InitializationState::kReady) {
    download_db_->Remove(guid);
  }
}

void DownloadDBCache::ScheduleUpdateAt(base::TimeTicks when) {
  if (!update_timer_.IsRunning() || when < update_timer_.desired_run_time()) {
    update_timer_.Start(
        FROM_HERE, std::max(when - base::TimeTicks::Now(), base::TimeDelta()),
        this, &DownloadDBCache::UpdateDownloadDB);
  }
}

void DownloadDBCache::UpdateDownloadDB() {
  if (write_in_progress_) {
    write_requested_ = true;
    return;
  }

  update_timer_.Stop();
  const base::TimeTicks now = base::TimeTicks::Now();
  std::vector<DownloadDBEntry> entries;
  PendingWrites writes;
  base::TimeTicks next_retry = base::TimeTicks::Max();
  for (auto it = pending_writes_.begin(); it != pending_writes_.end();) {
    if (it->second.retry_after > now) {
      next_retry = std::min(next_retry, it->second.retry_after);
      ++it;
    } else {
      entries.push_back(cached_entries_.at(it->first));
      writes.emplace(it->first, it->second);
      it = pending_writes_.erase(it);
    }
  }
  if (entries.empty()) {
    if (!pending_writes_.empty()) {
      ScheduleUpdateAt(next_retry);
    }
    return;
  }
  write_in_progress_ = true;
  download_db_->AddOrReplaceEntries(
      entries, base::BindOnce(&DownloadDBCache::OnDownloadDBUpdated,
                              weak_factory_.GetWeakPtr(), std::move(writes)));
}

void DownloadDBCache::OnDownloadDBUpdated(PendingWrites writes, bool success) {
  write_in_progress_ = false;
  const bool write_requested = std::exchange(write_requested_, false);
  if (!success) {
    LOG(ERROR) << "Unable to update DB entries";
  }

  const base::TimeTicks now = base::TimeTicks::Now();
  for (const auto& [guid, write] : writes) {
    auto entry = cached_entries_.find(guid);
    // A removal or a newer update takes precedence over this completion.
    if (entry == cached_entries_.end() || pending_writes_.contains(guid)) {
      continue;
    }
    const std::optional<InProgressInfo>& info =
        entry->second.download_info->in_progress_info;
    if (!success && write.failures < kMaxWriteRetries &&
        IsTerminalDownload(info)) {
      const int failures = write.failures + 1;
      pending_writes_.emplace(
          guid, PendingWrite{failures, now + kUpdateDBInterval * failures});
    } else if (!info || info->state != DownloadItem::IN_PROGRESS) {
      // Only the download manager can remove the last persisted record.
      cached_entries_.erase(entry);
    }
  }

  if (pending_writes_.empty()) {
    return;
  }
  if (write_requested && success) {
    UpdateDownloadDB();
    return;
  }
  base::TimeTicks next_update = base::TimeTicks::Max();
  for (const auto& [guid, write] : pending_writes_) {
    next_update = std::min(next_update, write.retry_after.is_null()
                                            ? now + kUpdateDBInterval
                                            : write.retry_after);
  }
  ScheduleUpdateAt(next_update);
}

void DownloadDBCache::OnDownloadUpdated(DownloadItem* download) {
  DownloadDBEntry entry = CreateDownloadDBEntryFromItem(
      *(static_cast<DownloadItemImpl*>(download)));
  AddOrReplaceEntry(entry);
}

void DownloadDBCache::OnDownloadRemoved(DownloadItem* download) {
  RemoveEntry(download->GetGuid());
}

void DownloadDBCache::OnDownloadDBInitialized(InitializeCallback callback,
                                              bool success) {
  if (success) {
    download_db_->LoadEntries(
        base::BindOnce(&DownloadDBCache::OnDownloadDBEntriesLoaded,
                       weak_factory_.GetWeakPtr(), std::move(callback)));
  } else {
    OnDownloadDBEntriesLoaded(std::move(callback), false,
                              std::make_unique<std::vector<DownloadDBEntry>>());
  }
}

void DownloadDBCache::OnDownloadDBEntriesLoaded(
    InitializeCallback callback,
    bool success,
    std::unique_ptr<std::vector<DownloadDBEntry>> entries) {
  if (!success) {
    state_ = InitializationState::kUnavailable;
    pending_writes_.clear();
    cached_entries_.clear();
    std::move(callback).Run(false, std::move(entries));
    return;
  }
  state_ = InitializationState::kReady;
  for (auto& entry : *entries) {
    // If the entry is from the metadata cache migration, just remove it from
    // DB as the data is not being cleaned up properly.
    if (entry.download_info->id < 0) {
      RemoveEntry(entry.download_info->guid);
    } else {
      CleanUpInProgressEntry(&entry);
    }
  }
  UpdateDownloadDB();
  std::move(callback).Run(true, std::move(entries));
}

void DownloadDBCache::SetTimerTaskRunnerForTesting(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  update_timer_.SetTaskRunner(task_runner);
}

}  //  namespace download
