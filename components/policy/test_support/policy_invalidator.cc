// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/policy_invalidator.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_path_watcher.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "components/gcm_driver/fake_gcm_server.h"
#include "components/invalidation/invalidation_constants.h"

namespace fakedms {

PolicyInvalidator::PolicyInvalidator(
    base::FilePath policy_blob_path,
    policy::RemoteCommandsState& remote_commands_state,
    ReloadPoliciesCallback reload_policies_callback,
    scoped_refptr<base::SequencedTaskRunner> debounce_task_runner)
    : policy_blob_path_(std::move(policy_blob_path)),
      reload_policies_callback_(std::move(reload_policies_callback)) {
  CHECK(reload_policies_callback_);
  CHECK(debounce_task_runner);
  policy_file_debounce_timer_.SetTaskRunner(std::move(debounce_task_runner));
  remote_commands_state_observation_.Observe(&remote_commands_state);
}

PolicyInvalidator::~PolicyInvalidator() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void PolicyInvalidator::Start(std::optional<int> fcm_port,
                              net::test_server::EmbeddedTestServer& http_server,
                              const base::FilePath& gcm_storage_dir) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!fcm_port) {
    LOG(INFO) << "Fake FCM server is disabled.";
  } else if (!base::IsValueInRangeForNumericType<uint16_t>(*fcm_port)) {
    LOG(WARNING) << "Invalid FCM port " << *fcm_port
                 << "; continuing without FCM.";
  } else {
    auto server = std::make_unique<gcm::FakeGCMServer>();
    if (server->InitializeAndListen(static_cast<uint16_t>(*fcm_port))) {
      server->RegisterRequestHandler(http_server);
      server->Start(gcm_storage_dir);
      gcm_server_ = std::move(server);
      LOG(INFO) << "Fake FCM server started running on port: " << GetFcmPort();
    } else {
      LOG(WARNING) << "Failed to start FakeGCMServer on port " << *fcm_port
                   << "; continuing without FCM.";
    }
  }

  if (policy_blob_path_.empty()) {
    return;
  }
  base::ReadFileToString(policy_blob_path_, &last_invalidated_policies_);
  policy_file_watcher_ = std::make_unique<base::FilePathWatcher>();
  if (!policy_file_watcher_->Watch(
          policy_blob_path_, base::FilePathWatcher::Type::kNonRecursive,
          base::BindRepeating(&PolicyInvalidator::OnPolicyBlobFileChanged,
                              weak_ptr_factory_.GetWeakPtr()))) {
    LOG(ERROR) << "Failed to watch policy blob path: " << policy_blob_path_;
  }
}

void PolicyInvalidator::NotifyPoliciesUpdated(const std::string& json_content) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_invalidated_policies_ = json_content;
  BroadcastPolicyInvalidation();
}

bool PolicyInvalidator::BroadcastPolicyInvalidation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const int64_t project = invalidation::kNonCriticalInvalidationsProjectNumber;
  const bool browser_sent =
      SendInvalidation(project, kBrowserPolicyInvalidationType);
  const bool user_sent = SendInvalidation(project, kUserPolicyInvalidationType);
  return browser_sent || user_sent;
}

int PolicyInvalidator::GetFcmPort() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return gcm_server_ ? gcm_server_->GetMCSEndpointURL().IntPort() : 0;
}

void PolicyInvalidator::OnRemoteCommandAdded(
    int64_t command_id,
    const enterprise_management::RemoteCommand& command,
    policy::RemoteCommandScope scope) {
  SendInvalidation(invalidation::kCriticalInvalidationsProjectNumber,
                   scope == policy::RemoteCommandScope::kProfile
                       ? kProfileRemoteCommandInvalidationType
                       : kBrowserRemoteCommandInvalidationType,
                   command_id);
}

bool PolicyInvalidator::SendInvalidation(int64_t project_number,
                                         std::string_view type,
                                         std::optional<int64_t> command_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!gcm_server_) {
    return false;
  }
  const std::string sender_id = base::NumberToString(project_number);
  const std::vector<std::string> tokens =
      gcm_server_->GetRegistrationTokens(sender_id);
  if (tokens.empty()) {
    return false;
  }
  gcm::FakeGCMServer::AppData app_data = {
      {"type", std::string(type)},
      {"issue_timestamp_ms",
       base::NumberToString(base::Time::Now().InMillisecondsSinceUnixEpoch())},
      {"payload", ""},
  };
  if (command_id.has_value()) {
    app_data["command_id"] = base::NumberToString(*command_id);
  }
  bool sent = false;
  for (const std::string& token : tokens) {
    sent |= gcm_server_->SendMessage(token, /*raw_data=*/"", app_data);
  }
  return sent && gcm_server_->HasLoggedInClients();
}

void PolicyInvalidator::OnPolicyBlobFileChanged(const base::FilePath& path,
                                                bool error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error) {
    LOG(ERROR) << "Policy blob file watcher error: " << path;
    return;
  }
  policy_file_debounce_timer_.Start(
      FROM_HERE, kPolicyFileDebounceDelay, this,
      &PolicyInvalidator::HandleDebouncedPolicyFileChange);
}

void PolicyInvalidator::HandleDebouncedPolicyFileChange() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::string contents;
  if (!base::ReadFileToString(policy_blob_path_, &contents)) {
    return;
  }
  if (contents == last_invalidated_policies_ ||
      !reload_policies_callback_.Run()) {
    return;
  }
  last_invalidated_policies_ = std::move(contents);
  BroadcastPolicyInvalidation();
}

}  // namespace fakedms
