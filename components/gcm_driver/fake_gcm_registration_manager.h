// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_GCM_DRIVER_FAKE_GCM_REGISTRATION_MANAGER_H_
#define COMPONENTS_GCM_DRIVER_FAKE_GCM_REGISTRATION_MANAGER_H_

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "components/gcm_driver/gcm_registration_manager.h"

namespace gcm {

class FakeGCMRegistrationManager : public GCMRegistrationManager {
 public:
  // Generates and returns a GCM registration ID based on `sender_ids` for
  // testing verification (or an empty string if `sender_ids` contains a single
  // entry with `"error"`).
  static std::string GenerateGCMRegistrationID(
      const std::vector<std::string>& sender_ids);

  // Generates and returns an Instance ID token based on `authorized_entity` and
  // `scope` for testing verification (or an empty string if `authorized_entity`
  // contains `"error"`).
  static std::string GenerateInstanceIDToken(std::string_view authorized_entity,
                                             std::string_view scope);

  FakeGCMRegistrationManager();

  FakeGCMRegistrationManager(const FakeGCMRegistrationManager&) = delete;
  FakeGCMRegistrationManager& operator=(const FakeGCMRegistrationManager&) =
      delete;

  ~FakeGCMRegistrationManager() override;

  // GCMRegistrationManager implementation:
  void Register(scoped_refptr<GCMRegistrationInfo> registration_info,
                RegisterCallback callback) override;
  void Unregister(scoped_refptr<GCMRegistrationInfo> registration_info,
                  UnregisterCallback callback) override;
  void GetToken(scoped_refptr<InstanceIDTokenInfo> token_info,
                GetTokenCallback callback) override;
  void DeleteToken(scoped_refptr<InstanceIDTokenInfo> token_info,
                   DeleteTokenCallback callback) override;
  bool ValidateRegistration(scoped_refptr<RegistrationInfo> registration_info,
                            const std::string& registration_id) override;
  std::vector<std::string> GetRegisteredAppIds() const override;
  void AddInstanceIDData(const std::string& app_id,
                         const std::string& instance_id,
                         const std::string& extra_data) override;
  void RemoveInstanceIDData(const std::string& app_id) override;
  std::pair<std::string, std::string> GetInstanceIDData(
      const std::string& app_id) const override;

 private:
  std::map<std::string, std::pair<std::string, std::string>> instance_id_data_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace gcm

#endif  // COMPONENTS_GCM_DRIVER_FAKE_GCM_REGISTRATION_MANAGER_H_
