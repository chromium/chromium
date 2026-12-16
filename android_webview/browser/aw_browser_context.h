// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_BROWSER_CONTEXT_H_
#define ANDROID_WEBVIEW_BROWSER_AW_BROWSER_CONTEXT_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/browser/aw_contents_origin_matcher.h"
#include "android_webview/browser/aw_context_permissions_delegate.h"
#include "android_webview/browser/aw_permission_manager.h"
#include "android_webview/browser/aw_preconnector.h"
#include "android_webview/browser/aw_ssl_host_state_delegate.h"
#include "android_webview/browser/file_system_access/aw_file_system_access_permission_context.h"
#include "android_webview/browser/http_headers/aw_header_interceptor_store.h"
#include "android_webview/browser/http_headers/aw_origin_matched_header.h"
#include "android_webview/browser/network_service/aw_proxy_config_monitor.h"
#include "android_webview/browser/prefetch/aw_prefetch_manager.h"
#include "base/android/jni_weak_ref.h"
#include "base/android/scoped_java_ref.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/lazy_instance.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "components/origin_matcher/origin_matcher.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/visitedlink/browser/visitedlink_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/zoom_level_delegate.h"
#include "net/http/http_request_headers.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom-forward.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-shared.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;
class PrefService;

namespace content {
class ClientHintsControllerDelegate;
class SSLHostStateDelegate;
class WebContents;
}  // namespace content

namespace download {
class InProgressDownloadManager;
}

namespace visitedlink {
// TODO(crbug.com/517136103): Remove VisitedLinkWriter and only use
// PartitionedVisitedLinkWriter
class VisitedLinkWriter;
class PartitionedVisitedLinkWriter;
}  // namespace visitedlink

