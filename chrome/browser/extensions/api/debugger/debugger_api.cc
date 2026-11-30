// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Implements the Chrome Extensions Debugger API.

#include "chrome/browser/extensions/api/debugger/debugger_api.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_host.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#include "pdf/buildflags.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/extensions/api/debugger/extension_dev_tools_message_delegate.h"
#else
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/api/debugger/extension_dev_tools_infobar_delegate.h"
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/grit/generated_resources.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/strings/grit/ui_strings.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/devtools/chrome_devtools_manager_delegate.h"
#include "extensions/browser/guest_view/mime_handler_view/mime_handler_view_guest.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/common/pdf_util.h"
#include "pdf/pdf_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

using content::DevToolsAgentHost;
using content::RenderProcessHost;
using content::RenderWidgetHost;
using content::WebContents;

namespace Attach = extensions::api::debugger::Attach;
namespace Detach = extensions::api::debugger::Detach;
namespace OnDetach = extensions::api::debugger::OnDetach;
namespace OnEvent = extensions::api::debugger::OnEvent;
namespace SendCommand = extensions::api::debugger::SendCommand;

#if BUILDFLAG(IS_ANDROID)
namespace ui {
class WindowAndroid;
}
#endif  // BUILDFLAG(IS_ANDROID)

namespace extensions {
class ExtensionRegistry;
class ExtensionDevToolsClientHost;

namespace {

constexpr char kAlreadyAttachedError[] =
    "Another debugger is already attached to the * with id: *.";
constexpr char kNoTargetError[] = "No * with given id *.";
constexpr char kInvalidTargetError[] =
    "Either tab id or extension id must be specified.";
constexpr char kNotAttachedError[] =
    "Debugger is not attached to the * with id: *.";
constexpr char kProtocolVersionNotSupportedError[] =
    "Requested protocol version is not supported: *.";
constexpr char kRestrictedError[] = "Cannot attach to this target.";
constexpr char kDetachedWhileHandlingError[] =
    "Detached while handling command.";
constexpr char kFileUrlsRequireFileAccess[] =
    "Cannot navigate to a file URL without local file access.";
constexpr char kDebuggerDisabledByScreenshotPolicy[] =
    "Screenshot capture is restricted by policy.";
constexpr char kDebuggerDisabledByTargetDlpPolicy[] =
    "Screenshot capture is restricted on this target.";
constexpr char kDebuggerDisabledByPolicyBlockedHosts[] =
    "Host access is restricted by policy.";

constexpr char kTabTargetType[] = "tab";
constexpr char kBackgroundPageTargetType[] = "background page";
constexpr char kOpaqueTargetType[] = "target";

// Helpers --------------------------------------------------------------------

void CopyDebuggee(Debuggee* dst, const Debuggee& src) {
  dst->tab_id = src.tab_id;
  dst->extension_id = src.extension_id;
  dst->target_id = src.target_id;
}

void DebuggerSessionFromDebugee(DebuggerSession& dst,
                                const Debuggee& src,
                                std::string* maybe_session_id) {
  dst.tab_id = src.tab_id;
  dst.extension_id = src.extension_id;
  dst.target_id = src.target_id;
  if (maybe_session_id) {
    dst.session_id = *maybe_session_id;
  }
}

void DebuggeeFromDebuggerSession(Debuggee& dst, const DebuggerSession& src) {
  dst.tab_id = src.tab_id;
  dst.extension_id = src.extension_id;
  dst.target_id = src.target_id;
}

#if BUILDFLAG(ENABLE_PDF)
// Returns whether `url` is the URL for the built-in PDF extension.
bool IsPdfExtensionUrl(const GURL& url) {
  return url.GetScheme() == kExtensionScheme &&
         url.GetHost() == extension_misc::kPdfExtensionId;
}

// Returns whether `principal` is for the built-in PDF extension.
bool IsPdfExtensionPrincipal(const content::SecurityPrincipal& principal) {
  return principal.SchemeIs(kExtensionScheme) &&
         principal.GetHost() == extension_misc::kPdfExtensionId;
}
#endif  // BUILDFLAG(ENABLE_PDF)

bool ExtensionMayAttachToTargetProfile(Profile* extension_profile,
                                       bool allow_incognito_access,
                                       DevToolsAgentHost& agent_host) {
  Profile* profile =
      Profile::FromBrowserContext(agent_host.GetBrowserContext());
  if (!profile) {
    return false;
  }
  if (!extension_profile->IsSameOrParent(profile)) {
    return false;
  }
  return profile == extension_profile || allow_incognito_access;
}

// Returns true if the given |Extension| is allowed to attach to the specified
// |url|.
bool ExtensionMayAttachToURL(const Extension& extension,
                             Profile* extension_profile,
                             const GURL& url,
                             std::string* error) {
  // Allow the extension to attach to about:blank and empty URLs.
  if (url.is_empty() || url == "about:" || url.IsAboutBlank()) {
    return true;
  }

  if (url == content::kUnreachableWebDataURL) {
    return true;
  }

  // NOTE: The `debugger` permission implies all URLs access (and indicates
  // such to the user), so we don't check explicit page access. However, we
  // still need to check if it's an otherwise-restricted URL.
  // NOTE: blob URLs are generally restricted but debugger should be able to
  // attach if it has access to the origin that created the blob.
  // See https://crbug.com/40285404.
  const GURL& url_for_restriction_check =
      url.SchemeIsBlob() ? url::Origin::Create(url).GetURL() : url;

  bool allow_on_extension_urls =
      ::extensions::switches::AreExtensionsOnExtensionURLsAllowed();
  if (url_for_restriction_check.SchemeIs(extensions::kExtensionScheme) &&
      url_for_restriction_check.host() != extension.id() &&
      !allow_on_extension_urls) {
    *error = manifest_errors::kCannotAccessExtensionUrl;
    return false;
  }

  if (url_for_restriction_check.SchemeIsFile() &&
      !util::AllowFileAccess(extension.id(), extension_profile)) {
    *error = kFileUrlsRequireFileAccess;
    return false;
  }

  if (extension.permissions_data()->IsRestrictedUrl(url_for_restriction_check,
                                                    error)) {
    return false;
  }

  // Fallback to per-URL host policy check when strict attach-time restrictions
  // are disabled via kill switch (crbug.com/561948316).
  if (!base::FeatureList::IsEnabled(
          extensions_features::kExtensionDebuggerStrictPolicyRestrictions) &&
      extension.permissions_data()->IsPolicyBlockedHost(
          url_for_restriction_check)) {
    *error = extension_misc::kPolicyBlockedScripting;
    return false;
  }

  return true;
}

// Returns whether the extension may attach to a frame. `frame_url` is the URL
// of the frame, If querying about a frame, `page_url` is non-null, and
// identifies the URL of the outermost frame.
bool ExtensionMayAttachToURLOrInnerURL(const Extension& extension,
                                       Profile* extension_profile,
                                       const GURL& frame_url,
                                       const GURL* page_url,
                                       std::string* error) {
  // cid: URLs within file: urls are just parts of the top level page, and don't
  // represent new origins. We skip over these and instead test against the
  // top-level page URL.
  if (page_url && page_url->SchemeIsFile() &&
      frame_url.SchemeIs(url::kContentIDScheme)) {
    return ExtensionMayAttachToURLOrInnerURL(extension, extension_profile,
                                             *page_url, nullptr, error);
  }

  if (!ExtensionMayAttachToURL(extension, extension_profile, frame_url,
                               error)) {
    return false;
  }
  // For nested URLs, make sure ExtensionMayAttachToURL() allows both
  // the outer and the inner URLs.
  if (frame_url.inner_url() &&
      !ExtensionMayAttachToURL(extension, extension_profile,
                               *frame_url.inner_url(), error)) {
    return false;
  }
  return true;
}

constexpr char kBrowserTargetId[] = "browser";

bool ExtensionIsTrusted(const Extension& extension) {
  if (extension.id() != extension_misc::kPerfettoUIExtensionId) {
    return false;
  }
  return !Manifest::IsUnpackedLocation(extension.location()) ||
         base::CommandLine::ForCurrentProcess()->HasSwitch(
             ::switches::kAllowUnpackedPerfettoExtension);
}

// Returns whether the extension may attach to an embedder frame.
bool ExtensionMayAttachToEmbedderFrame(const Extension& extension,
                                       Profile* extension_profile,
                                       content::RenderFrameHost* embedder_frame,
                                       const GURL& page_url,
                                       std::string* error) {
  CHECK(embedder_frame);
  if (embedder_frame->GetWebUI()) {
    *error = manifest_errors::kCannotAccessChromeUrl;
    return false;
  }
  if (content::WebContents::FromRenderFrameHost(embedder_frame)
          ->IsPrivileged()) {
    *error = manifest_errors::kCannotAccessPage;
    return false;
  }
  return ExtensionMayAttachToURLOrInnerURL(
             extension, extension_profile,
             embedder_frame->GetLastCommittedURL(), &page_url, error) &&
         ExtensionMayAttachToURLOrInnerURL(extension, extension_profile,
                                           embedder_frame->GetSiteInstance()
                                               ->GetSecurityPrincipal()
                                               .GetDeprecatedSiteURL(),
                                           &page_url, error);
}

bool ExtensionMayAttachToRenderFrameHost(
    const Extension& extension,
    Profile* extension_profile,
    content::RenderFrameHost* render_frame_host,
    std::string* error) {
  const GURL& page_url = render_frame_host->GetOutermostMainFrameOrEmbedder()
                             ->GetLastCommittedURL();
  for (content::RenderFrameHost* frame =
           render_frame_host->GetParentOrOuterDocumentOrEmbedder();
       frame; frame = frame->GetParentOrOuterDocumentOrEmbedder()) {
    if (!ExtensionMayAttachToEmbedderFrame(extension, extension_profile, frame,
                                           page_url, error)) {
      return false;
    }
  }
  bool result = true;
  render_frame_host->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
#if BUILDFLAG(ENABLE_EXTENSIONS)
        // If `rfh` is attached to an inner MimeHandlerViewGuest, skip it when
        // checking an ancestor frame. This is done to fix crbug.com/40213673
        // because an extension cannot inspect another extension. Do not skip if
        // `rfh` is the target `render_frame_host` itself so that extensions
        // cannot attach directly to the guest frame.
        if (rfh != render_frame_host &&
            MimeHandlerViewGuest::FromRenderFrameHost(rfh)) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_PDF)
        // The PDF extension frame would normally prevent all other frames in
        // the frame tree from being attachable. Skip it and its children when
        // checking an ancestor frame so this doesn't occur. Do not skip if
        // `rfh` is the target `render_frame_host` itself, and disallow direct
        // attachment to the PDF content frame. Check both the last committed
        // origin and the SecurityPrincipal for the PDF extension frame,
        // because this method may be called in the middle of a navigation where
        // the SecurityPrincipal has been updated but navigation hasn't
        // committed yet.
        if (chrome_pdf::features::IsOopifPdfEnabled() &&
            rfh != render_frame_host &&
            (IsPdfExtensionOrigin(rfh->GetLastCommittedOrigin()) ||
             IsPdfExtensionPrincipal(
                 rfh->GetSiteInstance()->GetSecurityPrincipal()))) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        if (rfh->GetProcess()->IsPdf()) {
          *error = kRestrictedError;
          result = false;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }
#endif  // BUILDFLAG(ENABLE_PDF)

