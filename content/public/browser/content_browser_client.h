// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_CONTENT_BROWSER_CLIENT_H_
#define CONTENT_PUBLIC_BROWSER_CONTENT_BROWSER_CLIENT_H_

#include <stddef.h>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/types/strong_alias.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/download/public/common/quarantine_connection.h"
#include "components/file_access/scoped_file_access.h"
#include "components/language_detection/content/common/language_detection.mojom-forward.h"
#include "content/common/content_export.h"
#include "content/public/browser/allow_service_worker_result.h"
#include "content/public/browser/auction_result.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/certificate_request_result_type.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/commit_deferring_condition.h"
#include "content/public/browser/digital_identity_provider.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/generated_code_cache_settings.h"
#include "content/public/browser/keep_alive_request_tracker.h"
#include "content/public/browser/legacy_tech_cookie_issue_details.h"
#include "content/public/browser/login_delegate.h"
#include "content/public/browser/mojo_binder_policy_map.h"
#include "content/public/browser/process_selection_deferring_condition.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/common/alternative_error_page_override_info.mojom-forward.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/page_visibility_state.h"
#include "content/public/common/window_container_type.mojom-forward.h"
#include "device/vr/buildflags/buildflags.h"
#include "media/base/picture_in_picture_events_info.h"
#include "media/mojo/mojom/media_service.mojom-forward.h"
#include "media/mojo/mojom/remoting.mojom-forward.h"
#include "media/mojo/mojom/speech_recognizer.mojom-forward.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/dns/public/insecure_dns_mode.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom-forward.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/fetch_api.mojom-forward.h"
#include "services/network/public/mojom/ip_address_space.mojom-forward.h"
#include "services/network/public/mojom/network_context.mojom-forward.h"
#include "services/network/public/mojom/proxy_config.mojom-forward.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom-forward.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-forward.h"
#include "services/network/public/mojom/web_transport.mojom-forward.h"
#include "services/network/public/mojom/websocket.mojom-forward.h"
#include "services/shape_detection/public/mojom/textdetection.mojom-forward.h"
#include "storage/browser/file_system/file_system_context.h"
#include "third_party/blink/public/common/mediastream/media_devices.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-forward.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_cloud_identifier.mojom-forward.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom-forward.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom-forward.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-forward.h"
#include "third_party/blink/public/mojom/origin_trials/origin_trials_settings.mojom-forward.h"
#include "third_party/blink/public/mojom/payments/secure_payment_confirmation_service.mojom-forward.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/base/page_transition_types.h"
#include "ui/color/color_provider_key.h"

#if (BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)) || BUILDFLAG(IS_FUCHSIA)
#include "base/posix/global_descriptors.h"
#endif

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
#include "content/public/browser/posix_file_descriptor_info.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "third_party/blink/public/mojom/installedapp/related_application.mojom-forward.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
namespace app_launch_prefetch {
enum class SubprocessType;
}  // namespace app_launch_prefetch
#endif

namespace net {
class SiteForCookies;
class IsolationInfo;
}  // namespace net

class GURL;

namespace base {
class CommandLine;
class Location;
class ResponsivenessCalculatorDelegate;
class SequencedTaskRunner;
class ScopedClosureRunner;
class Uuid;
}  // namespace base

namespace base::i18n {
class LanguageTag;
}  // namespace base::i18n

namespace blink {
namespace mojom {
class DeviceAPIService;
class ManagedConfigurationService;
class RendererPreferenceWatcher;
class WindowFeatures;
enum class WebFeature : int32_t;
enum class WebDXFeature : int32_t;
}  // namespace mojom
namespace web_pref {
struct WebPreferences;
}  // namespace web_pref
class AssociatedInterfaceRegistry;
class Manifest;
struct NavigationDownloadPolicy;
struct RendererPreferences;
class StorageKey;
class URLLoaderThrottle;
}  // namespace blink

namespace device {
class GeolocationSystemPermissionManager;
class LocationProvider;
}  // namespace device

namespace gfx {
class ImageSkia;
class Size;
}  // namespace gfx

namespace media {
class AudioLogFactory;
class AudioManager;
class ScreenEnumerator;
}  // namespace media

namespace mojo {
template <typename>
class BinderMapWithContext;
}  // namespace mojo

namespace network {
class SharedURLLoaderFactory;
class URLLoaderFactoryBuilder;
namespace mojom {
class TrustedHeaderClient;
class URLLoader;
class URLLoaderClient;
}  // namespace mojom
}  // namespace network

namespace optimization_guide {
class ModelBrokerClient;
}  // namespace optimization_guide

namespace service_manager {
template <typename...>
class BinderRegistryWithArgs;
using BinderRegistry = BinderRegistryWithArgs<>;
}  // namespace service_manager

namespace net {
class AuthChallengeInfo;
class ClientCertIdentity;
using ClientCertIdentityList = std::vector<std::unique_ptr<ClientCertIdentity>>;
class ClientCertStore;
class HttpResponseHeaders;
class SSLCertRequestInfo;
class SSLInfo;
class URLRequest;
}  // namespace net

namespace network {
namespace mojom {
class NetworkContext;
class NetworkService;
class TrustedURLLoaderHeaderClient;
class URLResponseHead;
}  // namespace mojom
struct ResourceRequest;
}  // namespace network

namespace sandbox {
class SandboxSerializer;
class TargetConfig;
namespace mojom {
enum class Sandbox;
}  // namespace mojom
}  // namespace sandbox

namespace ui {
class SelectFilePolicy;
class ClipboardFormatType;
}  // namespace ui

namespace ukm {
class UkmService;
}  // namespace ukm

namespace url {
class Origin;
}  // namespace url

namespace storage {
class FileSystemBackend;
}  // namespace storage

namespace content {
enum class SiteIsolationMode;
enum class SmsFetchFailureType;
class AnchorElementPreconnectDelegate;
class BluetoothDelegate;
class BrowserChildProcessHost;
class BrowserContext;
class BrowserMainParts;
class BrowserURLHandler;
class ClientCertificateDelegate;
class ControllerPresentationServiceDelegate;
class DevToolsManagerDelegate;
class BtmService;
class DirectSocketsDelegate;
class ExecutionContextData;
class FeatureObserverClient;
class FontAccessDelegate;
class GuestPageHolder;
class HidDelegate;
class NativeIdpFetcher;
class LoginDelegate;
class MediaObserver;
class NavigationHandle;
class NavigationThrottle;
class NavigationThrottleRegistry;
class NavigationUIData;
class PrefetchServiceDelegate;
class PrerenderWebContentsDelegate;
class PresentationObserver;
class ProcessSelectionUserData;
class ReceiverPresentationServiceDelegate;
class RenderFrameHost;
class RenderProcessHost;
class SecurityPrincipal;
class SensorDelegate;
class SerialDelegate;
class ServiceWorkerContext;
class SiteInstance;
class SpeechRecognitionManagerDelegate;
class StoragePartition;
class TracingDelegate;
class TtsPlatform;
class URLLoaderRequestInterceptor;
class UsbDelegate;
class VideoOverlayWindow;
class VideoPictureInPictureWindowController;
class WebAuthenticationDelegate;
class WebContents;
class WebContentsViewDelegate;
class WebUIBrowserInterfaceBrokerRegistry;
class XrIntegrationClient;
struct GlobalRenderFrameHostId;
struct GlobalRequestID;
struct OpenURLParams;
struct Referrer;
struct ServiceWorkerVersionBaseInfo;

#if BUILDFLAG(IS_ANDROID)
class TtsEnvironmentAndroid;
#else
class AuthenticatorRequestClientDelegate;
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
class TtsControllerDelegate;
#endif

#if BUILDFLAG(ENABLE_SMART_CARD)
class SmartCardDelegate;
#endif

namespace webid {
class DialogController;
}  // namespace webid

// Embedder API (or SPI) for participating in browser logic, to be implemented
// by the client of the content browser. See ChromeContentBrowserClient for the
// principal implementation. The methods are assumed to be called on the UI
// thread unless otherwise specified. Use this "escape hatch" sparingly, to
// avoid the embedder interface ballooning and becoming very specific to Chrome.
// (Often, the call out to the client can happen in a different part of the code
// that either already has a hook out to the embedder, or calls out to one of
// the observer interfaces.)
class CONTENT_EXPORT ContentBrowserClient {
 public:
  // Callback used with the `IsClipboardPasteAllowedByPolicy()` method.  If the
  // paste is not allowed, nullopt is passed to the callback.  Otherwise, the
  // data that should be pasted is passed in.
  using IsClipboardPasteAllowedCallback = base::OnceCallback<void(
      std::optional<ClipboardPasteData> clipboard_paste_data)>;

  // Callback used with the `IsClipboardCopyAllowedByPolicy()` method.
  // If the copy is allowed, nullopt is passed to the callback and `data` is
  // expected to be copied. Otherwise, `replacement_data` should be written in
  // plaintext to the clipboard.
  using IsClipboardCopyAllowedCallback =
      base::OnceCallback<void(const ui::ClipboardFormatType& type,
                              const ClipboardPasteData& data,
                              std::optional<std::u16string> replacement_data)>;

  // Callback used with `CheckFileChooserFilesAllowedByPolicy()`, receiving the
  // subset of selected files allowed by policy (empty if no files are allowed).
  using CheckFileChooserFilesAllowedCallback = base::OnceCallback<void(
      std::vector<blink::mojom::FileChooserFileInfoPtr> files)>;

  // Checks if the drag operation initiated by the renderer is allowed by
  // enterprise policies. This mirrors `IsClipboardCopyAllowedByPolicy` but
  // accepts the full `DropData` bundle, allowing the embedder to inspect all
  // data types present in the drag. The default implementation allows the drag.
  virtual bool IsDragAllowedByPolicy(const ClipboardEndpoint& source,
                                     const struct DropData& drop_data);

  // Records the detailed reason for ShouldUseSpareRenderProcessHost returning
  // .
  //
  // LINT.IfChange(SpareProcessRefusedByEmbedderReason)
  enum class SpareProcessRefusedByEmbedderReason {
    DefaultDisabled = 0,
    NoProfile = 1,
    TopFrameChromeWebUI = 2,
    InstantRendererForNewTabPage = 3,
    ExtensionProcess = 4,
    JitDisabled = 5,
    V8OptimizationsDisabled = 6,
    DisallowV8FeatureFlagOverrides = 7,
    kMaxValue = DisallowV8FeatureFlagOverrides,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/browser/enums.xml:SpareProcessRefusedByEmbedderReason)

  virtual ~ContentBrowserClient() = default;

  // Allows the embedder to set any number of custom BrowserMainParts
  // implementations for the browser startup code. See comments in
  // browser_main_parts.h.
  // |is_integration_test| is true iff MainFunctionParams::ui_task was set and
  // will thus intercept MainMessageLoopRun (i.e. in integration tests -- ref.
  // BrowserMainParts::ShouldInterceptMainMessageLoopRun for additional control
  // the embedder has over that).
  virtual std::unique_ptr<BrowserMainParts> CreateBrowserMainParts(
      bool is_integration_test);

  // Queues `task` until after the startup phase (for whatever definition of
  // "startup" the embedder has in mind). This may be called on any thread.
  // Note: prefer to simply post a task with BEST_EFFORT priority. This will
  // delay the task until higher priority tasks are finished, which includes
  // critical startup tasks. If a task must run on an existing non-BEST_EFFORT
  // TaskRunner, bounce it through a BEST_EFFORT TaskRunner first. For example:
  // `base::ThreadPool::PostTask(FROM_HERE, {base::TaskPriority::BEST_EFFORT},
  // base::BindPostTask(task_runner, ...))`.
  virtual void PostAfterStartupTask(
      const base::Location& from_here,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner,
      base::OnceClosure task);

  // Allows the embedder to indicate whether it considers startup to be
  // complete. May be called on any thread. This should be called on a one-off
  // basis; if you need to poll this function constantly, use the above
  // PostAfterStartupTask() API instead.
  virtual bool IsBrowserStartupComplete();

  // Allows the embedder to control when to enable native ui task execution.
  // This API is called at most once during browser process initialization when
  // the BrowserTaskExecutor is created. It is not called if the ContentClient
  // is not set at the time the BrowserTaskExecutor is created.
  virtual void OnUiTaskRunnerReady(
      base::OnceClosure enable_native_ui_task_execution_callback);

  // Allows the embedder to handle a request from unit tests running in the
  // content layer to consider startup complete (for the sake of
  // PostAfterStartupTask()).
  virtual void SetBrowserStartupIsCompleteForTesting();

  // Returns true if the embedder is in the process of shutting down, whether
  // because of the user closing the browser or the OS is shutting down.
  virtual bool IsShuttingDown();

  // Indicating that the thread pool will terminate shortly.
  virtual void ThreadPoolWillTerminate();

  // If content creates the WebContentsView implementation, it will ask the
  // embedder to return an (optional) delegate to customize it.
  virtual std::unique_ptr<WebContentsViewDelegate> GetWebContentsViewDelegate(
      WebContents* web_contents);

  // Allow embedder control GPU process launch retry on failure behavior.
  virtual bool AllowGpuLaunchRetryOnIOThread();

  // Called when GPU process is not used for compositing. Allow embedder to
  // control whether to shut down the GPU process to save memory, at the cost
  // of slower start up the next time GPU process is needed.
  // Note this only ensures the GPU process is not used for compositing. It is
  // the embedder's responsibility to ensure there are no other services hosted
  // by the GPU process being used; examples include accelerated media decoders
  // and encoders.
  virtual bool CanShutdownGpuProcessNowOnIOThread();

  // Notifies that a render process will be created. This is called before
  // the content layer adds its own BrowserMessageFilters, so that the
  // embedder's IPC filters have priority.
  //
  // If the client provides a service request, the content layer will ask the
  // corresponding embedder renderer-side component to bind it to an
  // implementation at the appropriate moment during initialization.
  virtual void RenderProcessWillLaunch(RenderProcessHost* host) {}

  // Notifies that a BrowserChildProcessHost has been created.
  virtual void BrowserChildProcessHostCreated(BrowserChildProcessHost* host) {}

  // Gets the effective URL for the given actual URL, to allow an embedder to
  // group different url schemes in the same SiteInstance. If there is no
  // effective URL for the given URL, return std::nullopt.
  virtual std::optional<GURL> GetEffectiveURL(BrowserContext* browser_context,
                                              const GURL& url);

  // Invoked during renderer process lock state transitions (e.g., invalid ->
  // allows_any_site and allows_any_site -> locked_to_site) and when renderers
  // are respawned after crashing. Note that this method is gated to be called
  // only once per renderer to avoid reapplying static renderer settings.
  virtual void OnRendererProcessLockedStateUpdated(RenderProcessHost* host,
                                                   const GURL& site_url);

  // Returns true if effective URLs should be compared when choosing a
  // SiteInstance for a navigation to |destination_url|.
  // |is_outermost_main_frame| is true if the navigation will take place in an
  // outermost main frame.
  virtual bool ShouldCompareEffectiveURLsForSiteInstanceSelection(
      BrowserContext* browser_context,
      content::SiteInstance* candidate_site_instance,
      bool is_outermost_main_frame,
      const GURL& candidate_url,
      const GURL& destination_url);

  // Returns true if the user intentionally initiated the navigation. This is
  // used to determine whether we should process debug URLs like chrome://crash.
  // The default implementation checks whether the transition was initiated via
  // the address bar (rather than whether it was typed) to permit the pasting of
  // debug URLs.
  virtual bool IsExplicitNavigation(ui::PageTransition transition);

  // Returns whether the given |web_contents|, which does not currently have
  // focus, should be allowed to enter fullscreen mode. This provides a hook
  // for handling special scenarios where an unfocused WebContents needs
  // fullscreen capability. The primary motivating use case is to allow
  // embedded content, such as a Controlled Frame, to enter fullscreen
  // if its embedding context is focused. By default, returns false.
  virtual bool IsFullscreenAllowedForUnfocusedWebContents(
      content::WebContents* unfocused_web_contents);

  // Returns whether SiteInstances matching the specified |security_principal|
  // should share a single renderer process, rather than each getting its own
  // process (the default process-per-site-instance mode).
  virtual bool ShouldUseProcessPerSite(
      BrowserContext* browser_context,
      const SecurityPrincipal& security_principal);

  // Returns true if the embedder prefers reusing any same-site renderer process
  // not over-utilized for a main frame site instance for
  // `site_instance_original_url` in `browser_context`, for performance reasons.
  // The method is currently only used for experiments that use
  // ProcessPerSiteUpToMainFrameThreshold.
  // Note that other policies have precedence over this and can force or prevent
  // process reuse irrespective of what this returns. In particular, the feature
  // ReusePrerenderingProcessForMainFrames may choose to reuse a prerender
  // process under the same site event if the method returns false.
  virtual bool ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
      BrowserContext* browser_context,
      const GURL& site_instance_original_url);

  // Returns true if process-per-site feature could be used for multiple main
  // frames. Actual usage of the feature may depend a number of heuristics.
  // This is different than `ShouldUseProcessPerSite` where process-per-siste
  // is required for the correct functionality of the site.
  virtual bool ShouldAllowProcessPerSiteForMultipleMainFrames(
      BrowserContext* context);

  // Returns whether a spare RenderProcessHost should be used for navigating to
  // the specified site URL. If the spare render process can be used, the
  // function will return true with an empty refused_reason. Otherwise the
  // function returns false and the detailed reason will be returned.
  //
  // Using the spare RenderProcessHost is advisable, because it can improve
  // performance of a navigation that requires a new process.  On the other
  // hand, sometimes the spare RenderProcessHost cannot be used - for example
  // some embedders might override
  // ContentBrowserClient::AppendExtraCommandLineSwitches and add some cmdline
  // switches at navigation time (and this won't work for the spare, because the
  // spare RenderProcessHost is launched ahead of time).
  virtual bool ShouldUseSpareRenderProcessHost(
      BrowserContext* browser_context,
      const GURL& site_url,
      std::optional<SpareProcessRefusedByEmbedderReason>& refused_reason);

  // Returns whether any navigation in `browser_context` can use a spare
  // RenderProcessHost. If this returns false, no spare RenderProcessHost is
  // warmed up for `browser_context`, and the existing spare (which may belong
  // to another BrowserContext) is kept. This is useful for a BrowserContext
  // whose navigations never use a spare, so that warming up a spare for it
  // doesn't replace a spare that another BrowserContext could use.
  virtual bool CanBrowserContextUseSpareRenderProcessHost(
      BrowserContext* browser_context);

  // Returns true if site isolation should be enabled for |effective_site_url|.
  // This call allows the embedder to supplement the site isolation policy
  // enforced by the content layer. Will only be called if the content layer
  // didn't decide to isolate |effective_site_url| according to its internal
  // policy (e.g. because of --site-per-process).
  virtual bool DoesSiteRequireDedicatedProcess(BrowserContext* browser_context,
                                               const GURL& effective_site_url);

  // Returns true if a sandboxed document with `precursor` as the opaque
  // origin's precursor, and the specified `url`, is allowed to be put into a
  // separate process, if the IsolateSandboxedIframes feature is enabled.
  // Defaults to true, but allows embedders to skip isolated sandboxed frames
  // for certain cases.
  virtual bool ShouldAllowCrossProcessSandboxedFrameForPrecursor(
      BrowserContext* browser_context,
      const GURL& precursor,
      const GURL& url);

