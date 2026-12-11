// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/driver/driver_connection_manager.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/policy/developer_tools_policy_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "components/bidi_mapper/host/bidi_mapper_host.h"
#include "components/policy/core/browser/developer_tools_availability.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_factory.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/common/api/messaging/message.h"
#include "extensions/common/api/messaging/port_id.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/message_port.mojom-shared.h"

namespace extensions {

namespace {

using FailureReason = bidi_mapper::BidiMapperHost::FailureReason;

constexpr char kGuestModeError[] = "Not available in guest mode.";
constexpr char kOffTheRecordError[] = "Not available in incognito.";
constexpr char kUnsupportedProfileError[] = "Not available in this profile.";
constexpr char kNotAvailableError[] = "WebDriver BiDi is not available.";
constexpr char kNotAllowedError[] = "Developer tools are not allowed.";
constexpr char kFailedToStartError[] = "Failed to start WebDriver BiDi.";
constexpr char kConnectionLostError[] =
    "WebDriver BiDi connection closed unexpectedly.";
constexpr char kTooManyConnectionsError[] = "Too many open connections.";
constexpr char kTooManyPendingMessagesError[] =
    "Too many messages queued while starting WebDriver BiDi.";
constexpr char kMessageTooLargeError[] =
    "WebDriver BiDi message exceeded maximum allowed size.";
constexpr char kIncompatibleFormatError[] =
    "Could not send message. Receiving end expects JSON serialization.";

std::string GetStartError(FailureReason reason) {
  switch (reason) {
    case FailureReason::kNotAllowed:
      return kNotAllowedError;
    case FailureReason::kFailed:
      return kFailedToStartError;
  }
  NOTREACHED();
}

std::string GetCloseError(std::optional<FailureReason> reason) {
  if (!reason.has_value()) {
    return std::string();
  }
  switch (*reason) {
    case FailureReason::kNotAllowed:
      return kNotAllowedError;
    case FailureReason::kFailed:
      return kConnectionLostError;
  }
  NOTREACHED();
}

std::string GetUnsupportedProfileError(Profile* profile) {
  CHECK(profile);
  if (profile->IsGuestSession()) {
    return kGuestModeError;
  }
  if (profile->IsIncognitoProfile()) {
    return kOffTheRecordError;
  }
  return kUnsupportedProfileError;
}

agents::AgentPermissionsManager* GetAgentPermissionsManager(
    Profile* profile,
    const ExtensionId& extension_id) {
  agents::AgentService* agent_service =
      agents::AgentServiceFactory::GetForProfile(profile);
  return agent_service ? agent_service->GetPermissionsManager(extension_id)
                       : nullptr;
}

// Resolves `navigable_id` to a tab handle only if it matches the primary main
// frame of a tab in `profile` itself. Rejects subframes, privileged
// `WebContents`, DevTools windows, and tabs in any other profile (including
// `profile`'s incognito profile), and returns `std::nullopt` once `profile` is
// gone.
std::optional<agents::NavigableInfo> ResolveTopLevelNavigable(
    base::WeakPtr<Profile> profile,
    std::string_view navigable_id) {
  if (!profile) {
    return std::nullopt;
  }
  std::optional<base::UnguessableToken> token =
      DriverConnectionManager::ParseNavigableId(navigable_id);
  if (!token) {
    return std::nullopt;
  }
  std::optional<agents::NavigableInfo> result;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->IsDeleteScheduled() ||
            browser->GetProfile() != profile.get() ||
            browser->GetType() == BrowserWindowInterface::TYPE_DEVTOOLS) {
          return true;
        }
        TabListInterface* tab_list = TabListInterface::From(browser);
        if (!tab_list) {
          return true;
        }
        for (int i = 0; i < tab_list->GetTabCount(); ++i) {
          tabs::TabInterface* tab = tab_list->GetTab(i);
          if (!tab) {
            continue;
          }
          content::WebContents* contents = tab->GetContents();
          if (!contents || contents->IsPrivileged()) {
            continue;
          }
          if (contents->GetPrimaryMainFrame()->GetDevToolsFrameToken() ==
              *token) {
            result = agents::NavigableInfo{.tab = tab->GetHandle()};
            return false;
          }
        }
        return true;
      });
  return result;
}

