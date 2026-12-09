// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_provider_mac.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/cancelable_callback.h"
#import "base/check.h"
#import "base/containers/flat_set.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "base/threading/scoped_blocking_call.h"
#import "base/time/time.h"
#import "base/values.h"
#import "chrome/browser/browser_process.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_auth_controller_delegate.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_entra.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_metadata.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_ping.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_policy_handler.h"
#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_prefs_handler.h"
#import "chrome/browser/enterprise/platform_auth/platform_auth_features.h"
#import "chrome/browser/enterprise/platform_auth/platform_auth_provider_manager.h"
#import "chrome/common/pref_names.h"
#import "components/policy/core/common/policy_logger.h"
#import "components/prefs/pref_service.h"
#import "content/public/browser/browser_thread.h"
#import "net/base/apple/http_response_headers_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/http/http_request_headers.h"
#import "net/http/http_response_headers.h"
#import "net/http/http_util.h"
#import "net/url_request/url_request.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace enterprise_auth {

namespace {

using FailureReason = ExtensibleEnterpriseSSOProvider::FailureReason;
using MdmConfig = ExtensibleEnterpriseSSOPrefsHandler::Config;
using DelegateCallback = base::OnceCallback<void(
    std::unique_ptr<ExtensibleEnterpriseSSOProvider::DelegateResult>)>;

constexpr char kFailureReasonHistogram[] =
    "Enterprise.ExtensibleEnterpriseSSO.Failure.Reason";

// Empty function used to ensure `SSOServiceAuthControllerDelegate` does not
// get destroyed until the data is fetched.
void OnDataFetched(SSOServiceAuthControllerDelegate*) {
  VLOG_POLICY(2, EXTENSIBLE_SSO) << "[ExtensibleEnterpriseSSO] Deleting "
                                    "SSOServiceAuthControllerDelegate";
}

std::optional<std::string_view> GetIdpHistogramName(std::string_view idp_name) {
  if (idp_name == kMicrosoftIdentityProvider) {
    return "Entra";
  }
  if (idp_name == kPingIdentityProvider) {
    return "Ping";
  }
  return std::nullopt;
}

void RecordMetrics(
    std::unique_ptr<ExtensibleEnterpriseSSOProvider::Metrics> metrics) {
  if (metrics->failure_reason.has_value()) {
    base::UmaHistogramEnumeration(kFailureReasonHistogram,
                                  *metrics->failure_reason);
  }
  if (metrics->failure_reason == FailureReason::kCapabilityCheckTimedOut) {
    // Timeouts skip the OS interaction metrics below, because the OS didn't
    // say whether the URL is supported.
    return;
  }

  const base::TimeDelta duration = metrics->end_time - metrics->start_time;

  // Requests filtered out by the MDM config never reach the OS, so they get a
  // separate bucket to keep the other durations about the OS interaction.
  if (metrics->failure_reason == FailureReason::kUrlNotInMdmConfig) {
    base::UmaHistogramTimes(
        "Enterprise.ExtensibleEnterpriseSSO.NotInMdmConfig.Duration", duration);
    return;
  }

  if (metrics->url_is_supported) {
    base::UmaHistogramBoolean(
        "Enterprise.ExtensibleEnterpriseSSO.Supported.Result",
        metrics->success);
    base::UmaHistogramTimes(
        metrics->success
            ? "Enterprise.ExtensibleEnterpriseSSO.Supported.Success.Duration"
            : "Enterprise.ExtensibleEnterpriseSSO.Supported.Failure.Duration",
        duration);

    if (std::optional<std::string_view> idp_histogram_name =
            GetIdpHistogramName(metrics->idp_name)) {
      base::UmaHistogramBoolean(
          base::StrCat({"Enterprise.ExtensibleEnterpriseSSO.",
                        *idp_histogram_name, ".Result"}),
          metrics->success);
      base::UmaHistogramTimes(
          base::StrCat(
              {"Enterprise.ExtensibleEnterpriseSSO.", *idp_histogram_name,
               metrics->success ? ".Success.Duration" : ".Failure.Duration"}),
          duration);
    }
  } else {
    base::UmaHistogramTimes(
        "Enterprise.ExtensibleEnterpriseSSO.NotSupported.Duration", duration);
  }
}

// Function that takes all the possible idp handlers' results and records
// metrics about duration, success and returns the headers of the handler that
// was able to authenticate the request.
void OnAuthorizationDone(
    PlatformAuthProviderManager::GetDataCallback callback,
    std::unique_ptr<ExtensibleEnterpriseSSOProvider::Metrics> metrics,
    std::unique_ptr<ExtensibleEnterpriseSSOProvider::DelegateResult> result) {
  net::HttpRequestHeaders headers;
  metrics->success = result && result->success;
  if (result) {
    metrics->idp_name = result->name;
    if (result->success && !result->headers.IsEmpty()) {
      headers = result->headers;
    }
  }
  metrics->end_time = base::Time::Now();
  RecordMetrics(std::move(metrics));
  std::move(callback).Run(std::move(headers));
}

bool DoesCurrentMdmConfigMatchUrl(const GURL& url) {
  const MdmConfig* current_mdm_config =
      ExtensibleEnterpriseSSOPrefsHandler::GetCurrentConfig();
  return current_mdm_config && current_mdm_config->MatchesUrl(url);
}

void FetchHeadersWithDelegate(SSOServiceAuthControllerDelegate* delegate,
                              DelegateCallback on_authorization_done) {
  // Pass `delegate` as a callback parameter so that it lives beyond the
  // scope of this function and until the callback is called.
  auto final_callback = base::BindPostTaskToCurrentDefault(
      std::move(on_authorization_done)
          .Then(base::BindOnce(&OnDataFetched, delegate)));
  [delegate getAuthHeadersWithCallback:std::move(final_callback)];
}

void FetchHeadersForEntra(ASAuthorizationSingleSignOnProvider* provider,
                          DelegateCallback on_authorization_done) {
  SSOServiceAuthControllerDelegate* delegate =
      [[SSOServiceEntraAuthControllerDelegate alloc]
          initWithAuthorizationSingleSignOnProvider:provider];
  FetchHeadersWithDelegate(delegate, std::move(on_authorization_done));
}

void FetchHeadersForPing(ASAuthorizationSingleSignOnProvider* provider,
                         DelegateCallback on_authorization_done) {
  SSOServiceAuthControllerDelegate* delegate =
      [[SSOServicePingAuthControllerDelegate alloc]
          initWithAuthorizationSingleSignOnProvider:provider];
  FetchHeadersWithDelegate(delegate, std::move(on_authorization_done));
}

void FetchHeadersForConfiguredIdP(const base::ListValue& supported_idps,
                                  ASAuthorizationSingleSignOnProvider* provider,
                                  DelegateCallback on_authorization_done) {
  const MdmConfig* current_mdm_config =
      ExtensibleEnterpriseSSOPrefsHandler::GetCurrentConfig();
  const SsoExtensionMetadata* metadata =
      current_mdm_config
          ? FindSsoExtensionMetadata(current_mdm_config->team_id,
                                     current_mdm_config->extension_id)
          : nullptr;
  if (!metadata || !supported_idps.contains(metadata->idp_name)) {
    std::move(on_authorization_done).Run(nullptr);
    return;
  }

  if (metadata->idp_name == kMicrosoftIdentityProvider) {
    FetchHeadersForEntra(provider, std::move(on_authorization_done));
    return;
  }

  if (metadata->idp_name == kPingIdentityProvider) {
    FetchHeadersForPing(provider, std::move(on_authorization_done));
    return;
  }

  LOG_POLICY(WARNING, EXTENSIBLE_SSO)
      << "[ExtensibleEnterpriseSSO] Configured IdP '" << metadata->idp_name
      << "' is not handled by ExtensibleEnterpriseSSOProvider.";
  std::move(on_authorization_done).Run(nullptr);
}

}  // namespace

