// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/bindings_message_port_connector.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/cast/message_port/blink_message_port_adapter.h"
#include "components/cast/message_port/message_port.h"
#include "components/cast/named_message_port_connector/grit/named_message_port_connector_resources.h"
#include "content/public/browser/message_port_provider.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "third_party/blink/public/common/messaging/web_message_port.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace cast_receiver {

BASE_FEATURE(kConnectBindingsAfterDocumentLoad,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kConnectBindingsLoadTimeout,
                   &kConnectBindingsAfterDocumentLoad,
                   base::Seconds(12));

namespace {

constexpr uint64_t kNamedMessagePortConnectorBindingsId = 1000;

constexpr char kBindingsConnectTriggerHistogram[] =
    "Cast.Receiver.BindingsConnectTrigger";
constexpr char kBindingsConnectDelayHistogram[] =
    "Cast.Receiver.BindingsConnectDelay";

// Adds a return value to a void function, as the caller requires the method
// signature return a bool and base::BindRepeating cannot use weak_ptrs with
// non-void functions.
bool AddReturnValue(
    base::WeakPtr<BindingsMessagePortConnector> ptr,
    base::RepeatingCallback<
        void(std::string_view, std::unique_ptr<cast_api_bindings::MessagePort>)>
        callback,
    std::string_view port_name,
    std::unique_ptr<cast_api_bindings::MessagePort> port) {
  callback.Run(std::move(port_name), std::move(port));
  return !!ptr;
}

}  // namespace

BindingsMessagePortConnector::Client::~Client() = default;

BindingsMessagePortConnector::PendingConnection::PendingConnection(
    content::WeakDocumentPtr document,
    base::TimeTicks commit_time)
    : document(std::move(document)), commit_time(commit_time) {}

BindingsMessagePortConnector::PendingConnection::~PendingConnection() = default;

BindingsMessagePortConnector::BindingsMessagePortConnector(
    content::WebContents* web_contents,
    Client& client)
    : content::WebContentsObserver(web_contents),
      client_(client),
      weak_factory_(this) {
  // Register the port connection JS script for early injection.
  std::string bindings_script_string =
      ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
          IDR_PORT_CONNECTOR_JS);
  if (!bindings_script_string.empty()) {
    AddBeforeLoadJavaScript(kNamedMessagePortConnectorBindingsId,
                            bindings_script_string);
  }
}

BindingsMessagePortConnector::~BindingsMessagePortConnector() = default;

void BindingsMessagePortConnector::ConnectToBindingsService() {
  auto on_port_connected_cb =
      base::BindRepeating(&BindingsMessagePortConnector::OnPortConnected,
                          weak_factory_.GetWeakPtr());
  RegisterPortHandler(base::BindRepeating(&AddReturnValue,
                                          weak_factory_.GetWeakPtr(),
                                          std::move(on_port_connected_cb)));

  // Fetch bindings and inject scripts into |script_injector_|.
  std::vector<Client::ApiBinding> bindings = client_->GetAllBindings();
  if (bindings.empty()) {
    LOG(ERROR) << "Received empty bindings.";
    client_->OnError();
  } else {
    constexpr uint64_t kBindingsIdStart = 0xFF0000;

    // Enumerate and inject all scripts in |bindings|.
    uint64_t bindings_id = kBindingsIdStart;
    for (auto& entry : bindings) {
      AddBeforeLoadJavaScript(bindings_id++, entry.script);
    }
  }
}

bool BindingsMessagePortConnector::IsConnectTimerRunningForTesting() const {
  return pending_connection_ && pending_connection_->timeout_timer.IsRunning();
}

bool BindingsMessagePortConnector::HasPendingConnectionForTesting() const {
  return pending_connection_ &&
         pending_connection_->document.AsRenderFrameHostIfValid() != nullptr;
}

void BindingsMessagePortConnector::AddBeforeLoadJavaScript(
    uint64_t id,
    std::string_view script) {
  script_injector_.AddScriptForAllOrigins(id, std::string(script));
}

