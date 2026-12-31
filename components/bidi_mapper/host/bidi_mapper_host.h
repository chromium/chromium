// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BIDI_MAPPER_HOST_BIDI_MAPPER_HOST_H_
#define COMPONENTS_BIDI_MAPPER_HOST_BIDI_MAPPER_HOST_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"

namespace content {
class BrowserContext;
class DevToolsAgentHostClient;
}  // namespace content

namespace bidi_mapper {

// Access of a restricted BiDi session to a top-level navigable. Mirrors
// `TabAccessLevel` in
// third_party/chromium-bidi/src/bidiMapper/modules/session/AclManager.ts.
// Ordered from no access to full access: each level includes the levels
// before it.
enum class TabAccessLevel {
  kNone,
  // Commands and events that only read the state of the navigable.
  kRead,
  // `kRead`, and commands that change the navigable.
  kWrite,
};

// Access levels keyed by top-level navigable (browsing context) ID.
using NavigableAccessLevels = base::flat_map<std::string, TabAccessLevel>;

// Runs an instance of the BiDi mapper, the WebDriver BiDi implementation
// bundled with the browser, and exchanges WebDriver BiDi messages with it.
//
// Each host runs its own mapper in a never-composited `WebContents` and serves
// at most one BiDi session. A session is not limited to the `BrowserContext` of
// the host: it automates the whole browser.
//
// The WebContents is a privileged one, see
// content::WebContents::PrivilegedParams.
//
// The host plays the role of the remote end toward the mapper:
//  - `session.status`, `session.new` and `session.end` follow the lifetime of
//    the host. The host assigns the session ID returned by `session.new`, and
//    `session.end` closes the host.
//  - Commands other than `session.status` and `session.new` are refused until
//    a session is created.
//  - The mapper runs in restricted mode, requiring
//    `"goog:sessionType": "restricted"` on `session.new` and ACL grants for
//    commands and events.
//  - The `goog:cdp` module, which gives raw access to the DevTools protocol,
//    is refused.
//
// Must be used on the UI thread.
class BidiMapperHost {
 public:
  enum class FailureReason {
    // The embedder does not allow attaching to the mapper over the DevTools
    // protocol during startup, e.g. because DevTools are disabled by policy.
    // Currently only reported via OnFailed(); runtime DevTools detachment
    // (e.g. if DevTools are disabled while running) reports kFailed via
    // OnClosed().
    kNotAllowed,
    // The mapper could not be loaded or started, or was closed unexpectedly
    // after startup (e.g. it crashed, was navigated away, was detached from
    // DevTools, or encountered a protocol error).
    kFailed,
  };

  // Decision on an access request. `reason` optionally says why the request
  // is refused. The mapper sends it to the client.
  struct RequestAccessResult {
    bool approved = false;
    std::optional<std::string> reason;
  };
  using RequestAccessCallback = base::OnceCallback<void(RequestAccessResult)>;

  class Client {
   public:
    virtual ~Client() = default;

    // Called once when the mapper has started.
    virtual void OnStarted() = 0;

    // Called once if the mapper failed to start. The host does nothing and can
    // only be destroyed.
    virtual void OnFailed(FailureReason reason) = 0;

    // Receives the BiDi messages sent by the remote end, as JSON text.
    virtual void OnMessage(std::string message) = 0;

    // Called at most once, when a host that was started stops working: the
    // BiDi session ended (`reason` is std::nullopt), or the mapper crashed or
    // was closed unexpectedly (`reason` is set). A closed host does nothing; it
    // can only be destroyed.
    virtual void OnClosed(std::optional<FailureReason> reason) = 0;

    // Called when a restricted session (`"goog:sessionType": "restricted"`)
    // requests access with `goog:session.requestAccess`. `navigables` has the
    // highest level that the request needs in each navigable: `kRead` or
    // `kWrite`. The mapper owns the access grants and maps each command to a
    // level. The client approves or refuses the whole request with `callback`.
    virtual void OnAccessRequested(const NavigableAccessLevels& navigables,
                                   RequestAccessCallback callback) = 0;
  };

  // Returns true if hosts can be created (features::kChromeDriverExtensionApi
  // is enabled).
  static bool IsEnabled();

  // Returns true if `client` is the browser DevTools client of an active
  // BidiMapperHost. `client` may be null. Must be called on the UI thread.
  static bool IsMapperClient(const content::DevToolsAgentHostClient* client);

  // Creates and starts a host that runs the mapper in `browser_context`.
  // Returns nullptr unless IsEnabled().
  //
  // `privileged_feature_id` is the WebContents::PrivilegedParams::feature_id
  // of the WebContents that runs the mapper. The embedder must assign an id
  // that does not collide with its other privileged features.
  //
  // Both `browser_context` and `client` must outlive the returned host.
  //
  // `client` methods are invoked asynchronously, and never after the host is
  // destroyed. The host may be destroyed from within any of them.
  static std::unique_ptr<BidiMapperHost> Create(
      content::BrowserContext* browser_context,
      int32_t privileged_feature_id,
      Client* client);

  virtual ~BidiMapperHost() = default;

  // Returns the session ID (a lowercase random UUID) that the host assigns to
  // its session in the `session.new` response. Available synchronously upon
  // creation and unchanged for the lifetime of the host.
  virtual const std::string& GetSessionId() const = 0;

  // Sends a BiDi message, as JSON text, to the remote end. Must only be called
  // after OnStarted(). A host closes before OnClosed() tells its client, so the
  // client may send a message to a closed host. Such a message is dropped.
  virtual void SendBidiMessage(std::string_view message) = 0;

  // Tells the mapper that the access of its restricted session changed.
  // `navigables` has the new level of each changed navigable. The mapper
  // removes the grants that need more than the new level. `reason` optionally
  // says why the access changed. The mapper sends it to the client. Does
  // nothing unless the host is running.
  virtual void NotifyAccessChanged(const NavigableAccessLevels& navigables,
                                   std::optional<std::string> reason) = 0;
};

}  // namespace bidi_mapper

#endif  // COMPONENTS_BIDI_MAPPER_HOST_BIDI_MAPPER_HOST_H_