agents::TabAccessLevel ToAgentAccessLevel(bidi_mapper::TabAccessLevel level) {
  switch (level) {
    case bidi_mapper::TabAccessLevel::kNone:
      return agents::TabAccessLevel::kNone;
    case bidi_mapper::TabAccessLevel::kRead:
      return agents::TabAccessLevel::kRead;
    case bidi_mapper::TabAccessLevel::kWrite:
      return agents::TabAccessLevel::kWrite;
  }
  NOTREACHED();
}

bidi_mapper::TabAccessLevel ToMapperAccessLevel(agents::TabAccessLevel level) {
  switch (level) {
    case agents::TabAccessLevel::kNone:
      return bidi_mapper::TabAccessLevel::kNone;
    case agents::TabAccessLevel::kRead:
      return bidi_mapper::TabAccessLevel::kRead;
    case agents::TabAccessLevel::kWrite:
      return bidi_mapper::TabAccessLevel::kWrite;
  }
  NOTREACHED();
}
}  // namespace

// A connection: the client of the `BidiMapperHost` that runs its remote end.
class DriverConnectionManager::Connection
    : public bidi_mapper::BidiMapperHost::Client {
 public:
  Connection(DriverConnectionManager* manager,
             uint64_t id,
             ExtensionId extension_id,
             base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
             const PortId& receiver_port_id)
      : manager_(manager),
        id_(id),
        extension_id_(std::move(extension_id)),
        channel_delegate_(std::move(channel_delegate)),
        receiver_port_id_(receiver_port_id) {}

  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;
  ~Connection() override {
    if (session_registered_) {
      // Look up the manager again rather than caching it: `AgentService` may
      // have already destroyed it if its `OnExtensionUnloaded()` ran first.
      if (agents::AgentPermissionsManager* permissions_manager =
              GetAgentPermissionsManager(
                  Profile::FromBrowserContext(manager_->browser_context_),
                  extension_id_)) {
        permissions_manager->UnregisterSession(host_->GetSessionId());
      }
    }
  }

  void Start(content::BrowserContext* browser_context) {
    host_ = bidi_mapper::BidiMapperHost::Create(
        browser_context,
        static_cast<int32_t>(pwc::PrivilegedComponent::kBidiMapper), this);
    CHECK(host_);
    // Register before any client message is forwarded, so the session is
    // registered before the client can receive the `session.new` response and
    // attach the session to a conversation.
    Profile* profile = Profile::FromBrowserContext(browser_context);
    if (agents::AgentPermissionsManager* permissions_manager =
            GetAgentPermissionsManager(profile, extension_id_)) {
      session_registered_ = permissions_manager->RegisterSession(
          host_->GetSessionId(), base::BindRepeating(&ResolveTopLevelNavigable,
                                                     profile->GetWeakPtr()));
      // The host mints a unique session ID for each connection.
      CHECK(session_registered_);
      // Unregistering the session in the destructor drops the listener.
      permissions_manager->SetOnAccessChanged(
          host_->GetSessionId(),
          base::BindRepeating(&Connection::OnAccessChanged,
                              base::Unretained(this)));
    }
  }

  bool SendBidiMessage(std::string message, std::string* error_out) {
    CHECK(error_out);
    if (message.size() > manager_->max_outgoing_message_bytes_) {
      *error_out = kMessageTooLargeError;
      return false;
    }
    if (!is_started_) {
      CHECK_LE(pending_message_bytes_, manager_->max_pending_bytes_);
      if (pending_messages_.size() >= manager_->max_pending_messages_ ||
          message.size() >
              manager_->max_pending_bytes_ - pending_message_bytes_) {
        *error_out = kTooManyPendingMessagesError;
        return false;
      }
      pending_message_bytes_ += message.size();
      pending_messages_.push_back(std::move(message));
      return true;
    }
    host_->SendBidiMessage(message);
    return true;
  }

  const ExtensionId& extension_id() const { return extension_id_; }
  const PortId& receiver_port_id() const { return receiver_port_id_; }

  base::WeakPtr<MessagePort::ChannelDelegate> TakeChannelDelegate() {
    return std::move(channel_delegate_);
  }

 private:
  // bidi_mapper::BidiMapperHost::Client:
  void OnStarted() override {
    is_started_ = true;
    pending_message_bytes_ = 0;
    std::vector<std::string> pending = std::exchange(pending_messages_, {});
    for (const std::string& message : pending) {
      host_->SendBidiMessage(message);
    }
  }

  void OnFailed(FailureReason reason) override {
    // A host that did not start can only be destroyed. This deletes `this`.
    manager_->CloseConnection(id_, GetStartError(reason));
  }

  void OnMessage(std::string message) override {
    CHECK(is_started_);
    if (!channel_delegate_) {
      return;
    }
    if (message.size() > manager_->max_incoming_message_bytes_) {
      // Destroying the connection stops the mapper immediately. This deletes
      // `this`.
      manager_->CloseConnection(id_, kMessageTooLargeError);
      return;
    }
    channel_delegate_->PostMessage(
        receiver_port_id_, Message(std::move(message), /*user_gesture=*/false));
  }

  void OnClosed(std::optional<FailureReason> reason) override {
    CHECK(is_started_);
    // A closed host can only be destroyed. This deletes `this`.
    manager_->CloseConnection(id_, GetCloseError(reason));
  }

  void OnAccessRequested(
      const bidi_mapper::NavigableAccessLevels& navigables,
      bidi_mapper::BidiMapperHost::RequestAccessCallback callback) override {
    if (!session_registered_) {
      // Only the sessions of agents have a permissions manager.
      std::move(callback).Run({.approved = true});
      return;
    }
    agents::AgentPermissionsManager* permissions_manager =
        GetAgentPermissionsManager(
            Profile::FromBrowserContext(manager_->browser_context_),
            extension_id_);
    if (!permissions_manager) {
      std::move(callback).Run({});
      return;
    }
    agents::NavigableAccessLevels levels;
    for (const auto& [navigable_id, level] : navigables) {
      levels.emplace(navigable_id, ToAgentAccessLevel(level));
    }
    permissions_manager->RequestAccess(
        host_->GetSessionId(), levels,
        base::BindOnce(
            [](bidi_mapper::BidiMapperHost::RequestAccessCallback callback,
               agents::RequestAccessResult result) {
              std::move(callback).Run({.approved = result.approved,
                                       .reason = std::move(result.reason)});
            },
            std::move(callback)));
  }

  // Tells the mapper about the access that the permissions manager lowered.
  void OnAccessChanged(const agents::NavigableAccessLevels& navigables,
                       std::optional<std::string> reason) {
    bidi_mapper::NavigableAccessLevels levels;
    for (const auto& [navigable_id, level] : navigables) {
      levels.emplace(navigable_id, ToMapperAccessLevel(level));
    }
    host_->NotifyAccessChanged(levels, std::move(reason));
  }

  const raw_ptr<DriverConnectionManager> manager_;
  const uint64_t id_;
  const ExtensionId extension_id_;
  base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate_;
  const PortId receiver_port_id_;

  bool is_started_ = false;
  // True only for the connections of agents, whose sessions are registered with
  // the agent's `AgentPermissionsManager`. Also keeps other connections from
  // calling `AgentServiceFactory::GetForProfile()` (which creates the service
  // on demand) during shutdown.
  bool session_registered_ = false;

  // Messages posted on the port while the remote end is still starting.
  std::vector<std::string> pending_messages_;
  size_t pending_message_bytes_ = 0;

  std::unique_ptr<bidi_mapper::BidiMapperHost> host_;
};

