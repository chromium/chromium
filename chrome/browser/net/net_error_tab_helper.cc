// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/net/net_error_tab_helper.h"

#include "base/functional/bind.h"
#include "base/logging.h"
#include "chrome/browser/dino/dino_metrics.h"
#include "chrome/browser/net/dns_probe_service.h"
#include "chrome/browser/net/dns_probe_service_factory.h"
#include "chrome/browser/net/net_error_diagnostics_dialog.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/embedder_support/pref_names.h"
#include "components/error_page/common/net_error_info.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/net_errors.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
#include "chrome/browser/offline_pages/offline_page_utils.h"
#include "components/offline_pages/core/client_namespace_constants.h"
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGES)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "chrome/browser/ui/ash/network/network_portal_signin_controller.h"
#elif BUILDFLAG(IS_ANDROID)
#include "components/enterprise/net/content/enterprise_proxy_tab_helper.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/dino/dino_bookmark_iph_controller.h"
#endif

using content::BrowserContext;
using content::BrowserThread;
using content::WebContents;
using content::WebContentsObserver;
using error_page::DnsProbeStatus;
using error_page::DnsProbeStatusToString;
using ui::PageTransition;

namespace chrome_browser_net {

namespace {

static NetErrorTabHelper::TestingState testing_state_ =
    NetErrorTabHelper::TESTING_DEFAULT;

void MaybeRecordDinoImpressionSource(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument() ||
      !navigation_handle->IsErrorPage()) {
    return;
  }

  const GURL& url = navigation_handle->GetURL();
  if (url.SchemeIs(content::kChromeUIScheme) &&
      url.host() == content::kChromeUIDinoHost) {
    dino::RecordDinoImpressionSource(
        dino::GetDinoImpressionSourceFromTransition(
            navigation_handle->GetPageTransition()));
    return;
  }

  if (navigation_handle->GetNetErrorCode() == net::ERR_INTERNET_DISCONNECTED &&
      !url.SchemeIs(content::kChromeUIScheme)) {
    dino::RecordDinoImpressionSource(
        dino::DinoImpressionSource::kNetworkErrorPage);
  }
}

}  // namespace

DEFINE_USER_DATA(NetErrorTabHelper);

NetErrorTabHelper::~NetErrorTabHelper() = default;

// static
NetErrorTabHelper* NetErrorTabHelper::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
void NetErrorTabHelper::BindNetErrorPageSupport(
    mojo::PendingAssociatedReceiver<chrome::mojom::NetErrorPageSupport>
        receiver,
    content::RenderFrameHost* rfh) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents)
    return;
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  auto* tab_helper = tab ? NetErrorTabHelper::From(tab) : nullptr;
  if (!tab_helper)
    return;
  tab_helper->net_error_page_support_.Bind(rfh, std::move(receiver));
}

// static
void NetErrorTabHelper::BindNetworkDiagnostics(
    mojo::PendingAssociatedReceiver<chrome::mojom::NetworkDiagnostics> receiver,
    content::RenderFrameHost* rfh) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents)
    return;
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  auto* tab_helper = tab ? NetErrorTabHelper::From(tab) : nullptr;
  if (!tab_helper)
    return;
  tab_helper->network_diagnostics_receivers_.Bind(rfh, std::move(receiver));
}

// static
void NetErrorTabHelper::BindNetworkEasterEgg(
    mojo::PendingAssociatedReceiver<chrome::mojom::NetworkEasterEgg> receiver,
    content::RenderFrameHost* rfh) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents)
    return;
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  auto* tab_helper = tab ? NetErrorTabHelper::From(tab) : nullptr;
  if (!tab_helper)
    return;
  tab_helper->network_easter_egg_receivers_.Bind(rfh, std::move(receiver));
}

// static
void NetErrorTabHelper::set_state_for_testing(TestingState state) {
  testing_state_ = state;
}

void NetErrorTabHelper::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  // Ignore subframe and fencedframe creation - only primary frame error pages
  // can link to the platform's network diagnostics dialog.
  if (render_frame_host->GetParentOrOuterDocument())
    return;

  mojo::AssociatedRemote<chrome::mojom::NetworkDiagnosticsClient> client;
  render_frame_host->GetRemoteAssociatedInterfaces()->GetInterface(&client);
  client->SetCanShowNetworkDiagnosticsDialog(
      CanShowNetworkDiagnosticsDialog(web_contents()));
}

void NetErrorTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()){
    return;
  }

  MaybeRecordDinoImpressionSource(navigation_handle);

  if (net::IsHostnameResolutionError(navigation_handle->GetNetErrorCode())) {
    dns_error_active_ = true;
    OnMainFrameDnsError();
  }

  // Resend status every time an error page commits; this is somewhat spammy,
  // but ensures that the status will make it to the real error page, even if
  // the link doctor loads a blank intermediate page or the tab switches
  // renderer processes.
  if (navigation_handle->IsErrorPage() && dns_error_active_) {
    dns_error_page_committed_ = true;
    DVLOG(1) << "Committed error page; resending status.";
    SendInfo();
  } else if (navigation_handle->HasCommitted() &&
             !navigation_handle->IsErrorPage()) {
    dns_error_active_ = false;
    dns_error_page_committed_ = false;
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
    is_showing_download_button_in_error_page_ = false;
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGES)
  }
}

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
void NetErrorTabHelper::DownloadPageLater() {
  // Makes sure that this is coming from an error page.
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  if (!entry || entry->GetPageType() != content::PAGE_TYPE_ERROR)
    return;

  if (!net_error_page_support_.CurrentTargetFrame().IsInPrimaryMainFrame()) {
    return;
  }

  // Only download the page for HTTP/HTTPS URLs.
  GURL url(entry->GetVirtualURL());
  if (!url.SchemeIsHTTPOrHTTPS())
    return;

  DownloadPageLaterHelper(url);
}

void NetErrorTabHelper::SetIsShowingDownloadButtonInErrorPage(
    bool showing_download_button) {
  is_showing_download_button_in_error_page_ = showing_download_button;
}
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGES)

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
void NetErrorTabHelper::ShowPortalSignin() {
#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkPortalSigninController::Get()->ShowSignin(
      ash::NetworkPortalSigninController::SigninSource::kErrorPage);
#elif BUILDFLAG(IS_ANDROID)
  if (auto* helper = enterprise_net::EnterpriseProxyTabHelper::From(
          tabs::TabInterface::MaybeGetFromContents(web_contents()))) {
    helper->SignIn();
  }
#endif
}
#endif

NetErrorTabHelper::NetErrorTabHelper(tabs::TabInterface& tab,
                                     WebContents* contents)
    : WebContentsObserver(contents),
      network_diagnostics_receivers_(contents, this),
      network_easter_egg_receivers_(contents, this),
      net_error_page_support_(contents, this),
      dns_error_active_(false),
      dns_error_page_committed_(false),
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
      is_showing_download_button_in_error_page_(false),
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGES)
      dns_probe_status_(error_page::DNS_PROBE_POSSIBLE),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);

  // If this helper is under test, it won't have a WebContents.
  if (contents)
    InitializePref(contents);
}

void NetErrorTabHelper::OnMainFrameDnsError() {
  if (ProbesAllowed()) {
    // Don't start more than one probe at a time.
    if (dns_probe_status_ != error_page::DNS_PROBE_STARTED) {
      StartDnsProbe();
      dns_probe_status_ = error_page::DNS_PROBE_STARTED;
    }
  } else {
    dns_probe_status_ = error_page::DNS_PROBE_NOT_RUN;
  }
}

void NetErrorTabHelper::StartDnsProbe() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(dns_error_active_, base::NotFatalUntil::M161);
  CHECK_NE(error_page::DNS_PROBE_STARTED, dns_probe_status_,
           base::NotFatalUntil::M161);

  DVLOG(1) << "Starting DNS probe.";

  DnsProbeService* probe_service = DnsProbeServiceFactory::GetForContext(
      web_contents()->GetBrowserContext());
  probe_service->ProbeDns(base::BindOnce(&NetErrorTabHelper::OnDnsProbeFinished,
                                         weak_factory_.GetWeakPtr()));
}

void NetErrorTabHelper::OnDnsProbeFinished(DnsProbeStatus result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  // TODO(crbug.com/589281093): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_EQ(error_page::DNS_PROBE_STARTED, dns_probe_status_);
  CHECK(error_page::DnsProbeStatusIsFinished(result),
        base::NotFatalUntil::M161);

  DVLOG(1) << "Finished DNS probe with result "
           << DnsProbeStatusToString(result) << ".";

  dns_probe_status_ = result;

  if (dns_error_page_committed_)
    SendInfo();
}

// static
void NetErrorTabHelper::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* prefs) {
  // embedder_support::kAlternateErrorPagesEnabled is registered by
  // ProfileNetworkContextService.

  prefs->RegisterIntegerPref(prefs::kNetworkEasterEggHighScore, 0,
                             user_prefs::PrefRegistrySyncable::SYNCABLE_PREF);
}

void NetErrorTabHelper::InitializePref(WebContents* contents) {
  CHECK(contents, base::NotFatalUntil::M161);

  BrowserContext* browser_context = contents->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(browser_context);
  resolve_errors_with_web_service_.Init(
      embedder_support::kAlternateErrorPagesEnabled, profile->GetPrefs());
  easter_egg_high_score_.Init(prefs::kNetworkEasterEggHighScore,
                              profile->GetPrefs());
}

bool NetErrorTabHelper::ProbesAllowed() const {
  if (testing_state_ != TESTING_DEFAULT)
    return testing_state_ == TESTING_FORCE_ENABLED;

  // TODO(juliatuttle): Disable on mobile?
  return *resolve_errors_with_web_service_;
}