        if (rfh->GetWebUI()) {
          *error = manifest_errors::kCannotAccessChromeUrl;
          result = false;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }

        // A privileged WebContents (see //chrome's PrivilegedWebContents) is
        // invisible to extensions: block the debugger from attaching so an
        // extension with the "debugger" permission can neither inspect it nor
        // run script in it.
        if (content::WebContents* web_contents =
                content::WebContents::FromRenderFrameHost(rfh);
            web_contents && web_contents->IsPrivileged()) {
          *error = manifest_errors::kCannotAccessPage;
          result = false;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }

        // We check both the last committed URL and the SiteURL because this
        // method may be called in the middle of a navigation where the SiteURL
        // has been updated but navigation hasn't committed yet.
        if (!ExtensionMayAttachToURLOrInnerURL(extension, extension_profile,
                                               rfh->GetLastCommittedURL(),
                                               &page_url, error) ||
            !ExtensionMayAttachToURLOrInnerURL(extension, extension_profile,
                                               rfh->GetSiteInstance()
                                                   ->GetSecurityPrincipal()
                                                   .GetDeprecatedSiteURL(),
                                               &page_url, error)) {
          result = false;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }

        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });
  return result;
}

bool ExtensionMayAttachToWebContents(const Extension& extension,
                                     Profile* extension_profile,
                                     WebContents& web_contents,
                                     std::string* error) {
  content::RenderFrameHost* main = web_contents.GetPrimaryMainFrame();
  content::RenderFrameHost* outer = main->GetOutermostMainFrameOrEmbedder();
  if (outer != main) {
    content::WebContents* outer_wc =
        content::WebContents::FromRenderFrameHost(outer);
    if (auto* helper = security_interstitials::SecurityInterstitialTabHelper::
            FromWebContents(outer_wc);
        helper && helper->IsDisplayingInterstitial()) {
      *error = kRestrictedError;
      return false;
    }
    if (!ExtensionMayAttachToURL(extension, extension_profile,
                                 outer_wc->GetLastCommittedURL(), error)) {
      return false;
    }
    if (outer_wc->GetController().GetPendingEntry() &&
        !ExtensionMayAttachToURL(
            extension, extension_profile,
            outer_wc->GetController().GetPendingEntry()->GetURL(), error)) {
      return false;
    }
  }
  security_interstitials::SecurityInterstitialTabHelper*
      security_interstitial_tab_helper = security_interstitials::
          SecurityInterstitialTabHelper::FromWebContents(&web_contents);
  if (security_interstitial_tab_helper &&
      security_interstitial_tab_helper->IsDisplayingInterstitial()) {
    *error = kRestrictedError;
    return false;
  }
  // This is *not* redundant to the checks below, as
  // web_contents.GetLastCommittedURL() may be different from
  // web_contents.GetPrimaryMainFrame()->GetLastCommittedURL(), with the
  // former being a 'virtual' URL as obtained from NavigationEntry.
  if (!ExtensionMayAttachToURL(extension, extension_profile,
                               web_contents.GetLastCommittedURL(), error)) {
    return false;
  }
  if (web_contents.GetController().GetPendingEntry() &&
      !ExtensionMayAttachToURL(
          extension, extension_profile,
          web_contents.GetController().GetPendingEntry()->GetURL(), error)) {
    return false;
  }

  return ExtensionMayAttachToRenderFrameHost(
      extension, extension_profile, web_contents.GetPrimaryMainFrame(), error);
}

