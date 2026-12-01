// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_REALTIME_REPORTING_CLIENT_BASE_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_REALTIME_REPORTING_CLIENT_BASE_H_

#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/enterprise/common/proto/upload_request_response.pb.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"

namespace signin {
class IdentityManager;
}

namespace network {
class SharedURLLoaderFactory;
}

namespace policy {
class DeviceManagementService;
}

namespace enterprise_connectors {

// The base class of an event router that observes Safe Browsing events and
// notifies listeners. The router also uploads events to the chrome reporting
// server side API.
class RealtimeReportingClientBase : public KeyedService,
                                    public policy::CloudPolicyClient::Observer {
 public:
  static const char kKeyProfileIdentifier[];
  static const char kKeyProfileUserName[];

  RealtimeReportingClientBase(
      policy::DeviceManagementService* device_management_service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);

  RealtimeReportingClientBase(const RealtimeReportingClientBase&) = delete;
  RealtimeReportingClientBase& operator=(const RealtimeReportingClientBase&) =
      delete;

  ~RealtimeReportingClientBase() override;

  virtual base::WeakPtr<RealtimeReportingClientBase> AsWeakPtr() = 0;

  // Determines if the real-time reporting feature is enabled.
  // Obtain settings to apply to a reporting event from ConnectorsService.
  // std::nullopt represents that reporting should not be done.
  // Declared virtual for tests.
  virtual std::optional<ReportingSettings> GetReportingSettings() = 0;

  // Report an event to the reporting server. This method will not mutate the
  // event, so it is the caller's responsibility to ensure that all relevant
  // fields have been set on the event.
  virtual void ReportEvent(::chrome::cros::reporting::proto::Event event,
                           const ReportingSettings& settings);


  // Report a SaaS usage event to the reporting server. The `per_profile`
  // parameter determines if the browser or profile client will be used. The
  // `dm_token` parameter is used to validate and initialize the client if it
  // is not already initialized. The `upload_callback` will be called with the
  // upload result.
  virtual void ReportSaasUsageEvent(
      ::chrome::cros::reporting::proto::Event event,
      bool per_profile,
      const std::string& dm_token,
      base::OnceCallback<void(policy::CloudPolicyClient::Result)>
          upload_callback);

  // Report a browser launch event to the reporting server. The `per_profile`
  // parameter determines if the browser or profile client will be used. The
  // `dm_token` parameter is used to validate and initialize the client if it
  // is not already initialized. The `upload_callback` will be called with the
  // upload result.
  virtual void ReportBrowserLaunchEvent(
      ::chrome::cros::reporting::proto::Event event,
      bool per_profile,
      const std::string& dm_token,
      base::OnceCallback<void(policy::CloudPolicyClient::Result)>
          upload_callback);

  // Reports a browser histogram event to the reporting server. The
  // `per_profile` parameter determines if the browser or profile client will be
  // used. The `dm_token` parameter is used to validate and initialize the
  // client if it is not already initialized. The `upload_callback` will be
  // called with the upload result.
  virtual void ReportBrowserHistogramEvent(
      ::chrome::cros::reporting::proto::Event event,
      bool per_profile,
      const std::string& dm_token,
      base::OnceCallback<void(policy::CloudPolicyClient::Result)>
          upload_callback);

  // Return the user name associated with the profile.
  virtual std::string GetProfileUserName() = 0;

  // Sub-methods called by ReportEventWithTimestamp() to provide profile related
  // information.
  virtual std::string GetProfileIdentifier() = 0;

  // Sub-methods called by ReportEventWithTimestamp() to provide content area
  // account email.
  virtual std::string GetContentAreaAccountEmail(const GURL& url) = 0;

  // Returns whether device info should be reported for browser or profile.
  virtual bool ShouldIncludeDeviceInfo(bool per_profile) = 0;

 protected:
  // Sub-method called by InitRealtimeReportingClient() to make appropriate
  // verifications and initialize the profile reporting client. Returns a policy
  // client description and a client, which can be nullptr if it can't be
  // initialized.
  virtual std::pair<std::string, policy::CloudPolicyClient*>
  InitProfileReportingClient(const std::string& dm_token) = 0;

  // Returns the browser client id required for initializing browser reporting
  // client.
  virtual std::string GetBrowserClientId() = 0;

  // Sub-method called by ReportEventWithTimestamp() to collect device signals
  // on Windows/Mac/Linux platforms. Regardless of collecting device signals or
  // not, this method is expected to call `UploadSecurityEvent()` in the
  // end.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  virtual void MaybeCollectDeviceSignalsAndReportEvent(
      ::chrome::cros::reporting::proto::Event event,
      policy::CloudPolicyClient* client,
      const ReportingSettings& settings) = 0;
#endif

  // Callback used in FinishUploadSecurityEvent() to log UMA metrics and add
  // events with response to chrome://safe-browsing#tab-reporting page.
  virtual void UploadCallback(
      EnterpriseReportingEventType event_type,
      base::TimeTicks upload_started_at,
      policy::CloudPolicyClient::Result upload_result) = 0;

