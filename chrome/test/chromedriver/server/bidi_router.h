// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_SERVER_BIDI_ROUTER_H_
#define CHROME_TEST_CHROMEDRIVER_SERVER_BIDI_ROUTER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "chrome/test/chromedriver/chrome/status.h"
#include "chrome/test/chromedriver/command.h"
#include "chrome/test/chromedriver/net/sync_websocket.h"

namespace net {
class HttpServerRequestInfo;
}

class HttpServerInterface;
class Timeout;

// Data that the session thread gives to the BidiRouter after it attaches the
// second CDP session to the BiDi Mapper target.
struct BidiSessionRegistration {
  BidiSessionRegistration();
  BidiSessionRegistration(const BidiSessionRegistration& other);
  BidiSessionRegistration(BidiSessionRegistration&& other);
  BidiSessionRegistration& operator=(const BidiSessionRegistration& other);
  BidiSessionRegistration& operator=(BidiSessionRegistration&& other);
  ~BidiSessionRegistration();

  // WebDriver session id.
  std::string session_id;
  // Id of the CDP session that carries only the client BiDi traffic.
  std::string cdp_session_id;
  // Target id of the BiDi Mapper tab. The router uses it only in the logs.
  std::string mapper_target_id;
  // Thread-safe callback that enqueues a CDP message on the writer thread of
  // the browser transport.
  SyncWebSocket::PostMessageCallback post_message;
};

// Owns the mapping between the client WebSocket connections and the WebDriver
// sessions, and forwards the BiDi traffic between the clients and the BiDi
// Mapper. The router lives on the "ChromeDriver BiDi" thread. It never waits
// for a session thread, therefore a blocked Classic command does not delay
// the BiDi traffic.
//
// Wire logs: the router writes the CDP traffic of its CDP sessions with VLOG
// on the BiDi thread. The global log handler writes one entry with one
// fprintf call, which is thread-safe. The BiDi thread has no thread-local
// Session, thus the router never writes to the driver log of a session. As
// the result, the Classic and the BiDi traffic do not race on the logs.
class BidiRouter {
 public:
  using StatusCallback = base::OnceCallback<void(const Status&)>;
  using BidiResponseCallback =
      base::OnceCallback<void(const Status&, base::DictValue)>;

  // `io_task_runner` is the thread that owns the HttpServerInterface objects.
  explicit BidiRouter(scoped_refptr<base::SequencedTaskRunner> io_task_runner);

  BidiRouter(const BidiRouter&) = delete;
  BidiRouter& operator=(const BidiRouter&) = delete;

  ~BidiRouter();

  // Call this method one time, before the BiDi thread starts to use the
  // router. Use BidiRouterHandle to access the router from other threads.
  base::WeakPtr<BidiRouter> GetWeakPtr();

  // Sets the commands that create and end a WebDriver session. The commands
  // must be thread-safe. The router runs the command callbacks on the BiDi
  // thread.
  void SetSessionCommands(Command new_session_command,
                          Command end_session_command);

  // The HTTP server posts these calls from the IO thread.
  void OnWebSocketRequest(HttpServerInterface* http_server,
                          int connection_id,
                          const net::HttpServerRequestInfo& info);
  void OnWebSocketMessage(HttpServerInterface* http_server,
                          int connection_id,
                          const std::string& data);
  void OnClose(HttpServerInterface* http_server, int connection_id);

  // Adds a WebDriver session. The router enables the Runtime domain and adds
  // the "sendBidiResponse" binding in |registration.cdp_session_id|. Then it
  // runs `done` on the BiDi thread. If the setup fails, the router gives the
  // error to `done` and removes the session.
  void RegisterSession(BidiSessionRegistration registration,
                       StatusCallback done);

  // Removes the session mapping and closes the client WebSockets of the
  // session.
  void UnregisterSession(const std::string& session_id);

  // Sends a BiDi command that ChromeDriver itself issues. `command` must have
  // an "id" and a "goog:channel" that starts with "/". The router runs
  // `callback` on the BiDi thread when the response arrives in that channel.
  // A channel has one pending command. A second command in the same channel
  // gives an error to the callback of the first command.
  void SendInternalCommand(const std::string& session_id,
                           base::DictValue command,
                           BidiResponseCallback callback);

  // Receives a CDP message of the client BiDi CDP session. The reader thread
  // of the browser transport posts this call.
  void OnCdpMessage(const std::string& session_id, std::string message);