  // Returns true unless the effective URL is part of a site that cannot live in
  // a process restricted to just that site.  This is only called if site
  // isolation is enabled for this URL.
  virtual bool ShouldLockProcessToSite(BrowserContext* browser_context,
                                       const GURL& effective_url);

  // Returns a boolean indicating whether the WebUI |url| requires its process
  // to be locked to the WebUI origin. Note: This method can be called from
  // multiple threads. It is not safe to assume it runs only on the UI thread.
  //
  // TODO(crbug.com/40447789): Remove this exception once most visited tiles can
  // load in OOPIFs on the NTP.  Ideally, all WebUI urls should load in locked
  // processes.
  virtual bool DoesWebUIUrlRequireProcessLock(const GURL& url);

  // Returns true if everything embedded inside a document with given scheme
  // should be treated as first-party content. |scheme| will be in canonical
  // (lowercased) form. |is_embedded_origin_secure| refers to whether the origin
  // that is embedded in a document with the given scheme is secure.
  //
  // See also WebSecurityPolicy::RegisterURLSchemeAsFirstPartyWhenTopLevel() in
  // the renderer, and the network::mojom::CookieManagerParams fields:
  //  1. third_party_cookies_allowed_schemes (corresponding to schemes where
  //     this returns true regardless of |is_embedded_origin_secure|), and
  //  2. secure_origins_cookies_allowed_schemes (corresponding to schemes where
  //     this returns true if |is_embedded_origin_secure| is true),
  // which should both be synchronized with the output of this function.
  //
  // TODO(chlily): This doesn't take into account the
  // matching_scheme_cookies_allowed_schemes, but maybe we should remove that
  // anyway.
  virtual bool ShouldTreatAsFirstPartyWhenTopLevel(
      const url::Origin& top_frame_origin,
      bool is_embedded_origin_secure);

  // Similar to the above. Returns whether SameSite cookie restrictions should
  // be ignored when the site_for_cookies's origin is |top_frame_origin|,
  // for cookies relevant to |current_url_chain_entry|.
  //
  // This is a separate function from the above because the allowed schemes can
  // be different, as SameSite restrictions and third-party cookie blocking are
  // related but have different semantics.
  virtual bool ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(
      const url::Origin& top_frame_origin,
      const GURL& current_url_chain_entry);

  // Gets a user friendly display name for a given |site_url| to be used in the
  // CDM process name.
  virtual std::string GetSiteDisplayNameForCdmProcess(
      BrowserContext* browser_context,
      const GURL& site_url);

  // This method allows the //content embedder to override |factory_params| with
  // |origin|-specific properties (e.g. with relaxed Cross-Origin Read Blocking
  // enforcement as needed by some extensions, or with extension-specific CORS
  // exclusions).
  //
  // This method may be called in the following cases:
  // - The default factory to be used by a frame or worker.  In this case both
  //   the |origin| and |request_initiator_origin_lock| are the origin of the
  //   frame or worker (or the origin that is being committed in the frame).
  // - An isolated-world-specific factory for origins covered via
  //   RenderFrameHost::MarkIsolatedWorldAsRequiringSeparateURLLoaderFactory.
  //   In this case |origin| is the origin of the isolated world and the
  //   |request_initiator_origin_lock| is the origin committed in the frame.
  virtual void OverrideURLLoaderFactoryParams(
      BrowserContext* browser_context,
      const url::Origin& origin,
      bool is_for_isolated_world,
      bool is_for_service_worker,
      network::mojom::URLLoaderFactoryParams* factory_params);

  // Returns a list of additional WebUI schemes, if any.  These additional
  // schemes act as aliases to the chrome: scheme.  The additional schemes may
  // or may not serve specific WebUI pages depending on the particular
  // URLDataSource and its override of URLDataSource::ShouldServiceRequest.
  virtual void GetAdditionalWebUISchemes(
      std::vector<std::string>* additional_schemes) {}

  // Returns a list of additional schemes allowed for view-source.  Defaults to
  // the list of WebUI schemes returned by GetAdditionalWebUISchemes.
  virtual void GetAdditionalViewSourceSchemes(
      std::vector<std::string>* additional_schemes);

  // Allow the embedder to return true for URLs with any additional schemes that
  // should be considered as internal browser pages, beyond
  // content::kChromeUIScheme. Unlike GetAdditionalWebUISchemes, this only needs
  // to return true for pages that can be visible during back/forward
  // navigations. Defaults to returning false.
  virtual bool IsInternalScheme(const GURL& url);

  // Computes the IPAddressSpace of the given URL with embedder knowledge.
  // This is used to assign values to special schemes recognized only by the
  // embedders of content/. Returns kUnknown if no such scheme was found.
  // See https://wicg.github.io/local-network-access/ for details on what
  // the IPAddressSpace represents.
  virtual network::mojom::IPAddressSpace DetermineAddressSpaceFromURL(
      const GURL& url);

  // Called when WebUI objects are created for collecting WebUI usage data. Only
  // internal (e.g. chrome://) URLs are logged. `web_ui` may be nullptr for
  // WebUIs that don't have a WebUI object (crbug.com/40089364).
  virtual void LogWebUIUsage(const GURL& web_ui_url, WebUI* web_ui);

  // http://crbug.com/829412
  // Renderers with WebUI bindings shouldn't make http(s) requests for security
  // reasons (e.g. to avoid malicious responses being able to run code in
  // priviliged renderers). Fix these webui's to make requests through C++
  // code instead.
  virtual bool IsWebUIAllowedToMakeNetworkRequests(const url::Origin& origin);

  // Returns whether a specified URL is handled by the embedder's internal
  // protocol handlers.
  virtual bool IsHandledURL(const GURL& url);

  // Returns whether a custom handler is registered for the scheme of the
  // specified URL scheme.
  // https://html.spec.whatwg.org/multipage/system-state.html#custom-handlers
  // TODO(crbug.com/40153317) Move custom protocol handler code to content.
  virtual bool HasCustomSchemeHandler(content::BrowserContext* browser_context,
                                      const std::string& scheme);

  // Returns whether a browser context involves WebRequest API.
  // Note: In ChromeContentBrowserClient, the behavior changes based on the
  // kOptimizeWebRequestProxyForServiceWorkerAutoPreload feature. When disabled,
  // it returns true if any extension with 'webview' permission is installed.
  // When enabled, it returns false for such extensions (returning true only
  // for actual 'webRequest' or 'declarativeNetRequest' extensions).
  virtual bool HasWebRequestAPIProxy(BrowserContext* browser_context);

  // Returns whether the given process is allowed to commit |url|.  This is a
  // more conservative check than IsSuitableHost, since it is used after a
  // navigation has committed to ensure that the process did not exceed its
  // authority.
  // This is called on the UI thread.
  virtual bool CanCommitURL(RenderProcessHost* process_host, const GURL& url);

  // Allows the embedder to override parameters when navigating. Called for both
  // opening new URLs and when transferring URLs across processes.
  // If the initiator of the navigation is set, `source_process_site_url` is
  // the site URL that the initiator's process is locked to. Generally the
  // initiator is set on renderer-initiated navigations, but not on
  // browser-initiated navigations.
  virtual void OverrideNavigationParams(
      std::optional<GURL> source_process_site_url,
      ui::PageTransition* transition,
      bool* is_renderer_initiated,
      content::Referrer* referrer,
      std::optional<url::Origin>* initiator_origin) {}

  // Called when the process of a cross-process subframe has gone.
  virtual void CrossProcessSubframeRenderProcessGone(
      RenderFrameHost* render_frame_host) {}

  // Temporary hack to determine whether to skip OOPIFs on the new tab page.
  // TODO(creis): Remove when https://crbug.com/566091 is fixed.
  virtual bool ShouldStayInParentProcessForNTP(const GURL& url,
                                               const GURL& parent_site_url);

  // Returns whether a new view for a given |security_principal| can be
  // launched in a given |process_host|.
  virtual bool IsSuitableHost(RenderProcessHost* process_host,
                              const SecurityPrincipal& security_principal);

  // Returns whether a new view for a new site instance can be added to a
  // given |process_host|.
  virtual bool MayReuseHost(RenderProcessHost* process_host);

  // Returns a number of processes to ignore when deciding whether to reuse
  // processes when over the process limit. This is useful for embedders that
  // may want to partly delay when normal pages start reusing processes (e.g.,
  // if another process type has a large number of processes). Defaults to 0.
  // Must be less than or equal to the total number of RenderProcessHosts.
  virtual size_t GetProcessCountToIgnoreForLimit();

  // Allows the embedder to define a baseline permissions policy for an isolated
  // app origin; if supported, permissions policies derived from the
  // Permissions-Policy header of any document will be downscaled to respect the
  // baseline.
  //
  // Say, the returned baseline is equal to { cross-origin-isolated: (self) }.
  // Then a Permissions-Policy: cross-origin-isolated=(*), direct-sockets=(self)
  // header will be effectively reduced to cross-origin-isolated=(self).
  //
  // It's valid to return false to disable this functionality; in this case the
  // Permissions-Policy header will not be affected.
  virtual bool SupportsBaselinePermissionsPolicyForIsolatedApp();
  virtual std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr>
  GetBaselinePermissionsPolicyForIsolatedApp(BrowserContext* browser_context,
                                             const url::Origin& app_origin);

  // Isolated Apps rely on specific COOP/COEP/CSP headers as a a protective
  // measure; however, it's possible for an Isolated App page to register a
  // service worker with a fetch handler and accidentally bypass this protection
  // layer. This function allows the embedder to inspect the headers that are
  // about to be served as part of the response for an Isolated App resource
  // request and modify them accordingly.
  // `frame_tree_node` is only expected to be non-null for navigations.
  // For dedicated/shared workers, it should be std::nullopt as they are
  // only expected to run for already installed IWAs, where the source
  // can be determined without an inspection context.
  virtual void EnsureRequiredHeadersForIsolatedApp(
      BrowserContext* browser_context,
      const GURL& url,
      network::mojom::URLResponseHead* response_head,
      const std::optional<FrameTreeNodeId>& frame_tree_node);

  // Returns whether or not embedded frames (subframes or embedded main frames)
  // of |outermost_main_frame| should try to aggressively reuse existing
  // processes, even when below process limit.  This gets called when navigating
  // a subframe to a URL that requires a dedicated process and defaults to true,
  // which minimizes the process count.  The embedder can choose to override
  // this if there is a reason to avoid the reuse.
  virtual bool ShouldEmbeddedFramesTryToReuseExistingProcess(
      RenderFrameHost* outermost_main_frame);

  // Returns whether a process that no longer has active RenderFrameHosts (or
  // other reasons to be kept alive) can safely exit. This should return true,
  // unless the embedder cannot easily handle a process exit in non-live frames.
  virtual bool ShouldAllowNoLongerUsedProcessToExit();

  // Called when a SiteInstance is first associated with both a process and a
  // site. SiteInstances may be created with or without a site, and they may
  // get a process before or after their site is set. This call is only
  // dispatched when both the site and the process are set. Note that this may
  // get called after some navigations have already committed in the process,
  // if those earlier navigations did not set a site (e.g., about:blank) but a
  // subsequent navigation does.
  virtual void SiteInstanceGotProcessAndSite(SiteInstance* site_instance) {}

  // Returns true if for the navigation from |current_effective_url| to
  // |destination_effective_url| in |site_instance|, a new SiteInstance and
  // BrowsingInstance should be created (even if we are in a process model that
  // doesn't usually swap.) This forces a process swap and severs script
  // connections with existing tabs.
  virtual bool ShouldSwapBrowsingInstancesForNavigation(
      SiteInstance* site_instance,
      const GURL& current_effective_url,
      const GURL& destination_effective_url);

  // Returns true if error page should be isolated in its own process.
  virtual bool ShouldIsolateErrorPage(bool in_main_frame);

  // Allows the embedder to programmatically provide some origins that should be
  // opted into --isolate-origins mode of Site Isolation.
  virtual std::vector<url::Origin> GetOriginsRequiringDedicatedProcess();

  // Allows the embedder to programmatically take action before the site is
  // computed. |url| should be the full URL that is being navigated to.
  virtual void WillComputeSiteForNavigation(BrowserContext* browser_context,
                                            const GURL& url) {}

  // Allows the embedder to programmatically control whether the
  // --site-per-process mode of Site Isolation should be used.  Note that
  // returning true here will only take effect if ShouldDisableSiteIsolation()
  // below returns false.
  //
  // Note that for correctness, the same value should be consistently returned.
  // See also https://crbug.com/825369
  virtual bool ShouldEnableStrictSiteIsolation();

  // Determines whether Origin Isolation is overridden by either a user choice
  // or enterprise policy. Note that returning true here will override the
  // return value from ShouldDisableOriginIsolation(). Returns std::nullopt if
  // there is no overridden value.
  virtual std::optional<bool> GetOverrideValueForOriginKeyedProcesses();

  // Allows the embedder to programmatically control whether Site Isolation
  // should be disabled.  Note that this takes precedence over
  // ShouldEnableStrictSiteIsolation() if both return true.
  // `site_isolation_mode` specifies the site isolation mode to check; this
  // allows strict site isolation and partial site isolation to be disabled
  // according to different policies (e.g., different memory thresholds) on
  // Android.
  //
  // Note that for correctness, the same value should be consistently returned.
  virtual bool ShouldDisableSiteIsolation(
      SiteIsolationMode site_isolation_mode);

  // Allows the embedder to programmatically control whether the origin-keyed
  // processes by default feature should be disabled. Note that this is ignored
  // if GetOverrideValueForOriginKeyedProcesses() returns true.
  virtual bool ShouldDisableOriginIsolation();

  // Retrieves names of any additional site isolation modes from the embedder
  // for `browser_context`.
  virtual std::vector<std::string> GetAdditionalSiteIsolationModes(
      BrowserContext* browser_context);

  // Called when a new dynamic isolated origin was added in |context|, and the
  // origin desires to be persisted across restarts, to give the embedder an
  // opportunity to save this isolated origin to disk.
  virtual void PersistIsolatedOrigin(
      BrowserContext* context,
      const url::Origin& origin,
      ChildProcessSecurityPolicy::IsolatedOriginSource source) {}

  // Returns true if the given URL needs be loaded with the "isolated
  // application" isolation level. COOP/COEP headers must also be properly set
  // in order to enable the application isolation level.
  virtual bool ShouldUrlUseApplicationIsolationLevel(
      BrowserContext* browser_context,
      const GURL& url);

  // Returns true if `site_url` (the `SiteInstance` site URL) should use a Top
  // Chrome WebUI renderer process (see
  // `RenderProcessHost::IsForTopChromeWebUI()`). Used when creating a renderer
  // process and when deciding whether a generic spare renderer may be adopted.
  // Returns false by default.
  virtual bool ShouldUseTopChromeWebUIProcess(const GURL& site_url);

  // Returns true if the given `render_frame_host` is allowed to use MojoJS
  // bindings.
  virtual bool ShouldAllowMojoJsBindingsForFrame(
      RenderFrameHost& render_frame_host);

  // Returns whether the application running in the |render_frame_host| is
  // allowed to automatically capture all screens by using the
  // getAllScreensMedia API.
  virtual bool IsMultiCaptureAllowed(
      content::RenderFrameHost* render_frame_host);

  // Returns whether video capture is allowed for the given `origin` while the
  // screen is locked (e.g. for SAML authentication on ChromeOS lock screen).
  // This is called on the UI thread.
  virtual bool IsVideoCaptureAllowedWhileScreenLocked(
      const url::Origin& origin);

  // Returns the WebContents associated with the given window if it is allowed
  // to expose a capture handle. Returns nullptr otherwise.
  virtual content::WebContents* GetWebContentsFromWindowIfCaptureHandleAllowed(
      gfx::NativeWindow window);

  // Allow the embedder to control the maximum renderer process count. Only
  // applies if it is set to a non-zero value.  Once this limit is exceeded,
  // existing processes will be reused whenever possible.
  virtual size_t GetMaxRendererProcessCountOverride();

  // Allows the embedder to limit the number of renderer processes per shard in
  // `browser_context` (see BrowserContext::SetSitesForEmbedderShard()). Only
  // processes that are not locked to a site count towards the limit. Only
  // applies if it is set to a non-zero value. Once a shard reaches the limit,
  // existing processes will be reused whenever possible.
  virtual size_t GetMaxRendererProcessCountPerShardOverride(
      BrowserContext* browser_context);

  // Indicates whether a file path should be accessible via file URL given a
  // request from a browser context which lives within |profile_path|.
  //
  // On POSIX platforms, |absolute_path| is the path after resolving all
  // symboling links. On Windows, if the file URL is a shortcut,
  // IsFileAccessAllowed will be called twice: Once for the shortcut, which is
  // treated like a redirect, and once for the destination path after following
  // the shortcut, assuming access to the shortcut path was allowed.
  virtual bool IsFileAccessAllowed(const base::FilePath& path,
                                   const base::FilePath& absolute_path,
                                   const base::FilePath& profile_path);

  // Indicates whether to force the MIME sniffer to sniff file URLs for HTML.
  // By default, disabled. May be called on either the UI or IO threads.
  // See https://crbug.com/777737
  virtual bool ForceSniffingFileUrlsForHtml();

  // Allows the embedder to pass extra command line flags.
  // switches::kProcessType will already be set at this point.
  virtual void AppendExtraCommandLineSwitches(base::CommandLine* command_line,
                                              int child_process_id) {}

  // Returns a client GUID used for virus scanning.
  virtual std::string GetApplicationClientGUIDForQuarantineCheck();

  // Gets a callback which can connect to a Quarantine Service instance if
  // available.
  virtual download::QuarantineConnectionCallback
  GetQuarantineConnectionCallback();

  // Returns the locale used by the application.
  // This is called on the UI and IO threads.
  virtual base::i18n::LanguageTag GetApplicationLocale();

  // Returns a comma-separate list of language codes, in order of preference.
  // The legacy "accept-language" header is not affected by this setting (see
  // |ConfigureNetworkContextParams()| below).
  // (Not called GetAcceptLanguages so it doesn't clash with win32).
  virtual std::string GetAcceptLangs(BrowserContext* context);

  // Returns the default favicon.
  virtual gfx::ImageSkia GetDefaultFavicon();

  // Returns the fully qualified path to the log file name, or an empty path.
  // This function is used by the sandbox to allow write access to the log.
  virtual base::FilePath GetLoggingFileName(
      const base::CommandLine& command_line);

  // Allows the embedder to control if a service worker with the given
  // `storage_key` is allowed at the given `scope` and can be accessed from
  // `site_for_cookies` and `top_frame_origin`. `site_for_cookies` is used to
  // determine whether the request is done in a third-party context.
  // `top_frame_origin` is used to check if any content_setting affects this
  // request. Only calls that are made within the context of a tab can provide a
  // proper `top_frame_origin`, otherwise the scope of the service worker is
  // used. This function is called whenever an attempt is made to create or
  // access the persistent state of the registration, or to start the service
  // worker.
  //
  // If non-empty, `script_url` is the script of the service worker that is
  // attempted to be registered or started. If it's empty, an attempt is being
  // made to access the registration but there is no specific service worker in
  // the registration being acted on.
  //
  // This is called on the UI thread.
  virtual AllowServiceWorkerResult AllowServiceWorker(
      const GURL& scope,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const blink::StorageKey& storage_key,
      const GURL& script_url,
      BrowserContext* context);