// The provider is created by the capability check, possibly on a worker, and
// then only used on the UI thread. It is handed off rather than shared, so it
// is never used on two threads at once; Apple documents no thread affinity for
// it. The worker may still release its reference after the hand-off.
struct ExtensibleEnterpriseSSOProvider::AuthProvider {
  ASAuthorizationSingleSignOnProvider* provider;
};

ExtensibleEnterpriseSSOProvider::Metrics::Metrics()
    : start_time(base::Time::Now()) {}

ExtensibleEnterpriseSSOProvider::Metrics::~Metrics() = default;

ExtensibleEnterpriseSSOProvider::DelegateResult::DelegateResult(
    const std::string& name,
    bool success,
    net::HttpRequestHeaders headers)
    : name(name), success(success), headers(std::move(headers)) {}
ExtensibleEnterpriseSSOProvider::DelegateResult::~DelegateResult() = default;

ExtensibleEnterpriseSSOProvider::ExtensibleEnterpriseSSOProvider()
    : capability_check_task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
           base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN})) {}

ExtensibleEnterpriseSSOProvider::~ExtensibleEnterpriseSSOProvider() = default;

// static
std::unique_ptr<ExtensibleEnterpriseSSOProvider::AuthProvider>
ExtensibleEnterpriseSSOProvider::GetAuthProviderSupportingUrl(const GURL& url) {
  NSURL* native_url = net::NSURLWithGURL(url);
  if (!native_url) {
    return nullptr;
  }
  ASAuthorizationSingleSignOnProvider* provider =
      [ASAuthorizationSingleSignOnProvider
          authorizationProviderWithIdentityProviderURL:native_url];
  if (!provider.canPerformAuthorization) {
    return nullptr;
  }
  auto auth_provider = std::make_unique<AuthProvider>();
  auth_provider->provider = provider;
  return auth_provider;
}

