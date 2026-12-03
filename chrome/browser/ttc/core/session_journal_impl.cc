// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/session_journal_impl.h"

#include <stddef.h>

#include <optional>
#include <utility>

#include "base/byte_size.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/cstring_view.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/core/switches.h"
#include "components/actor/core/aggregated_journal_file_serializer.h"
#include "components/actor/core/aggregated_journal_in_memory_serializer.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/server_journal_event.h"
#include "url/gurl.h"

#include "base/feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ttc/core/features.h"
#include "components/variations/service/variations_service.h"

namespace ttc {

namespace {

// The most recent part of a session's journal that's kept in memory, to be
// saved from the UI. Saving copies it, so the peak use is twice this. Lower on
// Android, since Chrome is in the background while the file picker is open,
// where it's more likely to be killed. 64 MiB still keeps roughly 12 to 30
// minutes of a session, mostly the user's voice.
#if BUILDFLAG(IS_ANDROID)
constexpr base::ByteSize kInMemoryJournalMaxSize = base::MiB(64);
#else
constexpr base::ByteSize kInMemoryJournalMaxSize = base::MiB(128);
#endif

uint64_t MakeTrackUUID(SessionJournal::Track track, actor::TaskId task_id) {
  switch (track) {
    case SessionJournal::Track::kFrontEnd:
      return actor::MakeFrontEndTrackUUID(task_id);
    case SessionJournal::Track::kMesClientRecv:
      return actor::MakeTtcMesClientRecvTrackUUID(task_id);
    case SessionJournal::Track::kMesClientSend:
      return actor::MakeTtcMesClientSendTrackUUID(task_id);
  }
}

void EnsureUniquePath(
    const base::FilePath& file_path,
    base::OnceCallback<void(const base::FilePath&)> callback) {
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&base::GetUniquePathWithSuffixFormat, file_path,
                     base::cstring_view("_%d")),
      std::move(callback));
}

}  // namespace

// static
bool SessionJournalImpl::IsInMemoryJournalEnabled() {
  if (std::optional<bool> overridden =
          base::FeatureList::GetStateIfOverridden(kTtcInMemoryJournal)) {
    return *overridden;
  }
  variations::VariationsService* variations_service =
      g_browser_process ? g_browser_process->variations_service() : nullptr;
  return variations_service && variations_service->IsLikelyDogfoodClient();
}

SessionJournalImpl::SessionJournalImpl(actor::AggregatedJournal& journal,
                                       actor::TaskId task_id)
    : journal_(journal), task_id_(task_id) {
  if (IsInMemoryJournalEnabled()) {
    in_memory_journal_serializer_ =
        std::make_unique<actor::AggregatedJournalInMemorySerializer>(
            *journal_,
            base::checked_cast<size_t>(kInMemoryJournalMaxSize.InBytes()));
    in_memory_journal_serializer_->Init();
  }

  base::FilePath path =
      base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
          switches::kTtcActorJournal);
  if (!path.empty()) {
    EnsureUniquePath(path,
                     base::BindOnce(&SessionJournalImpl::StartSerializingToFile,
                                    weak_ptr_factory_.GetWeakPtr()));
  }
}

SessionJournalImpl::~SessionJournalImpl() = default;

std::vector<uint8_t> SessionJournalImpl::GetSnapshot() {
  if (!in_memory_journal_serializer_) {
    return {};
  }
  return in_memory_journal_serializer_->Snapshot();
}

void SessionJournalImpl::SetTaskId(actor::TaskId new_task_id) {
  CHECK_NE(new_task_id, task_id_);

  const actor::TaskId previous_task_id = task_id_;
  task_id_ = new_task_id;
  for (actor::TaskId logged_task_id : {previous_task_id, new_task_id}) {
    journal_->Log(GURL(), logged_task_id,
                  actor::MakeFrontEndTrackUUID(logged_task_id),
                  "TtcSessionTaskChanged",
                  actor::JournalDetailsBuilder()
                      .Add("previous_task_id", previous_task_id)
                      .Add("new_task_id", new_task_id)
                      .Build());
  }
}

void SessionJournalImpl::Log(
    std::string_view event_name,
    std::vector<actor::mojom::JournalDetailsPtr> details,
    Track track) {
  journal_->Log(GURL(), task_id_, MakeTrackUUID(track, task_id_), event_name,
                std::move(details));
}

void SessionJournalImpl::LogAudio(std::string_view mime_type,
                                  base::span<const uint8_t> data) {
  journal_->LogScreenshot(GURL(), task_id_, mime_type, data,
                          /*iframe_data=*/std::nullopt);
}