  // Returns true if the service worker associated with the given `scope` may be
  // deleted. This can return false if the service worker is tied to another
  // service that fundamentally should not be allowed to be removed (today, this
  // is limited to extensions).
  virtual bool MayDeleteServiceWorkerRegistration(
      const GURL& scope,
      BrowserContext* browser_context);

  // Returns true if the content layer should attempt to update the service
  // worker associated with the given `scope`. This can return false if the
  // service worker is tied to another service that handles the update flow
  // (today, this is limited to extensions).
  virtual bool ShouldTryToUpdateServiceWorkerRegistration(
      const GURL& scope,
      BrowserContext* browser_context);

  // Allow the embedder to control if a Shared Worker can be connected from a
  // given tab.
  // This is called on the UI thread.
  virtual bool AllowSharedWorker(
      const GURL& worker_url,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const std::string& name,
      const blink::StorageKey& storage_key,
      const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
      BrowserContext* context,
      int render_process_id,
      int render_frame_id);

  // Allow the embedder to control if a page/worker with |scheme| URL can create
  // a cross-origin shared workers.
  virtual bool DoesSchemeAllowCrossOriginSharedWorker(
      const std::string& scheme);

  // Allows the embedder to control whether Signed HTTP Exchanges (SXG) can be
  // loaded. This is called on the UI thread.
  virtual bool AllowSignedExchange(BrowserContext* context);

  // Allows the embedder to control whether Compression Dictionary Transport
  // feature can be used. This is called on the UI thread.
  virtual bool AllowCompressionDictionaryTransport(BrowserContext* context);

  // Allow to make ServiceWorker to control srcdoc iframe.
  // https://github.com/w3c/ServiceWorker/issues/765
  virtual bool AllowServiceWorkerToControlSrcdocIframe(BrowserContext* context);

  // Allow to apply the fix to make SharedWorker with a blob URL inherit a
  // ServiceWorker controller, which is aligned with the specification.
  // https://w3c.github.io/ServiceWorker/#control-and-use-worker-client.
  virtual bool AllowSharedWorkerBlobURLFix(BrowserContext* context);

  // Return whether data: URL web workers should have opaque origins.
  virtual bool IsDataUrlInWebWorkerOpaqueOriginEnabled(BrowserContext* context);

  // Allow the shared worker to have extended lifetime.
  virtual bool AllowSharedWorkerExtendedLifetime(BrowserContext* context);

  virtual bool IsDataSaverEnabled(BrowserContext* context);

  // Returns whether pinch-to-zoom is allowed for the given BrowserContext.
  // Defaults to true.
  virtual bool IsPinchToZoomAllowed(BrowserContext* context);

  // Updates the given prefs for Service Worker and Shared Worker. The prefs
  // are to be sent to the renderer process when a worker is created. Note that
  // We don't use this method for Dedicated Workers as they inherit preferences
  // from their closest ancestor frame.
  // Note: You probably want to call `UpdateRendererPreferencesForWorkerHelper`
  // to ensure proper content-specific overrides are applied.
  virtual void UpdateRendererPreferencesForWorker(
      BrowserContext* browser_context,
      blink::RendererPreferences* out_prefs);

  // Requests access to |files| in order to be sent to |destination_url|.
  // |continuation_callback| is called with a token that should be held until
  // `open()` operation on the files is finished.
  virtual void RequestFilesAccess(
      const std::vector<base::FilePath>& files,
      const GURL& destination_url,
      base::OnceCallback<void(file_access::ScopedFileAccess)>
          continuation_callback);

  // Requests platform-specific (OS-level) local network permission.
  // The `callback` will be invoked with true if granted, or false otherwise.
  virtual void RequestPlatformLocalNetworkPermission(
      WebContents& web_contents,
      base::OnceCallback<void(bool)> callback);

  // Allow the embedder to control if access to file system by a shared worker
  // is allowed.
  virtual void AllowWorkerFileSystem(
      const GURL& url,
      BrowserContext* browser_context,
      const std::vector<GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key,
      base::OnceCallback<void(bool)> callback);

  // Allow the embedder to control if access to IndexedDB by a shared worker
  // is allowed.
  virtual bool AllowWorkerIndexedDB(
      const GURL& url,
      BrowserContext* browser_context,
      const std::vector<GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key);

  // Allow the embedder to control if access to Web Locks by a shared worker
  // is allowed.
  virtual bool AllowWorkerWebLocks(
      const GURL& url,
      BrowserContext* browser_context,
      const std::vector<GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key);

  // Allow the embedder to control whether a service worker may write to the
  // system clipboard. Defaults to false: content/ has no notion of which
  // workers are privileged, so a grant has to come from the embedder.
  virtual bool AllowWorkerWriteToClipboard(const url::Origin& origin,
                                           BrowserContext* browser_context);

  // Allow the embedder to control if access to CacheStorage by a shared worker
  // is allowed.
  virtual bool AllowWorkerCacheStorage(
      const GURL& url,
      BrowserContext* browser_context,
      const std::vector<GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key);

  // Returns whether |destination_origin| can receive beacons sent through
  // window.fence.reportEvent() or automatic beacons. The reporting destination
  // is required to be attested for Protected Audience.
  virtual bool IsPrivacySandboxReportingDestinationAttested(
      content::BrowserContext* browser_context,
      const url::Origin& destination_origin);

  // Returns whether cookies should be allowed for requests to `url`, fetched
  // from contexts whose storage is keyed on `storage_key`.
  // The `web_contents` parameter should be `nullptr` for requests coming from
  // ServiceWorkers, otherwise set to the WebContents instance that is making
  // the request. The `browser_context` parameter must not be `nullptr`.
  virtual bool IsFullCookieAccessAllowed(
      content::BrowserContext* browser_context,
      content::WebContents* web_contents,
      const GURL& url,
      const blink::StorageKey& storage_key,
      net::CookieSettingOverrides overrides);

  // Returns whether prefetch with service worker is allowed for the profile in
  // a given context.
  virtual bool IsPrefetchWithServiceWorkerAllowed(
      content::BrowserContext* browser_context);

  // Allow ServiceWorkerAutoPreload.
  // https://github.com/WICG/service-worker-auto-preload
  virtual bool IsServiceWorkerAutoPreloadAllowed(BrowserContext* context);

  // Returns whether the synthetic response with service worker is allowed for
  // the profile in a given context and URL. Not all URLs are actually invoke
  // synthetic response. The opt-in from the server is required to invoke the
  // feature.
  virtual bool IsServiceWorkerSyntheticResponseAllowed(
      content::BrowserContext* browser_context,
      const GURL& url);

  // Returns whether third-party cookies are allowed by default.
  //
  // The `web_contents` parameter should be `nullptr` for requests coming from
  // ServiceWorkers, otherwise set to the WebContents instance that is making
  // the request. The `browser_context` parameter must not be `nullptr`.
  virtual bool AreThirdPartyCookiesGenerallyAllowed(
      content::BrowserContext* browser_context,
      content::WebContents* web_contents);

  // Prewarms the ServiceWorker registration of the DefaultSearchEngine (DSE) by
  // prefetching it from the database.
  virtual void PrewarmServiceWorkerRegistrationForDSE(
      BrowserContext* browser_context,
      ServiceWorkerContext& service_worker_context);

  // Returns the script injection policy for a page at `url`.
  virtual blink::mojom::ScriptInjectionPolicy GetScriptInjectionPolicy(
      BrowserContext* browser_context,
      const GURL& url);

  // Allows the embedder to implement policy for whether an SCT auditing report
  // should be sent.
  virtual bool CanSendSCTAuditingReport(BrowserContext* browser_context);

  // Notification that a new SCT auditing report has been sent.
  virtual void OnNewSCTAuditingReportSent(BrowserContext* browser_context) {}

  // Allows the embedder to override the LocationProvider implementation.
  // Return nullptr to indicate the default one for the platform should be
  // created. This is used by Qt, see
  // https://bugs.chromium.org/p/chromium/issues/detail?id=725057#c7
  virtual std::unique_ptr<device::LocationProvider>
  OverrideSystemLocationProvider();

  // Returns a SharedURLLoaderFactory attached to the system network context.
  // Must be called on the UI thread. The default implementation returns
  // nullptr.
  virtual scoped_refptr<network::SharedURLLoaderFactory>
  GetSystemSharedURLLoaderFactory();

  // Returns the system network context. This shouldn't be used to create a
  // URLLoaderFactory, instead use GetSystemSharedURLLoaderFactory(). Must be
  // called on the UI thread. The default implementation returns nullptr.
  virtual network::mojom::NetworkContext* GetSystemNetworkContext();

  // Allows an embedder to provide a Google API Key to use for network
  // geolocation queries.
  // * May be called from any thread.
  // * Default implementation returns empty string, meaning send no API key.
  virtual std::string GetGeolocationApiKey();

  // Returns the global BrowserProcessPlatformParts'
  // GeolocationSystemPermissionManager on supported operating systems and
  // returns nullptr otherwise. For tests this should return a
  // FakeGeolocationSystemPermissionManager with the
  // LocationSystemPermissionStatus set to allow.
  virtual device::GeolocationSystemPermissionManager*
  GetGeolocationSystemPermissionManager();

#if BUILDFLAG(IS_WIN)
  // Returns true if activating the camera might show a system
  // permission prompt.
  virtual bool SystemMayPromptForVideoCapture();
#endif

#if BUILDFLAG(IS_ANDROID)
  // Allows an embedder to decide whether to use the GmsCoreLocationProvider.
  virtual bool ShouldUseGmsCoreGeolocationProvider();
#endif

  // Allows the embedder to provide a storage partition configuration for a
  // site. A storage partition configuration includes a domain of the embedder's
  // choice, an optional name within that domain, and whether the partition is
  // in-memory only.
  virtual StoragePartitionConfig GetStoragePartitionConfigForSite(
      BrowserContext* browser_context,
      const GURL& site);

  // Allows the embedder to provide settings that determine if generated code
  // can be cached and the amount of disk space used for caching generated code.
  virtual GeneratedCodeCacheSettings GetGeneratedCodeCacheSettings(
      BrowserContext* context);

  // Gets the metrics appropriate hostname for a given WebUI URL for code cache
  // metrics. Returns an empty string if no relevant mapping has been defined.
  // Called from the GeneratedCodeCache thread.
  virtual std::string GetWebUIHostnameForCodeCacheMetrics(
      const GURL& webui_url) const;

  // Informs the embedder that a certificate error has occurred. If
  // |overridable| is true and if |strict_enforcement| is false, the user
  // can ignore the error and continue. The embedder can call the callback
  // asynchronously.
  virtual void AllowCertificateError(
      WebContents* web_contents,
      int cert_error,
      const net::SSLInfo& ssl_info,
      const GURL& request_url,
      bool is_primary_main_frame_request,
      bool strict_enforcement,
      base::OnceCallback<void(CertificateRequestResultType)> callback);

  // Returns true if all requests with certificate errors should be blocked
  // for a given |main_frame_url|, regardless of any other security settings.
  virtual bool ShouldDenyRequestOnCertificateError(const GURL main_frame_url);

  // Selects a SSL client certificate and returns it to the |delegate|. Note:
  // |delegate| may be called synchronously or asynchronously.
  //
  // Returns a callback that cancels the UI element corresponding to this
  // request. The callback should expect to be invoked on the UI thread. The
  // callback may be null. The callback is not required to be invoked.
  // `web_contents` may be null if the requestor was called from something
  // without an associated WebContents, like a service worker. In this case, UI
  // should not be shown, but a certificate may still be provided (such as when
  // the certificate is auto-selected by policy). `process_id` corresponds to
  // the ID of the renderer process initiating the request. It is null if the
  // initiating renderer is unknown, or if the request was initiated by the
  // browser process.
  virtual base::OnceClosure SelectClientCertificate(
      BrowserContext* browser_context,
      ChildProcessId process_id,
      WebContents* web_contents,
      net::SSLCertRequestInfo* cert_request_info,
      net::ClientCertIdentityList client_certs,
      std::unique_ptr<ClientCertificateDelegate> delegate);

  // Returns a class to get notifications about media event. The embedder can
  // return nullptr if they're not interested.
  virtual MediaObserver* GetMediaObserver();

  // Returns a class to observe usage of features. The embedder can return
  // nullptr if they're not interested. The returned FeatureObserverClient must
  // stay alive until BrowserMainParts::PostDestroyThreads() is called and
  // threads are destroyed.  Its interface will always be called from the same
  // sequence.
  virtual FeatureObserverClient* GetFeatureObserverClient();

  // Returns true if the given render frame host is allowed to bypass the popup
  // blocker.
  virtual bool IsPopupBypassAllowed(RenderFrameHost* render_frame_host);

  // Returns true if the given render frame host is allowed to use the
  // Unbounded Element API (for example, specific component extensions).
  virtual bool IsUnboundedElementAllowed(RenderFrameHost* render_frame_host);

  // Returns true if `subframe` is allowed to escape the viewport bounds of an
  // unprivileged `outermost_main_frame` when using the Unbounded Element API
  // (for example, an allowlisted component extension subframe embedded in a
  // trusted top-level origin).
  virtual bool IsUnboundedElementEscapingAllowed(
      RenderFrameHost* subframe,
      RenderFrameHost* outermost_main_frame);

  // Returns true if subframes of a privileged outermost main frame with the
  // given `origin` may use the non-privileged Unbounded Element API (subject
  // to permissions policy).
  // TODO(crbug.com/571879162): Remove this temporary allowlist.
  virtual bool IsUnboundedElementAllowedForSubframesOf(
      const url::Origin& origin);

  // Returns true if the given page is allowed to open a window of the given
  // type. If true is returned, |no_javascript_access| will indicate whether
  // the window that is created should be scriptable/in the same process.
  // This is called on the UI thread.
  virtual bool CanCreateWindow(
      RenderFrameHost* opener,
      const GURL& opener_url,
      const GURL& opener_top_level_frame_url,
      const url::Origin& source_origin,
      content::mojom::WindowContainerType container_type,
      const GURL& target_url,
      const Referrer& referrer,
      const std::string& frame_name,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& features,
      bool user_gesture,
      bool opener_suppressed,
      bool* no_javascript_access);

  // Allows the embedder to return a delegate for the SpeechRecognitionManager.
  // The delegate will be owned by the manager. It's valid to return nullptr.
  virtual SpeechRecognitionManagerDelegate*
  CreateSpeechRecognitionManagerDelegate();

  // Allows the embedder to create a ModelBrokerClient.
  virtual std::unique_ptr<optimization_guide::ModelBrokerClient>
  CreateModelBrokerClient(BrowserContext* browser_context);

  // Returns whether on-device speech recognition is available.
  virtual media::mojom::AvailabilityStatus
  GetOnDeviceSpeechRecognitionAvailabilityStatus(
      BrowserContext* context,
      const std::string& language,
      media::mojom::SpeechRecognitionQuality quality);

#if BUILDFLAG(IS_CHROMEOS)
  // Allows the embedder to return a delegate for the TtsController.
  virtual TtsControllerDelegate* GetTtsControllerDelegate();
#endif

  // Applies policy-dictated changes to the manifest that was loaded from the
  // provided `render_frame_host`, or returns `std::nullopt` if no override
  // applies. Any returned `blink::Manifest` must have the same `GetOrigin()` as
  // `manifest`.
  virtual std::optional<blink::Manifest> MaybeOverrideManifest(
      RenderFrameHost* render_frame_host,
      const blink::Manifest& manifest);

  // Allows the embedder to return a TTS platform implementation.
  virtual TtsPlatform* GetTtsPlatform();

#if !BUILDFLAG(IS_ANDROID)
  // Allows the embedder to return a DirectSocketsDelegate
  // implementation.
  virtual DirectSocketsDelegate* GetDirectSocketsDelegate();
#endif

  // Called by WebContents to override the web preferences that are used by
  // the renderer. The content layer will add its own settings, and then it's up
  // to the embedder to update it if it wants. `main_frame_site` is the
  // `SiteInstance` of the closest main frame. This can be called on inner frame
  // trees, and `main_frame_site` will not match the primary main frame's site.
  virtual void OverrideWebPreferences(WebContents* web_contents,
                                      SiteInstance& main_frame_site,
                                      blink::web_pref::WebPreferences* prefs) {}

  // Similar to OverrideWebPreferences, but is only called after navigations.
  // Some attributes in WebPreferences might need their values updated after
  // navigation, and this method will give the opportunity for the embedder to
  // update them. Returns true if some values in `prefs` changed due to embedder
  // override.
  virtual bool OverrideWebPreferencesAfterNavigation(
      WebContents* web_contents,
      SiteInstance& main_frame_site,
      blink::web_pref::WebPreferences* prefs);

  // Called by `WebContents` when its `ColorProviderSource` or the web instance
  // of the `NativeTheme` change. Returns whether the web preferences for
  // `web_contents` may be out of date as a result, which will trigger
  // recomputation. This can be used as an alternative to monitoring this state
  // directly and calling `OnWebPreferencesChanged()` on the `WebContents` when
  // items of interest change, to avoid duplicate updates. Note that calling
  // `OnWebPreferencesChanged()` is still necessary if state outside the above
  // items changes.
  virtual bool WebPreferencesNeedUpdateForColorRelatedStateChanges(
      WebContents& web_contents,
      const SiteInstance& main_frame_site) const;

  // Returns the forced-colors palette for `web_contents`.
  virtual ui::ColorProviderKey::ForcedColors GetForcedColorsForWebContents(
      WebContents& web_contents) const;

  // Returns whether `WebContents` should initialize font-related
  // `RendererPreferences` from system settings. Defaults to true.
  virtual bool ShouldUpdateFontRendererPreferencesFromSystemSettings() const;

  // Notifies that BrowserURLHandler has been created, so that the embedder can
  // optionally add their own handlers.
  virtual void BrowserURLHandlerCreated(BrowserURLHandler* handler) {}

  // Returns the default download directory.
  // This can be called on any thread.
  virtual base::FilePath GetDefaultDownloadDirectory();

  // Returns the default filename used in downloads when we have no idea what
  // else we should do with the file.
  virtual std::string GetDefaultDownloadName();

  // Returns the path to the browser shader disk cache root.
  virtual base::FilePath GetShaderDiskCacheDirectory();

  // Returns the path to the shader disk cache root for shaders generated by
  // skia.
  virtual base::FilePath GetGrShaderDiskCacheDirectory();

  // Returns the path to the shader disk cache root for shaders generated by
  // graphite dawn.
  virtual base::FilePath GetGraphiteDawnDiskCacheDirectory();

  // Returns the path to the GPU persistent cache root.
  virtual base::FilePath GetGPUPersistentCacheDirectory();

  // Returns the path to the net log default directory.
  virtual base::FilePath GetNetLogDefaultDirectory();

  // Returns the path to the First-Party Sets directory.
  virtual base::FilePath GetFirstPartySetsDirectory();

  // Returns the path to Local Traces directory.
  virtual std::optional<base::FilePath> GetLocalTracesDirectory();