// Receiver-side `MessagePort` for a `chrome.driver.connect()` channel.
class DriverConnectionManager::DriverMessagePort : public MessagePort {
 public:
  DriverMessagePort(base::WeakPtr<ChannelDelegate> channel_delegate,
                    const PortId& port_id,
                    base::WeakPtr<DriverConnectionManager> manager,
                    uint64_t connection_id)
      : MessagePort(std::move(channel_delegate), port_id),
        manager_(std::move(manager)),
        connection_id_(connection_id) {}

  ~DriverMessagePort() override {
    if (manager_) {
      manager_->DeleteConnection(connection_id_);
    }
  }

  // MessagePort:
  bool IsValidPort() override { return true; }

  void DispatchOnMessage(Message message) override {
    if (message.format() != mojom::SerializationFormat::kJson) {
      if (weak_channel_delegate_) {
        // `CloseChannel()` synchronously destroys `this`.
        const PortId port_id = port_id_;
        weak_channel_delegate_->CloseChannel(port_id, kIncompatibleFormatError);
      }
      return;
    }
    if (!manager_) {
      return;
    }
    // May synchronously close the channel and destroy `this`.
    manager_->SendBidiMessage(
        connection_id_,
        std::move(std::get<std::string>(message.message_data())));
  }

  void DispatchOnDisconnect(const std::string& error_message) override {
    if (manager_) {
      manager_->DeleteConnection(connection_id_);
    }
  }