 private:
  // Identifies a client WebSocket connection. The connection ids of two HTTP
  // servers (IPv4 and IPv6) can be equal.
  struct ConnectionKey {
    raw_ptr<HttpServerInterface> http_server;
    int connection_id = 0;
  };
  struct ConnectionKeyLess {
    bool operator()(const ConnectionKey& lhs, const ConnectionKey& rhs) const;
  };

  struct Connection {
    ConnectionKey key;
    // WebDriver session id. Empty if the connection is unbound.
    std::string session_id;
    // True while a "session.new" command of this connection has no result.
    bool is_creating_session = false;
  };

  struct PendingCdpCommand {
    enum class Kind {
      // A setup command of RegisterSession().
      kSetup,
      // The last setup command of RegisterSession().
      kLastSetup,
      // A BiDi command of a client.
      kClientCommand,
      // A BiDi command of SendInternalCommand().
      kInternalCommand,
    };

    PendingCdpCommand();
    PendingCdpCommand(PendingCdpCommand&& other);
    PendingCdpCommand& operator=(PendingCdpCommand&& other);
    ~PendingCdpCommand();

    Kind kind = Kind::kSetup;
    // CDP method name, for the logs.
    std::string method;
    // Channel id of the client connection. Only for kClientCommand.
    int channel_id = 0;
    // "id" of the BiDi command. Only for kClientCommand and kInternalCommand.
    std::optional<base::Value> bidi_command_id;
    // "goog:channel" of the BiDi command. Only for kInternalCommand.
    std::string internal_channel;
  };

  struct InternalWaiter {
    InternalWaiter();
    InternalWaiter(InternalWaiter&& other);
    InternalWaiter& operator=(InternalWaiter&& other);
    ~InternalWaiter();

    // "id" of the internal BiDi command.
    double command_id = 0;
    BidiResponseCallback callback;
  };

  struct SessionEntry {
    SessionEntry();
    SessionEntry(SessionEntry&& other);
    SessionEntry& operator=(SessionEntry&& other);
    ~SessionEntry();

    BidiSessionRegistration registration;
    // Command id counter of the client BiDi CDP session. Only the BiDi thread
    // sends commands in this CDP session, and the ids are positive.
    int next_cdp_command_id = 1;
    // True after the client sent "session.end".
    bool is_ending = false;
    // Channel id and "id" of the "session.end" command that has no response
    // yet. The channel id is 0 if there is no such command.
    int pending_end_channel_id = 0;
    std::optional<base::Value> pending_end_command_id;
    StatusCallback setup_done;
    std::map<int, PendingCdpCommand> pending_cdp_commands;
    // Key: "goog:channel" of the internal BiDi command.
    std::map<std::string, InternalWaiter> internal_waiters;
    // Channel ids of the client connections of this session.
    std::vector<int> channel_ids;
  };

  void OnWebSocketAttachToSessionRequest(
      const ConnectionKey& key,
      const std::string& session_id,
      const net::HttpServerRequestInfo& info);
  void OnWebSocketUnboundConnectionRequest(
      const ConnectionKey& key,
      const net::HttpServerRequestInfo& info);
  int AddConnection(const ConnectionKey& key, const std::string& session_id);

  // Removes the session from the maps, sends the pending "session.end"
  // response and closes the client WebSockets of the session. Returns the
  // removed entry, or nullopt if the router has no such session. The method
  // runs no callback of the session: the caller does that as its last step.
  std::optional<SessionEntry> RemoveSession(const std::string& session_id);

  // Gives `status` to the callback of RegisterSession() and removes the
  // session. `session_id` is a copy, because the method destroys the entry of
  // the session.
  void FailRegistration(std::string session_id, const Status& status);
  // Gives `status` to each callback of `session` that waits for a result.
  static void FailPendingCallbacks(SessionEntry& session, const Status& status);

  void OnNewSessionResult(int channel_id,
                          const std::optional<base::Value>& maybe_id,
                          const Status& status,
                          std::unique_ptr<base::Value> result,
                          const std::string& session_id,
                          bool w3c);
  // Sends the result of "session.status" to the client.
  void OnCommandResult(int channel_id,
                       const std::optional<base::Value>& maybe_id,
                       const Status& status,
                       std::unique_ptr<base::Value> result,
                       const std::string& session_id,
                       bool w3c);
  // Sends the result of "session.end" to the client.
  void OnEndSessionResult(const std::string& ended_session_id,
                          int channel_id,
                          const std::optional<base::Value>& maybe_id,
                          const Status& status,
                          std::unique_ptr<base::Value> result,
                          const std::string& session_id,
                          bool w3c);