  // Returns an implementation of a file selecition policy. Can return null.
  virtual std::unique_ptr<ui::SelectFilePolicy> CreateSelectFilePolicy(
      WebContents* web_contents);

  // Returns additional allowed scheme set which can access files in
  // FileSystem API.
  virtual void GetAdditionalAllowedSchemesForFileSystem(
      std::vector<std::string>* additional_schemes) {}

  // |schemes| is a return value parameter that gets an allowlist of schemes
  // that should bypass the Is Privileged Context check.
  // See http://www.w3.org/TR/powerful-features/#settings-privileged
  virtual void GetSchemesBypassingSecureContextCheckAllowlist(
      std::set<std::string>* schemes) {}

  // Returns auto mount handlers for URL requests for FileSystem APIs.
  virtual void GetURLRequestAutoMountHandlers(
      std::vector<storage::URLRequestAutoMountHandler>* handlers) {}

  // Returns additional file system backends for FileSystem API.
  // |browser_context| is needed in the additional FileSystemBackends.
  // It has mount points to create objects returned by additional
  // FileSystemBackends, and SpecialStoragePolicy for permission granting.
  virtual void GetAdditionalFileSystemBackends(
      BrowserContext* browser_context,
      const base::FilePath& storage_partition_path,
      std::vector<std::unique_ptr<storage::FileSystemBackend>>*
          additional_backends) {}

  // Creates a new DevToolsManagerDelegate. It's valid to return nullptr.
  virtual std::unique_ptr<content::DevToolsManagerDelegate>
  CreateDevToolsManagerDelegate();

  // Stores the new expiration time up until which events related to |service|
  // can still be logged. |service| is the int value of the
  // DevToolsBackgroundService enum. |expiration_time| can be null, denoting
  // that nothing should be recorded any more.
  virtual void UpdateDevToolsBackgroundServiceExpiration(
      BrowserContext* browser_context,
      int service,
      base::Time expiration_time);

  // Returns a mapping from a background service to the time up until which
  // recording the background service's events is still allowed.
  virtual base::flat_map<int, base::Time>
  GetDevToolsBackgroundServiceExpirations(BrowserContext* browser_context);

  // Returns the delay to create a new spare renderer after the previous spare
  // renderer is taken by `site_url`. This is used to avoid potential resource
  // contention.
  // If `delay` is nullopt, the spare renderer will be created immediately.
  virtual std::optional<base::TimeDelta> GetSpareRendererDelayForSiteURL(
      const GURL& site_url);

  // Creates a new TracingDelegate. The caller owns the returned value.
  virtual std::unique_ptr<TracingDelegate> CreateTracingDelegate();

  // Whether system-wide performance trace collection using the external system
  // tracing service is enabled.
  virtual bool IsSystemWideTracingEnabled();

  // Allows to register browser interfaces exposed through the
  // RenderProcessHost. Note that interface factory callbacks added to
  // |registry| will by default be run immediately on the IO thread, unless a
  // task runner is provided.
  virtual void ExposeInterfacesToRenderer(
      service_manager::BinderRegistry* registry,
      blink::AssociatedInterfaceRegistry* associated_registry,
      RenderProcessHost* render_process_host) {}

  // Allows to register browser interfaces exposed through the
  // BrowserChildProcessHost. Note that interface factory callbacks added to
  // `map` will by default be run immediately on the IO thread, unless a task
  // runner is provided.
  virtual void ExposeInterfacesToChild(
      mojo::BinderMapWithContext<BrowserChildProcessHost*>* map) {}

  // Called to bind additional frame-bound media interfaces to the renderer.
  virtual void BindMediaServiceReceiver(RenderFrameHost* render_frame_host,
                                        mojo::GenericPendingReceiver receiver) {
  }

  // The Media Service can run in many different types of configurations
  // (typically in the GPU process or its own isolated process), but some
  // clients want an additional dedicated instance to use for specific
  // operations (e.g. for rendering protected content). Clients should override
  // this to create such an instance, and return a bound Remote to control it.
  // See MediaInterfaceProxy and MediaInterfaceFactoryHolder for usage.
  virtual mojo::Remote<media::mojom::MediaService> RunSecondaryMediaService();

  // Allows to register browser interfaces exposed through the RenderFrameHost.
  // This mechanism will replace interface registries and binders used for
  // handling InterfaceProvider's GetInterface() calls (see crbug.com/718652).
  virtual void RegisterBrowserInterfaceBindersForFrame(
      RenderFrameHost* render_frame_host,
      mojo::BinderMapWithContext<RenderFrameHost*>* map) {}

  // Allows the embedder to control when Mojo interface binders are run for a
  // frame that is in a managed mode, such as prerendering.
  //
  // Prerender2 limits inactivated pages' capabilities by controlling when to
  // bind Mojo interfaces. See content/browser/preloading/prerender/README.md
  // for more about capability control.
  //
  // The embedder can add entries to `policy_map` for interfaces that it
  // registers in `RegisterBrowserInterfaceBindersForFrame()` and
  // `RegisterAssociatedInterfaceBindersForRenderFrameHost ()`. It should not
  // change or remove existing entries.
  //
  // This function is called at most once, when the first RenderFrameHost is
  // created for prerendering a page that is same-origin to the page that
  // triggered the prerender.
  virtual void RegisterMojoBinderPoliciesForSameOriginPrerendering(
      MojoBinderPolicyMap& policy_map) {}

  // Allows to register browser interfaces which are exposed to a service worker
  // execution context.
  virtual void RegisterBrowserInterfaceBindersForServiceWorker(
      BrowserContext* browser_context,
      const ServiceWorkerVersionBaseInfo& service_worker_version_info,
      mojo::BinderMapWithContext<const ServiceWorkerVersionBaseInfo&>* map) {}

  // Allows the embedder to register browser channel-associated interfaces that
  // are exposed through the ServiceWorker. `service_worker_version_info`
  // contains the information to uniquely identify the service worker instance.
  // `associated_registry` contains interfaces provided by the browser.
  virtual void RegisterAssociatedInterfaceBindersForServiceWorker(
      const ServiceWorkerVersionBaseInfo& service_worker_version_info,
      blink::AssociatedInterfaceRegistry& associated_registry) {}

  // Allows the embedder to register per-WebUI interface brokers that are used
  // for handling Mojo.bindInterface in WebUI JavaScript.
  //
  // The exposed interfaces are grouped by the WebUI controller type. For any
  // given WebUI page, only the interfaces corresponding to its controller type
  // will be exposed.
  virtual void RegisterTrustedWebUIInterfaceBrokers(
      WebUIBrowserInterfaceBrokerRegistry& registry) {}
  virtual void RegisterUntrustedWebUIInterfaceBrokers(
      WebUIBrowserInterfaceBrokerRegistry& registry) {}

  // Allows the embedder to register browser channel-associated interfaces that
  // are exposed through the RenderFrameHost.
  virtual void RegisterAssociatedInterfaceBindersForRenderFrameHost(
      RenderFrameHost& render_frame_host,
      blink::AssociatedInterfaceRegistry& associated_registry);

  // Handles an unhandled incoming interface binding request from the GPU
  // process. Called on the IO thread.
  virtual void BindGpuHostReceiver(mojo::GenericPendingReceiver receiver) {}

  // Handles an unhandled incoming interface binding request from a Utility
  // process. Called on the IO thread.
  virtual void BindUtilityHostReceiver(const std::string& service_name,
                                       mojo::GenericPendingReceiver receiver) {}

  // Called on the main thread to handle an unhandled interface receiver binding
  // request from a render process. See |RenderThread::BindHostReceiver()|.
  virtual void BindHostReceiverForRenderer(
      RenderProcessHost* render_process_host,
      mojo::GenericPendingReceiver receiver) {}

  // Allows an embedder to provide its own ControllerPresentationServiceDelegate
  // implementation. Returns nullptr if unavailable.
  virtual ControllerPresentationServiceDelegate*
  GetControllerPresentationServiceDelegate(WebContents* web_contents);

  // Allows an embedder to provide its own ReceiverPresentationServiceDelegate
  // implementation. Returns nullptr if unavailable. Only WebContents created
  // for offscreen presentations should be passed to this API. The WebContents
  // must belong to an incognito profile.
  virtual ReceiverPresentationServiceDelegate*
  GetReceiverPresentationServiceDelegate(WebContents* web_contents);

  // Add or remove an observer for presentations associated with `web_contents`.
  virtual void AddPresentationObserver(PresentationObserver* observer,
                                       WebContents* web_contents);
  virtual void RemovePresentationObserver(PresentationObserver* observer,
                                          WebContents* web_contents);

  // Allows programmatic opening of a new tab/window without going through
  // another WebContents. For example, from a Worker. |site_instance|
  // describes the context initiating the navigation. |callback| will be
  // invoked with the appropriate WebContents* when available.
  virtual void OpenURL(SiteInstance* site_instance,
                       const OpenURLParams& params,
                       base::OnceCallback<void(WebContents*)> callback);

  // Allows the embedder to register one or more NavigationThrottles for the
  // navigation indicated by |navigation_handle|.  A NavigationThrottle is used
  // to control the flow of a navigation on the UI thread. The embedder is
  // guaranteed that the throttles will be executed in the order they were
  // provided. NavigationThrottles are run only for document loading
  // navigations; they are specifically not run for page activating navigations
  // such as prerender activation and back-forward cache restores or for
  // navigations that don't use a URLLoader like same-document navigations.
  virtual void CreateThrottlesForNavigation(
      NavigationThrottleRegistry& registry);

  // Allows the embedder to register NavigationThrottles for a navigation that
  // commits without a URL loader (e.g. about:blank, about:srcdoc, other
  // empty-document schemes, and same-document navigations). Such navigations
  // do not go through CreateThrottlesForNavigation(); a throttle that wants to
  // observe them (via NavigationThrottle::WillCommitWithoutUrlLoader()) must be
  // registered here. The default implementation adds nothing.
  virtual void CreateThrottlesForCommitWithoutUrlLoader(
      NavigationThrottleRegistry& registry);

  // Allows the embedder to register one or more CommitDeferringConditions for
  // the navigation indicated by |navigation_handle|. A
  // CommitDeferringCondition is used to delay committing a navigation until an
  // embedder-defined condition is met. Similar to NavigationThrottles,
  // CommitDeferringConditions are not used in navigations that don't use a
  // URLLoader, like same-document navigations. Unlike NavigationThrottles,
  // CommitDeferringConditions are also run on page activating navigations such
  // as prerender activation and back-forward cache restores.
  virtual std::vector<std::unique_ptr<CommitDeferringCondition>>
  CreateCommitDeferringConditionsForNavigation(
      NavigationHandle* navigation_handle,
      content::CommitDeferringCondition::NavigationType type);

  // Allows the embedder to register one or more
  // `ProcessSelectionDeferringCondition` for the navigation indicated by
  // `navigation_handle`.
  virtual std::vector<std::unique_ptr<ProcessSelectionDeferringCondition>>
  CreateProcessSelectionDeferringConditionsForNavigation(
      NavigationHandle& navigation_handle);

  // Called in `NavigationRequest::WillStartRequest()` when no upfront
  // `NavigationUIData` was supplied for the navigation, to get opaque data the
  // embedder wants to see passed to the corresponding `NavigationURLLoader`.
  // Not called if upfront `NavigationUIData` was already provided (in which
  // case `NavigationUIData::PopulateFromNavigationHandle()` is called in
  // `NavigationRequest::StartNavigation()` instead) or if the navigation does
  // not require a `NavigationURLLoader`.
  virtual std::unique_ptr<NavigationUIData> GetNavigationUIData(
      NavigationHandle* navigation_handle);

  // Allows the embedder to provide its own AudioManager implementation.
  // If this function returns nullptr, a default platform implementation
  // will be used.
  virtual std::unique_ptr<media::AudioManager> CreateAudioManager(
      media::AudioLogFactory* audio_log_factory);

  // The ScreenEnumerator object can be used to query all attached screens
  // at once. This function should be called on the IO thread.
  virtual std::unique_ptr<media::ScreenEnumerator> CreateScreenEnumerator()
      const;

  // Returns true if (and only if) CreateAudioManager() is implemented and
  // returns a non-null value.
  virtual bool OverridesAudioManager();

  // Populates |mappings| with all files that need to be mapped before launching
  // a child process.
#if (BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)) || BUILDFLAG(IS_FUCHSIA)
  virtual void GetAdditionalMappedFilesForChildProcess(
      const base::CommandLine& command_line,
      int child_process_id,
      content::PosixFileDescriptorInfo* mappings) {}
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC) || BUILDFLAG(IS_FUCHSIA)

#if BUILDFLAG(IS_WIN)
  // Defines flags that can be passed to PreSpawnChild.
  enum ChildSpawnFlags {
    kChildSpawnFlagNone = 0,
  };

  // Defines flags that can be passed to GetAppContainerSidForSandboxType.
  enum AppContainerFlags {
    kAppContainerFlagNone = 0,
    kAppContainerFlagDisableAppContainer = 1 << 0,
  };

  // Extension policy applied to the Windows renderer sandbox.
  struct RendererSandboxPolicyExtension {
    // Suffix appended to the sandbox tag so processes with different
    // requirements do not share the same cached TargetConfig.
    std::string tag_suffix;

    // Additional DLL that the sandbox broker must explicitly authorize for
    // this process via TargetConfig::AllowExtraDll(). Must not be empty.
    // Requires the embedder to enable
    // `sandbox::MITIGATION_FORCE_MS_SIGNED_BINS` in `PreSpawnChild()`.
    base::FilePath extra_dll;

    friend bool operator==(const RendererSandboxPolicyExtension&,
                           const RendererSandboxPolicyExtension&) = default;
  };

  // This may be called on the PROCESS_LAUNCHER thread before the child process
  // configuration is set. It gives the embedder a chance to modify the sandbox
  // configuration. Returns false if configuration is invalid and the child
  // should not spawn. Only use this for embedder-specific policies, as standard
  // sandbox policies are configured by the content layer.
  virtual bool PreSpawnChild(sandbox::TargetConfig* config,
                             sandbox::mojom::Sandbox sandbox_type,
                             ChildSpawnFlags flags);

  // Returns embedder-specific policy extensions to apply to a renderer sandbox,
  // or std::nullopt if no extension is needed. Called on the UI thread during
  // renderer process initialization.
  virtual std::optional<RendererSandboxPolicyExtension>
  GetRendererSandboxPolicyExtension(ChildProcessId render_process_id);

  // Returns the App Launch PreFetch (ALPF) subprocess type for a renderer
  // process being launched with `command_line`. Called on the UI thread after
  // `AppendExtraCommandLineSwitches()` has populated embedder switches on
  // `command_line`. Returns `app_launch_prefetch::SubprocessType::kRenderer`
  // by default.
  virtual app_launch_prefetch::SubprocessType GetRendererSubprocessType(
      const base::CommandLine& command_line);

  // This may be called on the PROCESS_LAUNCHER thread before the child process
  // is launched. It gives the embedder a chance to indicate that a process will
  // not be compatible with Hardware-enforced Stack Protection (CET).
  // |utility_sub_type| should match that provided on the command line to the
  // child process. Only use this for embedder-specific processes, and prefer to
  // key off the sandbox where possible.
  virtual bool IsUtilityCetCompatible(const std::string& utility_sub_type);

  // Returns the AppContainer SID for the specified sandboxed process type, or
  // empty string if this sandboxed process type does not support living inside
  // an AppContainer. Called on PROCESS_LAUNCHER thread.
  // `flags` can signal to the embedder any special behavior that should happen
  // for the `sandbox_type`.
  virtual std::wstring GetAppContainerSidForSandboxType(
      sandbox::mojom::Sandbox sandbox_type,
      AppContainerFlags flags);

  // Returns true if App Container should be disabled for the specified
  // `sandbox_type`. This is called on the UI thread.
  virtual bool IsAppContainerDisabled(sandbox::mojom::Sandbox sandbox_type);

  // Returns the LPAC capability name to use for file data that the network
  // service needs to access to when running within LPAC sandbox. Embedders
  // should override this with their own unique name to ensure security of the
  // network service data.
  virtual std::wstring GetLPACCapabilityNameForNetworkService();

  // Performs a fast and orderly shutdown of the browser. If present,
  // `control_type` is a CTRL_* value from a Windows console control handler;
  // see https://learn.microsoft.com/en-us/windows/console/handlerroutine.
  virtual void SessionEnding(std::optional<DWORD> control_type) {}

  // Returns true if the audio process should run with high priority. false
  // otherwise.
  virtual bool ShouldEnableAudioProcessHighPriority();

  // Returns true if the renderer process should run with the
  // RestrictCoreSharing mitigation policy. This policy ensures that no other
  // processes are scheduled on the same CPU core as the renderer process.
  virtual bool ShouldRestrictCoreSharingOnRenderer();

  // Obtains the name of the security attribute in the browser process token, to
  // be used in child process tokens, or nullopt if there is no security
  // attribute.
  virtual std::optional<std::wstring> GetWindowsSecurityAttributeName() const;
