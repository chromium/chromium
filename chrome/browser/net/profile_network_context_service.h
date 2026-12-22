// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NET_PROFILE_NETWORK_CONTEXT_SERVICE_H_
#define CHROME_BROWSER_NET_PROFILE_NETWORK_CONTEXT_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/enterprise/encryption/cache_encryption_provider_impl.h"
#include "chrome/browser/net/proxy_config_monitor.h"
#include "chrome/browser/ssl/ssl_config_overlay.h"
#include "chrome/common/buildflags.h"
#include "components/content_settings/core/browser/content_settings_observer.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_member.h"
#include "net/net_buildflags.h"
#include "net/ssl/client_cert_matcher.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom-forward.h"
#include "services/network/public/mojom/cert_verifier_service_updater.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom-forward.h"
#include "services/network/public/mojom/network_context.mojom-forward.h"

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
#include "components/server_certificate_database/server_certificate_database.h"  // nogncheck
#endif

class PrefRegistrySimple;
class Profile;

namespace content {
class StoragePartition;
}

namespace net {
class ClientCertStore;

// Enum that specifies which profiles are allowed to do
// ambient authentication.
enum class AmbientAuthAllowedProfileTypes {
  kRegularOnly = 0,
  kIncognitoAndRegular = 1,
  kGuestAndRegular = 2,
  kAll = 3,
};

}  // namespace net

namespace user_prefs {
class PrefRegistrySyncable;
}

// KeyedService that initializes and provides access to the NetworkContexts for
// a Profile. This will eventually replace ProfileIOData.
class ProfileNetworkContextService
    : public KeyedService,
      public content_settings::Observer,
      public content_settings::CookieSettings::Observer {
 public:
  explicit ProfileNetworkContextService(Profile* profile);

  ProfileNetworkContextService(const ProfileNetworkContextService&) = delete;
  ProfileNetworkContextService& operator=(const ProfileNetworkContextService&) =
      delete;

  ~ProfileNetworkContextService() override;

  // Configures the NetworkContextParams and the CertVerifierCreationParams for
  // the BrowserContext, using the specified parameters. An empty
  // |relative_partition_path| corresponds to the main network context.
  void ConfigureNetworkContextParams(
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params);

  // Update all of the profile_'s CertVerifierServices with certificates from
  // enterprise policies, and any user-added certificates if present.
  void UpdateAdditionalCertificates();

  struct CertificatePoliciesForView {
    CertificatePoliciesForView();
    ~CertificatePoliciesForView();
    CertificatePoliciesForView(CertificatePoliciesForView&&);
    CertificatePoliciesForView& operator=(CertificatePoliciesForView&& other);

    cert_verifier::mojom::AdditionalCertificatesPtr certificate_policies;

#if !BUILDFLAG(IS_CHROMEOS)
    bool is_include_system_trust_store_managed;
#endif

    std::vector<std::vector<uint8_t>> full_distrusted_certs;
  };

  // Get enterprise certificate policies for viewing by end users.
  CertificatePoliciesForView GetCertificatePolicyForView();

  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);
  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  // Packages up configuration info in |profile| and |cookie_settings| into a
  // mojo-friendly form.
  static network::mojom::CookieManagerParamsPtr CreateCookieManagerParams(
      Profile* profile,
      const content_settings::CookieSettings& cookie_settings);

  // Extracts sorted, deduplicated Trust Anchor IDs from any MTC CA
  // certificates in the trust-anchor lists of |additional_certs|.
  static std::vector<std::vector<uint8_t>> ExtractMtcCaTrustAnchorIDs(
      const cert_verifier::mojom::AdditionalCertificates& additional_certs);

  // Merges |additional_trust_anchor_ids| into |config->trust_anchor_ids| and,
  // if present, |config->time_bound_trust_anchor_ids->trust_anchor_ids|.
  // The merged outputs are sorted and deduplicated.
  static void MergeTrustAnchorIDs(
      base::span<const std::vector<uint8_t>> additional_trust_anchor_ids,
      network::mojom::SSLConfig* config);

  // Flushes a cached client certificate preference for |host| if |certificate|
  // doesn't match the cached certificate.
  void FlushCachedClientCertIfNeeded(
      const net::HostPortPair& host,
      const scoped_refptr<net::X509Certificate>& certificate);

  // Returns true if an explicit proxy is configured for this profile, false if
  // direct (or only WPAD auto-detect), or std::nullopt if the proxy
  // configuration is pending/unknown.
  std::optional<bool> IsProxyConfigured() const;

  // Flushes all pending proxy configuration changes.
  void FlushProxyConfigMonitorForTesting();

  static void SetDiscardDomainReliabilityUploadsForTesting(bool value);

  void set_client_cert_store_factory_for_testing(
      base::RepeatingCallback<std::unique_ptr<net::ClientCertStore>()>
          factory) {
    client_cert_store_factory_for_testing_ = std::move(factory);
  }

  // Get platform ClientCertStore. May return nullptr.
  std::unique_ptr<net::ClientCertStore> CreateClientCertStore();