namespace android_webview {

class AwBrowserContextIoThreadHandle;
class AwContentRestrictionManagerClient;
class AwContentRestrictionBlockedNavigationTracker;
class AwHttpCacheManager;
class AwQuotaManagerBridge;
class CookieManager;

// The maximum number of prerendering allowed for this BrowserContext.
inline constexpr int kMaxAllowedPrerenderingCount = 3;
inline constexpr int kDefaultAllowedPrerenderingCount = 2;

// Lifetime: Profile
class AwBrowserContext : public content::BrowserContext,
                         public visitedlink::VisitedLinkDelegate,
                         public AwContextPermissionsDelegate {
 public:
  explicit AwBrowserContext(std::string name,
                            base::FilePath relative_path,
                            bool is_default);

  AwBrowserContext(const AwBrowserContext&) = delete;
  AwBrowserContext& operator=(const AwBrowserContext&) = delete;

  ~AwBrowserContext() override;

  // Return the default context. The default context must be initialized.
  static AwBrowserContext* GetDefault();

  // Convenience method to returns the AwBrowserContext corresponding to the
  // given WebContents.
  static AwBrowserContext* FromWebContents(content::WebContents* web_contents);

  base::FilePath GetHttpCachePath();
  base::FilePath GetPrefStorePath();
  base::FilePath GetCookieStorePath();
  static base::FilePath BuildStoragePath(const base::FilePath& relative_path);

  // Set up the paths and other data storage for a new context.
  static void PrepareNewContext(const base::FilePath& relative_path);
  // Delete all files and other stored data for a given context.
  static void DeleteContext(const base::FilePath& relative_path);
  static void RegisterPrefs(PrefRegistrySimple* registry);

  // Get the list of authentication schemes to support.
  static std::vector<std::string> GetAuthSchemes();

  // These methods map to Add methods in visitedlink::VisitedLinkWriter.
  void AddVisitedURLs(const std::vector<GURL>& urls);

  AwQuotaManagerBridge* GetQuotaManagerBridge();
  int64_t GetQuotaManagerBridge(JNIEnv* env);

  AwContentRestrictionManagerClient* GetContentRestrictionManagerClient();
  AwContentRestrictionBlockedNavigationTracker*
  GetContentRestrictionBlockedNavigationTracker();

  CookieManager* GetCookieManager();

  bool IsDefaultBrowserContext() const;

  base::android::ScopedJavaLocalRef<jobjectArray>
  UpdateServiceWorkerXRequestedWithAllowListOriginMatcher(
      JNIEnv* env,
      const base::android::JavaRef<jobjectArray>& rules);
  void SetServiceWorkerIoThreadClient(
      JNIEnv* env,
      const base::android::JavaRef<jobject>& io_thread_client);

  // Returns the ServiceWorkerWebSettings BlockNetworkLoads value of this
  // context, which also applies to shared workers. Called on the UI thread.
  bool ShouldBlockServiceWorkerNetworkLoads();

  int AllowedPrerenderingCount() const;
  void SetAllowedPrerenderingCount(JNIEnv* env, int allowed_count);
  void ClearAllowedPrerenderingCount(JNIEnv* env);

  void WarmUpSpareRenderer(JNIEnv* env);

  // content::BrowserContext implementation.
  base::FilePath GetPath() const override;
  bool IsOffTheRecord() override;
  content::DownloadManagerDelegate* GetDownloadManagerDelegate() override;
  content::BrowserPluginGuestManager* GetGuestManager() override;
  storage::SpecialStoragePolicy* GetSpecialStoragePolicy() override;
  content::PlatformNotificationService* GetPlatformNotificationService()
      override;
  content::PushMessagingService* GetPushMessagingService() override;
  content::StorageNotificationService* GetStorageNotificationService() override;
  content::SSLHostStateDelegate* GetSSLHostStateDelegate() override;
  AwPermissionManager* GetPermissionControllerDelegate() override;
  content::ClientHintsControllerDelegate* GetClientHintsControllerDelegate()
      override;
  content::BackgroundFetchDelegate* GetBackgroundFetchDelegate() override;
  content::BackgroundSyncController* GetBackgroundSyncController() override;
  content::BrowsingDataRemoverDelegate* GetBrowsingDataRemoverDelegate()
      override;
  content::FileSystemAccessPermissionContext*
  GetFileSystemAccessPermissionContext() override;
  std::unique_ptr<download::InProgressDownloadManager>
  RetrieveInProgressDownloadManager() override;
  content::OriginTrialsControllerDelegate* GetOriginTrialsControllerDelegate()
      override;
  std::unique_ptr<content::ZoomLevelDelegate> CreateZoomLevelDelegate(
      const base::FilePath& partition_path) override;
  std::string GetExtraHeadersForUrl(const GURL& url) override;

  // visitedlink::VisitedLinkDelegate implementation.
  void RebuildTable(const scoped_refptr<URLEnumerator>& enumerator) override;
  void BuildVisitedLinkTable(
      const scoped_refptr<VisitedLinkEnumerator>& enumerator) override;

  // android_webview::AwContextPermissionsDelegate implementation.
  blink::mojom::PermissionStatus GetGeolocationPermission(
      const GURL& origin) const override;

  // Returns the default "Accept Language" header before WebView has access
  // to the user preferred locale.
  std::string GetDefaultAcceptLanguageHeader();

  mojo::PendingRemote<network::mojom::URLLoaderFactory>
  CreateURLLoaderFactory();

  PrefService* GetPrefService() const { return user_pref_service_.get(); }

  void SetExtendedReportingAllowed(bool allowed);

  void ConfigureNetworkContextParams(
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params);

  base::android::ScopedJavaLocalRef<jobject> GetJavaBrowserContext();

  void ClearPersistentOriginTrialStorageForTesting(JNIEnv* env);

  void SetExtraHeadersForUrl(const GURL& url, const std::string& headers);

  // Set a static header name-value pair to be sent to origins that match the
  // `origin_rules` patterns.
  //
  // This method exist for legacy reasons, and will overwrite the first mapping
  // of `header_name`. It should not be used alongside `AddOriginMatchedHeader`.
  //
  // The values of `header_name` and `header_value`
  // must pass `HttpUtil::IsValidHeaderName()` and
  // `HttpUtil::IsValidHeaderValue()` respectively. This check is being enforced
  // in Java by the WebView code.
  std::vector<std::string> SetOriginMatchedHeader(
      JNIEnv* env,
      const std::string& header_name,
      const std::string& header_value,
      const std::vector<std::string>& origin_rules);

  // Set a static header name-value pair to be sent to origins that match the
  // `origin_rules` patterns.
  //
  // If the (header_name, header_value) pair already exists, then the provided
  // `origin_rules` will be merged with the existing origin rules.
  //
  // The values of `header_name` and `header_value`
  // must pass `HttpUtil::IsValidHeaderName()` and
  // `HttpUtil::IsValidHeaderValue()` respectively. This check is being enforced
  // in Java by the WebView code.
  std::vector<std::string> AddOriginMatchedHeader(
      JNIEnv* env,
      const std::string& header_name,
      const std::string& header_value,
      const std::vector<std::string>& origin_rules);

  bool HasOriginMatchedHeader(JNIEnv* env, const std::string& header_name);

  // Finds all `AwOriginMatchedHeader`s that match the `header_name` and
  // `header_value`.
  //
  // If `header_name` is std::nullopt, it will return all values.
  // If `header_name` is provided and `header_value` is std::nullopt, it will
  // return all values where `header_name` matches. If both values are provided,
  // it will return values where both match.
  std::vector<scoped_refptr<AwOriginMatchedHeader>> FindOriginMatchedHeaders(
      JNIEnv* env,
      const std::optional<std::string>& header_name,
      const std::optional<std::string>& header_value);

  // Removes origin matched headers that match the `header_name` and
  // `header_value`. If `header_value` is `std::nullopt`, it only uses
  // `header_name` for matching.
  void ClearOriginMatchedHeader(JNIEnv* env,
                                const std::string& header_name,
                                const std::optional<std::string>& header_value);

  void ClearAllOriginMatchedHeaders(JNIEnv* env);

  const std::vector<scoped_refptr<AwOriginMatchedHeader>>&
  GetOriginMatchedHeaders();

  // Returns the `AwHeaderInterceptorStore` associated to this BrowserContext.
  // This reference is valid for as long as this AwBrowserContext instance is
  // alive.
  AwHeaderInterceptorStore& GetHeaderInterceptorStore() {
    return header_interceptor_store_;
  }
  jni_zero::JniRawPtr<AwHeaderInterceptorStore>
  GetHeaderInterceptorStoreFromJava(JNIEnv* env);

  // Adds QUIC hints for the given origins, wildcard suffixes, or enables QUIC
  // by default.
  void AddQuicHints(JNIEnv* env,
                    const std::vector<GURL>& origins,
                    const std::vector<std::string>& wildcard_suffixes,
                    bool try_quic_by_default);

  AwHttpCacheManager* GetHttpCacheManager() {
    return http_cache_manager_.get();
  }
  AwPrefetchManager& GetPrefetchManager() { return *prefetch_manager_.get(); }

  // Records UMA metrics for cases where an operation was blocked waiting for
  // NetworkContext initialization.
  static void RecordNetworkContextInitializationBlocking(
      std::string_view operation_detail,
      base::TimeDelta duration,
      bool was_blocked);

  std::vector<std::string> SetCrossOriginIsolatedAllowList(
      JNIEnv* env,
      const std::vector<std::string>& origin_patterns);
  std::vector<std::string> GetCrossOriginIsolatedAllowList(JNIEnv* env);

  // Applies the site isolation policy for this profile (`isolated_sites` via
  // SetSitesForEmbedderShard and `enable_partial_site_isolation`).
  //
  // Note that entries in `isolated_sites` must strictly be HTTP/HTTPS sites
  // (scheme + registrable domain or host, with no subdomain or port) in strict
  // canonical form, not arbitrary origins. What is considered a site can vary
  // over time based on eTLDs in the Public Suffix List. An empty
  // `isolated_sites` with `enable_partial_site_isolation` false is valid and
  // explicitly configures no isolation, locking out subsequent configuration.
  //
  // CanConfigureSiteIsolationPolicy should be queried before using this method,
  // as this method will CHECK-fail if the conditions described there are not
  // met.
  //
  // Returns empty vector if all inputs in `isolated_sites` are valid (and
  // therefore the policy was applied). Otherwise, returns a vector of invalid
  // input sites for error handling.
  std::vector<std::string> ConfigureSiteIsolationPolicy(
      JNIEnv* env,
      bool enable_partial_site_isolation,
      const std::vector<std::string>& isolated_sites);

  // Returns whether ConfigureSiteIsolationPolicy can still be called on this
  // profile; i.e., site isolation has not already been configured and a
  // RenderProcessHost has not already been used by this profile.
  bool CanConfigureSiteIsolationPolicy(JNIEnv* env) const;

  // Mirrors content::BrowserContextImpl::HasShards().
  // TODO(b/597054870): Remove once the //content fix lands.
  bool has_shards() const { return has_shards_; }

  // Returns if an origin is allowed to use APIs that require
  // CrossOriginIsolated. Checks if the origin matches any rule set by
  // AwBrowserContext#SetCrossOriginIsolatedAllowList()
  bool AllowCrossOriginIsolatedApis(const url::Origin& origin) const;

 private:
  friend class AwBrowserContextIoThreadHandle;
  friend class AwBrowserContextTest;
  void CreateUserPrefService();
  void MigrateLocalStatePrefs();

  // Return the IO thread client for this browser context that should be used
  // by service workers. This method should never be called except by
  // AwBrowserContextIoThreadHandle#GetServiceWorkerIoThreadClient().
  std::unique_ptr<AwContentsIoThreadClient>
  GetServiceWorkerIoThreadClientThreadSafe();

  const std::string name_;
  const base::FilePath relative_path_;
  const bool is_default_;

  // The file path where data for this context is persisted.
  base::FilePath context_storage_path_;
  base::FilePath http_cache_path_;

  scoped_refptr<AwQuotaManagerBridge> quota_manager_bridge_;

  // TODO(crbug.com/517136103): Remove VisitedLinkWriter and only use
  // PartitionedVisitedLinkWriter
  std::unique_ptr<visitedlink::VisitedLinkWriter> visitedlink_writer_;
  std::unique_ptr<visitedlink::PartitionedVisitedLinkWriter>
      partitioned_visitedlink_writer_;

  std::unique_ptr<PrefService> user_pref_service_;
  std::unique_ptr<AwSSLHostStateDelegate> ssl_host_state_delegate_;
  std::unique_ptr<AwPermissionManager> permission_manager_;
  std::unique_ptr<content::ClientHintsControllerDelegate>
      client_hints_controller_delegate_;
  std::unique_ptr<content::OriginTrialsControllerDelegate>
      origin_trials_controller_delegate_;

  AwFileSystemAccessPermissionContext fsa_permission_context_;
  SimpleFactoryKey simple_factory_key_;

  // Map of extra headers for specific URLs supplied through the loadUrl(String,
  // Map) API.
  std::map<std::string, std::string> extra_headers_for_urls_;

  base::android::ScopedJavaGlobalRef<jobject> obj_;

  // For non-default profiles, the context owns its CookieManager in
  // cookie_manager_ (and it will not be null after construction). But if this
  // is the default profile then cookie_manager_ will be null, as the default
  // context does not own the default cookie manager (it is instead obtained via
  // CookieManager::GetDefaultInstance()).
  //
  // In generally, use GetCookieManager() rather than using this directly.
  std::unique_ptr<CookieManager> cookie_manager_;

  std::unique_ptr<AwHttpCacheManager> http_cache_manager_;

  std::unique_ptr<AwPrefetchManager> prefetch_manager_;
  std::unique_ptr<AwPreconnector> preconnector_;
  std::unique_ptr<AwContentRestrictionManagerClient>
      content_restriction_manager_client_;
  std::unique_ptr<AwContentRestrictionBlockedNavigationTracker>
      content_restriction_blocked_navigation_tracker_;

  // The IO thread client that should be used by service workers.
  base::android::ScopedJavaGlobalRef<jobject> sw_io_thread_client_;

  // The maximum number of concurrent prerendering attempts that can be
  // triggered by AwContents::StartPrerendering().
  int allowed_prerendering_count_ = kDefaultAllowedPrerenderingCount;

  // Enables usage of net::StaleHostResolver. This will not be applied to any
  // in-flight requests, only applied to the requests made afterwards. It should
  // be enabled before making any requests.
  bool enable_stale_dns_ = false;

  std::vector<scoped_refptr<AwOriginMatchedHeader>> origin_matched_headers_;
  AwHeaderInterceptorStore header_interceptor_store_;

  std::unique_ptr<origin_matcher::OriginMatcher>
      cross_origin_allow_list_matcher_;

  bool site_isolation_configured_ = false;
  // Mirrors content::BrowserContextImpl::HasShards().
  // TODO(b/597054870): Remove once the //content fix lands.
  bool has_shards_ = false;

  base::WeakPtrFactory<AwBrowserContext> weak_method_factory_{this};
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_BROWSER_CONTEXT_H_