#endif

  // Binds a new media remoter service to |receiver|, if supported by the
  // embedder, for the |source| that lives in the render frame represented
  // by |render_frame_host|. This may be called multiple times if there is more
  // than one source candidate in the same render frame.
  virtual void CreateMediaRemoter(
      RenderFrameHost* render_frame_host,
      mojo::PendingRemote<media::mojom::RemotingSource> source,
      mojo::PendingReceiver<media::mojom::Remoter> receiver) {}

  // Allows the embedder to register one or more URLLoaderThrottles for a
  // browser-initiated request. These include navigation requests and requests
  // for web worker scripts.
  //
  // |wc_getter| returns the WebContents of the context of the |request| when
  // available. It can return nullptr for requests for which it there are no
  // WebContents (e.g., requests for web workers).
  //
  // |navigation_ui_data| is only valid if this is a navigation request.
  //
  // |frame_tree_node_id| is also invalid in some cases (e.g., requests for web
  // workers).
  //
  // |navigation_id| is only valid if this is a navigation request.
  //
  // This is called on the UI thread.
  virtual std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id);

  // Allows the embedder to register one or more URLLoaderThrottles for handling
  // a user-initiated `fetch(url, {keepalive: true})` request from documents or
  // from worker scripts in the renderer. Note this is different from
  // `CreateURLLoaderThrottles` and `CreateThrottlesForNavigation` that are
  // created for requests initiated in the browser.
  //
  // Keepalive requests are initiated in the renderer, and have throttles
  // created by `ContentRendererClient::CreateURLLoaderThrottleProvider`.
  // However, these requests may live longer than the renderer process itself.
  // Therefore, this method is used to create browser-side throttles in addition
  // to renderer-side throttles.
  //
  // All the `URLLoaderThrottle` methods up to `WillProcessResponse` are called
  // on the browser-side throttles for keepalive requests, but are effectively
  // ignored while the renderer is still alive. However, if the renderer
  // terminates before the request has finished, subsequent calls to
  // browser-side throttle take effect, for example any throttling applied to
  // redirects. Response on the browser side is ignored, so response-related
  // throttle methods, e.g. `WillProcessResponse` itself, will not be called.
  //
  // See this section for the difference between the renderer-side throttles and
  // browser-side throttles for keepalive requests:
  // https://docs.google.com/document/d/1ZzxMMBvpqn8VZBZKnb7Go8TWjnrGcXuLS_USwVVRUvY/edit#heading=h.eu8mlvut479
  //
  // |frame_tree_node_id| is also invalid in some cases
  // (e.g., requests for web workers).
  //
  // This is called on the UI thread.
  virtual std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottlesForKeepAlive(BrowserContext* browser_context,
                                       FrameTreeNodeId frame_tree_node_id);

  // Creates browser-side throttles for a `fetchLater()` request associated
  // with a previously bound `FetchLaterLoaderFactory`. Invoked on the UI
  // thread once per request start and once per retry. May be invoked after the
  // initiating `WebContents` has been destroyed, so callbacks returned by
  // `CreateFetchLaterURLLoaderThrottleFactory()` must not retain raw pointers
  // to `WebContents` or frame-scoped objects.
  using FetchLaterURLLoaderThrottleFactory = base::RepeatingCallback<
      std::vector<std::unique_ptr<blink::URLLoaderThrottle>>()>;

  // Allows the embedder to return a per-factory callback for creating
  // browser-side `URLLoaderThrottle`s for `fetchLater()` requests initiated
  // from `web_contents`.
  //
  // Called on the UI thread when `FetchLaterLoaderFactory` is bound, while
  // `web_contents` is alive.
  // Unlike `CreateURLLoaderThrottlesForKeepAlive()`, this is scoped strictly to
  // `fetchLater()` (which bypasses renderer throttles) and lets embedders bind
  // lifetime-safe state (such as ref-counted policy rules) while `web_contents`
  // is alive so deferred requests still enforce rules after `web_contents` is
  // destroyed.
  //
  // Throttles returned by the callback run before any throttles from
  // `CreateURLLoaderThrottlesForKeepAlive()`. Returns a null callback by
  // default.
  virtual FetchLaterURLLoaderThrottleFactory
  CreateFetchLaterURLLoaderThrottleFactory(WebContents* web_contents);

  // Allows the embedder to register per-scheme URLLoaderFactory implementations
  // to handle navigation URL requests for schemes not handled by the Network
  // Service.
  // When a non-null PendingRemote is returned, requests for the given `scheme`
  // are to be handled by the ContentBrowserClient-supplied factory.
  // Otherwise (returning null), falling back to a default content//-supplied
  // factory if any.
  //
  // Note that a RenderFrameHost or RenderProcessHost aren't passed in because
  // these can change during a navigation (e.g. depending on redirects).
  virtual mojo::PendingRemote<network::mojom::URLLoaderFactory>
  CreateNonNetworkNavigationURLLoaderFactory(
      const std::string& scheme,
      FrameTreeNodeId frame_tree_node_id);

  using NonNetworkURLLoaderFactoryMap =
      std::map<std::string,
               mojo::PendingRemote<network::mojom::URLLoaderFactory>>;

  // Allows the embedder to register per-scheme URLLoaderFactory
  // implementations to handle dedicated/shared worker main script requests
  // initiated by the browser process for schemes not handled by the Network
  // Service. The resulting |factories| must be used only by the browser
  // process. The caller must not send any of |factories| to any other process.
  virtual void RegisterNonNetworkWorkerMainResourceURLLoaderFactories(
      BrowserContext* browser_context,
      const std::optional<url::Origin>& request_initiator,
      network::mojom::RequestDestination request_destination,
      NonNetworkURLLoaderFactoryMap* factories);

  // Allows the embedder to register per-scheme URLLoaderFactory
  // implementations to handle service worker main/imported script requests
  // initiated by the browser process for schemes not handled by the Network
  // Service. Only called for service worker update check.
  // The resulting |factories| must be used only by the browser process. The
  // caller must not send any of |factories| to any other process.
  virtual void RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories(
      BrowserContext* browser_context,
      NonNetworkURLLoaderFactoryMap* factories);

  // Allows the embedder to register per-scheme URLLoaderFactory implementations
  // to handle subresource URL requests for schemes not handled by the Network
  // Service. This function can also be used to make a factory for other
  // non-subresource requests, such as:
  //   -downloads
  //   -service worker script when starting a service worker. In that case, the
  //    frame id will be IPC::mojom::kRoutingIdNone
  virtual void RegisterNonNetworkSubresourceURLLoaderFactories(
      int render_process_id,
      int render_frame_id,
      const std::optional<url::Origin>& request_initiator_origin,
      NonNetworkURLLoaderFactoryMap* factories);

  // Describes the purpose of the factory in WillCreateURLLoaderFactory().
  enum class URLLoaderFactoryType {
    // For navigations.
    kNavigation,

    // For downloads.
    kDownload,

    // For subresource requests from a document.
    kDocumentSubResource,

    // For the main script request of a dedicated worker or shared worker.
    kWorkerMainResource,

    // For the subresource requests from a dedicated worker or shared worker,
    // including importScripts().
    kWorkerSubResource,

    // For fetching a service worker main script or subresource scripts,
    // including importScripts().
    kServiceWorkerScript,

    // For regular fetches from a service worker (e.g., fetch(), XHR), not
    // including importScripts().
    kServiceWorkerSubResource,

    // For prefetches.
    kPrefetch,

    // For DevTools-initiated requests.
    kDevTools,

    // For early hints.
    kEarlyHints,
  };

  // Allows the embedder to intercept URLLoaderFactory interfaces used by the
  // content layer to request resources from (usually) the network service.
  //
  // The parameters for URLLoaderFactory creation, namely |header_client| and
  // |factory_override|, are used in the network service where the resulting
  // factory is bound.
  //
  // |type| indicates the type of requests the factory will be used for.
  //
  // |frame| is set upon |type|:
  // - For kServiceWorkerSubResource type and kServiceWorkerScript type,
  //   nullptr is set.
  // - For kWorkerSubResource type used for SharedWorker, nullptr is set.
  // - For kWorkerSubResource type used for DedicatedWorker
  //   (Note: used only in PlzDedicatedWorker cases),
  //   the worker's ancestor RenderFrameHost, which is always non-null, is set
  //   for preserving non-PlzDedicatedWorker behavior for WebViewClient.
  //   See: crbug.com/356827071.
  //   However, if the feature flag kUseAncestorRenderFrameForWorker is
  //   disabled, nullptr is set instead.
  // - For kNavigation type, it's the RenderFrameHost the navigation might
  //   commit in.
  // - Else, it's the initiating frame.
  //
  // |render_process_id| is the id of a render process host in which the
  // URLLoaderFactory will be used.
  //
  // |request_initiator| indicates which origin will be the initiator of
  // requests that will use the URLLoaderFactory. It's set when this factory is
  // created a) for a renderer to use to fetch subresources
  // (kDocumentSubResource, kWorkerSubResource, kServiceWorkerSubResource), or
  // b) for the browser to use to fetch a worker (kWorkerMainResource) or
  // service worker scripts (kServiceWorkerScript).
  // An opaque origin is passed currently for navigation (kNavigation) and
  // download (kDownload) factories even though requests from these factories
  // can have a valid |network::ResourceRequest::request_initiator|.
  // Note: For the kDocumentSubResource case, the |request_initiator| may be
  // incorrect in some cases:
  // - Sandboxing flags of the frame are not taken into account, which may mean
  //   that |request_initiator| might need to be opaque but isn't.
  // - For about:blank frames, the |request_initiator| might be opaque or might
  //   be the process lock.
  // TODO(lukasza): https://crbug.com/888079: Ensure that |request_initiator| is
  // always accurate.
  //
  // |isolation_info| is only set for untrusted factories (according to
  // |URLLoaderFactoryParams::is_trusted|). It is empty for trusted factories
  // as they have no fixed IsolationInfo.
  // |isolation_info| value should be identical to
  // |URLLoaderFactoryParams::isolation_info|.
  // For more information about trusted factories, see documentation at
  // |network.mojom.URLRequest.trusted_params|.
  //
  // |navigation_id| is valid iff |type| is |kNavigation|. It corresponds to the
  // Navigation ID returned by NavigationHandle::GetNavigationId().
  //
  // |ukm_source_id| can be used to record UKM events associated with the
  // page or worker this URLLoaderFactory is intended for (it may be
  // ukm::kInvalidSourceIdObj if there is no such ID available).
  //
  // |factory_builder| is used to add interceptors for requests for the
  // URLLoaderFactory.
  //
  // |header_client| may be bound within this call. This can be used in
  // URLLoaderFactoryParams when creating the factory.
  //
  // |bypass_redirect_checks| will be set to true when the embedder will be
  // handling redirect security checks.
  //
  // |disable_secure_dns| will be set to true when the URLLoaderFactory will be
  // used exclusively within a window that requires secure DNS to be turned off,
  // such as a window created for captive portal resolution.
  //
  // |factory_override| gives the embedder a chance to replace the network
  // service's "internal" URLLoaderFactory. See more details in the
  // documentation for URLLoaderFactoryOverride in network_context.mojom.
  // The point is to allow the embedder to override network behavior without
  // losing the security features of the network service. The embedder should
  // use |factory_override| instead of |factory_builder| if such security
  // features are desired.
  //
  // Prefer |factory_builder| to this parameter if both work, as it is less
  // error-prone.
  //
  // |factory_override| may be nullptr when this WillCreateURLLoaderFactory()
  // call is for a factory that will be used for requests where such security
  // features are no-op (e.g., for navigations). Otherwise, |*factory_override|
  // is nullptr by default, and the embedder can elect to set
  // |*factory_override| to a valid override.
  //
  // |navigation_response_task_runner| is a task runner that may be used for
  // navigation request blocking tasks. Null when the URLLoaderFactory is not
  // being created for a navigation request, except that it may be non-null for
  // a main frame's kDocumentSubResource factory, in which case proxies may bind
  // their receivers to it to run ahead of the UI thread's default task queue.
  // TODO(crbug.com/578355574): Rename |navigation_response_task_runner| now
  // that it is also used for kDocumentSubResource proxies.
  //
  // |is_for_network_service| is true when the URLLoaderFactory is being
  // created for the network service.
  //
  // Always called on the UI thread.
  virtual void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service);

  // Returns true when the embedder wants to intercept a websocket connection.
  // `frame` is null for connections from service workers and shared workers.
  // `browser_context` is the context of the frame or worker that initiated the
  // connection, and is never null.
  virtual bool WillInterceptWebSocket(RenderFrameHost* frame,
                                      BrowserContext* browser_context);

  struct CONTENT_EXPORT WebSocketOptions {
    WebSocketOptions();
    ~WebSocketOptions();
    WebSocketOptions(WebSocketOptions&&);
    WebSocketOptions& operator=(WebSocketOptions&&) = default;

    WebSocketOptions(const WebSocketOptions&) = delete;
    WebSocketOptions& operator=(const WebSocketOptions&) = delete;

    uint32_t options = network::mojom::kWebSocketOptionNone;
    mojo::PendingRemote<network::mojom::TrustedHeaderClient> header_client;
  };

  // Returns the WebSocket creation options.
  virtual WebSocketOptions GetWebSocketOptions(RenderFrameHost* frame);

  using WebSocketFactory = base::OnceCallback<void(
      const GURL& /* url */,
      std::vector<network::mojom::HttpHeaderPtr> /* additional_headers */,
      mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>,
      mojo::PendingRemote<network::mojom::WebSocketAuthenticationHandler>,
      mojo::PendingRemote<network::mojom::TrustedHeaderClient>)>;

  // Allows the embedder to intercept a WebSocket connection. This is called
  // only when WillInterceptWebSocket returns true.
  //
  // |factory| provides a way to create a usual WebSocket connection. |url|,
  // |requested_protocols|, |user_agent|, |handshake_client| are arguments
  // given from the renderer.
  //
  // Always called on the UI thread and only when the Network Service is
  // enabled.
  virtual void CreateWebSocket(
      RenderFrameHost* frame,
      WebSocketFactory factory,
      const GURL& url,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<std::string>& user_agent,
      mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
          handshake_client,
      WebSocketOptions options);

  // Allows the embedder to control if establishing a WebTransport connection is
  // allowed.
  //
  // `process_id` is the ID of the process which hosts the initiator context.
  // `frame_routing_id` is the ID of the frame with which the initiator context
  // is associated, or IPC::mojom::kRoutingIdNone if there is no associated
  // frame. `url` is the destination URL and `initiator_origin` is the origin of
  // the initiator context. When the connection is blocked, `callback` is called
  // with `error`. `handshake_client` will be proxied to block the connection
  // while handshaking.
  using WillCreateWebTransportCallback = base::OnceCallback<void(
      mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
          handshake_client,
      std::optional<network::mojom::WebTransportErrorPtr> error)>;
  virtual void WillCreateWebTransport(
      int process_id,
      int frame_routing_id,
      const GURL& url,
      const url::Origin& initiator_origin,
      mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
          handshake_client,
      WillCreateWebTransportCallback callback);

  // Allows the embedder to intercept or replace the mojo objects used for
  // preference-following access to cookies. This is primarily used for objects
  // vended to renderer processes for limited, origin-locked (to |origin|),
  // access to script-accessible cookies from JavaScript, so returned objects
  // should treat their inputs as untrusted. |site_for_cookies| held by
  // |isolation_info| represents which domains the cookie manager should
  // consider to be first-party, for purposes of SameSite cookies and any
  // third-party cookie blocking the embedder may implement (if
  // |site_for_cookies| is empty, no domains are first-party).
  // |top_frame_origin| held by |isolation_info| represents the domain for
  // top-level frame, and can be used to look up preferences that are dependent
  // on that.
  //
  // |*receiver| is always valid upon entry.
  //
  // If this methods returns true, it should have created an object bound to
  // |*receiver|, and the value of |*receiver| afterwards is unusable.
  //
  // If the method returns false, it's the caller's responsibility to create
  // an appropriate RestrictedCookieManager bound to the value of |*receiver|
  // after it finishes executing --- the implementation is permitted to swap out
  // the value of |*receiver| for a different one (which permits interposition
  // of a proxy object).
  //
  // If |is_service_worker| is false, then |process_id| and |routing_id|
  // describe the frame the result is to be used from. If it's true, operations
  // are not bound to a particular frame, but are in context of a service worker
  // appropriate for |origin|.
  //
  // |prefer_bound_cookie_context| requests that cookie access decisions use
  // |isolation_info|'s cookie context instead of the renderer-provided
  // per-call values; an interposed RestrictedCookieManager that makes its own
  // cookie access decisions must honor it.
  //
  // This is called on the UI thread.
  virtual bool WillCreateRestrictedCookieManager(
      network::mojom::RestrictedCookieManagerRole role,
      BrowserContext* browser_context,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info,
      bool is_service_worker,
      int process_id,
      int routing_id,
      bool prefer_bound_cookie_context,
      mojo::PendingReceiver<network::mojom::RestrictedCookieManager>* receiver);

  // Allows the embedder to returns a list of request interceptors that can
  // intercept a navigation request.
  //
  // Always called on the IO thread and only when the Network Service is
  // enabled.
  virtual std::vector<std::unique_ptr<URLLoaderRequestInterceptor>>
  WillCreateURLLoaderRequestInterceptors(
      content::NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      int64_t navigation_id,
      bool force_no_https_upgrade,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner);

  // Callback to handle a request for a URLLoader.
  using URLLoaderRequestHandler = base::OnceCallback<void(
      const network::ResourceRequest& resource_request,
      mojo::PendingReceiver<network::mojom::URLLoader> url_loader_receiver,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client)>;

  // Allows the embedder to return a callback that is capable of loading a
  // service worker initiated navigational preload request (e.g., navigation
  // preload or synthetic response). Similar to
  // |WillCreateURLLoaderRequestInterceptors()|, but only allows for synchronous
  // decisions of whether to handle the preload request with no fallback. As a
  // result of being synchronous, the embedder can decide which, if there are
  // multiple, URLLoader handlers is appropriate. If the embedder returns a null
  // callback, the default behavior will be used to fetch the request.
  virtual URLLoaderRequestHandler
  CreateURLLoaderHandlerForServiceWorkerInitiatedNavigationRequest(
      FrameTreeNodeId frame_tree_node_id,
      const network::ResourceRequest& resource_request,
      int64_t navigation_id,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner);

  // Called when the NetworkService, accessible through
  // content::GetNetworkService(), is created. Implementations should avoid
  // calling into GetNetworkService() again to avoid re-entrancy if the service
  // fails to start.
  virtual void OnNetworkServiceCreated(
      network::mojom::NetworkService* network_service);

  // Configures the NetworkContextParams (|network_context_params|) and
  // CertVerifierCreationParams (|cert_verifier_creation_params|) for a
  // BrowserContext's StoragePartition. StoragePartition will use the
  // NetworkService to create a new NetworkContext using these params.
  //
  // Embedders wishing to modify the initial configuration of the CertVerifier
  // should edit |cert_verifier_creation_params| rather than
  // |network_context_params->cert_verifier_params|, which will be discarded.
  //
  // By default the |network_context_params| is populated with |user_agent|
  // based on the value returned by GetUserAgent(), and with a fixed legacy
  // "accept-language" header value of "en-us,en".
  // If |in_memory| is true, |relative_partition_path| is still a path that
  // uniquely identifies the storage partition, though nothing should be written
  // to it.
  //
  // If |relative_partition_path| is the empty string, it means this needs to
  // create the default NetworkContext for the BrowserContext.
  virtual void ConfigureNetworkContextParams(
      BrowserContext* context,
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params);

  // Returns the parent paths that contain all the network service's
  // BrowserContexts' storage. Multiple paths can be returned, e.g. in case the
  // persistent storage location differs from the cache storage location.
  virtual std::vector<base::FilePath> GetNetworkContextsParentDirectory();

  // Returns the directory containing persistent data for network contexts (e.g.
  // user data directory), or std::nullopt if not applicable.
  virtual std::optional<base::FilePath> GetNetworkContextsDataDirectory();

  // Returns the cache directory for network contexts, or std::nullopt if not
  // applicable.
  virtual std::optional<base::FilePath> GetNetworkContextsCacheDirectory();

  // Called once during initialization of NetworkService to provide constants
  // to NetLog.  (Though it may be called multiples times if NetworkService
  // crashes and needs to be reinitialized).  The return value is merged with
  // |GetNetConstants()| and passed to FileNetLogObserver - see documentation
  // of |FileNetLogObserver::CreateBounded()| for more information.  The
  // convention is to put new constants under a subdict at the key "clientInfo".
  virtual base::DictValue GetNetLogConstants();

#if BUILDFLAG(IS_ANDROID)
  // Only used by Android WebView.
  // Returns:
  //   true  - The check was successfully performed without throwing a
  //           Java exception. |*ignore_navigation| is set to the
  //           result of the check in this case.
  //   false - A Java exception was thrown. It is no longer safe to
  //           make JNI calls, because of the uncleared exception.
  //           Callers should return to the message loop as soon as
  //           possible, so that the exception can be rethrown.
  virtual bool ShouldOverrideUrlLoading(FrameTreeNodeId frame_tree_node_id,
                                        bool browser_initiated,
                                        const GURL& gurl,
                                        const std::string& request_method,
                                        bool has_user_gesture,
                                        bool is_redirect,
                                        bool is_outermost_main_frame,
                                        bool is_prerendering,
                                        ui::PageTransition transition,
                                        bool* ignore_navigation);