bool ExtensibleEnterpriseSSOProvider::SupportsOriginFiltering() {
  return base::FeatureList::IsEnabled(kPingSso) &&
         base::FeatureList::IsEnabled(kExtensibleEnterpriseSsoOriginsFiltering);
}

void ExtensibleEnterpriseSSOProvider::FetchOrigins(
    FetchOriginsCallback on_fetch_complete) {
  CHECK(SupportsOriginFiltering());

  std::vector<url::Origin> origins;
  const MdmConfig* current_mdm_config =
      ExtensibleEnterpriseSSOPrefsHandler::GetCurrentConfig();
  if (current_mdm_config && current_mdm_config->urls.has_value()) {
    const std::vector<GURL>& urls = *current_mdm_config->urls;
    origins.reserve(urls.size());
    for (const GURL& url : urls) {
      CHECK(url.is_valid());
      origins.push_back(url::Origin::Create(url));
    }
  }

  // De-duplicate origins by constructing a `flat_set`.
  auto origins_ptr = std::make_unique<std::vector<url::Origin>>(
      base::flat_set<url::Origin>(std::move(origins)).extract());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(on_fetch_complete), std::move(origins_ptr)));
}

void ExtensibleEnterpriseSSOProvider::GetData(
    const GURL& url,
    PlatformAuthProviderManager::GetDataCallback callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  auto metrics = std::make_unique<Metrics>();

  // The authentication headers only apply to HTTP(S) requests.
  if (!url.SchemeIsHTTPOrHTTPS()) {
    OnAuthorizationDone(std::move(callback), std::move(metrics), nullptr);
    return;
  }

  // With origin filtering, the manager only forwards requests whose origin is
  // in the MDM config's `URLs`; this additionally enforces the path prefixes of
  // those entries. The config may have changed since the manager last fetched
  // origins, so a missing config or `URLs` entry is treated as a mismatch.
  if (SupportsOriginFiltering() && !DoesCurrentMdmConfigMatchUrl(url)) {
    VLOG_POLICY(1, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Skipping request because its URL does "
           "not match any URL in the MDM config. Origin: "
        << url::Origin::Create(url).Serialize();
    metrics->failure_reason = FailureReason::kUrlNotInMdmConfig;
    OnAuthorizationDone(std::move(callback), std::move(metrics), nullptr);
    return;
  }

  if (!base::FeatureList::IsEnabled(
          kExtensibleEnterpriseSSOAsyncCapabilityCheck)) {
    OnCanPerformAuthorization(std::move(callback), std::move(metrics),
                              /*timed_out=*/false,
                              GetAuthProviderSupportingUrl(url));
    return;
  }

  // Continues with whichever comes first, the check's reply or the timeout,
  // and ignores the other: `CancelableOnceCallback` invalidates its other
  // forwarder on first run (unlike `SplitOnceCallback`, which crashes if both
  // callbacks run). The blocking OS call can't be cancelled, so a stalled check
  // fails open instead of deferring the navigation.
  using CheckDoneCallback =
      base::CancelableOnceCallback<void(bool, std::unique_ptr<AuthProvider>)>;
  auto check_done = std::make_unique<CheckDoneCallback>(base::BindOnce(
      &ExtensibleEnterpriseSSOProvider::OnCanPerformAuthorization,
      weak_factory_.GetWeakPtr(), std::move(callback), std::move(metrics)));
  base::OnceClosure on_timeout =
      base::BindOnce(check_done->callback(), /*timed_out=*/true, nullptr);
  base::OnceCallback<void(std::unique_ptr<AuthProvider>)> on_reply =
      base::BindOnce(check_done->callback(), /*timed_out=*/false);

  // Owns `check_done` on the UI sequence so both forwarders' weak pointers stay
  // valid until the timeout task runs.
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](std::unique_ptr<CheckDoneCallback>,
             base::OnceClosure timeout_closure) {
            std::move(timeout_closure).Run();
          },
          std::move(check_done), std::move(on_timeout)),
      kExtensibleEnterpriseSSOAsyncCapabilityCheckTimeout.Get());

  capability_check_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(
          [](const GURL& url) {
            base::ScopedBlockingCall scoped_blocking_call(
                FROM_HERE, base::BlockingType::MAY_BLOCK);
            return GetAuthProviderSupportingUrl(url);
          },
          url),
      std::move(on_reply));
}

