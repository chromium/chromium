// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/threading/sequence_bound.h"
#include "chrome/browser/browser_actuator/local_actuation/ensure_profile_window_handler.h"
#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"

namespace base {
class FilePath;
class SequencedTaskRunner;
}  // namespace base

namespace browser_actuator {

class LocalActuationRequest;

// Owns the browser process's local-actuation Mach service and routes verified
// requests to their handlers. Create and destroy it on the same sequence,
// which is also where the handlers run.
class LocalActuationService {
 public:
  using ServerFactory = base::OnceCallback<std::unique_ptr<MachRequestServer>(
      const base::FilePath& user_data_dir,
      scoped_refptr<base::SequencedTaskRunner> request_task_runner,
      MachRequestServer::RequestCallback on_request)>;

  // Returns a service that starts the Mach server asynchronously, or nullptr
  // unless `kBrowserActuatorLocalActuationService` is enabled, the browser is
  // using the default user data directory and is not running in headless
  // mode, and this executable carries the local-actuation Keychain access
  // group entitlement.
  static std::unique_ptr<LocalActuationService> MaybeCreate();

  // Creates a service unconditionally, using `factory` to build the
  // `MachRequestServer`. `factory` runs on a sequence that may block and
  // returns nullptr on failure. If `on_started` is non-null, runs it on the
  // calling sequence with whether creation succeeded; it may run after the
  // service is destroyed.
  static std::unique_ptr<LocalActuationService> CreateForTesting(
      ServerFactory factory,
      base::OnceCallback<void(bool)> on_started);

  LocalActuationService(const LocalActuationService&) = delete;
  LocalActuationService& operator=(const LocalActuationService&) = delete;
  ~LocalActuationService();

 private:
  class ServerHost;

  LocalActuationService();

  // `on_started` may be null.
  LocalActuationService(ServerFactory factory,
                        base::OnceCallback<void(bool)> on_started);

  void HandleRequest(LocalActuationRequest request,
                     MachRequestServer::ReplyCallback reply);

  SEQUENCE_CHECKER(sequence_checker_);

  // Creates and destroys the `MachRequestServer` on one sequence that may
  // block, as the server requires.
  base::SequenceBound<ServerHost> server_host_;

  EnsureProfileWindowHandler ensure_profile_window_handler_;

  base::WeakPtrFactory<LocalActuationService> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_LOCAL_ACTUATION_SERVICE_H_