 private:
  base::WeakPtr<DriverConnectionManager> manager_;
  const uint64_t connection_id_;
};

DriverConnectionManager::DriverConnectionManager(
    content::BrowserContext* browser_context)
    : browser_context_(browser_context) {
  extension_registry_observation_.Observe(
      ExtensionRegistry::Get(browser_context_));
}

DriverConnectionManager::~DriverConnectionManager() = default;

// static
DriverConnectionManager* DriverConnectionManager::Get(
    content::BrowserContext* browser_context) {
  return BrowserContextKeyedAPIFactory<DriverConnectionManager>::Get(
      browser_context);
}

// static
DriverConnectionManager* DriverConnectionManager::GetIfExists(
    content::BrowserContext* browser_context) {
  return BrowserContextKeyedAPIFactory<DriverConnectionManager>::GetIfExists(
      browser_context);
}

// static
std::optional<std::string> DriverConnectionManager::CheckAccess(
    content::BrowserContext* browser_context) {
  CHECK(browser_context);
  if (!bidi_mapper::BidiMapperHost::IsEnabled()) {
    return kNotAvailableError;
  }
  Profile* profile = Profile::FromBrowserContext(browser_context);
  CHECK(profile);
  if (!ProfileSelections::BuildForRegularProfile().ApplyProfileSelection(
          profile)) {
    return GetUnsupportedProfileError(profile);
  }
  // TODO(crbug.com/585298118): Decouple chrome.driver and BidiMapperHost from
  // DevTools availability policies so chrome.driver works even when DevTools
  // is disallowed.
  if (policy::DeveloperToolsPolicyHandler::GetEffectiveAvailability(profile) ==
      policy::DeveloperToolsAvailability::kDisallowed) {
    return kNotAllowedError;
  }
  return std::nullopt;
}

// static
std::optional<base::UnguessableToken> DriverConnectionManager::ParseNavigableId(
    std::string_view navigable_id) {
  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(navigable_id);
  if (!token || token->ToString() != navigable_id) {
    return std::nullopt;
  }
  return token;
}

// static
std::unique_ptr<MessagePort> DriverConnectionManager::CreateReceiverPort(
    content::BrowserContext* source_context,
    base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
    const ExtensionId& extension_id,
    const PortId& receiver_port_id,
    std::string* error_out) {
  CHECK(error_out);
  if (std::optional<std::string> error = CheckAccess(source_context)) {
    *error_out = std::move(*error);
    return nullptr;
  }
  DriverConnectionManager* manager = Get(source_context);
  CHECK(manager);
  return manager->CreatePort(std::move(channel_delegate), extension_id,
                             receiver_port_id, error_out);
}

// static
BrowserContextKeyedAPIFactory<DriverConnectionManager>*
DriverConnectionManager::GetFactoryInstance() {
  static base::NoDestructor<
      BrowserContextKeyedAPIFactory<DriverConnectionManager>>
      instance;
  return instance.get();
}

std::vector<uint64_t> DriverConnectionManager::GetConnectionIdsForTesting()
    const {
  std::vector<uint64_t> ids;
  for (const auto& [id, connection] : connections_) {
    ids.push_back(id);
  }
  return ids;
}

base::AutoReset<size_t>
DriverConnectionManager::SetMaxConnectionsPerExtensionForTesting(
    size_t max_connections) {
  return base::AutoReset<size_t>(&max_connections_per_extension_,
                                 max_connections);
}

base::AutoReset<size_t>
DriverConnectionManager::SetMaxPendingMessagesForTesting(
    size_t max_pending_messages) {
  return base::AutoReset<size_t>(&max_pending_messages_, max_pending_messages);
}

base::AutoReset<size_t> DriverConnectionManager::SetMaxPendingBytesForTesting(
    size_t max_pending_bytes) {
  return base::AutoReset<size_t>(&max_pending_bytes_, max_pending_bytes);
}