#endif

  // Returns true if navigation can synchronously continue if the frame being
  // navigated (and all child frames) do not have beforeunload handlers.
  //
  // Synchronously continuing with navigation can lead to trying to start
  // another navigation synchronously while the first navigation is still being
  // processed on the stack. This results in re-entrancy which is unsafe and
  // triggers a CHECK.
  //
  // If this returns false, PostTask() is used to instead asynchronously
  // continue the navigation to avoid the re-entrancy issue.
  //
  // Embedders like Android WebView have to set this to false because they
  // cannot guarantee that this would never occur - in particular, there are
  // existing Android WebView apps that do the problematic sync navigation.
  virtual bool SupportsAvoidUnnecessaryBeforeUnloadCheckSync();

  // Whether same-site RenderFrameHost swaps due to RenderDocument is allowed
  // for navigations from `rfh`. Embedders can choose to disallow this if there
  // are cases that are not correctly supported yet.
  enum ShouldAllowSameSiteRenderFrameHostChangeResult {
    // The embedder doesn't allow the same-site RenderFrameHost change.
    kNotAllowed,
    // The embedder allows the same-site RenderFrameHost change. Depending on
    // the RenderDocument feature flag state in //content, this might not
    // actually result in a RenderFrameHost change.
    kAllowed,
    // The embedder allows a same-site RenderFrameHost change on both main
    // frames and subframes, regardless of the RenderDocument feature flag or
    // parameter state in //content. This allows embedders to fully control
    // RenderDocument behavior without setting RenderDocument feature flag or
    // parameter.
    kAllowedOverrideLevel
  };

  virtual ShouldAllowSameSiteRenderFrameHostChangeResult
  ShouldAllowSameSiteRenderFrameHostChange(const content::RenderFrameHost& rfh);

  // Called on IO or UI thread to determine whether or not to allow load and
  // render MHTML page from http/https URLs.
  virtual bool AllowRenderingMhtmlOverHttp(
      NavigationUIData* navigation_ui_data);

  // Called on IO or UI thread to determine whether or not to allow load and
  // render MHTML page from http/https URLs.
  virtual bool ShouldForceDownloadResource(
      content::BrowserContext* browser_context,
      const GURL& url,
      const std::string& mime_type);

  virtual void CreateDeviceInfoService(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::DeviceAPIService> receiver);

  virtual void CreateManagedConfigurationService(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::ManagedConfigurationService>
          receiver);

  virtual void CreateSecurePaymentConfirmationService(
      RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<payments::mojom::SecurePaymentConfirmationService>
          receiver);

  // Allows the embedder to provide an implementation of the Serial API.
  virtual SerialDelegate* GetSerialDelegate();

  // Allows the embedder to provide an implementation of the WebHID API.
  virtual HidDelegate* GetHidDelegate();

  // Allows the embedder to provide an implementation of the Web Bluetooth API.
  virtual BluetoothDelegate* GetBluetoothDelegate();

  // Allows the embedder to provide an implementation of the WebUSB API.
  virtual UsbDelegate* GetUsbDelegate();

  // Allows the embedder to provide an implementation of the Generic Sensor API.
  virtual SensorDelegate* GetSensorDelegate();

  // Allows the embedder to provide an implementation of the Local Font Access
  // API.
  virtual FontAccessDelegate* GetFontAccessDelegate();

#if BUILDFLAG(ENABLE_SMART_CARD)
  // Allows the embedder to provide an implementation of the Web Smart Card API.
  virtual SmartCardDelegate* GetSmartCardDelegate();
#endif

  // Attempt to open the Payment Handler window inside its corresponding
  // PaymentRequest UI surface. Returns true if the ContentBrowserClient
  // implementation supports this operation (desktop Chrome) or false otherwise.
  // |callback| is invoked with true if the window opened successfully, false if
  // the attempt failed. Both the render process and frame IDs are also passed
  // to |callback|.
  virtual bool ShowPaymentHandlerWindow(
      content::BrowserContext* browser_context,
      const GURL& url,
      const std::optional<gfx::Size>& preferred_web_contents_size,
      base::OnceCallback<void(bool /* success */,
                              int /* render_process_id */,
                              int /* render_frame_id */)> callback);

  // Returns true if the tab security level is acceptable to allow WebAuthn
  // requests, false otherwise. This is not attached to
  // WebAuthenticationDelegate so it can be available on Android as well.
  virtual bool IsSecurityLevelAcceptableForWebAuthn(
      content::RenderFrameHost* rfh,
      const url::Origin& caller_origin);

  // Returns an embedder-provided subclass of WebAuthenticationDelegate. This
  // allows the embedder to customize the implementation of the Web
  // Authentication API.
  virtual WebAuthenticationDelegate* GetWebAuthenticationDelegate();

#if !BUILDFLAG(IS_ANDROID)
  // Returns an AuthenticatorRequestClientDelegate subclass instance to provide
  // embedder-specific configuration for a single Web Authentication API request
  // being serviced in a given RenderFrame. The instance is guaranteed to be
  // destroyed before the RenderFrame goes out of scope. The embedder may choose
  // to return nullptr to indicate that the request cannot be serviced right
  // now.
  virtual std::unique_ptr<AuthenticatorRequestClientDelegate>
  GetWebAuthenticationRequestDelegate(RenderFrameHost* render_frame_host);
#endif

  // Get platform ClientCertStore. May return nullptr. Called on the UI thread.
  virtual std::unique_ptr<net::ClientCertStore> CreateClientCertStore(
      BrowserContext* browser_context);

  // Creates a LoginDelegate that asks the user for a username and password.
  // |web_contents| can be null if the auth request is coming from a service
  // worker. If |web_contents| is not null, it is guaranteed to be associated
  // with the same BrowserContext as |browser_context|.
  // |browser_context| is always set.
  // |is_request_for_primary_main_frame_navigation| is whether the request is
  // for a navigation of the primary main frame.
  // |is_request_for_navigation| is whether the request is for a navigation.
  // |first_auth_attempt| is needed by AwHttpAuthHandler constructor.
  // |do_not_prompt_for_login| is true if the request must not show login UI
  // (see network::ResourceRequest::do_not_prompt_for_login). This is only the
  // case for proxy auth challenges. The embedder must not show login UI for
  // such requests, but may still provide credentials from sources that don't
  // involve UI (e.g. extensions or enterprise policy). Otherwise it should
  // return nullptr or run |auth_required_callback| with std::nullopt.
  // |guest_page_holder| is set if the auth is occurring in the context of
  // a guest view.
  // |auth_required_callback| is used to transfer auth credentials to
  // URLRequest::SetAuth(). The credentials parameter of the callback
  // is std::nullopt if the request should be cancelled; otherwise
  // the credentials will be used to respond to the auth challenge.
  // This method is called on the UI thread. The callback must be
  // called on the UI thread as well. If the LoginDelegate is destroyed
  // before the callback, the request has been canceled and the callback
  // should not be called.
  //
  // NOTE: For the Negotiate challenge on ChromeOS the credentials are handled
  // on OS level. In that case CreateLoginDelegate returns nullptr, since the
  // credentials are not passed to the browser and the authentication
  // should be cancelled. (See b/260522530).
  //
  // |auth_required_callback| may not be called reentrantly. If the request may
  // be handled synchronously, CreateLoginDelegate must post the callback to a
  // separate event loop iteration, taking care not to call it if the
  // LoginDelegate is destroyed in the meantime.
  //
  // There is no guarantee that |web_contents| will outlive the
  // LoginDelegate. The LoginDelegate implementation can use WebContentsObserver
  // to be notified when the WebContents is destroyed.
  //
  // TODO(davidben): This should be guaranteed. It isn't due to asynchronous
  // destruction between the network logic and the owning WebContents, but that
  // should be hidden from the embedder. Ideally this method would be on
  // WebContentsDelegate, where the lifetime ordering is more
  // obvious. https://crbug.com/456255
  virtual std::unique_ptr<LoginDelegate> CreateLoginDelegate(
      const net::AuthChallengeInfo& auth_info,
      WebContents* web_contents,
      BrowserContext* browser_context,
      const GlobalRequestID& request_id,
      bool is_request_for_primary_main_frame_navigation,
      bool is_request_for_navigation,
      const GURL& url,
      scoped_refptr<net::HttpResponseHeaders> response_headers,
      bool first_auth_attempt,
      bool do_not_prompt_for_login,
      GuestPageHolder* guest_page_holder,
      LoginDelegate::LoginAuthRequiredCallback auth_required_callback);

  // Launches the url for the given tab. Returns true if an attempt to handle
  // the url was made, e.g. by launching an app. Note that this does not
  // guarantee that the app successfully handled it.
  //
  // |initiating_origin| is the origin of the last redirecting server (falling
  // back to the request initiator if there were no redirects / if the request
  // goes straight to an external protocol, or null, e.g. in the case of
  // browser-initiated navigations. The initiating origin is intended to help
  // users make security decisions about whether to allow an external
  // application to launch.
  //
  // |initiator_document| refers to the document that initiated the navigation,
  // if it is still available. Use |initiating_origin| instead for security
  // decisions.
  //
  // |out_factory| allows the embedder to continue the navigation, by providing
  // their own URLLoader. If it isn't set, the navigation is canceled. It is
  // canceled either silently when this function returns true, or with an error
  // page otherwise.
  virtual bool HandleExternalProtocol(
      const GURL& url,
      base::RepeatingCallback<WebContents*()> web_contents_getter,
      FrameTreeNodeId frame_tree_node_id,
      NavigationUIData* navigation_data,
      bool is_primary_main_frame,
      bool is_in_fenced_frame_tree,
      network::mojom::WebSandboxFlags sandbox_flags,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      RenderFrameHost* initiator_document,
      const net::IsolationInfo& isolation_info,
      mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory);

  // Creates an OverlayWindow to be used for video or Picture-in-Picture.
  // This window will house the content shown when in Picture-in-Picture mode.
  // This will return a new OverlayWindow.
  //
  // May return nullptr if embedder does not support this functionality. The
  // default implementation provides nullptr OverlayWindow.
  virtual std::unique_ptr<VideoOverlayWindow>
  CreateWindowForVideoPictureInPicture(
      VideoPictureInPictureWindowController* controller);

  // Creates a scoper that will tuck picture-in-picture windows for the lifetime
  // of the scoper.
  virtual base::ScopedClosureRunner MaybeGetScopedPictureInPictureTucker(
      WebContents* web_contents);

  // Returns information related to auto picture in picture. The auto picture in
  // picture reason is recorded in metrics.
  virtual media::PictureInPictureEventsInfo::AutoPipInfo GetAutoPipInfo(
      const WebContents& web_contents) const;

  // Registers the watcher to observe updates in RendererPreferences.
  virtual void RegisterRendererPreferenceWatcher(
      BrowserContext* browser_context,
      mojo::PendingRemote<blink::mojom::RendererPreferenceWatcher> watcher);

  // Returns true if it is OK to accept untrusted exchanges, such as expired
  // signed exchanges, and unsigned Web Bundles.
  // The embedder may require --user-data-dir flag and so on to accept it in
  // order to make sure that insecure contents will not persist accidentally.
  virtual bool CanAcceptUntrustedExchangesIfNeeded();

  // Called on every request completion to update the data use when network
  // service is enabled.
  virtual void OnNetworkServiceDataUseUpdate(
      GlobalRenderFrameHostId render_frame_host_id,
      int32_t network_traffic_annotation_id_hash,
      base::ByteSize recv_bytes,
      base::ByteSize sent_bytes);

  // Returns the absolute path to a directory in which sandboxed out-of-process
  // Storage Service instances should be confined. By default this is empty, and
  // the browser cannot create sandboxed Storage Service instances.
  virtual base::FilePath GetSandboxedStorageServiceDataDirectory();

  // Returns true if the audio service should be sandboxed. false otherwise.
  virtual bool ShouldSandboxAudioService();

  // Returns true if the network service should be sandboxed. false otherwise.
  // This is called on the UI thread.
  virtual bool ShouldSandboxNetworkService();

  // Returns true if the WebNN compiler service should be sandboxed. false
  // otherwise. This is called on the UI thread.
  virtual bool ShouldSandboxWebNNCompilerService();

  // Returns true if system DNS resolution should be run outside of the network
  // service. This is useful if the network service is sandboxed but system DNS
  // resolution cannot run sandboxed.
  virtual bool ShouldRunOutOfProcessSystemDnsResolution();

  // Returns the initial InsecureDnsMode to configure on the NetworkService's
  // HostResolverManager at initialization time.
  //
  // This is the "initial" mode because it can be updated later via
  // `network::mojom::NetworkService::ConfigureStubHostResolver()`. Embedders
  // whose DNS configuration depends on user preferences, enterprise policies,
  // or asynchronous platform checks (e.g., Chrome) cannot determine their mode
  // at NetworkService creation time, so they leave this as `kDisabled` and
  // call `ConfigureStubHostResolver()` once ready. Embedders with a static
  // startup configuration (e.g., WebView) can override this to configure the
  // resolver at initialization time and avoid an extra post-creation IPC.
  //
  // Platform modes (`kEnabledPlatform` and `kEnabledPlatformNoSystem`) may only
  // be returned if `net::features::IsDnsPlatformSupported()` is true.
  virtual net::InsecureDnsMode GetInitialInsecureDnsMode();

  // Browser-side API to log blink UseCounters for events that don't occur in
  // the renderer.
  virtual void LogWebFeatureForCurrentPage(
      content::RenderFrameHost* render_frame_host,
      blink::mojom::WebFeature feature) {}
  virtual void LogWebDXFeatureForCurrentPage(
      content::RenderFrameHost* render_frame_host,
      blink::mojom::WebDXFeature feature) {}

  // Returns a string describing the embedder product name and version,
  // of the form "productname/version", with no other slashes.
  // Used as part of the user agent string.
  virtual std::string GetProduct();

  // Returns the user agent. Content may cache this value.
  virtual std::string GetUserAgent();

  // Returns user agent metadata. Content may cache this value.
  virtual blink::UserAgentMetadata GetUserAgentMetadata();

  // Returns a 256x256 transparent background image of the product logo, i.e.
  // the browser icon, if available.
  virtual std::optional<gfx::ImageSkia> GetProductLogo();

  // Returns whether |origin| should be considered a integral component similar
  // to native code, and as such whether its log messages should be recorded.
  virtual bool IsBuiltinComponent(BrowserContext* browser_context,
                                  const url::Origin& origin);

  // Tries to start RTC diagnostic logging (best effort).
  virtual void StartRtcDiagnosticLogging(
      RenderFrameHost& frame_host,
      const base::Uuid& session_id,
      bool should_upload_on_stop,
      const base::flat_map<std::string, std::string>& metadata,
      base::OnceClosure callback);

  // Finishes RTC diagnostic logging if a session is ongoing.
  // The results of logging are stored to disk and potentially uploaded.
  virtual void FinishRtcDiagnosticLogging(
      RenderFrameHost& frame_host,
      const base::flat_map<std::string, std::string>& metadata,
      base::OnceClosure callback);

  // Cancels RTC diagnostic logging if a session is ongoing. If a session is
  // cancelled, the results of logging are not stored in a file or uploaded.
  virtual void CancelRtcDiagnosticLogging(RenderFrameHost& frame_host,
                                          base::OnceClosure callback);

  // Returns whether given |url| has to be blocked. It's used only for renderer
  // debug URLs, as other requests are handled via NavigationThrottlers and
  // blocklist policies are applied there.
  virtual bool ShouldBlockRendererDebugURL(const GURL& url,
                                           BrowserContext* context,
                                           RenderFrameHost* render_frame_host);

#if BUILDFLAG(IS_ANDROID)
  // Defines the heuristics we can use to enable wide color gamut (WCG).
  enum class WideColorGamutHeuristic {
    kUseDisplay,  // Use WCG if display supports it.
    kUseWindow,   // Use WCG if window is WCG.
    kNone,        // Never use WCG.
  };

  // Returns kNone by default.
  virtual WideColorGamutHeuristic GetWideColorGamutHeuristic();

  // Creates the TtsEnvironmentAndroid. A return value of null results in using
  // a default implementation.
  virtual std::unique_ptr<TtsEnvironmentAndroid> CreateTtsEnvironmentAndroid();

  // If enabled, DialogOverlays will observe the container view for location
  // changes and reposition themselves automatically. Note that this comes with
  // some overhead and should only be enabled if the embedder itself can be
  // moved. Defaults to false.
  virtual bool ShouldObserveContainerViewLocationForDialogOverlays();
#endif

  // Obtains the list of MIME types that are for plugins with external handlers.
  virtual base::flat_set<std::string> GetPluginMimeTypesWithExternalHandlers(
      BrowserContext* browser_context);

  // Possibly augment |download_policy| based on the status of |frame_host| as
  // well as |user_gesture|.
  virtual void AugmentNavigationDownloadPolicy(
      RenderFrameHost* frame_host,
      bool user_gesture,
      blink::NavigationDownloadPolicy* download_policy);

  // Returns via callback:
  //  1. A boolean indicating whether persistent device IDs are allowed.
  //  2. A salt for hashing media device IDs for the given storage key.
  //  Ideally, the salt should be unique per `storage_key` and persistent if
  //  cookie access is allowed for `site_for_cookies`. However the embedder is
  //  free to return a salt that does not satisfy all these properties.
  virtual void GetMediaDeviceIDSalt(
      content::RenderFrameHost* rfh,
      const net::SiteForCookies& site_for_cookies,
      const blink::StorageKey& storage_key,
      base::OnceCallback<void(bool, const std::string&)> callback);

  // Requests an SMS from |origin_list| from a remote device with telephony
  // capabilities, for example the user's mobile phone. Callbacks |callback|
  // with the origins and one-time-code from the SMS upon success or a failure
  // type on error. The returned callback cancels receiving of the response.
  // Calling it will run |callback| if it hasn't been executed yet, otherwise it
  // will be a no-op. Returns a null callback if fetching from a remote device
  // is disabled.
  virtual base::OnceClosure FetchRemoteSms(
      content::WebContents* web_contents,
      const std::vector<url::Origin>& origin_list,
      base::OnceCallback<void(std::optional<std::vector<url::Origin>>,
                              std::optional<std::string>,
                              std::optional<content::SmsFetchFailureType>)>
          callback);

  // Uploads an enterprise legacy tech event to the enterprise management server
  // if the `url` or `frame_url` that triggers the event is matched to any
  // enterprise policies that are set by administrators. For a description of
  // reported fields, see
  // https://crsrc.org/c/components/enterprise/common/proto/synced/legacy_tech_events.proto
  virtual void ReportLegacyTechEvent(
      content::RenderFrameHost* render_frame_host,
      const std::string& type,
      const GURL& url,
      const GURL& frame_url,
      const std::string& filename,
      uint64_t line,
      uint64_t column,
      std::optional<LegacyTechCookieIssueDetails> cookie_issue_details);

  // Get the desired URL for clipboard source/destination reporting, if one
  // exists, from a non-null RenderFrameHost. For example, given chrome://print
  // and its rfh, return the URL of the page being printed.
  virtual std::optional<GURL> MaybeOverrideSourceURLForClipboardAccess(
      RenderFrameHost* render_frame_host,
      const GURL& original_url);

  // Returns the BrowserContext of the user that `web_contents` is shown for.
  // Its policies and off-the-record state apply to user data in the frames of
  // `web_contents`, e.g. clipboard and drag-and-drop data. By default, this is
  // the BrowserContext of `web_contents`. Chrome returns the user profile for
  // a Top Chrome WebUI in TopChromeWebUIProfile, which is shared by the windows
  // of all profiles. Storage and processes still use the BrowserContext of the
  // WebContents.
  virtual BrowserContext* GetUserBrowserContext(WebContents& web_contents);

  // Check whether paste is allowed. To paste, an implementation may require
  // a `render_frame_host` to have user activation or various permissions.
  // Primary checks should be done in the renderer, to allow for errors to
  // be emitted, but this allows for a security recheck in the browser in
  // case of compromised renderers.
  //
  // Due to potential race conditions, permissions may be disallowed here in
  // uncompromised renderers. For example, a permission may be granted when
  // checked in the renderer, but the permission may be revoked by the time
  // this check starts.
  virtual bool IsClipboardPasteAllowed(
      content::RenderFrameHost* render_frame_host);

  // Returns whether a service worker with `origin` may be given a
  // ClipboardHost at all. This runs once, when the interface is bound, and
  // answers only whether this class of context is ever eligible, not whether
  // any individual clipboard call is allowed.
  virtual bool IsClipboardAllowedForServiceWorker(const url::Origin& origin);