void BindingsMessagePortConnector::OnPortConnected(
    std::string_view port_name,
    std::unique_ptr<cast_api_bindings::MessagePort> port) {
  client_->Connect(std::string(port_name), std::move(port));
}

void BindingsMessagePortConnector::PostMessageToPage(
    content::Page& page,
    const std::u16string& message,
    std::vector<blink::WebMessagePort> ports) {
  content::MessagePortProvider::PostMessageToFrame(page, nullptr, nullptr,
                                                   message, std::move(ports));
}

void BindingsMessagePortConnector::InjectScriptsForURL(
    const GURL& url,
    content::RenderFrameHost& render_frame_host) {
  script_injector_.InjectScriptsForURL(url, &render_frame_host);
}

content::RenderFrameHost*
BindingsMessagePortConnector::GetPendingPrimaryMainFrame() {
  if (!pending_connection_) {
    return nullptr;
  }
  if (!web_contents() || web_contents()->IsBeingDestroyed()) {
    pending_connection_.reset();
    return nullptr;
  }
  content::RenderFrameHost* rfh =
      pending_connection_->document.AsRenderFrameHostIfValid();
  if (!rfh || rfh != web_contents()->GetPrimaryMainFrame() ||
      !rfh->IsRenderFrameLive()) {
    pending_connection_.reset();
    return nullptr;
  }
  return rfh;
}

void BindingsMessagePortConnector::RecordPendingTerminalTrigger(
    content::RenderFrameHost* render_frame_host,
    ConnectTrigger trigger) {
  content::RenderFrameHost* pending_rfh = GetPendingPrimaryMainFrame();
  if (!pending_rfh || pending_rfh != render_frame_host) {
    return;
  }

  if (!pending_connection_->terminal_trigger) {
    if (trigger == ConnectTrigger::kAbortedLoad ||
        trigger == ConnectTrigger::kFailedLoad) {
      DLOG(WARNING) << "Primary main frame load did not complete cleanly (url="
                    << pending_rfh->GetLastCommittedURL()
                    << "); marking bindings message port ready to connect.";
    }
    pending_connection_->terminal_trigger = trigger;
  }

  if (active_navigations_.empty() && pending_commit_navigations_.empty()) {
    ConnectPendingDocument(*pending_rfh,
                           *pending_connection_->terminal_trigger);
  }
}

void BindingsMessagePortConnector::ScheduleOrConnectPendingDocument() {
  content::RenderFrameHost* pending_rfh = GetPendingPrimaryMainFrame();
  if (!pending_rfh) {
    return;
  }

  if (!base::FeatureList::IsEnabled(kConnectBindingsAfterDocumentLoad)) {
    if (pending_commit_navigations_.empty()) {
      ConnectPendingDocument(*pending_rfh, ConnectTrigger::kFeatureDisabled);
    }
    return;
  }

  if (active_navigations_.empty() && pending_commit_navigations_.empty()) {
    if (pending_connection_->terminal_trigger) {
      ConnectPendingDocument(*pending_rfh,
                             *pending_connection_->terminal_trigger);
      return;
    }

    // Defensive fallback if a committed document is already reported as
    // load-completed (for example, prerender activation or a synchronous load).
    // BackForwardCache restores are filtered out in DidFinishNavigation()
    // because named_message_port_connector.js removes its 'message' listener
    // after the initial handshake.
    if (web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
      ConnectPendingDocument(*pending_rfh, ConnectTrigger::kAlreadyLoaded);
      return;
    }
  }

  // Do not fire or arm the safety timer while a primary main-frame navigation
  // is already pending commit: when a RenderFrameHost is reused across
  // cross-document navigations, a postMessage sent after CommitNavigation
  // would be delivered to the new document and then revoked by Reset() in
  // DidFinishNavigation(), leaving the new document unable to bind.
  if (!pending_commit_navigations_.empty()) {
    return;
  }

  const base::TimeDelta timeout = kConnectBindingsLoadTimeout.Get();
  if (!timeout.is_positive()) {
    ConnectPendingDocument(*pending_rfh, ConnectTrigger::kTimeout);
    return;
  }

  const base::TimeDelta remaining =
      (pending_connection_->commit_time + timeout) - base::TimeTicks::Now();
  if (!remaining.is_positive()) {
    LOG(WARNING) << "Timed out waiting for primary main-frame document load "
                    "after "
                 << timeout << "; connecting bindings message port for url="
                 << pending_rfh->GetLastCommittedURL();
    ConnectPendingDocument(*pending_rfh, ConnectTrigger::kTimeout);
    return;
  }

  if (!pending_connection_->timeout_timer.IsRunning()) {
    pending_connection_->timeout_timer.Start(
        FROM_HERE, remaining,
        base::BindOnce(&BindingsMessagePortConnector::OnConnectTimeout,
                       base::Unretained(this)));
  }
}

