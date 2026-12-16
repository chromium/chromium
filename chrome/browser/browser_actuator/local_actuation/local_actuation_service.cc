// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service.h"

#include <memory>
#include <utility>

#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/browser_actuator/local_actuation/ensure_profile_window_handler.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_peer_verifier.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/local_actuation/mach_request_server.h"
#include "chrome/browser/headless/headless_mode_util.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"
#include "components/browser_actuator/public/features.h"
#include "crypto/apple/keychain_util.h"

namespace browser_actuator {

namespace {

std::unique_ptr<MachRequestServer> CreateDefaultServer(
    const base::FilePath& user_data_dir,
    scoped_refptr<base::SequencedTaskRunner> request_task_runner,
    MachRequestServer::RequestCallback on_request) {
  return MachRequestServer::Create(
      GetLocalActuationInstallId(user_data_dir),
      std::make_unique<LocalActuationPeerVerifier>(),
      std::move(request_task_runner), std::move(on_request));
}

}  // namespace

class LocalActuationService::ServerHost {
 public:
  ServerHost(ServerFactory factory,
             base::FilePath user_data_dir,
             scoped_refptr<base::SequencedTaskRunner> request_task_runner,
             MachRequestServer::RequestCallback on_request)
      : server_(std::move(factory).Run(user_data_dir,
                                       std::move(request_task_runner),
                                       std::move(on_request))) {}

  ServerHost(const ServerHost&) = delete;
  ServerHost& operator=(const ServerHost&) = delete;
  ~ServerHost() = default;

  bool is_running() const { return !!server_; }

 private:
  // Null if the server could not be created.
  const std::unique_ptr<MachRequestServer> server_;
};

// static
std::unique_ptr<LocalActuationService> LocalActuationService::MaybeCreate() {
  if (!base::FeatureList::IsEnabled(kBrowserActuatorLocalActuationService) ||
      !chrome::IsUsingDefaultDataDirectory().value_or(false) ||
      headless::IsHeadlessMode()) {
    return nullptr;
  }
  // Peers accept only an official Google Chrome, so any other build would
  // register a name that no caller trusts. The access group entitlement
  // checks for that signing identity.
  if (!crypto::apple::ExecutableHasKeychainAccessGroupEntitlement(
          kLocalActuationKeychainAccessGroup)) {
    return nullptr;
  }
  return base::WrapUnique(new LocalActuationService());
}

LocalActuationService::LocalActuationService()
    : LocalActuationService(base::BindOnce(&CreateDefaultServer), {}) {}

// static
std::unique_ptr<LocalActuationService> LocalActuationService::CreateForTesting(
    ServerFactory factory,
    base::OnceCallback<void(bool)> on_started) {
  CHECK_IS_TEST();
  return base::WrapUnique(
      new LocalActuationService(std::move(factory), std::move(on_started)));
}

LocalActuationService::LocalActuationService(
    ServerFactory factory,
    base::OnceCallback<void(bool)> on_started) {
  base::FilePath user_data_dir;
  if (!base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir)) {
    DVLOG(1) << "No user data directory; local actuation service not started";
    if (on_started) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(on_started), false));
    }
    return;
  }

  // `BLOCK_SHUTDOWN` so that the server's destructor, which stops the receive
  // source, is not skipped at shutdown.
  scoped_refptr<base::SequencedTaskRunner> server_task_runner =
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
  MachRequestServer::RequestCallback on_request = base::BindRepeating(
      &LocalActuationService::HandleRequest, weak_ptr_factory_.GetWeakPtr());
  server_host_.emplace(std::move(server_task_runner), std::move(factory),
                       std::move(user_data_dir),
                       base::SequencedTaskRunner::GetCurrentDefault(),
                       std::move(on_request));
  if (on_started) {
    server_host_.AsyncCall(&ServerHost::is_running).Then(std::move(on_started));
  }
}

LocalActuationService::~LocalActuationService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void LocalActuationService::HandleRequest(
    LocalActuationRequest request,
    MachRequestServer::ReplyCallback reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (request.request_case()) {
    case LocalActuationRequest::kHello: {
      LocalActuationResponse response;
      response.mutable_hello();
      std::move(reply).Run(std::move(response));
      break;
    }
    case LocalActuationRequest::kEnsureProfileWindow:
      ensure_profile_window_handler_.Handle(request.ensure_profile_window(),
                                            std::move(reply));
      break;
    case LocalActuationRequest::kFocusActuatedTab: {
      // TODO(b/534995082): Handle `FocusActuatedTab`.
      LocalActuationResponse response;
      response.set_error(LocalActuationResponse::UNSUPPORTED_REQUEST);
      std::move(reply).Run(std::move(response));
      break;
    }
    case LocalActuationRequest::REQUEST_NOT_SET: {
      // `MachRequestServer` answers a request with no case set itself.
      LocalActuationResponse response;
      response.set_error(LocalActuationResponse::UNSUPPORTED_REQUEST);
      std::move(reply).Run(std::move(response));
      break;
    }
  }
}

}  // namespace browser_actuator