#if BUILDFLAG(IS_CHROMEOS)
  // Returns whether `origin` may use the reserved `fs/*` DataTransfer custom
  // types. Embedder UI can use these types to pass file system entries between
  // its own windows via copy/paste and drag-and-drop. The main example is the
  // ChromeOS Files app (`chrome://file-manager`). content/ strips `fs/*` types
  // from clipboard writes and drags that start in frames whose origin isn't
  // allowed. Allowed origins also see all clipboard formats when the clipboard
  // has files, not just the file list. Defaults to false.
  virtual bool CanUseFileSystemCustomData(const url::Origin& origin) const;
#endif

  // Determines if a clipboard paste containing |data| of type |data_type| is
  // allowed in this renderer frame.  Possible data types supported for paste
  // are in the ClipboardHostImpl class.  Text based formats will use the
  // data_type ui::ClipboardFormatType::PlainTextType() unless it is known
  // to be of a more specific type, like RTF or HTML, in which case a type
  // such as ui::ClipboardFormatType::RtfType() or
  // ui::ClipboardFormatType::HtmlType() is used.
  //
  // It is also possible for the data type to be
  // ui::ClipboardFormatType::DataTransferCustomType() indicating that the paste
  // uses a custom data format.  It is up to the implementation to attempt to
  // understand the type if possible.  It is acceptable to deny pastes of
  // unknown data types.
  //
  // The implementation is expected to show UX to the user if needed.  If
  // shown, the UX should be associated with the specific WebContents.
  //
  // The callback is called, possibly asynchronously, with a status indicating
  // whether the operation is allowed or not.  If the operation is allowed,
  // the callback is passed the data the can be pasted.
  virtual void IsClipboardPasteAllowedByPolicy(
      const ClipboardEndpoint& source,
      const ClipboardEndpoint& destination,
      const ui::ClipboardMetadata& metadata,
      ClipboardPasteData clipboard_paste_data,
      IsClipboardPasteAllowedCallback callback);

  // Determines if a clipboard copy is allowed by enterprise policies. The
  // implementation might show UX to the user and call `callback`
  // asynchronously.
  virtual void IsClipboardCopyAllowedByPolicy(
      const ClipboardEndpoint& source,
      const ui::ClipboardMetadata& metadata,
      const ClipboardPasteData& data,
      IsClipboardCopyAllowedCallback callback);

  // Determines which files selected via a file chooser are allowed by
  // enterprise policies before read permissions are granted to the renderer.
  // `render_frame_host` must be non-null. The implementation may show UX to the
  // user and must always invoke `callback` (synchronously or asynchronously)
  // with the allowed subset of `files` (or an empty vector if no files are
  // allowed). When `mode` is `kUploadFolder`, a blocked file may cause the
  // entire folder upload to be blocked (an empty vector). The default
  // implementation allows all `files`.
  virtual void CheckFileChooserFilesAllowedByPolicy(
      RenderFrameHost* render_frame_host,
      std::vector<blink::mojom::FileChooserFileInfoPtr> files,
      blink::mojom::FileChooserParams_Mode mode,
      CheckFileChooserFilesAllowedCallback callback);

#if BUILDFLAG(ENABLE_VR)
  // Allows the embedder to provide mechanisms to integrate with WebXR
  // functionality.
  virtual XrIntegrationClient* GetXrIntegrationClient();
#endif

  // External applications and services may launch the browser in a mode which
  // exposes browser control interfaces via Mojo. Any such interface binding
  // request received from an external client is passed to this method.
  virtual void BindBrowserControlInterface(mojo::ScopedMessagePipeHandle pipe);

  // Returns true when a context (e.g., iframe) whose URL is |url| should
  // inherit the parent COEP value implicitly, similar to "blob:"
  virtual bool ShouldInheritCrossOriginEmbedderPolicyImplicitly(
      const GURL& url);

  // Returns true when a ServiceWorker whose URL is |url| should inherit its
  // PolicyContainer from its creator instead of from its main script
  // response.
  virtual bool ShouldServiceWorkerInheritPolicyContainerFromCreator(
      const GURL& url);

  // Returns true if a service worker with the given `script_url` that is
  // currently starting up should be given foreground process priority for the
  // duration of startup. This lets the embedder keep workers that are started
  // headlessly (e.g. extension service workers servicing events such as
  // webRequest/declarativeNetRequest, which often have no controllee or other
  // foreground signal) from being starved at background priority before they
  // finish starting. The boost is re-evaluated and dropped once the worker
  // finishes starting or stops. See https://crbug.com/484218883.
  virtual bool ShouldServiceWorkerRequireForegroundPriorityDuringStartup(
      const GURL& script_url);

  // Allows the embedder to grant `child_id` access to additional origins.
  // This is needed for Service Workers running in non-web-safe origins.
  // This will only be called if the worker process is locked to the same
  // origin as `script_url`.
  virtual void GrantAdditionalRequestPrivilegesToWorkerProcess(
      int child_id,
      const GURL& script_url);

  enum class LocalNetworkAccessRequestPolicyOverride {
    kForceAllow,
    kBlockInsteadOfWarn,
    kWarnInsteadOfBlock,
    kDefault,
  };

  // Returns whether and how we should override the default local network
  // request policy.
  //
  // See the Private Network Access spec for more details:
  // https://wicg.github.io/local-network-access.
  //
  // |browser_context| must not be nullptr. Caller retains ownership.
  // |origin| is the origin of a navigation ready to commit.
  virtual LocalNetworkAccessRequestPolicyOverride
  ShouldOverrideLocalNetworkAccessRequestPolicy(BrowserContext* browser_context,
                                                const url::Origin& origin);

  // Whether the JIT should be disabled for the given |browser_context| and
  // |site_url|. Pass an empty GURL for |site_url| to get the default JIT policy
  // for the current |browser_context|.
  // |site_url| should not be resolved to an effective URL before passing to
  // this function.
  virtual bool IsJitDisabledForSite(BrowserContext* browser_context,
                                    const GURL& site_url);

  // Whether v8 optimizations should be enabled for the given |browser_context|
  // and |site_url|. Pass an empty GURL for |site_url| to get the default
  // optimization policy for |browser_context|. Don't resolve |site_url| to an
  // effective URL before passing it to this function.
  //
  // This is distinct from IsJitDisabledForSite(): IsJitDisabledForSite()
  // disables JIT compilation altogether in the process, which fully disables
  // wasm and forces v8 to operate in interpreted mode.
  // AreV8OptimizationsEnabledForSite() only controls the enabled-state of v8's
  // "higher tier" optimizers, leaving the basic JIT compiler and the wasm JIT
  // compiler unaffected.
  virtual bool AreV8OptimizationsEnabledForSite(
      BrowserContext* browser_context,
      const std::optional<base::SafeRef<ProcessSelectionUserData>>&
          process_selection_user_data,
      const GURL& site_url);

  // Whether v8 feature flag overrides are disallowed for the given `site_url`.
  virtual bool DisallowV8FeatureFlagOverridesForSite(const GURL& site_url);

  // Whether Advanced Protection is enabled for Android.
  // Returns false if build is not Android.
  virtual bool IsAndroidAdvancedProtectionEnabled();

  // Returns the URL-Keyed Metrics service for chrome:ukm.
  virtual ukm::UkmService* GetUkmService();

  // Returns the Origin Trials Settings. If the embedder does not support Origin
  // Trials, the method will return a null
  // blink::mojom::OriginTrialsSettingsPtr.
  virtual blink::mojom::OriginTrialsSettingsPtr GetOriginTrialsSettings();

  // Called when a keepalive request
  // (https://fetch.spec.whatwg.org/#request-keepalive-flag) is requested.
  virtual void OnKeepaliveRequestStarted(BrowserContext* browser_context);

  // Called when a keepalive request finishes either successfully or
  // unsuccessfully.
  virtual void OnKeepaliveRequestFinished();

  // Acquires an optional embedder hold for the active keepalive phase of a
  // browser-side fetch keepalive URLLoader. The returned ScopedClosureRunner
  // runs on loader destruction, or earlier when entering a long-lived retry
  // wait. Because that closure may run during `browser_context` teardown (as
  // loaders are torn down with its StoragePartition), the closure must not
  // bind or dereference `browser_context`.
  virtual base::ScopedClosureRunner AcquireFetchKeepAliveRequestHold(
      BrowserContext& browser_context);

  // Called when the user dismissed the XSLT deprecation warning banner with
  // the "don't show this again" checkbox checked. Embedders that support it
  // should persist this, and report it back to renderers through
  // `WebPreferences::is_xslt_deprecation_banner_suppressed`.
  // TODO(crbug.com/560233256): This method is temporary, and is only required
  // before XSLT is disabled by default in M158. It can be removed in M158, or
  // whenever XSLT is disabled by default (other than for origin trials and
  // enterprise policy).
  virtual void SuppressXSLTDeprecationBanner(
      RenderFrameHost* render_frame_host);

#if BUILDFLAG(IS_MAC)
  // Sets up the embedder sandbox parameters for the given sandbox type. Returns
  // true if parameters were successfully set up or false if no additional
  // parameters were set up.
  virtual bool SetupEmbedderSandboxParameters(
      sandbox::mojom::Sandbox sandbox_type,
      sandbox::SandboxSerializer* serializer);
#endif  // BUILDFLAG(IS_MAC)

  virtual void GetHyphenationDictionary(
      base::OnceCallback<void(const base::FilePath&)>);

  // Returns true if the embedder has an error page to show for the given http
  // status code.
  virtual bool HasErrorPage(int http_status_code);

  // Creates a controller that intermediates the exchange of ID tokens for the
  // given |web_contents|.
  virtual std::unique_ptr<webid::DialogController>
  CreateIdentityRequestDialogController(WebContents* web_contents);

  // Creates a digital credential provider to fetch from native apps.
  virtual std::unique_ptr<DigitalIdentityProvider>
  CreateDigitalIdentityProvider();

  // Creates a NativeIdpFetcher to interact with a native application identity
  // provider for the given `idp_origin`. Returns nullptr if not supported.
  virtual std::unique_ptr<NativeIdpFetcher> CreateNativeIdpFetcher(
      const url::Origin& idp_origin);

  // Returns true if JS dialogs from an iframe with different origin from the
  // main frame should be disallowed.
  virtual bool SuppressDifferentOriginSubframeJSDialogs(
      BrowserContext* browser_context);

  // Allows the embedder to provide an AnchorElementPreconnectDelegate that will
  // be used to make heuristics based preconnects.
  virtual std::unique_ptr<AnchorElementPreconnectDelegate>
  CreateAnchorElementPreconnectDelegate(RenderFrameHost& render_frame_host);

  // Allows the embedder to provide a PrefetchServiceDelegate that will be used
  // to make prefetches.
  virtual std::unique_ptr<PrefetchServiceDelegate>
  CreatePrefetchServiceDelegate(BrowserContext* browser_context);

  // Allows the embedder to provide a PrerenderWebContentsDelegate that will be
  // used to start prerendering in a new WebContents (i.e. new tab).
  virtual std::unique_ptr<PrerenderWebContentsDelegate>
  CreatePrerenderWebContentsDelegate();

  // Returns true if find-in-page should be disabled for a given `origin`.
  virtual bool IsFindInPageDisabledForOrigin(const url::Origin& origin);

  // Called on every WebContents creation.
  virtual void OnWebContentsCreated(WebContents* web_contents);

  // Allows overriding the policy of whether to assign documents to origin-keyed
  // agent clusters by default. That is, it controls the behaviour when the
  // Origin-Agent-Cluster header is absent.
  //
  // If the embedder returns true, this prevents the use of origin-keyed agent
  // clusters by default (i.e., when the Origin-Agent-Cluster header is absent).
  // If the embedder returns false, then the decision is based on
  // blink::features::kOriginAgentClusterDefaultEnabled instead.
  virtual bool ShouldDisableOriginAgentClusterDefault(
      BrowserContext* browser_context);

  // Whether a navigation in |render_frame_host| should preconnect early.
  virtual bool ShouldPreconnectNavigation(RenderFrameHost* render_frame_host);

  // This returns a dictionary that an embedder can use to pass data from the
  // browser to the renderer for error pages.
  // The |error_code| is the network error as specified in
  // `net/base/net_error_list.h`. Information is returned in a struct. Default
  // implementation returns nullptr.
  virtual mojom::AlternativeErrorPageOverrideInfoPtr
  GetAlternativeErrorPageOverrideInfo(
      content::NavigationHandle& navigation_handle,
      content::RenderFrameHost* render_frame_host,
      content::BrowserContext* browser_context,
      int32_t error_code);

  // Whether the outermost origin should be sent to the renderer. This is
  // needed if the outermost origin is an extension, but for normal pages
  // we do not want to expose this.
  virtual bool ShouldSendOutermostOriginToRenderer(
      const url::Origin& outermost_origin);

  // Returns true if a given filesystem: `url` navigation is allowed (i.e.
  // originates from a Chrome App). Returns false for all other
  // navigations.
  virtual bool IsFileSystemURLNavigationAllowed(
      content::BrowserContext* browser_context,
      const GURL& url);

#if BUILDFLAG(IS_ANDROID)
  // Returns true if navigation to `url`, which must have a content:// scheme,
  // is allowed. By default, returns false unless
  // features::kBlockContentUriNavigationByDefault is disabled. If false is
  // returned, navigation fails immediately with net::ERR_BLOCKED_BY_CLIENT
  // without falling through to external intent handling.
  virtual bool IsContentSchemeURLNavigationAllowed(const GURL& url);