base::AutoReset<size_t>
DriverConnectionManager::SetMaxOutgoingMessageBytesForTesting(
    size_t max_outgoing_message_bytes) {
  return base::AutoReset<size_t>(&max_outgoing_message_bytes_,
                                 max_outgoing_message_bytes);
}

base::AutoReset<size_t>
DriverConnectionManager::SetMaxIncomingMessageBytesForTesting(
    size_t max_incoming_message_bytes) {
  return base::AutoReset<size_t>(&max_incoming_message_bytes_,
                                 max_incoming_message_bytes);
}

void DriverConnectionManager::Shutdown() {
  extension_registry_observation_.Reset();
  weak_factory_.InvalidateWeakPtrs();

  // The hosts must not outlive the profile. The connections are deleted after
  // they leave the map.
  std::map<uint64_t, std::unique_ptr<Connection>> connections;
  connections.swap(connections_);
}

void DriverConnectionManager::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const Extension* extension,
    UnloadedExtensionReason reason) {
  // Frames and workers are also reported through ExtensionMessagePort as they
  // go away. This covers a context that outlives extension unload.
  const ExtensionId& extension_id = extension->id();
  std::vector<uint64_t> ids;
  for (const auto& [id, connection] : connections_) {
    if (connection->extension_id() == extension_id) {
      ids.push_back(id);
    }
  }
  for (uint64_t id : ids) {
    CloseConnection(id, std::string());
  }
}

std::unique_ptr<MessagePort> DriverConnectionManager::CreatePort(
    base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate,
    const ExtensionId& extension_id,
    const PortId& receiver_port_id,
    std::string* error_out) {
  CHECK(error_out);
  CHECK(bidi_mapper::BidiMapperHost::IsEnabled());

  const size_t extension_connection_count =
      std::ranges::count_if(connections_, [&](const auto& entry) {
        return entry.second->extension_id() == extension_id;
      });
  if (extension_connection_count >= max_connections_per_extension_) {
    *error_out = kTooManyConnectionsError;
    return nullptr;
  }

  const uint64_t connection_id = ++last_connection_id_;
  auto connection = std::make_unique<Connection>(
      this, connection_id, extension_id, channel_delegate, receiver_port_id);
  Connection* connection_ptr = connection.get();
  connections_.emplace(connection_id, std::move(connection));
  connection_ptr->Start(browser_context_);

  return std::make_unique<DriverMessagePort>(
      std::move(channel_delegate), receiver_port_id, weak_factory_.GetWeakPtr(),
      connection_id);
}

void DriverConnectionManager::SendBidiMessage(uint64_t connection_id,
                                              std::string message) {
  auto it = connections_.find(connection_id);
  if (it == connections_.end()) {
    return;
  }
  std::string error;
  if (!it->second->SendBidiMessage(std::move(message), &error)) {
    CloseConnection(connection_id, error);
  }
}

void DriverConnectionManager::CloseConnection(uint64_t connection_id,
                                              const std::string& error) {
  auto node = connections_.extract(connection_id);
  if (!node) {
    return;
  }
  base::WeakPtr<MessagePort::ChannelDelegate> channel_delegate =
      node.mapped()->TakeChannelDelegate();
  const PortId receiver_port_id = node.mapped()->receiver_port_id();
  // The connection is deleted after it leaves the map and before closing the
  // channel so any re-entrant call sees it gone.
  node.mapped().reset();
  if (channel_delegate) {
    channel_delegate->CloseChannel(receiver_port_id, error);
  }
}

void DriverConnectionManager::DeleteConnection(uint64_t connection_id) {
  // The connection is deleted after it leaves the map.
  if (auto node = connections_.extract(connection_id)) {
    node.mapped().reset();
  }
}

// static
void BrowserContextFactoryDependencies<DriverConnectionManager>::
    DeclareFactoryDependencies(
        BrowserContextKeyedAPIFactory<DriverConnectionManager>* factory) {
  // Connections unregister from `AgentService` when `Shutdown()` destroys them,
  // so `AgentService` must shut down after `DriverConnectionManager`.
  factory->DependsOn(agents::AgentServiceFactory::GetInstance());
  factory->DependsOn(
      ExtensionsBrowserClient::Get()->GetExtensionSystemFactory());
  factory->DependsOn(ExtensionRegistryFactory::GetInstance());
}

}  // namespace extensions