#if BUILDFLAG(IS_CHROMEOS)
  // Returns a factory callback that may be run to get the issuer sources for
  // client cert pathbuilding. The factory callback may run its result callback
  // either synchronously or asynchronously.
  net::ClientCertIssuerSourceGetter GetClientCertIssuerSourceFactory();
#endif

 private:
  friend class AmbientAuthenticationTestHelper;

  // Checks |quic_allowed_|, and disables QUIC if needed.
  void DisableQuicIfNotAllowed();

  // Forwards changes to |pref_accept_language_| to the NetworkContext, after
  // formatting them as appropriate.
  void UpdateAcceptLanguage();

  // Computes appropriate value of Accept-Language header based on
  // |pref_accept_language_|
  std::string ComputeAcceptLanguage() const;

  void UpdateReferrersEnabled();

  // Gets the current CTPolicy from preferences.
  network::mojom::CTPolicyPtr GetCTPolicy();

  // Update the CTPolicy for the all of profiles_'s NetworkContexts.
  void UpdateCTPolicy();

  void ScheduleUpdateCTPolicy();

  void ScheduleUpdateCertificatePolicy();

  // Get the current certificate policies from preferences.
  cert_verifier::mojom::AdditionalCertificatesPtr GetCertificatePolicy(
      const base::FilePath& storage_partition_path);

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  // Like UpdateAdditionalCertificates, but also includes the passed in user
  // added certificates.
  void UpdateAdditionalCertificatesWithUserAddedCerts(
      std::vector<net::ServerCertificateDatabase::CertInformation> cert_infos);
#endif
  void UpdateAdditionalCertificatesForStoragePartition(
      cert_verifier::mojom::AdditionalCertificatesPtr additional_certs,
      content::StoragePartition* storage_partition);
  void UpdateLocalMtcTrustAnchorIDs(
      const base::FilePath& partition_path,
      const cert_verifier::mojom::AdditionalCertificates& additional_certs);
#if BUILDFLAG(IS_CHROMEOS)
  void CreateClientCertIssuerSources(
      net::ClientCertIssuerSourceGetterCallback callback);
  void CreateClientCertIssuerSourcesWithDBCerts(
      net::ClientCertIssuerSourceGetterCallback callback,
      std::vector<net::ServerCertificateDatabase::CertInformation>
          db_cert_infos);