  // Wraps `bidi_command` into Runtime.evaluate("onBidiMessage(...)") and posts
  // the CDP command to the writer thread of the browser transport.
  Status PostBidiCommandToMapper(SessionEntry& session,
                                 const base::DictValue& bidi_command,
                                 PendingCdpCommand pending);
  Status SendCdpCommand(SessionEntry& session,
                        const std::string& method,
                        base::DictValue params,
                        PendingCdpCommand pending);
  void OnCdpResponse(SessionEntry& session,
                     int id,
                     const base::DictValue& message);
  void OnBidiMessage(SessionEntry& session, base::DictValue payload);

  // Sends a BiDi response that ChromeDriver itself creates.
  void SendResponse(const ConnectionKey& key,
                    const std::optional<base::Value>& maybe_id,
                    const Status& status,
                    std::unique_ptr<base::Value> result);
  void SendOverWebSocket(const ConnectionKey& key, std::string message);
  void SendWebSocketRejectResponse(const ConnectionKey& key,
                                   const std::string& message);

  scoped_refptr<base::SequencedTaskRunner> io_task_runner_;
  Command new_session_command_;
  Command end_session_command_;

  // Key: channel id. The router adds the channel id to "goog:channel" of each
  // client command. The BiDi Mapper returns it in the responses and events,
  // and the router finds the target connection with it.
  // This map replaces HttpHandler::connection_session_map_.
  std::map<int, Connection> connections_;
  std::map<ConnectionKey, int, ConnectionKeyLess> channel_ids_;
  int next_channel_id_ = 1;

  // Key: WebDriver session id.
  // This map replaces HttpHandler::session_connection_map_.
  std::map<std::string, SessionEntry> sessions_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<BidiRouter> weak_ptr_factory_{this};
};

// Thread-safe handle of the BidiRouter. Each method posts a task to the BiDi
// thread. A default-constructed handle is not valid: its methods do nothing
// or return an error.
class BidiRouterHandle {
 public:
  BidiRouterHandle();
  BidiRouterHandle(scoped_refptr<base::SequencedTaskRunner> task_runner,
                   base::WeakPtr<BidiRouter> router);
  BidiRouterHandle(const BidiRouterHandle& other);
  BidiRouterHandle& operator=(const BidiRouterHandle& other);
  ~BidiRouterHandle();

  bool IsValid() const;

  void SetSessionCommands(Command new_session_command,
                          Command end_session_command) const;

  void OnWebSocketRequest(HttpServerInterface* http_server,
                          int connection_id,
                          const net::HttpServerRequestInfo& info) const;
  void OnWebSocketMessage(HttpServerInterface* http_server,
                          int connection_id,
                          std::string data) const;
  void OnClose(HttpServerInterface* http_server, int connection_id) const;

  void UnregisterSession(const std::string& session_id) const;

  // Returns the callback to register in the browser transport with
  // SyncWebSocket::RegisterCdpSessionHandler(). The callback posts
  // BidiRouter::OnCdpMessage() to the BiDi thread.
  SyncWebSocket::MessageCallback CreateCdpMessageCallback(
      const std::string& session_id) const;

  // Returns true while the browser transport of the session is connected.
  // The blocking methods call it on the thread that calls them.
  using IsConnectedCallback = base::RepeatingCallback<bool()>;

  // Posts BidiRouter::RegisterSession() and waits for its completion.
  // Call this method only on a session thread. If the router or the BiDi
  // thread is gone, the method returns an error immediately. After a timeout
  // the method removes the session from the router.
  //
  // If `is_connected` is not null, the method calls it at intervals. When it
  // returns false, the method removes the session from the router and returns
  // kDisconnected. A closed transport cannot deliver the CDP responses that
  // complete the registration.
  Status RegisterSession(BidiSessionRegistration registration,
                         const Timeout& timeout,
                         const IsConnectedCallback& is_connected) const;

  // Posts BidiRouter::SendInternalCommand() and waits for the BiDi response.
  // Call this method only on a session thread. If the router or the BiDi
  // thread is gone, the method returns an error immediately. The method uses
  // `is_connected` as RegisterSession() does.
  Status SendInternalCommand(const std::string& session_id,
                             base::DictValue command,
                             const Timeout& timeout,
                             const IsConnectedCallback& is_connected,
                             base::DictValue* response) const;

 private:
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  base::WeakPtr<BidiRouter> router_;
};

#endif  // CHROME_TEST_CHROMEDRIVER_SERVER_BIDI_ROUTER_H_