void BindingsMessagePortConnector::ConnectPendingDocument(
    content::RenderFrameHost& pending_rfh,
    ConnectTrigger trigger) {
  CHECK(pending_commit_navigations_.empty());
  CHECK(active_navigations_.empty() || trigger == ConnectTrigger::kTimeout ||
        trigger == ConnectTrigger::kFeatureDisabled);
  CHECK(pending_connection_);

  const base::TimeDelta connect_delay =
      std::max(base::TimeDelta(),
               base::TimeTicks::Now() - pending_connection_->commit_time);
  content::Page& target_page = pending_rfh.GetPage();

  pending_connection_.reset();

  base::UmaHistogramEnumeration(kBindingsConnectTriggerHistogram, trigger);
  base::UmaHistogramMediumTimes(kBindingsConnectDelayHistogram, connect_delay);

  SendConnectMessage(target_page);
}

void BindingsMessagePortConnector::SendConnectMessage(content::Page& page) {
  std::string connect_message;
  std::unique_ptr<cast_api_bindings::MessagePort> port;
  GetConnectMessage(&connect_message, &port);

  std::vector<blink::WebMessagePort> ports;
  ports.push_back(
      cast_api_bindings::BlinkMessagePortAdapter::FromServerPlatformMessagePort(
          std::move(port)));

  DCHECK(!connect_message.empty());
  std::u16string data_utf16 = base::UTF8ToUTF16(connect_message);

  PostMessageToPage(page, data_utf16, std::move(ports));
}

void BindingsMessagePortConnector::OnConnectTimeout() {
  CHECK(pending_commit_navigations_.empty());
  content::RenderFrameHost* pending_rfh = GetPendingPrimaryMainFrame();
  if (!pending_rfh) {
    return;
  }

  LOG(WARNING) << "Timed out waiting for primary main-frame document load "
                  "after "
               << kConnectBindingsLoadTimeout.Get()
               << "; connecting bindings message port for url="
               << pending_rfh->GetLastCommittedURL();
  ConnectPendingDocument(*pending_rfh, ConnectTrigger::kTimeout);
}

void BindingsMessagePortConnector::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  // Track all in-flight primary main-frame cross-document navigations so
  // terminal load signals are latched while any replacement navigation is
  // pending, while leaving |pending_connection_->timeout_timer| running until
  // ReadyToCommitNavigation() so a slow uncommitted navigation cannot starve
  // the current document past its commit deadline.
  active_navigations_.insert(navigation_handle);
  latest_navigation_ = navigation_handle;
}