std::unique_ptr<SessionJournalImpl::PendingAsyncEvent>
SessionJournalImpl::BeginAsyncEvent(
    std::string_view event_name,
    std::vector<actor::mojom::JournalDetailsPtr> details) {
  return journal_->CreatePendingAsyncEntry(
      GURL(), task_id_, actor::MakeFrontEndTrackUUID(task_id_), event_name,
      std::move(details));
}

void SessionJournalImpl::HandleServerJournalEvent(
    const ServerJournalEvent& event) {
  actor::JournalDetailsBuilder details_builder;
  for (const ServerJournalEvent::Details& detail : event.details) {
    details_builder.Add(detail.key, detail.value);
  }
  const base::Time timestamp = event.timestamp + server_clock_delta_;

  if (event.type != ServerJournalEvent::Type::kClockSync &&
      !received_clock_sync_) {
    // The ClockSync event must be the first journal event received.
    journal_->Log(GURL(), task_id_, actor::MakeFrontEndTrackUUID(task_id_),
                  "ServerJournalEventBeforeClockSync", {});
  }

  uint64_t track_uuid;
  switch (event.track) {
    case ServerJournalEvent::Track::kUnspecified:
    case ServerJournalEvent::Track::kMain:
      track_uuid = actor::MakeTtcBackendTrackUUID(task_id_);
      break;
    case ServerJournalEvent::Track::kTurn:
      track_uuid = actor::MakeTtcCurrentTurnTrackUUID(task_id_);
      break;
  }

  switch (event.type) {
    case ServerJournalEvent::Type::kInstant:
      journal_->Log(GURL(), task_id_, track_uuid, timestamp, event.name,
                    std::move(details_builder).Build());
      break;
    case ServerJournalEvent::Type::kAsyncBegin:
      // If there is a matching ID, make sure it terminates before the new
      // event is created.
      pending_server_async_events_.erase(event.async_event_id);
      pending_server_async_events_[event.async_event_id] =
          journal_->CreatePendingAsyncEntry(GURL(), task_id_, track_uuid,
                                            timestamp, event.name,
                                            std::move(details_builder).Build());
      break;
    case ServerJournalEvent::Type::kAsyncEnd: {
      auto it = pending_server_async_events_.find(event.async_event_id);
      if (it == pending_server_async_events_.end()) {
        details_builder.Add("event_name", event.name)
            .Add("async_event_id", event.async_event_id);
        journal_->Log(GURL(), task_id_, track_uuid, timestamp,
                      "UnmatchedAsyncEnd", std::move(details_builder).Build());
        break;
      }
      it->second->EndEntry(timestamp, std::move(details_builder).Build());
      pending_server_async_events_.erase(it);
      break;
    }
    case ServerJournalEvent::Type::kClockSync: {
      received_clock_sync_ = true;
      if (event.sync_timestamp <= base::Time::UnixEpoch()) {
        // Avoid adjusting if the server doesn't provide a timestamp or sends
        // an obviously bogus one.
        journal_->Log(GURL(), task_id_, actor::MakeFrontEndTrackUUID(task_id_),
                      "Bad ClockSync Message",
                      actor::JournalDetailsBuilder()
                          .Add("sync_timestamp", event.sync_timestamp)
                          .Build());
        break;
      }
      const base::Time client_receive_time = base::Time::Now();
      const base::Time client_midpoint =
          event.sync_timestamp +
          (client_receive_time - event.sync_timestamp) / 2;
      server_clock_delta_ = client_midpoint - event.timestamp;
      details_builder.Add("clock_delta", server_clock_delta_);
      journal_->Log(GURL(), task_id_, track_uuid, client_midpoint,
                    event.name.empty() ? "ClockSync" : event.name,
                    std::move(details_builder).Build());
      break;
    }
    case ServerJournalEvent::Type::kUnspecified:
      break;
  }
}

void SessionJournalImpl::StartSerializingToFile(
    const base::FilePath& file_path) {
  LOG(ERROR) << "Ttc Journal: " << file_path;
  file_journal_serializer_ =
      std::make_unique<actor::AggregatedJournalFileSerializer>(*journal_);
  file_journal_serializer_->Init(
      file_path, base::BindOnce(&SessionJournalImpl::OnSerializerInitDone,
                                weak_ptr_factory_.GetWeakPtr()));
}

void SessionJournalImpl::OnSerializerInitDone(bool success) {
  if (!success) {
    LOG(ERROR) << "Failed to serialize Ttc Journal";
    file_journal_serializer_.reset();
  }
}

}  // namespace ttc