content::StoragePartition* GetGuestPartitionForAgentHost(
    DevToolsAgentHost& agent_host) {
  content::StoragePartition* partition = agent_host.GetStoragePartition();
  if (!partition) {
    return nullptr;
  }
  if (RenderProcessHost* rph = agent_host.GetProcessHost()) {
    CHECK_EQ(partition->IsGuest(), rph->IsForGuestsOnly());
  }
  return partition->IsGuest() ? partition : nullptr;
}

// Returns whether `extension` may attach to non-WebContents targets (such as
// service workers or shared workers) running in a guest `StoragePartition`.
// Because worker `DevToolsAgentHost`s have no `WebContents` (and shared/service
// workers have no parent host ID), we locate the `kTypeGuest` host(s) in the
// same `StoragePartition` to check their embedder `WebContents`, failing closed
// if no live guest `WebContents` exists in `partition`.
bool ExtensionMayAttachToGuestPartition(const Extension& extension,
                                        Profile* extension_profile,
                                        content::StoragePartition& partition,
                                        std::string* error) {
  bool found_guest = false;
  for (const auto& host : DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() != DevToolsAgentHost::kTypeGuest) {
      continue;
    }
    if (host->GetStoragePartition() != &partition) {
      continue;
    }
    content::RenderProcessHost* rph = host->GetProcessHost();
    if (!rph) {
      continue;
    }
    CHECK(rph->IsForGuestsOnly());
    if (content::WebContents* wc = host->GetWebContents()) {
      found_guest = true;
      if (!ExtensionMayAttachToWebContents(extension, extension_profile, *wc,
                                           error)) {
        return false;
      }
    }
  }
  if (!found_guest) {
    *error = kRestrictedError;
    return false;
  }
  return true;
}

bool ExtensionMayAttachToAgentHost(const Extension& extension,
                                   bool allow_incognito_access,
                                   Profile* extension_profile,
                                   DevToolsAgentHost& agent_host,
                                   std::string* error) {
  if (!ExtensionMayAttachToTargetProfile(extension_profile,
                                         allow_incognito_access, agent_host)) {
    *error = kRestrictedError;
    return false;
  }
  if (WebContents* wc = agent_host.GetWebContents()) {
    return ExtensionMayAttachToWebContents(extension, extension_profile, *wc,
                                           error);
  }
  if (content::StoragePartition* partition =
          GetGuestPartitionForAgentHost(agent_host)) {
    if (!ExtensionMayAttachToGuestPartition(extension, extension_profile,
                                            *partition, error)) {
      return false;
    }
  }

  const GURL& url = agent_host.GetURL();
  if (!ExtensionMayAttachToURL(extension, extension_profile, url, error)) {
    return false;
  }

  // For worker targets, always check the parent's URL to prevent security
  // bypass if the worker was spawned by a restricted page.
  std::string type = agent_host.GetType();
  if (type == DevToolsAgentHost::kTypeDedicatedWorker ||
      type == DevToolsAgentHost::kTypeSharedWorker ||
      type == DevToolsAgentHost::kTypeOther) {
    std::string parent_id = agent_host.GetParentId();
    if (parent_id.empty()) {
      parent_id = agent_host.GetParentFrameId();
    }

    bool verified_parent = false;
    if (!parent_id.empty()) {
      scoped_refptr<DevToolsAgentHost> parent_host =
          DevToolsAgentHost::GetForId(parent_id);
      if (parent_host) {
        verified_parent = true;
        if (!ExtensionMayAttachToAgentHost(extension, allow_incognito_access,
                                           extension_profile, *parent_host,
                                           error)) {
          return false;
        }
      }
    }

    if (!verified_parent && url.is_empty()) {
      // If we couldn't verify the parent (either no ID or stale ID), and the
      // URL is empty, we can't determine access. For known worker types, we
      // block it.
      if (type != DevToolsAgentHost::kTypeOther) {
        *error = kRestrictedError;
        return false;
      }
    }
  }

  return true;
}

}  // namespace

// ExtensionDevToolsClientHost ------------------------------------------------

using AttachedClientHosts = std::set<ExtensionDevToolsClientHost*>;
AttachedClientHosts& GetAttachedClientHosts() {
  static base::NoDestructor<AttachedClientHosts> attached_client_hosts;
  return *attached_client_hosts;
}

class ExtensionDevToolsClientHost : public content::DevToolsAgentHostClient,
                                    public ExtensionRegistryObserver,
                                    public ProfileObserver {
 public:
  ExtensionDevToolsClientHost(
      Profile* profile,
      DevToolsAgentHost* agent_host,
      scoped_refptr<const Extension> extension,
      std::optional<WorkerId> extension_service_worker_id,
      const Debuggee& debuggee);

  ExtensionDevToolsClientHost(const ExtensionDevToolsClientHost&) = delete;
  ExtensionDevToolsClientHost& operator=(const ExtensionDevToolsClientHost&) =
      delete;

  ~ExtensionDevToolsClientHost() override;

  std::string GetTypeForMetrics() override { return "Extension"; }

  bool Attach();
#if BUILDFLAG(IS_ANDROID)
  // Creates the "Foo started debugging this browser" warning. Android uses
  // the messages API for this.
  void CreateWarningMessage();
#else
  // Creates the "Foo started debugging this browser" warning.
  // Win/Mac/Linux/Chrome OS use the infobar API for this.
  void CreateWarningInfobar();
#endif
  const ExtensionId& extension_id() { return extension_->id(); }
  DevToolsAgentHost* agent_host() { return agent_host_.get(); }
  void RespondDetachedToPendingRequests();
  void Close();
  void SendMessageToBackend(DebuggerSendCommandFunction* function,
                            const std::string& method,
                            SendCommand::Params::CommandParams* command_params,
                            std::optional<std::string> session_id);

  // Closes connection as terminated by the user.
  void WarningUiDestroyed();

  // DevToolsAgentHostClient interface.
  void AgentHostClosed(DevToolsAgentHost* agent_host) override;
  void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override;
  bool MayAttachToRenderFrameHost(
      content::RenderFrameHost* render_frame_host) override;
  bool MayAttachToWorker(content::DevToolsAgentHost* agent_host) override;
  bool MayAttachToURL(const GURL& url, bool is_webui) override;
  bool IsTrusted() override;
  bool MayReadLocalFiles() override;
  bool MayWriteLocalFiles() override;
  std::optional<url::Origin> GetNavigationInitiatorOrigin() override;

 private:
  using PendingRequests =
      std::map<int, scoped_refptr<DebuggerSendCommandFunction>>;

  void SendDetachedEvent();

  void OnAppTerminating();

  // ExtensionRegistryObserver implementation.
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override;
  // ProfileObserver implementation
  void OnProfileWillBeDestroyed(Profile* profile) override;

  raw_ptr<Profile> profile_;
  scoped_refptr<DevToolsAgentHost> agent_host_;
  scoped_refptr<const Extension> extension_;
  // The WorkerId of the extension service worker that called attach() for this
  // client host, if any.
  const std::optional<WorkerId> extension_service_worker_id_;

  Debuggee debuggee_;
  base::CallbackListSubscription on_app_terminating_subscription_;
  int last_request_id_ = 0;
  PendingRequests pending_requests_;
#if BUILDFLAG(IS_ANDROID)
  // Android uses the messages API for warnings.
  std::unique_ptr<ExtensionDevToolsMessageDelegate> warning_message_;
#else
  // Win/Mac/Linux/Chrome OS use the infobar API for warnings.
  base::CallbackListSubscription warning_infobar_subscription_;
#endif
  api::debugger::DetachReason detach_reason_ =
      api::debugger::DetachReason::kTargetClosed;

  // A service worker keepalive used to keep the associated worker alive while
  // this client is attached. Only used if `extension_service_worker_id_` has a
  // value.
  std::optional<base::Uuid> service_worker_keepalive_;

  // Listen to extension unloaded notification.
  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      extension_registry_observation_{this};
  // Set of child session IDs and target IDs suppressed from the extension.
  std::set<std::string> suppressed_session_ids_;
  std::set<std::string> suppressed_target_ids_;

  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::WeakPtrFactory<ExtensionDevToolsClientHost> weak_factory_{this};
};