void ExtensibleEnterpriseSSOProvider::OnCanPerformAuthorization(
    PlatformAuthProviderManager::GetDataCallback callback,
    std::unique_ptr<Metrics> metrics,
    bool timed_out,
    std::unique_ptr<AuthProvider> auth_provider) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (timed_out) {
    VLOG_POLICY(2, EXTENSIBLE_SSO)
        << "[ExtensibleEnterpriseSSO] Capability check timed out; continuing "
           "without SSO headers";
    metrics->failure_reason = FailureReason::kCapabilityCheckTimedOut;
    OnAuthorizationDone(std::move(callback), std::move(metrics), nullptr);
    return;
  }

  metrics->url_is_supported = !!auth_provider;

  if (!auth_provider) {
    metrics->failure_reason = FailureReason::kOsCannotPerformAuthorization;
    OnAuthorizationDone(std::move(callback), std::move(metrics), nullptr);
    return;
  }

  const base::ListValue& supported_idps =
      g_browser_process->local_state()->GetList(
          prefs::kExtensibleEnterpriseSSOEnabledIdps);

  auto on_authorization_done = base::BindOnce(
      &OnAuthorizationDone, std::move(callback), std::move(metrics));

  if (base::FeatureList::IsEnabled(kPingSso)) {
    FetchHeadersForConfiguredIdP(supported_idps, auth_provider->provider,
                                 std::move(on_authorization_done));
    return;
  }

  if (supported_idps.contains(kMicrosoftIdentityProvider)) {
    FetchHeadersForEntra(auth_provider->provider,
                         std::move(on_authorization_done));
    return;
  }

  // Reached when `kMicrosoftIdentityProvider` is excluded from
  // `kExtensibleEnterpriseSSOEnabledIdps` by `ExtensibleEnterpriseSSOBlocklist`
  // (e.g. while another IdP keeps the manager enabled). Skipping a
  // policy-disabled IdP is not recorded in `Failure.Reason`.
  std::move(on_authorization_done).Run(nullptr);
}

}  // namespace enterprise_auth