#endif

  // Called when optionally blockable insecure content is displayed on a secure
  // page (resulting in mixed content).
  virtual void OnDisplayInsecureContent(WebContents* web_contents) {}

  // Returns the executable path to use for a child process with the given
  // `flags` (from ChildProcessHost) and `child_process_id` (which may be null
  // when called from contexts without a specific process ID), allowing
  // embedders to override the binary for specific child processes. Return an
  // empty FilePath to use the default path.
  virtual base::FilePath GetChildProcessPath(int flags,
                                             ChildProcessId child_process_id);

  // Checks if Isolated Web Apps are enabled, e.g. by feature flag
  // or in any other way.
  virtual bool AreIsolatedWebAppsEnabled(BrowserContext* browser_context);

  // Checks whether credentials should be included in fenced frame automatic
  // beacon requests, based on user cookie settings. Any cookies sent in an
  // automatic beacon response header will be honored and stored.
  //
  // `destination_url` is the URL that the automatic beacon is being sent to,
  // and the URL whose origin's cookies will be accessed.
  //
  // `top_frame_origin` is the main frame of the page that ran the auction that
  // resulted in the creation of the FencedFrameReporter that called this
  // function.
  //
  // TODO(crbug.com/40286778): After 3PCD, this will be dead code and should be
  // removed.
  virtual bool AreDeprecatedAutomaticBeaconCredentialsAllowed(
      content::BrowserContext* browser_context,
      const GURL& destination_url,
      const url::Origin& top_frame_origin);

  // Checks if file or directory pickers from the file system access web API
  // require a user gesture (transient activation). They usually do, but this
  // can be bypassed via admin policy.
  [[nodiscard]] virtual bool
  IsTransientActivationRequiredForShowFileOrDirectoryPicker(
      WebContents* web_contents);

  // Checks if the file picker from the file system access web API should be
  // blocked.
  virtual bool IsFileSystemAccessApiFilePickerAllowed(
      WebContents* web_contents);

  // Checks if `origin` should always receive a first-party StorageKey
  // in RenderFrameHostImpl. Currently in Chrome, this is true for all
  // extension origins.
  virtual bool ShouldUseFirstPartyStorageKey(const url::Origin& origin);

  // Returns the RenderFrameHost that should act as the effective top-level
  // frame for `render_frame_host`, or nullptr to fall back to the document
  // tree. Used in:
  //   - partitioning (StorageKey, IsolationInfo, NetworkIsolationKey,
  //     SiteForCookies)
  //   - ancestor-policy walks (CSP frame-ancestors, X-Frame-Options
  //     SAMEORIGIN, Embedding-requires-opt-in, Location.ancestorOrigins)
  //
  // The primary use case is MIME handler extensions (e.g., a full-page PDF
  // where Chrome wants the extension RFH, not the wrapper that embeds it,
  // to act as the effective top). Other embedders may decide to use this
  // hook for analogous cases.
  //
  // Implementations must return a non-null frame only when that frame is
  // genuinely the outermost user-meaningful frame. When an HTML page
  // explicitly iframes a sub-resource (e.g., `<iframe src="foo.pdf">`),
  // the embedder is a real web ancestor and must not be hidden;
  // implementations should return nullptr in that case.
  virtual RenderFrameHost* GetEffectiveTopFrameForPartitioning(
      RenderFrameHost* render_frame_host);

  // Allows the embedder to provide an alternate target RenderFrameHost for a
  // postMessage sent to `target_rfh`. This is used, for example, to route
  // messages in special cases. nullptr is returned if no override is needed.
  virtual RenderFrameHost* GetPostMessageTargetOverride(
      RenderFrameHost* target_rfh,
      const std::optional<blink::LocalFrameToken>& source_frame_token,
      const url::Origin& source_origin,
      const std::optional<url::Origin>& target_origin);

  // Returns true if the frame identified by `frame_tree_node_id`, committing
  // at `url`, should be treated as a secure-context inheritance root. Such a
  // frame acts as an independent security boundary that does not inherit an
  // insecure state from its embedder. Instead, the frame evaluates its
  // secure context status based solely on its own origin's trustworthiness,
  // ignoring the parent's status.
  //
  // This is used to isolate trusted environments embedded within potentially
  // insecure contexts. For example, MIME-handler extension OOPIFs need this
  // because they can be embedded under arbitrary (possibly HTTP) pages yet
  // must maintain their secure-context status to support features like
  // Service Workers.
  //
  // `parent_frame` is the evaluated frame's committed parent/embedder, or
  // nullptr for a main frame. The evaluated frame may be mid-navigation with
  // no committed RenderFrameHost yet, so it is identified by FrameTreeNode id.
  virtual bool IsSecureContextRoot(RenderFrameHost* parent_frame,
                                   FrameTreeNodeId frame_tree_node_id,
                                   const GURL& url);

  // Returns the origin of the owner of the document that `navigation_handle`
  // commits, if the embedder generates that document instead of using the
  // response body and reports an owner for it. Returns nullopt otherwise.
  //
  // The owner is the origin the embedder generated the document for. It is not
  // the document's own origin. The document still commits at the navigation's
  // URL with the origin computed for it as usual. For example, the page that
  // hosts a MIME handler extension's viewer has the origin of the site that
  // served the PDF, but its owner is the extension. See
  // `blink::WebFrame::GetGeneratedDocumentOwnerOrigin()` for how the renderer
  // may use the owner and which documents keep it.
  //
  // Called when the navigation's response starts, or when a navigation that
  // needs no URL loader begins, before a `RenderFrameHost` is picked for it, so
  // `navigation_handle.GetRenderFrameHost()` must not be used. Not called for a
  // same-document navigation, which keeps the current document's owner, or for
  // a navigation that is already an error page. If the navigation ends in an
  // error page later, the answer is dropped. Runs for every such navigation, so
  // it must be cheap.
  virtual std::optional<url::Origin> GetOwnerOriginForGeneratedDocument(
      NavigationHandle& navigation_handle);

  // Browser-side authoritative permission check, allowing embedders to grant
  // a file picker exemption to a known-trusted cross-origin subframe.
  // Contexts where `blink::StorageKey::IsThirdPartyContext()` is true are
  // rejected unconditionally before this hook is reached. Called only when
  // `render_frame_host`'s `StorageKey` is first-party and `requesting_origin`
  // differs from the outermost main frame's origin (same-origin first-party
  // contexts are allowed by default and never reach this hook). Returns true
  // if the embedder considers `render_frame_host` exempt (e.g., a MIME handler
  // extension frame). Default: false.
  virtual bool IsCrossOriginSubframeAllowedToShowFilePicker(
      RenderFrameHost* render_frame_host,
      const url::Origin& requesting_origin);

  // Returns an override that fully replaces the parent-imposed
  // `frame_policy.container_policy` at commit, or `std::nullopt` to
  // leave it untouched. Called from `CommitNavigation()` only; not
  // invoked on page-activating navigations (BFCache, prerender).
  virtual std::optional<network::ParsedPermissionsPolicy>
  GetContainerPolicyOverrideForCommit(NavigationHandle& navigation_handle);

  // Checks if the BeforeUnload Dialog event should be skipped.
  virtual bool ShouldSkipBeforeUnloadDialog(content::RenderFrameHost* rfh);

  // Allows the embedder to return a delegate for the responsiveness calculator.
  // The default implementation returns nullptr.
  virtual std::unique_ptr<base::ResponsivenessCalculatorDelegate>
  CreateResponsivenessCalculatorDelegate();

  // Callback will be called with either an error
  // (!=`FileSystemAccessStatus::kOk`) or a list of cloud file handles as
  // result.
  using GetCloudIdentifiersCallback = base::OnceCallback<void(
      blink::mojom::FileSystemAccessErrorPtr,
      std::vector<blink::mojom::FileSystemAccessCloudIdentifierPtr>)>;

  // Retrieve the identifiers the cloud storage providers use for a given
  // file/directory.
  virtual void GetCloudIdentifiers(
      const storage::FileSystemURL& url,
      FileSystemAccessPermissionContext::HandleType handle_type,
      GetCloudIdentifiersCallback callback);

  // Checks if the given BrowserContext allows to store the page loaded with
  // "Cache-control: no-store" header in BFCache.
  virtual bool ShouldAllowBackForwardCacheForCacheControlNoStorePage(
      content::BrowserContext* browser_context);

  // Returns false if documents at `url` must not be stored in, or restored
  // from, the back/forward cache (e.g. because `url` is blocked by enterprise
  // policy).
  virtual bool IsUrlAllowedForBackForwardCache(
      content::BrowserContext* browser_context,
      const GURL& url);

  // Determine whether Blob URL fetching should be restricted for a given
  // context.
  virtual bool IsBlobUrlPartitioningEnabled(
      content::BrowserContext* browser_context);

  // Checks whether window.name is allowed to be cleared for top-level
  // cross-site navigations that create a new BrowsingContextGroup.
  virtual bool IsClearWindowNameForNewBrowsingContextGroupAllowed(
      content::BrowserContext* browser_context);

  // Returns whether, when using SubCaptureTargets (cropTo, restrictTo),
  // the sub-capture target tokens should be associated with the *outermost*
  // main-frame or embedder. If not, then the direct main-frame will be used.
  // This even allows changing the WebContents being captured, which is a very
  // powerful feature, and is likely only appropriate on embedded systems
  // where the Web application is trusted.
  virtual bool UseOutermostMainFrameOrEmbedderForSubCaptureTargets() const;

  // Re-order audio device `infos` based on user preference. The ordering will
  // be from most preferred to least preferred.
  virtual void PreferenceRankVideoDeviceInfos(
      BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos);

  // Re-order video device `infos` based on user preference. The ordering will
  // be from most preferred to least preferred.
  virtual void PreferenceRankAudioDeviceInfos(
      BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos);

  // Prewarms the HTTP disk cache entries for the given URL and the
  // subresources if possible.
  // `initiator_origin` is the origin that triggers the prewarm request,
  // if it exists. More precisely:
  // - If the prewarm is triggered by navigation, `initiator_origin` is
  //   the navigation's initiator origin.
  // - If the prewarm is triggered by interactions with the contents of a
  //   document (e.g. anchor links), `initiator_origin` is the document's
  //   origin.
  // - For all other triggers (e.g. interaction with browser UI),
  //   `initiator_origin` is nullopt.
  // `initiator_origin` will be used to key the entry, along with the URL
  // for LCP prediction.
  virtual void MaybePrewarmHttpDiskCache(
      BrowserContext& browser_context,
      const std::optional<url::Origin>& initiator_origin,
      const GURL& navigation_url);

  enum class MultiCaptureChanged { kStarted, kStopped };

  // Notifies embedders that a the `state` of a multi capture with `label`
  // changed for a certain `capturer_rfh_id`. `stop_callback` can be used by
  // the embedder to terminate the newly started capture.
  virtual void NotifyMultiCaptureStateChanged(
      GlobalRenderFrameHostId capturer_rfh_id,
      const std::string& label,
      MultiCaptureChanged state,
      base::OnceClosure stop_callback);

  // BTM will be enabled in browser contexts for which this returns true. The
  // default implementation returns true for all contexts.
  virtual bool ShouldEnableBtm(BrowserContext* browser_context);

  // Called once for each BtmService instance when it's created.
  // BtmService::Get() is guaranteed to return the given instance if called
  // i.e., BtmService::Get(browser_context) == btm_service.
  virtual void OnBtmServiceCreated(BrowserContext* browser_context,
                                   BtmService* btm_service) {}

  // The default value returned by ContentBrowserClient::GetBtmRemoveMask().
  // This should contain everything known to //content that can be deleted by
  // domain or origin.
  static constexpr uint64_t kDefaultBtmRemoveMask =
      BrowsingDataRemover::DATA_TYPE_COOKIES |
      BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
      BrowsingDataRemover::DATA_TYPE_MEDIA_LICENSES |
      BrowsingDataRemover::DATA_TYPE_PRIVACY_SANDBOX |
      BrowsingDataRemover::DATA_TYPE_CACHE |
      BrowsingDataRemover::DATA_TYPE_DOWNLOADS |
      BrowsingDataRemover::DATA_TYPE_DEVICE_BOUND_SESSIONS |
      BrowsingDataRemover::DATA_TYPE_PREFETCH_CACHE |
      BrowsingDataRemover::DATA_TYPE_PRERENDER_CACHE |
      BrowsingDataRemover::DATA_TYPE_DECLARATIVE_PERFORMANCE_OBSERVER;

  // Get the `remove_mask` that BTM will pass to BrowsingDataRemover::Remove()
  // to delete storage for a site. This allows BTM to clear types of storage
  // added by embedders. The default implementation returns
  // kDefaultBtmRemoveMask.
  virtual uint64_t GetBtmRemoveMask();

  // BTM keeps separate records of storage and interactions for relevant sites.
  // It clears storage records for sites when their cookies are deleted, and
  // clears interaction records for sites when this method returns true, given
  // the `remove_mask` that a client passed to BrowsingDataRemover::Remove().
  // The default implementation returns true when clearing cookies.
  virtual bool ShouldBtmDeleteInteractionRecords(uint64_t remove_mask);

  // Allows the embedder to suppress the firing of the AXLoadComplete event.
  // Currently, this is only respected on Mac. Since VoiceOver on Mac will
  // move the focus to web content if the AXLoadComplete event is fired,
  // this is used to not move VoiceOver's focus on navigation. This is used
  // today to suppress the event when the user navigates to the new tab page.
  virtual bool ShouldSuppressAXLoadComplete(RenderFrameHost* rfh);

  // Called when a frame requests that the operating system's caption style
  // settings be shown.
  virtual void ShowCaptionSettings(RenderFrameHost* rfh);

  // Binds the AIManager for a given `browser_context` to `receiver`. The
  // created AIManager will be owned by the `context_user_data`. The
  // RenderFrameHost may be null if this is called for a service worker or
  // shared worker. If present, `rfh` will be used to listen for page visibility
  // changes, and that will be used to adjust priority of requests.
  virtual void BindAIManager(
      BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      RenderFrameHost* rfh,
      mojo::PendingReceiver<blink::mojom::AIManager> receiver);

  // Binds the TranslationManager for the given `process_host`,
  // `browser_context`, `context_user_data` and `origin` to `receiver`. The
  // created TranslationManager will be owned by the `context_user_data`.
  virtual void BindTranslationManager(
      RenderProcessHost* process_host,
      BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      const url::Origin& origin,
      mojo::PendingReceiver<blink::mojom::TranslationManager> receiver);

  // Binds to a singleton new instance of
  // `language_detection::ContentLanguageDetectionDriver` which receives the
  // model from a local file specified by a flag param..
  virtual void BindLanguageDetectionDriver(
      BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      mojo::PendingReceiver<
          language_detection::mojom::ContentLanguageDetectionDriver> receiver);

  // Binds `shape_detection::mojom::TextDetection` for a given non-null
  // `browser_context` and the requesting execution context (`context_data`).
  // Embedders may attach bound state to `context_data` to tie its lifetime to
  // the execution context, and should not retain `browser_context` beyond the
  // call. The default implementation forwards to the platform
  // `ShapeDetectionService`.
  virtual void BindTextDetection(
      BrowserContext* browser_context,
      ExecutionContextData& context_data,
      mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver);

#if !BUILDFLAG(IS_ANDROID)
  // Given the last committed URL of the RenderFrameHost, |frame_url|, and the
  // |manifest_id| of an app, the embedder should call |callback| with the
  // first matching web app ensuring:
  //
  // - |manifest_id| is equal to the found app id.
  // - |frame_url| is within the scope of the found app.
  // - The found app is locally installed in |browser_context|.
  //
  // When no app is found, |callback| should be called with a nullopt.
  virtual void QueryInstalledWebAppsByManifestId(
      const GURL& frame_url,
      const GURL& manifest_id,
      content::BrowserContext* browser_context,
      base::OnceCallback<void(std::optional<blink::mojom::RelatedApplication>)>
          callback);
#endif  // !BUILDFLAG(IS_ANDROID)

  // Indicates whether this client allows paint holding in cross-origin
  // navigations even if there was no user activation.
  virtual bool AllowNonActivatedCrossOriginPaintHolding();

  // Called when the tracing service is started.
  virtual void OnTracingServiceStarted() {}

  // Called when the tracing service has stopped.
  virtual void OnTracingServiceStopped() {}

  // Embedders can override the cross origin embedder policy of a local URL
  // navigation. A local URL is a URL with a local scheme as defined in
  // https://fetch.spec.whatwg.org/#local-scheme. Returns the cross origin
  // embedder policy to use, or std::nullopt if the cross origin embedder policy
  // should not be overridden.
  virtual std::optional<network::CrossOriginEmbedderPolicy>
  MaybeOverrideLocalURLCrossOriginEmbedderPolicy(
      content::NavigationHandle* navigation_handle);

  // Returns true if subframe zoom should be enabled for one or more features in
  // a higher layer.
  virtual bool ShouldEnableSubframeZoom();

  // Returns true if the given `url` should be prioritized for BFCache.
  // Depending on the corresponding feature flag values, the prioritized page
  // might be kept in BFCache even when it exceeds the entries limit.
  virtual bool ShouldPrioritizeForBackForwardCache(
      BrowserContext* browser_context,
      const GURL& url);

  // Should return true if the process priority of a renderer can be dynamically
  // adjusted depending on its visibility and other properties (i.e. audibility,
  // mirroring, etc). Defaults to returning true.
  virtual bool IsRendererProcessPriorityEnabled();

  // Returns a list of `KeepAliveRequestTracker` instances if `request` is
  // eligible to be tracked, or returns an empty list otherwise.
  //
  // `ukm_source_id` is the UKM ID to associate with the events logged by the
  // returned tracker.
  // `is_context_detached_callback` tells if the context of `request` is
  // detached at the time running the callback.
  virtual std::vector<std::unique_ptr<KeepAliveRequestTracker>>
  MaybeCreateKeepAliveRequestTracker(
      const network::ResourceRequest& request,
      std::optional<ukm::SourceId> ukm_source_id,
      content::BrowserContext* browser_context,
      KeepAliveRequestTracker::IsContextDetachedCallback
          is_context_detached_callback);

  // Allows embedder to override the clipboard types if a policy has inspected
  // or modified the clipboard content. This is called by the browser process
  // when a renderer needs to read available formats. Returns `std::nullopt` if
  // there is no override for the current clipboard state.
  virtual std::optional<std::vector<std::u16string>>
  GetClipboardTypesIfPolicyApplied(
      const ui::ClipboardSequenceNumberToken& seqno);

#if !BUILDFLAG(IS_ANDROID)
  // Gives the content embedder a chance to disallow a credential request,
  // for example if there's an active actor task in the tab associated with
  // `web_contents`.
  virtual bool ShouldDisallowCredentialRequest(WebContents* web_contents);
#endif  // !BUILDFLAG(IS_ANDROID)

  // Whether to animate back-forward transition gestures with a screenshot of
  // the destination.
  virtual bool ShouldAnimateBackForwardTransitions();

  // Returns the enterprise policy or user setting override for the CPU
  // performance tier, if one is configured.
  virtual std::optional<int> GetCpuPerformanceTierOverride(
      BrowserContext* browser_context);

  // Describes the type of logins assisted by the browser via passkeys or
  // federation.
  enum class AssistedLoginType {
    kFedCmPassive,
    kFedCmActive,
    kPasskeyStoredInGPM,
    kPasskeyStoredInWindowsHello,
    kPasskeyStoredInICloudKeychain,
    kPasskeyStoredInChromeProfile,
    kPasskeyHybrid,
    kPasskeySecurityKey,
  };

  // Records a browser-assisted login. This is used to record metrics in the
  // embedder. This covers federated and webauthn assisted logins.
  virtual void RecordAssistedLogin(AssistedLoginType login_type);

  // Determines whether storage quota behavior is overridden by either a user
  // choice or enterprise policy. True should result in static values being
  // returned by quota APIs, false in dynamic ones, regardless of command line
  // flags or launches.
  // Returns std::nullopt if there is no overridden value.
  virtual std::optional<bool> GetOverrideValueForStaticStorageQuota(
      BrowserContext* browser_context);

  // Returns a URL prefix for a server that resolves DNS TXT records or the
  // empty string if this is not supported.
  // The record to query will be appended to this string (url-escaped). The
  // returned data must be JSON in the the format described here:
  // https://developers.google.com/speed/public-dns/docs/doh/json
  virtual std::string GetDnsTxtResolverUrlPrefix();

  // Returns true if the given redirected destination url `url` of the given
  // `browser_context` should be allowed for prefetch redirect.
  // `embedder_histogram_suffix` is used to determine whether this is a trigger
  // of interest.
  // TODO(crbug.com/479250358): Figure out a better way for identifying the
  // trigger. The parameter `embedder_histogram_suffix` corresponds to
  // `PrefetchBrowserInitiatorInfo::embedder_histogram_suffix_`.
  virtual bool ShouldAllowPrefetchRedirection(
      content::BrowserContext& browser_context,
      const GURL& url,
      const std::string& embedder_histogram_suffix);

#if BUILDFLAG(IS_ANDROID)
  // Gives the content embedder a chance to allow a system UI popup that
  // content opens directly, e.g. date/time pickers and select dropdowns. These
  // popups can extend beyond the bounds of the web contents. Popups that
  // content delegates to the embedder through WebContentsDelegate, such as
  // file choosers and color pickers, are controlled by the embedder directly.
  virtual bool ShouldAllowSystemUiPopups(WebContents* web_contents);
#endif

  // Allows the embedder to modify the request headers for a prefetch request
  // initiated by `content::PrefetchContainer` (not by other prefetches).
  //
  // This performs a part of the operations that would be done by
  // `URLLoaderThrottle`s of `CreateURLLoaderThrottles()`. Currently,
  // `CreateURLLoaderThrottles()` is not applied to
  // `content::PrefetchContainer`. As a workaround, this function applies some
  // necessary operations until the prefetch supports
  // `CreateURLLoaderThrottles()`.
  //
  // The embedder implementation is expected to add:
  // - headers that should be removed when the request is redirection to
  //   `removed_headers` (For non-redirect prefetch requests, the caller ignores
  //   this vector),
  // - headers that should be present on the request to `modified_headers`, and
  // - cors-exempt headers that should be present on the request to
  //   `modified_cors_exempt_headers`.
  virtual void ModifyRequestHeadersForPrefetch(
      const GURL& url,
      std::vector<std::string>& removed_headers,
      net::HttpRequestHeaders& modified_headers,
      net::HttpRequestHeaders& modified_cors_exempt_headers);

  // Allows the embedder to update the cors exempt header list for a new
  // NetworkContext created for a cross-site prefetch request initiated by
  // `content::PrefetchContainer` (not by other prefetches).
  virtual void UpdateCorsExemptHeaderForPrefetch(
      network::mojom::NetworkContextParams* params);

  // Returns whether to enable concrete cross-origin isolation, which gives
  // access to cross-origin isolated APIs. If this return false, logical
  // cross-origin isolation will be applied instead, which applies web-visible
  // restrictions but does not give access to cross-origin isolated APIs.
  virtual bool OriginSupportsConcreteCrossOriginIsolation(
      content::BrowserContext* browser_context,
      const url::Origin& origin);

  // Returns true if `url` belongs to a privileged or trusted scheme (such as
  // WebUI, DevTools, or an embedder-specific extension scheme) that should be
  // exempt from top-level window size checks in `WebContentsBasedCanceller`.
  virtual bool IsExemptFromWindowSizeCheck(const GURL& url);

  // Returns true if `web_contents` is used for NoStatePrefetch and will not be
  // rendered.
  virtual bool IsNoStatePrefetch(WebContents* web_contents);
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_CONTENT_BROWSER_CLIENT_H_
