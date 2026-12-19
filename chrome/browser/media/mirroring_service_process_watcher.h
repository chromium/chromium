// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MEDIA_MIRRORING_SERVICE_PROCESS_WATCHER_H_
#define CHROME_BROWSER_MEDIA_MIRRORING_SERVICE_PROCESS_WATCHER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/service_process_info.h"

namespace mirroring {

// The Mirroring Service process normally exits by itself once its
// MirroringService pipe is closed. A compromised process could keep running
// instead, along with connections the browser can't close, such as its socket
// factory. This kills the process if it is still running a while after the
// session stops.
class MirroringServiceProcessWatcher final
    : public content::ServiceProcessHost::Observer {
 public:
  // How long the process may keep running after the session stops. If it
  // launches after the session stopped, this counts from the launch.
  static constexpr base::TimeDelta kServiceProcessKillDelay = base::Seconds(5);

  // Kills the service process with the given ID, if it is still running.
  using KillCallback = base::OnceCallback<void(content::ServiceProcessId)>;

  MirroringServiceProcessWatcher();
  // Lets tests see the kill without a real process.
  explicit MirroringServiceProcessWatcher(KillCallback kill_callback);
  MirroringServiceProcessWatcher(const MirroringServiceProcessWatcher&) =
      delete;
  MirroringServiceProcessWatcher& operator=(
      const MirroringServiceProcessWatcher&) = delete;
  ~MirroringServiceProcessWatcher() override;

  // Adds what `this` needs to `options` to track the launched process.
  content::ServiceProcessHost::Options& Watch(
      content::ServiceProcessHost::Options& options);

  // Called when the session stops. Kills the process if it is still running
  // `kServiceProcessKillDelay` after both the session stopped and the process
  // launched. Until then `watcher` is owned by a delayed task on the current
  // sequence, so it can outlive its owner, and it is freed with the task queue
  // at shutdown.
  static void OnSessionStopped(
      std::unique_ptr<MirroringServiceProcessWatcher> watcher);

  // content::ServiceProcessHost::Observer implementation.
  void OnServiceProcessLaunched(
      const content::ServiceProcessInfo& info) override;
  void OnServiceProcessTerminatedNormally(
      const content::ServiceProcessInfo& info) override;
  void OnServiceProcessCrashed(
      const content::ServiceProcessInfo& info) override;

 private:
  void OnExited();

  static void PostCheck(std::unique_ptr<MirroringServiceProcessWatcher> watcher,
                        base::TimeDelta delay);
  static void Check(std::unique_ptr<MirroringServiceProcessWatcher> watcher);

  KillCallback kill_callback_;

  // Set once the process has launched.
  std::optional<content::ServiceProcessId> service_process_id_;
  base::TimeTicks launch_time_;
  // Set once the process has exited, or its launch was abandoned.
  bool exited_ = false;

  base::WeakPtrFactory<MirroringServiceProcessWatcher> weak_factory_{this};
};

}  // namespace mirroring

#endif  // CHROME_BROWSER_MEDIA_MIRRORING_SERVICE_PROCESS_WATCHER_H_