ExtensionDevToolsClientHost::ExtensionDevToolsClientHost(
    Profile* profile,
    DevToolsAgentHost* agent_host,
    scoped_refptr<const Extension> extension,
    std::optional<WorkerId> extension_service_worker_id,
    const Debuggee& debuggee)
    : profile_(profile),
      agent_host_(agent_host),
      extension_(std::move(extension)),
      extension_service_worker_id_(std::move(extension_service_worker_id)) {
  CopyDebuggee(&debuggee_, debuggee);

  GetAttachedClientHosts().insert(this);

  // ExtensionRegistryObserver listen extension unloaded and detach debugger
  // from there.
  extension_registry_observation_.Observe(ExtensionRegistry::Get(profile_));
  profile_observation_.Observe(profile_);

  // RVH-based agents disconnect from their clients when the app is terminating
  // but shared worker-based agents do not.
  // Disconnect explicitly to make sure that |this| observer is not leaked.
  on_app_terminating_subscription_ =
      browser_shutdown::AddAppTerminatingCallback(
          base::BindOnce(&ExtensionDevToolsClientHost::OnAppTerminating,
                         base::Unretained(this)));
}

bool ExtensionDevToolsClientHost::Attach() {
  // Attach to debugger and tell it we are ready.
  if (!agent_host_->AttachClient(this)) {
    return false;
  }

  // We allow policy-installed extensions to circumvent the normal
  // infobar warning. See crbug.com/41302695.
  const bool suppress_warning =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kSilentDebuggerExtensionAPI) ||
      Manifest::IsPolicyLocation(extension_->location());

  if (!suppress_warning) {
#if BUILDFLAG(IS_ANDROID)
    CreateWarningMessage();
#else
    CreateWarningInfobar();
#endif
  }

  if (extension_service_worker_id_) {
    ProcessManager* process_manager = ProcessManager::Get(profile_);
    CHECK(process_manager);
    // The service worker should definitely be registered at this point.
    CHECK(process_manager->HasServiceWorker(*extension_service_worker_id_));
    service_worker_keepalive_ =
        process_manager->IncrementServiceWorkerKeepaliveCount(
            *extension_service_worker_id_,
            content::ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout,
            Activity::DEBUGGER, /*extra_data=*/std::string());
  }

  return true;
}

