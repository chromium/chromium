// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SESSION_JOURNAL_IMPL_H_
#define CHROME_BROWSER_TTC_CORE_SESSION_JOURNAL_IMPL_H_

#include <stdint.h>

#include <memory>
#include <string_view>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/ttc/app/public/session_journal.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace base {
class FilePath;
}

namespace actor {
class AggregatedJournalFileSerializer;
class AggregatedJournalInMemorySerializer;
}  // namespace actor

namespace ttc {

struct ServerJournalEvent;

// Records a TTC session's events in the actor journal, under the session's
// current actor task.
//
// TODO(b/555804825): Entries aren't associated with a page. Rather than tagging
// each entry with a URL, journal the active page's details on a track of their
// own, updated whenever the active page changes (e.g. from ActiveTabTracker).
class SessionJournalImpl : public SessionJournal {
 public:
  // Whether a session's actor journal should be serialized in memory. Enabled
  // when `kTtcInMemoryJournal` is enabled, or by default on dogfood clients
  // when `kTtcInMemoryJournal` is not explicitly disabled. This can change
  // while Chrome runs, e.g. on Android, where dogfood clients are only known
  // once the accounts are, so it only applies to sessions started after.
  static bool IsInMemoryJournalEnabled();

  // `journal` must outlive `this`.
  SessionJournalImpl(actor::AggregatedJournal& journal, actor::TaskId task_id);
  SessionJournalImpl(const SessionJournalImpl&) = delete;
  SessionJournalImpl& operator=(const SessionJournalImpl&) = delete;
  ~SessionJournalImpl() override;

  // Attributes subsequent events to `new_task_id`, e.g. when the session's task
  // is replaced, and logs the change under both the previous and new tasks.
  // Pending async events stay on the track of the task they began under.
  // `new_task_id` must differ from the current task ID.
  //
  // A single session currently may require starting multiple actor tasks,
  // since the session's task can be stopped outside of TTC (e.g. when the user
  // closes a tab it acted on) and must then be replaced.
  // TODO(b/552544497): Remove this once a session's task can only be stopped
  // by the session itself.
  void SetTaskId(actor::TaskId new_task_id);

  // SessionJournal:
  using SessionJournal::Log;
  void Log(std::string_view event_name,
           std::vector<actor::mojom::JournalDetailsPtr> details,
           Track track) override;
  void HandleServerJournalEvent(const ServerJournalEvent& event) override;
  void LogAudio(std::string_view mime_type,
                base::span<const uint8_t> data) override;
  [[nodiscard]] std::unique_ptr<PendingAsyncEvent> BeginAsyncEvent(
      std::string_view event_name,
      std::vector<actor::mojom::JournalDetailsPtr> details) override;

  actor::TaskId task_id() const { return task_id_; }
  base::TimeDelta server_clock_delta() const { return server_clock_delta_; }

  bool HasInMemorySerializer() const {
    return in_memory_journal_serializer_ != nullptr;
  }

  // Returns a snapshot of the trace serialized in memory so far, or empty if
  // in-memory serialization is not enabled.
  std::vector<uint8_t> GetSnapshot();

 private:
  void StartSerializingToFile(const base::FilePath& file_path);
  void OnSerializerInitDone(bool success);

  const raw_ref<actor::AggregatedJournal> journal_;
  actor::TaskId task_id_;
  bool received_clock_sync_ = false;
  base::TimeDelta server_clock_delta_;
  std::unique_ptr<actor::AggregatedJournalFileSerializer>
      file_journal_serializer_;
  std::unique_ptr<actor::AggregatedJournalInMemorySerializer>
      in_memory_journal_serializer_;
  absl::flat_hash_map<int32_t, std::unique_ptr<PendingAsyncEvent>>
      pending_server_async_events_;
  base::WeakPtrFactory<SessionJournalImpl> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SESSION_JOURNAL_IMPL_H_