  // Creates and returns an UploadEventsRequest proto with the Device, Browser
  // and Profile protos set.
  virtual ::chrome::cros::reporting::proto::UploadEventsRequest
  CreateUploadEventsRequest() = 0;

  // Initialize a real-time report client if needed.  This client is used only
  // if real-time reporting is enabled, the machine is properly reigistered
  // with CBCM and the appropriate policies are enabled.
  void InitRealtimeReportingClient(bool per_profile,
                                   const std::string& dm_token);

  void OnIpAddressesFetched(::chrome::cros::reporting::proto::Event event,
                            base::WeakPtr<policy::CloudPolicyClient> client,
                            const ReportingSettings& settings,
                            std::vector<std::string> ip_addresses);

  // Prepares information required by CloudPolicyClient::UploadSecurityEvent()
  // and calls it.
  void UploadSecurityEvent(::chrome::cros::reporting::proto::Event event,
                           policy::CloudPolicyClient* client,
                           const ReportingSettings& settings);

  void FinishUploadSecurityEvent(::chrome::cros::reporting::proto::Event event,
                                 policy::CloudPolicyClient* client,
                                 const ReportingSettings& settings);


  const std::string GetProfilePolicyClientDescription();

  // Helper method to report an event that is independent of the reporting
  // connector policy.
  void ReportStandaloneEvent(
      ::chrome::cros::reporting::proto::Event event,
      EnterpriseReportingEventType event_type,
      bool per_profile,
      const std::string& dm_token,
      base::OnceCallback<void(policy::CloudPolicyClient::Result)> callback);

  void OnStandaloneEventUploadCompleted(
      base::OnceCallback<void(policy::CloudPolicyClient::Result)> callback,
      EnterpriseReportingEventType event_type,
      base::TimeTicks upload_started_at,
      policy::CloudPolicyClient::Result upload_result);

  // Helper method to get the reporting client. If the client is not
  // initialized, it will attempt to initialize it. If initialization fails or
  // the DM token is rejected, it returns nullptr.
  policy::CloudPolicyClient* GetReportingClient(const std::string& dm_token,
                                                bool per_profile);

  // Replaces the cloud policy client owned by this class for the given scope,
  // unregistering the observer and clearing `browser_client_`/`profile_client_`
  // before destroying any previously owned client.
  void SetOwnedReportingClient(
      bool per_profile,
      std::unique_ptr<policy::CloudPolicyClient> client);

  policy::CloudPolicyClient* GetOwnedReportingClient(bool per_profile) const;

  raw_ptr<signin::IdentityManager, DanglingUntriaged> identity_manager_ =
      nullptr;

  // The cloud policy clients currently used to upload browser events and
  // profile events to the cloud. These clients are never used to fetch
  // policies. Each is either owned by
  // `browser_private_client_`/`profile_private_client_` below, or injected by
  // a test.
  //
  // There is at most one client per scope, which is only correct because each
  // scope maps to exactly one DM token:
  //
  //                    browser scope              profile scope
  //   ChromeOS         device DM token            user DM token
  //                    (connectors, affiliated)   (connectors unaffiliated,
  //                                                SaaS usage)
  //   Other platforms  CBCM DM token              user DM token
  //
  // Reporting features do not all use the same DM token, so this mapping is
  // what keeps them from fighting over a scope. If a feature ever uploads with
  // a DM token that does not match its scope, IsClientValid() will see a
  // mismatch and the scope's client will be torn down and rebuilt under the
  // feature that was already using it. Events in flight on the old client are
  // dropped. Put a new feature's (DM token, scope) pair in the table above
  // rather than reusing a scope that already carries a different token.
  raw_ptr<policy::CloudPolicyClient, DanglingUntriaged> browser_client_ =
      nullptr;
  raw_ptr<policy::CloudPolicyClient, DanglingUntriaged> profile_client_ =
      nullptr;

  // When a request is rejected for a given DM token, wait 24 hours before
  // trying again for this specific DM Token.
  base::flat_map<std::string, std::unique_ptr<base::OneShotTimer>>
      rejected_dm_token_timers_;

 private:
  // Sub-method called by InitRealtimeReportingClient to make appropriate
  // verifications and initialize the browser reporting client. Returns a policy
  // client description and a client, which can be nullptr if it can't be
  // initialized.
  std::pair<std::string, policy::CloudPolicyClient*> InitBrowserReportingClient(
      const std::string& dm_token);

  // Handle the availability of a cloud policy client.
  void OnCloudPolicyClientAvailable(const std::string& policy_client_desc,
                                    policy::CloudPolicyClient* client);

  // The private clients are used on platforms where we cannot just get a
  // client and we create our own (used through `browser_client_` and
  // `profile_client_`). Always modified via SetOwnedReportingClient() so that
  // the observer registration and raw pointers are cleared before destruction.
  std::unique_ptr<policy::CloudPolicyClient> browser_private_client_;
  std::unique_ptr<policy::CloudPolicyClient> profile_private_client_;

  raw_ptr<policy::DeviceManagementService> device_management_service_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
};

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_REALTIME_REPORTING_CLIENT_BASE_H_