#if BUILDFLAG(IS_ANDROID)
// Android uses the messages API for the warning message.
void ExtensionDevToolsClientHost::CreateWarningMessage() {
  if (warning_message_) {
    // Already open.
    return;
  }
  WebContents* web_contents = agent_host_->GetWebContents();
  if (!web_contents) {
    return;
  }
  ui::WindowAndroid* window = web_contents->GetTopLevelNativeWindow();
  if (!window) {
    return;
  }
  warning_message_ = std::make_unique<ExtensionDevToolsMessageDelegate>(
      extension_->name(),
      base::BindOnce(&ExtensionDevToolsClientHost::WarningUiDestroyed,
                     base::Unretained(this)));
  warning_message_->Show(window);
}
#else
// Win/Mac/Linux/Chrome OS use the infobar API for the warning message.
void ExtensionDevToolsClientHost::CreateWarningInfobar() {
  if (infobars::IsInfoBarMigrated(
          infobars::InfoBarDelegate::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE)) {
    ExtensionDevToolsInfoBarController::GetInstance()->OnClientHostAttached(
        this, extension_->name());
  } else {
    warning_infobar_subscription_ = ExtensionDevToolsInfoBarDelegate::Create(
        extension_id(), extension_->name(),
        base::BindOnce(&ExtensionDevToolsClientHost::WarningUiDestroyed,
                       base::Unretained(this)));
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

ExtensionDevToolsClientHost::~ExtensionDevToolsClientHost() {
  GetAttachedClientHosts().erase(this);

#if !BUILDFLAG(IS_ANDROID)
  if (infobars::IsInfoBarMigrated(
          infobars::InfoBarDelegate::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE)) {
    ExtensionDevToolsInfoBarController::GetInstance()->OnClientHostDetached(
        this);
  }
#endif

  // Decrement the associated worker keepalive, if any.
  if (service_worker_keepalive_) {
    CHECK(extension_service_worker_id_);
    ProcessManager* process_manager = ProcessManager::Get(profile_);
    CHECK(process_manager);
    // The worker may have terminated for other reasons. Only decrement the
    // keepalive if it's still around.
    if (process_manager->HasServiceWorker(*extension_service_worker_id_)) {
      process_manager->DecrementServiceWorkerKeepaliveCount(
          *extension_service_worker_id_, *service_worker_keepalive_,
          Activity::DEBUGGER, /*extra_data=*/std::string());
    }
  }
}

// DevToolsAgentHostClient implementation.
void ExtensionDevToolsClientHost::AgentHostClosed(
    DevToolsAgentHost* agent_host) {
  CHECK(agent_host == agent_host_.get(), base::NotFatalUntil::M161);
  RespondDetachedToPendingRequests();
  SendDetachedEvent();
  delete this;
}

void ExtensionDevToolsClientHost::Close() {
  agent_host_->DetachClient(this);
  delete this;
}

void ExtensionDevToolsClientHost::SendMessageToBackend(
    DebuggerSendCommandFunction* function,
    const std::string& method,
    SendCommand::Params::CommandParams* command_params,
    std::optional<std::string> session_id) {
  if (method == "Target.attachToTarget" ||
      method == "Target.autoAttachRelated") {
    if (command_params) {
      if (const std::string* target_id =
              command_params->additional_properties.FindString("targetId")) {
        if (scoped_refptr<DevToolsAgentHost> target_host =
                DevToolsAgentHost::GetForId(*target_id)) {
          std::string error;
          if (!ExtensionMayAttachToAgentHost(
                  *extension_,
                  util::IsIncognitoEnabled(extension_->id(), profile_),
                  profile_, *target_host, &error)) {
            base::DictValue error_dict;
            base::DictValue inner_error;
            inner_error.Set("code", -32000);
            inner_error.Set("message", "Not allowed");
            error_dict.Set("error", std::move(inner_error));
            function->SendResponseBody(base::Value(std::move(error_dict)));
            return;
          }
        }
      }
    }
  }

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  enterprise_connectors::ExtensionActorTracker::SetActiveActor(
      agent_host_->GetWebContents(), extension_id(), method);
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

  base::DictValue protocol_request;
  int request_id = ++last_request_id_;
  pending_requests_[request_id] = function;
  protocol_request.Set("id", request_id);
  protocol_request.Set("method", method);
  if (command_params) {
    protocol_request.Set("params",
                         command_params->additional_properties.Clone());
  }
  if (session_id.has_value()) {
    protocol_request.Set("sessionId", session_id.value());
  }

  std::string json = base::WriteJson(protocol_request).value_or("");
  agent_host_->DispatchProtocolMessage(this, base::as_byte_span(json));
}

void ExtensionDevToolsClientHost::WarningUiDestroyed() {
  detach_reason_ = api::debugger::DetachReason::kCanceledByUser;
  RespondDetachedToPendingRequests();
  SendDetachedEvent();
  Close();
}

void ExtensionDevToolsClientHost::RespondDetachedToPendingRequests() {
  for (const auto& it : pending_requests_) {
    it.second->SendDetachedError();
  }
  pending_requests_.clear();
}

void ExtensionDevToolsClientHost::SendDetachedEvent() {
  if (!EventRouter::Get(profile_)) {
    return;
  }

  auto event_args = base::MakeRefCounted<EventArgs>(
      OnDetach::Create(debuggee_, detach_reason_));
  auto event =
      std::make_unique<Event>(events::DEBUGGER_ON_DETACH, OnDetach::kEventName,
                              std::move(event_args), profile_);
  EventRouter::Get(profile_)->DispatchEventToExtension(extension_id(),
                                                       std::move(event));
}

void ExtensionDevToolsClientHost::OnProfileWillBeDestroyed(Profile* profile) {
  if (profile == profile_) {
    Close();
  }
}

void ExtensionDevToolsClientHost::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const Extension* extension,
    UnloadedExtensionReason reason) {
  if (extension->id() == extension_id()) {
    Close();
  }
}

void ExtensionDevToolsClientHost::OnAppTerminating() {
  Close();
}

void ExtensionDevToolsClientHost::DispatchProtocolMessage(
    DevToolsAgentHost* agent_host,
    base::span<const uint8_t> message) {
  CHECK(agent_host == agent_host_.get(), base::NotFatalUntil::M161);
  if (!EventRouter::Get(profile_)) {
    return;
  }

  std::string_view message_str = base::as_string_view(message);
  std::optional<base::Value> result = base::JSONReader::Read(
      message_str, base::JSON_REPLACE_INVALID_CHARACTERS);
  if (!result || !result->is_dict()) {
    LOG(ERROR) << "Tried to send invalid message to extension: " << message_str;
    return;
  }
  base::DictValue& dictionary = result->GetDict();

  std::optional<int> id = dictionary.FindInt("id");
  if (!id) {
    if (const std::string* session_id = dictionary.FindString("sessionId");
        session_id && suppressed_session_ids_.contains(*session_id)) {
      return;
    }
    std::string* method_name = dictionary.FindString("method");
    if (!method_name) {
      return;
    }
    base::DictValue* params_dict = dictionary.FindDict("params");
    if (*method_name == "Target.detachedFromTarget") {
      if (params_dict) {
        if (const std::string* session_id = params_dict->FindString("sessionId");
            session_id && suppressed_session_ids_.erase(*session_id) > 0) {
          return;
        }
      }
    } else if (*method_name == "Target.receivedMessageFromTarget") {
      if (params_dict) {
        if (const std::string* session_id = params_dict->FindString("sessionId");
            session_id && suppressed_session_ids_.contains(*session_id)) {
          return;
        }
      }
    } else if (*method_name == "Target.targetDestroyed") {
      if (params_dict) {
        if (const std::string* target_id = params_dict->FindString("targetId");
            target_id && suppressed_target_ids_.erase(*target_id) > 0) {
          return;
        }
      }
    } else if (*method_name == "Target.targetCrashed") {
      if (params_dict) {
        if (const std::string* target_id = params_dict->FindString("targetId");
            target_id && suppressed_target_ids_.contains(*target_id)) {
          return;
        }
      }
    } else if (*method_name == "Target.attachedToTarget" ||
               *method_name == "Target.targetCreated" ||
               *method_name == "Target.targetInfoChanged") {
      if (params_dict) {
        if (base::DictValue* target_info =
                params_dict->FindDict("targetInfo")) {
          if (const std::string* target_id =
                  target_info->FindString("targetId")) {
            bool suppressed = suppressed_target_ids_.contains(*target_id);
            bool allowed = !suppressed;
            if (scoped_refptr<DevToolsAgentHost> target_host =
                    DevToolsAgentHost::GetForId(*target_id)) {
              std::string error;
              allowed = ExtensionMayAttachToAgentHost(
                  *extension_,
                  util::IsIncognitoEnabled(extension_->id(), profile_),
                  profile_, *target_host, &error);
            }
            if (*method_name == "Target.attachedToTarget") {
              if (!allowed) {
                suppressed_target_ids_.insert(*target_id);
                if (const std::string* session_id =
                        params_dict->FindString("sessionId")) {
                  suppressed_session_ids_.insert(*session_id);
                  std::string parent_session_id;
                  if (const std::string* top_session_id =
                          dictionary.FindString("sessionId")) {
                    parent_session_id = *top_session_id;
                  }
                  bool waiting =
                      params_dict->FindBool("waitingForDebugger")
                          .value_or(false);
                  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                      FROM_HERE,
                      base::BindOnce(
                          [](base::WeakPtr<ExtensionDevToolsClientHost> self,
                             std::string child_session_id,
                             std::string outer_session_id, bool resume_first) {
                            if (!self || !self->agent_host_) {
                              return;
                            }
                            if (resume_first) {
                              base::DictValue resume_request;
                              resume_request.Set("id",
                                                 ++self->last_request_id_);
                              resume_request.Set(
                                  "method", "Runtime.runIfWaitingForDebugger");
                              resume_request.Set("sessionId", child_session_id);
                              std::string resume_json =
                                  base::WriteJson(resume_request).value_or("");
                              self->agent_host_->DispatchProtocolMessage(
                                  self.get(), base::as_byte_span(resume_json));
                            }
                            base::DictValue detach_request;
                            detach_request.Set("id", ++self->last_request_id_);
                            detach_request.Set("method",
                                               "Target.detachFromTarget");
                            if (!outer_session_id.empty()) {
                              detach_request.Set("sessionId",
                                                 std::move(outer_session_id));
                            }
                            base::DictValue detach_params;
                            detach_params.Set("sessionId",
                                              std::move(child_session_id));
                            detach_request.Set("params",
                                               std::move(detach_params));
                            std::string json =
                                base::WriteJson(detach_request).value_or("");
                            self->agent_host_->DispatchProtocolMessage(
                                self.get(), base::as_byte_span(json));
                          },
                          weak_factory_.GetWeakPtr(), *session_id,
                          std::move(parent_session_id), waiting));
                }
                return;
              }
            } else if (*method_name == "Target.targetCreated") {
              if (!allowed) {
                suppressed_target_ids_.insert(*target_id);
                return;
              }
              suppressed_target_ids_.erase(*target_id);
            } else if (*method_name == "Target.targetInfoChanged") {
              if (allowed && suppressed) {
                // Restricted -> Allowed: synthesize Target.targetCreated.
                suppressed_target_ids_.erase(*target_id);
                *method_name = "Target.targetCreated";
              } else if (!allowed && !suppressed) {
                // Allowed -> Restricted: synthesize Target.targetDestroyed.
                std::string target_id_copy = *target_id;
                suppressed_target_ids_.insert(target_id_copy);
                *method_name = "Target.targetDestroyed";
                params_dict->clear();
                params_dict->Set("targetId", std::move(target_id_copy));
              } else if (!allowed && suppressed) {
                // Restricted -> Restricted: drop.
                return;
              }
            }
          }
        }
      }
    }

    OnEvent::Params params;
    if (base::DictValue* params_value = dictionary.FindDict("params")) {
      params.additional_properties = std::move(*params_value);
    }

    DebuggerSession session;
    DebuggerSessionFromDebugee(session, debuggee_,
                               dictionary.FindString("sessionId"));

    auto event_args = base::MakeRefCounted<EventArgs>(
        OnEvent::Create(session, *method_name, params));
    auto event =
        std::make_unique<Event>(events::DEBUGGER_ON_EVENT, OnEvent::kEventName,
                                std::move(event_args), profile_);
    EventRouter::Get(profile_)->DispatchEventToExtension(extension_id(),
                                                         std::move(event));
  } else {
    auto it = pending_requests_.find(*id);
    if (it == pending_requests_.end()) {
      return;
    }

    it->second->SendResponseBody(base::Value(std::move(dictionary)));
    pending_requests_.erase(it);
  }
}

