// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_ENTERPRISE_COMPANION_TOKEN_RENEWAL_MANAGER_H_
#define CHROME_ENTERPRISE_COMPANION_TOKEN_RENEWAL_MANAGER_H_

#include <memory>
#include <string>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/dm_client.h"
#include "chrome/enterprise_companion/proto/enterprise_companion_event.pb.h"
#include "components/policy/core/common/cloud/cloud_policy_client_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"

namespace device_management_storage {
class CachedPolicyInfo;
class DMStorage;
}  // namespace device_management_storage

namespace enterprise_management {
class RenewDmTokenResponse;
}  // namespace enterprise_management

namespace policy {
class CloudPolicyClient;
}  // namespace policy

namespace enterprise_companion {

class EnterpriseCompanionEventLogger;
class EnterpriseCompanionStatus;

// Manages DM token renewal when requested by the DM Server in policy fetch
// responses.
class TokenRenewalManager {
 public:
  using OnTokenRenewedCallback =
      base::RepeatingCallback<void(const std::string& new_dm_token)>;

  TokenRenewalManager(
      base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>
          cloud_policy_client_factory,
      scoped_refptr<device_management_storage::DMStorage> dm_storage,
      PolicyFetchResponseValidator policy_fetch_response_validator,
      OnTokenRenewedCallback on_token_renewed);
  ~TokenRenewalManager();

  // Initiates DM token renewal if the Chrome machine-level user cloud policy
  // in `client`'s last fetch responses requests it. `client` must be non-null
  // and is not retained.
  // `cached_policy_info` is used to configure and validate the subsequent
  // policy fetch with the renewed DM token.
  // If non-null, `event_logger` is used to record the outcome of the renewal
  // operation.
  void MaybeRenewDmToken(
      policy::CloudPolicyClient* client,
      const device_management_storage::CachedPolicyInfo& cached_policy_info,
      scoped_refptr<EnterpriseCompanionEventLogger> event_logger);

 private:
  class DedicatedPolicyFetcher;

  void OnRenewDmTokenResponse(
      base::Time start_time,
      base::flat_set<policy::PolicyTypeToFetch> types_to_fetch,
      device_management_storage::CachedPolicyInfo cached_policy_info,
      scoped_refptr<EnterpriseCompanionEventLogger> event_logger,
      policy::DeviceManagementStatus status,
      const enterprise_management::RenewDmTokenResponse& response);
  void OnDedicatedFetcherDone(
      base::Time start_time,
      scoped_refptr<EnterpriseCompanionEventLogger> event_logger,
      const std::string& new_dm_token,
      proto::BrowserDmTokenRenewalEvent::Outcome outcome,
      const EnterpriseCompanionStatus& status);

  bool is_renewing_ = false;
  base::RepeatingCallback<std::unique_ptr<policy::CloudPolicyClient>()>
      cloud_policy_client_factory_;
  scoped_refptr<device_management_storage::DMStorage> dm_storage_;
  PolicyFetchResponseValidator policy_fetch_response_validator_;
  OnTokenRenewedCallback on_token_renewed_;
  std::unique_ptr<DedicatedPolicyFetcher> dedicated_policy_fetcher_;
  base::WeakPtrFactory<TokenRenewalManager> weak_ptr_factory_{this};
};

}  // namespace enterprise_companion

#endif  // CHROME_ENTERPRISE_COMPANION_TOKEN_RENEWAL_MANAGER_H_