void BindingsMessagePortConnector::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  const bool was_tracked = active_navigations_.erase(navigation_handle) > 0;
  const bool was_pending_commit =
      pending_commit_navigations_.erase(navigation_handle) > 0;
  if (navigation_handle == latest_navigation_) {
    latest_navigation_ = nullptr;
  }

  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  if (!navigation_handle->HasCommitted()) {
    // Resume flushing latched load signals (when no primary main-frame
    // navigations remain) or re-arming the commit-based timeout (when a
    // pending-commit navigation aborts).
    if ((was_tracked && active_navigations_.empty()) ||
        (was_pending_commit && pending_commit_navigations_.empty())) {
      ScheduleOrConnectPendingDocument();
    }
    return;
  }

  // Revoke any prior control port and generation token on commit (including
  // error pages) so a departing or BFCached document cannot bind ports while
  // the new document loads.
  Reset();

  if (navigation_handle->IsErrorPage()) {
    // Scripts are not injected for error pages; do not connect bindings.
    pending_connection_.reset();
    return;
  }

  if (navigation_handle->IsServedFromBackForwardCache()) {
    // Cast receiver embedders do not enable BackForwardCache
    // (WebContentsDelegate::IsBackForwardCacheSupported() defaults to false).
    // If an embedder ever enables it, named_message_port_connector.js removes
    // its 'message' listener after the initial handshake and Reset() already
    // closed the prior control port on commit, so re-posting would be dropped.
    DLOG(WARNING) << "Skipping bindings connect on BackForwardCache restore "
                     "for url="
                  << navigation_handle->GetURL();
    pending_connection_.reset();
    return;
  }

  // Overwriting |pending_connection_| (together with frame-associated Mojo
  // ordering) isolates this document from prior documents on the same
  // RenderFrameHost; WeakDocumentPtr invalidates it if the document is
  // destroyed before another commit replaces it.
  pending_connection_.emplace(
      navigation_handle->GetRenderFrameHost()->GetWeakDocumentPtr(),
      base::TimeTicks::Now());

  ScheduleOrConnectPendingDocument();
}

void BindingsMessagePortConnector::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  pending_commit_navigations_.insert(navigation_handle);
  if (pending_connection_) {
    pending_connection_->timeout_timer.Stop();
  }

  // Skip injecting bindings scripts if |navigation_handle| is not the most
  // recent primary main-frame navigation or is committing an error page.
  // NavigationHandle::IsErrorPage() is only valid after commit, so check
  // GetNetErrorCode() here.
  if (navigation_handle == latest_navigation_ &&
      navigation_handle->GetNetErrorCode() == net::OK) {
    // Injects registered bindings script into the main frame.
    InjectScriptsForURL(navigation_handle->GetURL(),
                        *navigation_handle->GetRenderFrameHost());
  }
}

void BindingsMessagePortConnector::DocumentOnLoadCompletedInPrimaryMainFrame() {
  RecordPendingTerminalTrigger(web_contents()->GetPrimaryMainFrame(),
                               ConnectTrigger::kDocumentLoad);
}

void BindingsMessagePortConnector::DidFinishLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& validated_url) {
  RecordPendingTerminalTrigger(render_frame_host,
                               ConnectTrigger::kDidFinishLoad);
}

void BindingsMessagePortConnector::DidFailLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& validated_url,
    int error_code) {
  // Blink's DocumentLoader::LoadFailed() stops parsing and transitions the
  // frame to its finished-load state for any committed-document load failure
  // (including ERR_ABORTED from MediaDocument/window.stop() and mid-body
  // network errors), so DocumentOnLoadCompletedInPrimaryMainFrame() and
  // DidFinishLoad() will not follow.
  const ConnectTrigger trigger = (error_code == net::ERR_ABORTED)
                                     ? ConnectTrigger::kAbortedLoad
                                     : ConnectTrigger::kFailedLoad;
  RecordPendingTerminalTrigger(render_frame_host, trigger);
}

void BindingsMessagePortConnector::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  // Keep |active_navigations_| and |latest_navigation_| intact: a
  // browser-initiated navigation before ReadyToCommit survives
  // RenderProcessGone(), and DidFinishNavigation() clears it if discarded.
  pending_connection_.reset();
  Reset();
}

void BindingsMessagePortConnector::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (web_contents()->IsBeingDestroyed()) {
    pending_connection_.reset();
    Reset();
    return;
  }
  if (!pending_connection_) {
    return;
  }
  content::RenderFrameHost* pending_rfh =
      pending_connection_->document.AsRenderFrameHostIfValid();
  if (!pending_rfh || pending_rfh == render_frame_host) {
    pending_connection_.reset();
  }
}

}  // namespace cast_receiver