bool ExtensionDevToolsClientHost::MayAttachToRenderFrameHost(
    content::RenderFrameHost* render_frame_host) {
  std::string error;
  return ExtensionMayAttachToRenderFrameHost(*extension_, profile_,
                                             render_frame_host, &error);
}

bool ExtensionDevToolsClientHost::MayAttachToWorker(
    content::DevToolsAgentHost* agent_host) {
  std::string error;
  return ExtensionMayAttachToAgentHost(
      *extension_, util::IsIncognitoEnabled(extension_->id(), profile_),
      profile_, *agent_host, &error);
}

bool ExtensionDevToolsClientHost::MayAttachToURL(const GURL& url,
                                                 bool is_webui) {
  if (is_webui) {
    return false;
  }
  std::string error;
  return ExtensionMayAttachToURLOrInnerURL(*extension_, profile_, url, nullptr,
                                           &error);
}

bool ExtensionDevToolsClientHost::IsTrusted() {
  return ExtensionIsTrusted(*extension_);
}

bool ExtensionDevToolsClientHost::MayReadLocalFiles() {
  return util::AllowFileAccess(extension_->id(), profile_);
}

bool ExtensionDevToolsClientHost::MayWriteLocalFiles() {
  return false;
}

std::optional<url::Origin>
ExtensionDevToolsClientHost::GetNavigationInitiatorOrigin() {
  // Ensure that navigations started by debugger API are treated as
  // renderer-initiated by this extension, so that URL spoof defenses are in
  // effect.
  return extension_->origin();
}

namespace {

// When rendering the text is being truncated to a 10000 characters (see
// https://source.chromium.org/chromium/chromium/src/+/main:ui/gfx/render_text_harfbuzz.cc;l=70-71;drc=736ed6e5da7f81505b547d4b03d31b30ed025a46).
// If the extension name is longer then this limit, the part of the text saying
// that "... is debugging the browser" would be truncated. To work this around
// enforce more modest limit on the name length here, so that the user will see
// '<end of extension name> is debugging the browser.
constexpr size_t kMaxExtensionNameLength = 1000;

}  // namespace

std::u16string GetExtensionNameForDevToolsWarning(
    std::u16string_view extension_name) {
  std::u16string name(extension_name.substr(0, kMaxExtensionNameLength));
  // The name was sanitized when the extension was loaded, but the truncation
  // above may have dropped the characters terminating its directional
  // formatting. Terminate it again so that it can't spill over into the rest of
  // the warning.
  base::i18n::EnsureTerminatedDirectionalFormatting(&name);
  return name;
}

#if !BUILDFLAG(IS_ANDROID)
// static
ExtensionDevToolsInfoBarController*
ExtensionDevToolsInfoBarController::GetInstance() {
  static base::NoDestructor<ExtensionDevToolsInfoBarController> instance;
  return instance.get();
}

ExtensionDevToolsInfoBarController::ExtensionDevToolsInfoBarController()
    : last_extension_name_(u"Extension") {}
ExtensionDevToolsInfoBarController::~ExtensionDevToolsInfoBarController() =
    default;

// static
std::vector<MessageSubstitution>
ExtensionDevToolsInfoBarController::GetMessageSubstitutions() {
  return {MessageSubstitution(
      GetExtensionNameForDevToolsWarning(GetInstance()->last_extension_name_),
      /*is_link=*/false, /*accessible_name=*/std::nullopt)};
}

// static
void ExtensionDevToolsInfoBarController::OnInfoBarAction() {
  GetInstance()->OnInfoBarActionInternal();
}

void ExtensionDevToolsInfoBarController::OnInfoBarActionInternal() {
  autoclose_timer_.Stop();
  auto hosts = std::move(active_hosts_);
  active_hosts_.clear();
  for (ExtensionDevToolsClientHost* host : hosts) {
    host->WarningUiDestroyed();
  }
}

void ExtensionDevToolsInfoBarController::OnClientHostAttached(
    ExtensionDevToolsClientHost* host,
    const std::string& extension_name) {
  active_hosts_.insert(host);
  last_extension_name_ = base::UTF8ToUTF16(extension_name);
  autoclose_timer_.Stop();

  auto* browser_infobar_manager =
      infobars::BrowserInfoBarManager::From(g_browser_process);
  if (browser_infobar_manager) {
    browser_infobar_manager->ShowGlobally(
        infobars::InfoBarDelegate::EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE);
  }
}

