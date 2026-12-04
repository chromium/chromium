// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_RECEIVER_BROWSER_BINDINGS_MESSAGE_PORT_CONNECTOR_H_
#define COMPONENTS_CAST_RECEIVER_BROWSER_BINDINGS_MESSAGE_PORT_CONNECTOR_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/process/kill.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/cast/named_message_port_connector/named_message_port_connector.h"
#include "components/on_load_script_injector/browser/on_load_script_injector_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"

class GURL;

namespace blink {
class WebMessagePort;
}  // namespace blink

namespace cast_api_bindings {
class MessagePort;
}  // namespace cast_api_bindings

namespace content {
class NavigationHandle;
class Page;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace cast_receiver {

// Defers posting the bindings control port until the primary main document
// reaches a terminal load state (DocumentOnLoadCompletedInPrimaryMainFrame,
// DidFinishLoad, or DidFailLoad, bounded by `kConnectBindingsLoadTimeout`).
// Disabling this feature restores navigation-commit connect timing while
// keeping direct WebContentsObserver lifecycle tracking.
BASE_DECLARE_FEATURE(kConnectBindingsAfterDocumentLoad);

// Maximum time to wait after a primary main-frame navigation commits before
// falling back to posting the bindings control port if no terminal load event
// has fired. Enforced as a single deadline from commit time even while an
// intervening navigation is in flight.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kConnectBindingsLoadTimeout);

// Injects and connects NamedMessagePortConnector services into documents
// hosted by |web_contents|.
class BindingsMessagePortConnector
    : public cast_api_bindings::NamedMessagePortConnector,
      public content::WebContentsObserver {
 public:
  // Lifecycle trigger that caused `cast.master.connect` to be posted.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(CastReceiverBindingsConnectTrigger)
  enum class ConnectTrigger {
    kFeatureDisabled = 0,
    kAlreadyLoaded = 1,
    kDocumentLoad = 2,
    kDidFinishLoad = 3,
    kAbortedLoad = 4,
    kTimeout = 5,
    kFailedLoad = 6,
    kMaxValue = kFailedLoad,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:CastReceiverBindingsConnectTrigger)

  class Client {
   public:
    struct ApiBinding {
      // Script to execute before the load of a web document. |script| uses
      // UTF-8 encoding.
      std::string script;
    };

    virtual ~Client();

    // Gets the list of bindings to early-inject into the page at load time.
    // The returned ApiBindings must be evaluated in order.
    virtual std::vector<ApiBinding> GetAllBindings() = 0;

    // Should be invoked when connecting a named MessagePort to a native
    // bindings backend.
    // |port_name| is a string-based ID. It is used to locate the corresponding
    // native bindings backend.
    // |port| is one end of a paired platform message channel for bi-directional
    // communication with the page.
    virtual void Connect(
        const std::string& port_name,
        std::unique_ptr<cast_api_bindings::MessagePort> port) = 0;

    // Called when a non-recoverable error has occurred.
    virtual void OnError() = 0;
  };

  BindingsMessagePortConnector(content::WebContents* web_contents,
                               Client& client);
  ~BindingsMessagePortConnector() override;

  BindingsMessagePortConnector(const BindingsMessagePortConnector&) = delete;
  void operator=(const BindingsMessagePortConnector&) = delete;

  // Connect to the underlying bindings service and apply all bindings of which
  // the client is aware.
  void ConnectToBindingsService();

  bool IsConnectTimerRunningForTesting() const;
  bool HasPendingConnectionForTesting() const;

 protected:
  // Posts |message| and |ports| to |page|. Virtual for testing.
  virtual void PostMessageToPage(content::Page& page,
                                 const std::u16string& message,
                                 std::vector<blink::WebMessagePort> ports);

  // Injects registered bindings scripts into |render_frame_host| for |url|.
  // Virtual for testing.
  virtual void InjectScriptsForURL(const GURL& url,
                                   content::RenderFrameHost& render_frame_host);

 private:
  struct PendingConnection {
    PendingConnection(content::WeakDocumentPtr document,
                      base::TimeTicks commit_time);
    ~PendingConnection();

    content::WeakDocumentPtr document;
    base::TimeTicks commit_time;
    std::optional<ConnectTrigger> terminal_trigger;
    base::OneShotTimer timeout_timer;
  };

  // Adds a new binding.
  void AddBeforeLoadJavaScript(uint64_t id, std::string_view script);

  // Callback for RegisterPortHandler().
  void OnPortConnected(std::string_view port_name,
                       std::unique_ptr<cast_api_bindings::MessagePort> port);

  // Returns the RenderFrameHost for |pending_connection_| if it is still the
  // active primary main-frame document of a live WebContents; otherwise clears
  // |pending_connection_| and returns nullptr.
  content::RenderFrameHost* GetPendingPrimaryMainFrame();

  // Records a terminal load signal (onload, DidFinishLoad, or DidFailLoad) for
  // |pending_connection_| if it matches |render_frame_host|, and connects
  // immediately when no newer primary main-frame navigation is in flight.
  void RecordPendingTerminalTrigger(content::RenderFrameHost* render_frame_host,
                                    ConnectTrigger trigger);

  // Schedules or immediately sends the bindings connect message for the
  // committed primary main-frame document tracked by |pending_connection_|.
  void ScheduleOrConnectPendingDocument();

  // Sends the bindings connect message for the already-validated primary
  // main-frame document |pending_rfh| and clears |pending_connection_|.
  void ConnectPendingDocument(content::RenderFrameHost& pending_rfh,
                              ConnectTrigger trigger);

  // Creates a fresh control port pair and posts the connect message to |page|.
  void SendConnectMessage(content::Page& page);

  // Fallback invoked when no terminal load event fires before the single
  // commit-based deadline (|pending_connection_->commit_time| +
  // |kConnectBindingsLoadTimeout|).
  void OnConnectTimeout();

  // content::WebContentsObserver implementation:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override;
  void DidFailLoad(content::RenderFrameHost* render_frame_host,
                   const GURL& validated_url,
                   int error_code) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;

  raw_ref<Client> const client_;

  on_load_script_injector::OnLoadScriptInjectorHost<uint64_t> script_injector_;

  // All in-flight primary main-frame cross-document navigations (a newer
  // navigation can start while an earlier one is already pending commit).
  base::flat_set<raw_ptr<content::NavigationHandle>> active_navigations_;

  // Subset of |active_navigations_| that have already reached
  // ReadyToCommitNavigation(). The commit-based safety timer is paused while
  // this set is non-empty so postMessage cannot queue behind CommitNavigation
  // on a reused RenderFrameHost (e.g., when RenderDocument is disabled).
  base::flat_set<raw_ptr<content::NavigationHandle>>
      pending_commit_navigations_;

  // Most recently started primary main-frame cross-document navigation, used
  // to avoid injecting scripts for a superseded navigation at ReadyToCommit.
  raw_ptr<content::NavigationHandle> latest_navigation_ = nullptr;

  std::optional<PendingConnection> pending_connection_;

  base::WeakPtrFactory<BindingsMessagePortConnector> weak_factory_;
};

}  // namespace cast_receiver

#endif  // COMPONENTS_CAST_RECEIVER_BROWSER_BINDINGS_MESSAGE_PORT_CONNECTOR_H_
