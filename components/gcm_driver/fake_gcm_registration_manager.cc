// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/gcm_driver/fake_gcm_registration_manager.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"

namespace gcm {

// static
std::string FakeGCMRegistrationManager::GenerateInstanceIDToken(
    std::string_view authorized_entity,
    std::string_view scope) {
  if (authorized_entity.find("error") != std::string_view::npos) {
    return "";
  }
  return base::StrCat({authorized_entity, ",", scope});
}

FakeGCMRegistrationManager::FakeGCMRegistrationManager() = default;

FakeGCMRegistrationManager::~FakeGCMRegistrationManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void FakeGCMRegistrationManager::GetToken(
    scoped_refptr<InstanceIDTokenInfo> token_info,
    GetTokenCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(token_info);
  CHECK(instance_id_data_.contains(token_info->app_id));
  CHECK(callback);

  std::string token =
      GenerateInstanceIDToken(token_info->authorized_entity, token_info->scope);
  GCMClient::Result result =
      token.empty() ? GCMClient::SERVER_ERROR : GCMClient::SUCCESS;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), std::move(token), result));
}

void FakeGCMRegistrationManager::DeleteToken(
    scoped_refptr<InstanceIDTokenInfo> token_info,
    DeleteTokenCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(token_info);
  CHECK(instance_id_data_.contains(token_info->app_id));
  CHECK(callback);

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), GCMClient::SUCCESS));
}

bool FakeGCMRegistrationManager::ValidateRegistration(
    scoped_refptr<RegistrationInfo> registration_info,
    const std::string& registration_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return true;
}

std::vector<std::string> FakeGCMRegistrationManager::GetRegisteredAppIds()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {};
}

void FakeGCMRegistrationManager::AddInstanceIDData(
    const std::string& app_id,
    const std::string& instance_id,
    const std::string& extra_data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  instance_id_data_[app_id] = std::make_pair(instance_id, extra_data);
}

void FakeGCMRegistrationManager::RemoveInstanceIDData(
    const std::string& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  instance_id_data_.erase(app_id);
}

std::pair<std::string, std::string>
FakeGCMRegistrationManager::GetInstanceIDData(const std::string& app_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto iter = instance_id_data_.find(app_id);
  if (iter == instance_id_data_.end()) {
    return {};
  }
  return iter->second;
}

}  // namespace gcm
