// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_SETUP_DAEMON_CONTROLLER_DELEGATE_MAC_H_
#define REMOTING_HOST_SETUP_DAEMON_CONTROLLER_DELEGATE_MAC_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "remoting/base/auto_thread.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/host/setup/daemon_controller.h"

namespace remoting {

namespace mac {
class PermissionWizard;
}

class DaemonControllerDelegateMac : public DaemonController::Delegate {
 public:
  DaemonControllerDelegateMac();

  DaemonControllerDelegateMac(const DaemonControllerDelegateMac&) = delete;
  DaemonControllerDelegateMac& operator=(const DaemonControllerDelegateMac&) =
      delete;

  ~DaemonControllerDelegateMac() override;

  // DaemonController::Delegate interface.
  DaemonController::State GetState() override;
  std::optional<base::DictValue> GetConfig() override;
  void CheckPermission(bool it2me, DaemonController::BoolCallback) override;
  void SetConfigAndStart(base::DictValue config,
                         bool consent,
                         DaemonController::CompletionCallback done) override;
  void UpdateConfig(base::DictValue config,
                    DaemonController::CompletionCallback done) override;
  void Stop(DaemonController::CompletionCallback done) override;
  DaemonController::UsageStatsConsent GetUsageStatsConsent() override;
  bool is_privileged() const override;

  // Returns the usage stats consent for unit tests without initializing macOS
  // resource bundles or the helper IO thread.
  static DaemonController::UsageStatsConsent GetUsageStatsConsentForTesting();

 private:
  std::unique_ptr<mac::PermissionWizard> permission_wizard_;

  // Task runner used to run blocking calls that would otherwise block the UI
  // thread.
  scoped_refptr<AutoThreadTaskRunner> io_task_runner_;
  AutoThread io_thread_;
};

}  // namespace remoting

#endif  // REMOTING_HOST_SETUP_DAEMON_CONTROLLER_DELEGATE_MAC_H_