void ExtensionDevToolsInfoBarController::OnClientHostDetached(
    ExtensionDevToolsClientHost* host) {
  size_t count = active_hosts_.erase(host);
  if (count > 0 && active_hosts_.empty()) {
    autoclose_timer_.Start(
        FROM_HERE, ExtensionDevToolsInfoBarDelegate::kAutoCloseDelay,
        base::BindOnce([]() {
          auto* browser_infobar_manager =
              infobars::BrowserInfoBarManager::From(g_browser_process);
          if (browser_infobar_manager) {
            browser_infobar_manager->Hide(
                infobars::InfoBarDelegate::
                    EXTENSION_DEV_TOOLS_INFOBAR_DELEGATE);
          }
        }));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

// DebuggerFunction -----------------------------------------------------------

DebuggerFunction::DebuggerFunction() : client_host_(nullptr) {}

DebuggerFunction::~DebuggerFunction() = default;

std::string DebuggerFunction::FormatErrorMessage(const std::string& format) {
  if (debuggee_.tab_id) {
    return ErrorUtils::FormatErrorMessage(
        format, kTabTargetType, base::NumberToString(*debuggee_.tab_id));
  }
  if (debuggee_.extension_id) {
    return ErrorUtils::FormatErrorMessage(format, kBackgroundPageTargetType,
                                          *debuggee_.extension_id);
  }

  return ErrorUtils::FormatErrorMessage(format, kOpaqueTargetType,
                                        *debuggee_.target_id);
}

bool DebuggerFunction::InitAgentHost(std::string* error) {
  if (debuggee_.tab_id) {
    WebContents* web_contents = nullptr;
    bool result = ExtensionTabUtil::GetTabById(
        *debuggee_.tab_id, browser_context(), include_incognito_information(),
        &web_contents);
    if (result && web_contents) {
      if (!ExtensionMayAttachToWebContents(
              *extension(), Profile::FromBrowserContext(browser_context()),
              *web_contents, error)) {
        return false;
      }

      agent_host_ = DevToolsAgentHost::GetOrCreateFor(web_contents);
    }
  } else if (debuggee_.extension_id) {
    ExtensionHost* extension_host =
        ProcessManager::Get(browser_context())
            ->GetBackgroundHostForExtension(*debuggee_.extension_id);
    if (extension_host) {
      const GURL& url = extension_host->GetLastCommittedURL();
      if (extension()->permissions_data()->IsRestrictedUrl(url, error)) {
        return false;
      }
      // Fallback to per-URL host policy check when strict attach-time
      // restrictions are disabled via kill switch (crbug.com/561948316).
      if (!base::FeatureList::IsEnabled(
              extensions_features::
                  kExtensionDebuggerStrictPolicyRestrictions) &&
          extension()->permissions_data()->IsPolicyBlockedHost(url)) {
        *error = extension_misc::kPolicyBlockedScripting;
        return false;
      }
      agent_host_ =
          DevToolsAgentHost::GetOrCreateFor(extension_host->host_contents());
    }
  } else if (debuggee_.target_id) {
    scoped_refptr<DevToolsAgentHost> agent_host =
        DevToolsAgentHost::GetForId(*debuggee_.target_id);
    if (agent_host) {
      if (!ExtensionMayAttachToAgentHost(
              *extension(), include_incognito_information(),
              Profile::FromBrowserContext(browser_context()), *agent_host,
              error)) {
        return false;
      }
      agent_host_ = std::move(agent_host);
    } else if (*debuggee_.target_id == kBrowserTargetId &&
               ExtensionIsTrusted(*extension())) {
      // TODO(caseq): get rid of the below code, browser agent host should
      // really be a singleton.
      // Re-use existing browser agent hosts.
      const ExtensionId& extension_id = extension()->id();
      AttachedClientHosts& hosts = GetAttachedClientHosts();
      auto it = std::ranges::find_if(
          hosts, [&extension_id](ExtensionDevToolsClientHost* client_host) {
            return client_host->extension_id() == extension_id &&
                   client_host->agent_host() &&
                   client_host->agent_host()->GetType() ==
                       DevToolsAgentHost::kTypeBrowser;
          });
      agent_host_ = it != hosts.end()
                        ? (*it)->agent_host()
                        : DevToolsAgentHost::CreateForBrowser(
                              nullptr /* tethering_task_runner */,
                              DevToolsAgentHost::CreateServerSocketCallback());
    }
  } else {
    *error = kInvalidTargetError;
    return false;
  }

  if (!agent_host_.get()) {
    *error = FormatErrorMessage(kNoTargetError);
    return false;
  }
  return true;
}

bool DebuggerFunction::InitClientHost(std::string* error) {
  if (!InitAgentHost(error)) {
    return false;
  }

  client_host_ = FindClientHost();
  if (!client_host_) {
    *error = FormatErrorMessage(kNotAttachedError);
    return false;
  }

  return true;
}

ExtensionDevToolsClientHost* DebuggerFunction::FindClientHost() {
  if (!agent_host_.get()) {
    return nullptr;
  }

  const ExtensionId& extension_id = extension()->id();
  DevToolsAgentHost* agent_host = agent_host_.get();
  AttachedClientHosts& hosts = GetAttachedClientHosts();
  auto it = std::ranges::find_if(
      hosts,
      [&agent_host, &extension_id](ExtensionDevToolsClientHost* client_host) {
        return client_host->agent_host() == agent_host &&
               client_host->extension_id() == extension_id;
      });

  return it == hosts.end() ? nullptr : *it;
}

// DebuggerAttachFunction -----------------------------------------------------

DebuggerAttachFunction::DebuggerAttachFunction() = default;

DebuggerAttachFunction::~DebuggerAttachFunction() = default;

ExtensionFunction::ResponseAction DebuggerAttachFunction::Run() {
  std::optional<Attach::Params> params = Attach::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  // Kill switch for strict attach-time enterprise policy checks
  // (crbug.com/561948316).
  const bool strict_policy_restrictions = base::FeatureList::IsEnabled(
      extensions_features::kExtensionDebuggerStrictPolicyRestrictions);

  // Reject if an untrusted extension has any runtime blocked hosts configured
  // by enterprise policy, because attaching the debugger grants raw CDP access
  // that cannot be restricted to specific hosts.
  // Details: crbug.com/533240995, crbug.com/561948316
  if (strict_policy_restrictions && !ExtensionIsTrusted(*extension()) &&
      !extension()->permissions_data()->policy_blocked_hosts().is_empty()) {
    return RespondNow(Error(kDebuggerDisabledByPolicyBlockedHosts));
  }

  CopyDebuggee(&debuggee_, params->target);
  std::string error;
  if (!InitAgentHost(&error)) {
    return RespondNow(Error(std::move(error)));
  }

  if (!DevToolsAgentHost::IsSupportedProtocolVersion(
          params->required_version)) {
    return RespondNow(Error(ErrorUtils::FormatErrorMessage(
        kProtocolVersionNotSupportedError, params->required_version)));
  }

  if (FindClientHost()) {
    return RespondNow(Error(FormatErrorMessage(kAlreadyAttachedError)));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());

  // Reject if an untrusted extension has screenshot capture disabled globally
  // by enterprise policy, because attaching the debugger grants screenshot
  // capabilities.
  // Details: crbug.com/533240995, crbug.com/561948316
  if (strict_policy_restrictions && !ExtensionIsTrusted(*extension()) &&
      profile->GetPrefs()->GetBoolean(
          policy::policy_prefs::kDisableScreenshots)) {
    return RespondNow(Error(kDebuggerDisabledByScreenshotPolicy));
  }

  // Reject if screenshot capture is restricted on this specific target (e.g.
  // by Data Leak Prevention (DLP) policy).
  // Details: crbug.com/533240995, crbug.com/561948316
  content::WebContents* web_contents = agent_host_->GetWebContents();
  if (strict_policy_restrictions && web_contents &&
      !ExtensionsBrowserClient::Get()
           ->IsScreenshotRestricted(web_contents)
           .has_value()) {
    return RespondNow(Error(kDebuggerDisabledByTargetDlpPolicy));
  }

  auto host = std::make_unique<ExtensionDevToolsClientHost>(
      profile, agent_host_.get(), extension(), worker_id(), debuggee_);

  if (!host->Attach()) {
    return RespondNow(Error(kRestrictedError));
  }

  host.release();  // An attached client host manages its own lifetime.

  return RespondNow(NoArguments());
}

// DebuggerDetachFunction -----------------------------------------------------

DebuggerDetachFunction::DebuggerDetachFunction() = default;

DebuggerDetachFunction::~DebuggerDetachFunction() = default;

ExtensionFunction::ResponseAction DebuggerDetachFunction::Run() {
  std::optional<Detach::Params> params = Detach::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  CopyDebuggee(&debuggee_, params->target);
  std::string error;
  if (!InitClientHost(&error)) {
    return RespondNow(Error(std::move(error)));
  }

  client_host_->RespondDetachedToPendingRequests();
  client_host_->Close();
  return RespondNow(NoArguments());
}

// DebuggerSendCommandFunction ------------------------------------------------

DebuggerSendCommandFunction::DebuggerSendCommandFunction() = default;

DebuggerSendCommandFunction::~DebuggerSendCommandFunction() = default;

ExtensionFunction::ResponseAction DebuggerSendCommandFunction::Run() {
  std::optional<SendCommand::Params> params =
      SendCommand::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  DebuggeeFromDebuggerSession(debuggee_, params->target);
  std::string error;
  if (!InitClientHost(&error)) {
    return RespondNow(Error(std::move(error)));
  }

  client_host_->SendMessageToBackend(
      this, params->method, base::OptionalToPtr(params->command_params),
      params->target.session_id);
  if (did_respond()) {
    return AlreadyResponded();
  }
  return RespondLater();
}

void DebuggerSendCommandFunction::SendResponseBody(base::Value response) {
  if (base::Value* error_body = response.GetDict().Find("error")) {
    Respond(Error(base::WriteJson(*error_body).value_or("")));
    return;
  }

  SendCommand::Results::Result result;
  if (base::DictValue* result_body = response.GetDict().FindDict("result")) {
    result.additional_properties = std::move(*result_body);
  }

  Respond(ArgumentList(SendCommand::Results::Create(result)));
}

void DebuggerSendCommandFunction::SendDetachedError() {
  Respond(Error(kDetachedWhileHandlingError));
}

// DebuggerGetTargetsFunction -------------------------------------------------

namespace {

const char kTargetIdField[] = "id";
const char kTargetTypeField[] = "type";
const char kTargetTitleField[] = "title";
const char kTargetAttachedField[] = "attached";
const char kTargetUrlField[] = "url";
const char kTargetFaviconUrlField[] = "faviconUrl";
const char kTargetTabIdField[] = "tabId";
const char kTargetExtensionIdField[] = "extensionId";
const char kTargetTypePage[] = "page";
#if BUILDFLAG(ENABLE_EXTENSIONS)
const char kTargetTypeBackgroundPage[] = "background_page";
#endif
const char kTargetTypeWorker[] = "worker";
const char kTargetTypeOther[] = "other";

base::DictValue SerializeTarget(scoped_refptr<DevToolsAgentHost> host) {
  base::DictValue dictionary;
  dictionary.Set(kTargetIdField, host->GetId());
  dictionary.Set(kTargetTitleField, host->GetTitle());
  dictionary.Set(kTargetAttachedField, host->IsAttached());
  dictionary.Set(kTargetUrlField, host->GetURL().spec());

  std::string type = host->GetType();
  std::string target_type = kTargetTypeOther;
  if (type == DevToolsAgentHost::kTypePage) {
    int tab_id =
        extensions::ExtensionTabUtil::GetTabId(host->GetWebContents());
    if (tab_id != api::tabs::TAB_ID_NONE) {
      dictionary.Set(kTargetTabIdField, tab_id);
    } else {
      dictionary.Set(kTargetExtensionIdField, host->GetURL().GetHost());
    }
    target_type = kTargetTypePage;
// TODO(crbug.com/405218860): Support background pages on desktop Android.
#if BUILDFLAG(ENABLE_EXTENSIONS)
  } else if (type == ChromeDevToolsManagerDelegate::kTypeBackgroundPage) {
    dictionary.Set(kTargetExtensionIdField, host->GetURL().GetHost());
    target_type = kTargetTypeBackgroundPage;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)
  } else if (type == DevToolsAgentHost::kTypeServiceWorker ||
             type == DevToolsAgentHost::kTypeSharedWorker) {
    target_type = kTargetTypeWorker;
  }

  dictionary.Set(kTargetTypeField, target_type);

  GURL favicon_url = host->GetFaviconURL();
  if (favicon_url.is_valid()) {
    dictionary.Set(kTargetFaviconUrlField, favicon_url.spec());
  }

  return dictionary;
}

}  // namespace

DebuggerGetTargetsFunction::DebuggerGetTargetsFunction() = default;

DebuggerGetTargetsFunction::~DebuggerGetTargetsFunction() = default;

ExtensionFunction::ResponseAction DebuggerGetTargetsFunction::Run() {
  content::DevToolsAgentHost::List list = DevToolsAgentHost::GetOrCreateAll();
  base::ListValue result;
  Profile* profile = Profile::FromBrowserContext(browser_context());
  base::flat_map<content::StoragePartition*, bool> allowed_guest_partitions;
  for (auto& host : list) {
    // TODO(crbug.com/40233332): hide all Tab targets for now to avoid
    // compatibility problems. Consider exposing them later when they're fully
    // supported, and compatibility considerations are better understood.
    if (host->GetType() == DevToolsAgentHost::kTypeTab) {
      continue;
    }
    if (!ExtensionMayAttachToTargetProfile(
            profile, include_incognito_information(), *host)) {
      continue;
    }
    // Don't list a privileged WebContents (see //chrome's
    // PrivilegedWebContents): it is invisible to extensions, so its target must
    // not be enumerable (nor, per the attach check, attachable).
    if (content::WebContents* web_contents = host->GetWebContents();
        web_contents && web_contents->IsPrivileged()) {
      continue;
    }
    if (host->GetType() == DevToolsAgentHost::kTypeGuest && extension()) {
      std::string error;
      if (auto* wc = host->GetWebContents();
          wc && !ExtensionMayAttachToWebContents(*extension(), profile, *wc,
                                                 &error)) {
        continue;
      }
    } else if (content::StoragePartition* partition =
                   GetGuestPartitionForAgentHost(*host);
               partition && extension()) {
      auto [it, inserted] = allowed_guest_partitions.insert({partition, false});
      if (inserted) {
        std::string error;
        it->second = ExtensionMayAttachToGuestPartition(*extension(), profile,
                                                        *partition, &error);
      }
      if (!it->second) {
        continue;
      }
    }
#if BUILDFLAG(ENABLE_PDF)
    // OOPIF PDF viewer only. Don't list the `content::DevToolsAgentHost`s for
    // inner PDF frames. PDF extension frames and PDF content frames shouldn't
    // be exposed to chrome.debugger clients.
    auto* process_host = host->GetProcessHost();
    if (chrome_pdf::features::IsOopifPdfEnabled() &&
        (IsPdfExtensionUrl(host->GetURL()) ||
         (process_host && process_host->IsPdf()))) {
      continue;
    }
#endif  // BUILDFLAG(ENABLE_PDF)
    result.Append(SerializeTarget(host));
  }

  return RespondNow(WithArguments(std::move(result)));
}

}  // namespace extensions
