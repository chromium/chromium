// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_POLICY_POLICY_FETCHER_H_
#define CHROME_UPDATER_POLICY_POLICY_FETCHER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/mojom/enterprise_companion.mojom-forward.h"
#include "chrome/updater/policy/manager.h"
#include "chrome/updater/policy/service.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace mojo {
class IsolatedConnection;
}  // namespace mojo

namespace policy {
enum class PolicyFetchReason;
}  // namespace policy

namespace updater {

class PersistedData;

class PolicyFetcher : public base::RefCountedThreadSafe<PolicyFetcher> {
 public:
  // Fetches policies asynchronously and invokes `callback` on the calling
  // sequence. Implementations keep themselves alive until `callback` runs.
  virtual void FetchPolicies(
      policy::PolicyFetchReason reason,
      base::OnceCallback<void(int, scoped_refptr<PolicyManagerInterface>)>
          callback) = 0;

 protected:
  friend class base::RefCountedThreadSafe<PolicyFetcher>;
  virtual ~PolicyFetcher() = default;
};

using EnterpriseCompanionConnectedCallback = base::OnceCallback<void(
    std::unique_ptr<mojo::IsolatedConnection>,
    mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion>)>;

using EnterpriseCompanionConnectCallback =
    base::OnceCallback<void(base::TimeDelta connection_timeout,
                            bool enable_usage_stats,
                            const std::string& cohort_id,
                            EnterpriseCompanionConnectedCallback)>;

// Creates an out-of-process policy fetcher that delegates fetch tasks to the
// enterprise companion app. `override_ceca_connection_timeout` bounds
// connecting/launching the companion app; the subsequent `FetchPolicies` RPC
// gets an independent timeout capped at
// `std::min(override_ceca_connection_timeout, kCecaRpcTimeout)`.
[[nodiscard]] scoped_refptr<PolicyFetcher> CreateOutOfProcessPolicyFetcher(
    scoped_refptr<PersistedData> persisted_data,
    std::optional<bool> override_is_managed_device,
    base::TimeDelta override_ceca_connection_timeout);

[[nodiscard]] scoped_refptr<PolicyFetcher>
CreateOutOfProcessPolicyFetcherForTesting(
    scoped_refptr<PersistedData> persisted_data,
    std::optional<bool> override_is_managed_device,
    base::TimeDelta override_ceca_connection_timeout,
    EnterpriseCompanionConnectCallback connect_callback);

}  // namespace updater

#endif  // CHROME_UPDATER_POLICY_POLICY_FETCHER_H_