#endif

  bool ShouldSplitAuthCacheByNetworkIsolationKey() const;
  void UpdateSplitAuthCacheByNetworkIsolationKey();

  void UpdateCorsNonWildcardRequestHeadersSupport();

  // Applies profile-scoped SSL compliance settings and per-partition local MTC
  // Trust Anchor IDs on top of the SSLConfigServiceManager's
  // NetworkService-global settings.
  void ConfigureSSLConfig(const base::FilePath& partition_path,
                          network::mojom::SSLConfig* config) const;
  void UpdateSSLComplianceConfig();

  // Triggers updates for overlays for StoragePartitions matching
  // |partition_path|, or if null, updates all overlays.
  void UpdateSSLConfigOverlays(const base::FilePath* partition_path);

  // Creates parameters for the NetworkContext. Use |in_memory| instead of
  // |profile_->IsOffTheRecord()| because sometimes normal profiles want off the
  // record partitions (e.g. for webview tag).
  void ConfigureNetworkContextParamsInternal(
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params);

  // Returns the path for a given storage partition.
  base::FilePath GetPartitionPath(
      const base::FilePath& relative_partition_path);

  // content_settings::Observer:
  void OnContentSettingChanged(const ContentSettingsPattern& primary_pattern,
                               const ContentSettingsPattern& secondary_pattern,
                               ContentSettingsType content_type) override;

  // content_settings::CookieSettings::Observer:
  void OnThirdPartyCookieBlockingChanged(
      bool block_third_party_cookies) override;

#if BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)
  void SaveEncryptedCachePrimaryKey(
      const std::vector<uint8_t>& encrypted_primary_key);

  // Returns the encrypted cache primary key stored in the profile prefs.
  // Returns an empty vector if the key is not set or cannot be decoded.
  std::vector<uint8_t> GetEncryptedCachePrimaryKey();
#endif  // BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)

  // KeyedService:
  void Shutdown() override;

  bool is_shutting_down_ = false;

  raw_ptr<Profile> profile_;

  std::unique_ptr<ProxyConfigMonitor> proxy_config_monitor_;

  BooleanPrefMember quic_allowed_;
  StringPrefMember pref_accept_language_;
  BooleanPrefMember enable_referrers_;
  PrefChangeRegistrar pref_change_registrar_;
  StringPrefMember profile_key_exchange_compliance_;
  StringPrefMember profile_tls13_cipher_compliance_;

  // Holds helper objects used to override certain SSLConfig settings for the
  // NetworkContexts associated with this object's Profile. Each entry pairs a
  // storage partition path with the SSLConfigOverlay for a single
  // NetworkContext. Note that this may contain multiple entries with the same
  // path, as in-memory and persistent StoragePartitions currently return the
  // same path. (See TODO in StoragePartitionImplMap::GetStoragePartitionPath.)
  std::vector<std::pair<base::FilePath, std::unique_ptr<SSLConfigOverlay>>>
      ssl_config_overlays_;

  // Per-partition sorted, deduplicated Trust Anchor IDs extracted from locally
  // trusted MTC CA certificates.
  base::flat_map<base::FilePath, std::vector<std::vector<uint8_t>>>
      local_mtc_trust_anchor_ids_;

  scoped_refptr<content_settings::CookieSettings> cookie_settings_;
  base::ScopedObservation<content_settings::CookieSettings,
                          content_settings::CookieSettings::Observer>
      cookie_settings_observation_{this};

  // Used to post schedule CT and Certificate policy updates
  base::OneShotTimer ct_policy_update_timer_;
  base::OneShotTimer cert_policy_update_timer_;

#if BUILDFLAG(CHROME_ROOT_STORE_CERT_MANAGEMENT_UI)
  base::CallbackListSubscription server_cert_database_observer_;
#endif

  base::RepeatingCallback<std::unique_ptr<net::ClientCertStore>()>
      client_cert_store_factory_for_testing_;

#if BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)
  std::unique_ptr<enterprise_encryption::CacheEncryptionProviderImpl>
      cache_encryption_provider_;
#endif  // BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)

  base::WeakPtrFactory<ProfileNetworkContextService> weak_factory_{this};
};

#endif  // CHROME_BROWSER_NET_PROFILE_NETWORK_CONTEXT_SERVICE_H_
