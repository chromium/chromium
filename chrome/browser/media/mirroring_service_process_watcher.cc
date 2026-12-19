// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/mirroring_service_process_watcher.h"

#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/process/process.h"
#include "base/task/sequenced_task_runner.h"
#include "content/public/common/result_codes.h"

namespace mirroring {

namespace {

void TerminateServiceProcess(content::ServiceProcessId id) {
  // Look the process up by its ID instead of holding a duplicate of its handle
  // for the whole session. Content forgets the process as soon as it exits, so
  // a reused process ID is never killed.
  for (const content::ServiceProcessInfo& info :
       content::ServiceProcessHost::GetRunningProcessInfo()) {
    if (info.service_process_id() == id) {
      // The process did not exit when asked, so treat it as compromised. This
      // result code makes Terminate() kill it at once, without waiting.
      info.GetProcess().Terminate(content::RESULT_CODE_KILLED_BAD_MESSAGE,
                                  /*wait=*/false);
      return;
    }
  }
}

}  // namespace

MirroringServiceProcessWatcher::MirroringServiceProcessWatcher()
    : MirroringServiceProcessWatcher(base::BindOnce(&TerminateServiceProcess)) {
}

MirroringServiceProcessWatcher::MirroringServiceProcessWatcher(
    KillCallback kill_callback)
    : kill_callback_(std::move(kill_callback)) {}

MirroringServiceProcessWatcher::~MirroringServiceProcessWatcher() = default;

content::ServiceProcessHost::Options& MirroringServiceProcessWatcher::Watch(
    content::ServiceProcessHost::Options& options) {
  // The process callback is only dropped without running if the launch fails
  // or is abandoned. Content tells observers nothing in that case.
  base::ScopedClosureRunner on_launch_abandoned(base::BindOnce(
      &MirroringServiceProcessWatcher::OnExited, weak_factory_.GetWeakPtr()));
  return options.WithObserver(weak_factory_.GetWeakPtr())
      .WithProcessCallback(base::BindOnce(
          [](base::ScopedClosureRunner on_launch_abandoned,
             const base::Process&) {
            std::ignore = on_launch_abandoned.Release();
          },
          std::move(on_launch_abandoned)));
}

// static
void MirroringServiceProcessWatcher::OnSessionStopped(
    std::unique_ptr<MirroringServiceProcessWatcher> watcher) {
  if (watcher->exited_) {
    // Nothing left to watch; let `watcher` go now.
    return;
  }
  PostCheck(std::move(watcher), kServiceProcessKillDelay);
}

void MirroringServiceProcessWatcher::OnServiceProcessLaunched(
    const content::ServiceProcessInfo& info) {
  service_process_id_ = info.service_process_id();
  launch_time_ = base::TimeTicks::Now();
}

void MirroringServiceProcessWatcher::OnServiceProcessTerminatedNormally(
    const content::ServiceProcessInfo& info) {
  OnExited();
}

void MirroringServiceProcessWatcher::OnServiceProcessCrashed(
    const content::ServiceProcessInfo& info) {
  OnExited();
}

void MirroringServiceProcessWatcher::OnExited() {
  exited_ = true;
}

// static
void MirroringServiceProcessWatcher::PostCheck(
    std::unique_ptr<MirroringServiceProcessWatcher> watcher,
    base::TimeDelta delay) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&MirroringServiceProcessWatcher::Check,
                     std::move(watcher)),
      delay);
}

// static
void MirroringServiceProcessWatcher::Check(
    std::unique_ptr<MirroringServiceProcessWatcher> watcher) {
  if (watcher->exited_) {
    return;
  }
  if (!watcher->service_process_id_) {
    // The process has not launched yet. It still gets the full delay once it
    // does. This ends when the launch completes or is abandoned.
    PostCheck(std::move(watcher), kServiceProcessKillDelay);
    return;
  }
  const base::TimeDelta running =
      base::TimeTicks::Now() - watcher->launch_time_;
  if (running < kServiceProcessKillDelay) {
    PostCheck(std::move(watcher), kServiceProcessKillDelay - running);
    return;
  }
  std::move(watcher->kill_callback_).Run(*watcher->service_process_id_);
}

}  // namespace mirroring
