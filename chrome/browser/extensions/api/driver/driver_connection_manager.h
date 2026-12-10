// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_CONNECTION_MANAGER_H_
#define CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_CONNECTION_MANAGER_H_

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/unguessable_token.h"
#include "extensions/browser/api/messaging/message_port.h"
#include "extensions/browser/browser_context_keyed_api_factory.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/message_port.mojom-forward.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace extensions {
class ExtensionRegistry;
struct PortId;

// Owns the WebDriver BiDi connections that the extensions of a profile open
// with `chrome.driver.connect()`.
//
// Each connection runs its own `bidi_mapper::BidiMapperHost` and serves at most
// one BiDi session. It is exposed to the opening extension context as a
// JSON-serialized `runtime.Port` managed by `MessageService`.
//
// Outgoing messages received before `BidiMapperHost` finishes starting are
// queued in order (up to per-connection count and byte caps) and flushed once
// it starts. Exceeding the pending queue limits or the outgoing/incoming
// message size limits closes the channel with an error. When the port
// disconnects for any reason (explicit `port.disconnect()`, document
// navigation/BFCache/unload, service worker stop, renderer crash, or extension
// unload), or on profile shutdown, the connection is destroyed synchronously.
//
// Connections are only allowed in regular (original user) profiles. Incognito,
// other off-the-record, guest, system, and non-user ChromeOS profiles cannot
// open connections. Note that disallowing those callers does not restrict
// targets reached by a regular-profile session: BidiMapperHost currently
// automates the whole browser.
// TODO(crbug.com/585298118): Restrict targets by profile/incognito access,
// restricted/extension URLs, and policy-blocked hosts, and show an active
// automation indicator before enabling ChromeDriverExtensionApi by default.
class DriverConnectionManager : public BrowserContextKeyedAPI,
                                public ExtensionRegistryObserver {
 public:
  explicit DriverConnectionManager(content::BrowserContext* browser_context);
  DriverConnectionManager(const DriverConnectionManager&) = delete;
  DriverConnectionManager& operator=(const DriverConnectionManager&) = delete;
  ~DriverConnectionManager() override;

  // Returns the manager for `browser_context`, creating it if needed. Returns
  // nullptr for off-the-record, guest, and system profiles; callers must also
  // run `CheckAccess()` to exclude non-user ChromeOS profiles.
  static DriverConnectionManager* Get(content::BrowserContext* browser_context);

  // Like Get(), but does not create the manager.
  static DriverConnectionManager* GetIfExists(
      content::BrowserContext* browser_context);

  // Checks whether `browser_context` may use `chrome.driver`, returning an
  // error message if WebDriver BiDi is disabled, the profile is unsupported, or
  // developer tools are disallowed by policy.
  static std::optional<std::string> CheckAccess(
      content::BrowserContext* browser_context);

  // Parses a canonical WebDriver BiDi navigable ID (a DevTools frame token
  // string). Returns `std::nullopt` if `navigable_id` is malformed or does not
  // match the canonical uppercase hex form.
  static std::optional<base::UnguessableToken> ParseNavigableId(
      std::string_view navigable_id);

  // Creates the receiver `MessagePort` for a new `chrome.driver.connect()`
  // channel opened from `source_context`. Returns nullptr and populates
  // `*error_out` if WebDriver BiDi is disabled, the profile is unsupported,
  // developer tools are disallowed by policy, or the extension reached its
  // concurrent connection limit.
  static std::unique_ptr<MessagePort> CreateReceiverPort(
      content::BrowserContext* source_context,
      base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
      const ExtensionId& extension_id,
      const PortId& receiver_port_id,
      std::string* error_out);

  // BrowserContextKeyedAPI:
  static BrowserContextKeyedAPIFactory<DriverConnectionManager>*
  GetFactoryInstance();

  std::vector<uint64_t> GetConnectionIdsForTesting() const;
  base::AutoReset<size_t> SetMaxConnectionsPerExtensionForTesting(
      size_t max_connections);
  base::AutoReset<size_t> SetMaxPendingMessagesForTesting(
      size_t max_pending_messages);
  base::AutoReset<size_t> SetMaxPendingBytesForTesting(
      size_t max_pending_bytes);
  base::AutoReset<size_t> SetMaxOutgoingMessageBytesForTesting(
      size_t max_outgoing_message_bytes);
  base::AutoReset<size_t> SetMaxIncomingMessageBytesForTesting(
      size_t max_incoming_message_bytes);

 private:
  class Connection;
  class DriverMessagePort;
  friend class BrowserContextKeyedAPIFactory<DriverConnectionManager>;

  // Default cap on concurrent connections (including starting ones) per
  // extension in this profile, since each connection runs a privileged hidden
  // WebContents and holds a non-timing-out strong keepalive on any running
  // extension service worker (`ExtensionMessagePort` applies keepalives across
  // the extension's workers regardless of opener type; see crbug.com/41487026).
  static constexpr size_t kDefaultMaxConnectionsPerExtension = 16;

  // Default cap on outgoing messages (16 MiB). `BidiMapperHostImpl` wraps
  // outgoing payloads inside a JSON-escaped JS string inside a CDP JSON
  // command (up to 7x expansion in the worst case, e.g. `<` -> `\\u003C`), so
  // 16 MiB keeps the encoded command under Mojo's 128 MiB IPC limit.
  static constexpr size_t kDefaultMaxOutgoingMessageBytes = 16 * 1024 * 1024;

  // Default cap on incoming messages from the mapper, matching extension
  // messaging's `mojom::kMaxMessageBytes` (64 MiB) so `DeliverMessage` stays
  // under Mojo's 128 MiB IPC limit (DevTools notifications are UnlimitedSize).
  static constexpr size_t kDefaultMaxIncomingMessageBytes =
      static_cast<size_t>(mojom::kMaxMessageBytes);

  // Default per-connection caps on outgoing messages queued while
  // `BidiMapperHost` is still starting.
  static constexpr size_t kDefaultMaxPendingMessages = 1024;
  static constexpr size_t kDefaultMaxPendingBytes = 16 * 1024 * 1024;

  static_assert(kDefaultMaxOutgoingMessageBytes <= mojom::kMaxMessageBytes);
  static_assert(kDefaultMaxPendingBytes >= kDefaultMaxOutgoingMessageBytes);
  static_assert(kDefaultMaxIncomingMessageBytes <= mojom::kMaxMessageBytes);

  // BrowserContextKeyedAPI:
  static const char* service_name() { return "DriverConnectionManager"; }
  static const bool kServiceIsCreatedInGuestMode = false;
  static const bool kServiceIsCreatedWithBrowserContext = false;

  // KeyedService:
  void Shutdown() override;

  // ExtensionRegistryObserver:
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override;

  // Creates a new connection and returns the receiver `MessagePort` backed by
  // it. Callers must satisfy `CheckAccess()` first. Returns nullptr and sets
  // `*error_out` on synchronous failure.
  std::unique_ptr<MessagePort> CreatePort(
      base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
      const ExtensionId& extension_id,
      const PortId& receiver_port_id,
      std::string* error_out);

  // Forwards `message` (JSON text) to connection `connection_id`, queuing it if
  // the remote end has not finished starting yet. Closes `connection_id` with
  // an error if the message exceeds size or startup-queue limits.
  void SendBidiMessage(uint64_t connection_id, std::string message);

  // If `connection_id` exists, deletes it and closes its channel with `error`
  // (empty for a normal close).
  void CloseConnection(uint64_t connection_id, const std::string& error);

  // Deletes `connection_id` if it exists.
  void DeleteConnection(uint64_t connection_id);

  const raw_ptr<content::BrowserContext> browser_context_;

  uint64_t last_connection_id_ = 0;
  size_t max_connections_per_extension_ = kDefaultMaxConnectionsPerExtension;
  size_t max_pending_messages_ = kDefaultMaxPendingMessages;
  size_t max_pending_bytes_ = kDefaultMaxPendingBytes;
  size_t max_outgoing_message_bytes_ = kDefaultMaxOutgoingMessageBytes;
  size_t max_incoming_message_bytes_ = kDefaultMaxIncomingMessageBytes;

  // The connections by id, including ones still starting.
  std::map<uint64_t, std::unique_ptr<Connection>> connections_;

  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      extension_registry_observation_{this};

  base::WeakPtrFactory<DriverConnectionManager> weak_factory_{this};
};

template <>
struct BrowserContextFactoryDependencies<DriverConnectionManager> {
  static void DeclareFactoryDependencies(
      BrowserContextKeyedAPIFactory<DriverConnectionManager>* factory);
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_DRIVER_DRIVER_CONNECTION_MANAGER_H_