void NetErrorTabHelper::SendInfo() {
  CHECK_NE(error_page::DNS_PROBE_POSSIBLE, dns_probe_status_,
           base::NotFatalUntil::M161);
  CHECK(dns_error_page_committed_, base::NotFatalUntil::M161);

  DVLOG(1) << "Sending status " << DnsProbeStatusToString(dns_probe_status_);
  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();

  mojo::AssociatedRemote<chrome::mojom::NetworkDiagnosticsClient> client;
  rfh->GetRemoteAssociatedInterfaces()->GetInterface(&client);
  client->DNSProbeStatus(dns_probe_status_);

  if (!dns_probe_status_snoop_callback_.is_null())
    dns_probe_status_snoop_callback_.Run(dns_probe_status_);
}

void NetErrorTabHelper::RunNetworkDiagnostics(const GURL& url) {
  // Only run diagnostics on HTTP or HTTPS URLs.  Shouldn't receive URLs with
  // any other schemes, but the renderer is not trusted.
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS())
    return;

  // Sanitize URL prior to running diagnostics on it.
  RunNetworkDiagnosticsHelper(url.DeprecatedGetOriginAsURL().spec());
}

void NetErrorTabHelper::RunNetworkDiagnosticsHelper(
    const std::string& sanitized_url) {
  // The button shouldn't even be shown in this case, but still best to be safe,
  // since the renderer isn't trusted.
  if (!CanShowNetworkDiagnosticsDialog(web_contents()))
    return;

  if (!network_diagnostics_receivers_.CurrentTargetFrame()
           .IsInPrimaryMainFrame()) {
    return;
  }

  ShowNetworkDiagnosticsDialog(web_contents(), sanitized_url);
}

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
void NetErrorTabHelper::DownloadPageLaterHelper(const GURL& page_url) {
  offline_pages::OfflinePageUtils::ScheduleDownload(
      web_contents(), offline_pages::kAsyncNamespace, page_url,
      offline_pages::OfflinePageUtils::DownloadUIActionFlags::PROMPT_DUPLICATE);
}
#endif  // BUILDFLAG(ENABLE_OFFLINE_PAGES)

void NetErrorTabHelper::GetHighScore(GetHighScoreCallback callback) {
  content::RenderFrameHost& target_frame =
      network_easter_egg_receivers_.CurrentTargetFrame();
  if (!target_frame.IsErrorDocument()) {
    // IsInMessageDispatch() is checked to avoid calling ReportBadMessage()
    // and crashing when unit tests invoke these methods directly.
    if (mojo::IsInMessageDispatch()) {
      network_easter_egg_receivers_.ReportBadMessage(
          "Easter egg high score request from a non-error document");
    }
    std::move(callback).Run(0);
    return;
  }
  if (!target_frame.IsInPrimaryMainFrame()) {
    std::move(callback).Run(0);
    return;
  }
  std::move(callback).Run(
      static_cast<uint32_t>(easter_egg_high_score_.GetValue()));
}

void NetErrorTabHelper::UpdateHighScore(uint32_t high_score) {
  content::RenderFrameHost& target_frame =
      network_easter_egg_receivers_.CurrentTargetFrame();
  if (!target_frame.IsErrorDocument()) {
    // IsInMessageDispatch() is checked to avoid calling ReportBadMessage()
    // and crashing when unit tests invoke these methods directly.
    if (mojo::IsInMessageDispatch()) {
      network_easter_egg_receivers_.ReportBadMessage(
          "Easter egg high score request from a non-error document");
    }
    return;
  }
  if (!target_frame.IsInPrimaryMainFrame() ||
      high_score <= static_cast<uint32_t>(easter_egg_high_score_.GetValue())) {
    return;
  }
  easter_egg_high_score_.SetValue(static_cast<int>(high_score));
}

void NetErrorTabHelper::ResetHighScore() {
  content::RenderFrameHost& target_frame =
      network_easter_egg_receivers_.CurrentTargetFrame();
  if (!target_frame.IsErrorDocument()) {
    // IsInMessageDispatch() is checked to avoid calling ReportBadMessage()
    // and crashing when unit tests invoke these methods directly.
    if (mojo::IsInMessageDispatch()) {
      network_easter_egg_receivers_.ReportBadMessage(
          "Easter egg high score request from a non-error document");
    }
    return;
  }
  if (!target_frame.IsInPrimaryMainFrame()) {
    return;
  }
  easter_egg_high_score_.SetValue(0);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
void NetErrorTabHelper::OnGameOver() {
  content::RenderFrameHost& target_frame =
      network_easter_egg_receivers_.CurrentTargetFrame();
  if (!target_frame.IsErrorDocument()) {
    // IsInMessageDispatch() is checked to avoid calling ReportBadMessage()
    // and crashing when unit tests invoke these methods directly.
    if (mojo::IsInMessageDispatch()) {
      network_easter_egg_receivers_.ReportBadMessage(
          "Easter egg game over notification from a non-error document");
    }
    return;
  }
  if (!target_frame.IsInPrimaryMainFrame()) {
    return;
  }

  if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents())) {
    dino::MaybeTriggerDinoBookmarkPrompt(*tab);
  }
}
#endif

}  // namespace chrome_browser_net
