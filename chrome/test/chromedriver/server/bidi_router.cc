// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/chromedriver/server/bidi_router.h"

#include <algorithm>
#include <functional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "chrome/test/chromedriver/chrome/log.h"
#include "chrome/test/chromedriver/chrome/util.h"
#include "chrome/test/chromedriver/commands.h"
#include "chrome/test/chromedriver/net/timeout.h"
#include "chrome/test/chromedriver/server/http_handler.h"
#include "chrome/test/chromedriver/server/http_server.h"
#include "chrome/test/chromedriver/session.h"
#include "net/http/http_status_code.h"
#include "net/server/http_server_request_info.h"
#include "net/server/http_server_response_info.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"

namespace {

const char kSendBidiResponseBinding[] = "sendBidiResponse";

// The interval between two checks of the browser transport while a session
// thread waits for the router.
constexpr base::TimeDelta kConnectionCheckInterval = base::Milliseconds(100);

// The commands are in the order as they ordered in the WebDriver BiDi
// specification.
constexpr auto kKnownBidiSessionCommands =
    base::MakeFixedFlatSet<std::string_view>({
        // session
        "session.end",
        "session.subscribe",
        "session.unsubscribe",
        // browsingContext
        "browsingContext.activate",
        "browsingContext.captureScreenshot",
        "browsingContext.close",
        "browsingContext.create",
        "browsingContext.getTree",
        "browsingContext.handleUserPrompt",
        "browsingContext.navigate",
        "browsingContext.print",
        "browsingContext.reload",
        "browsingContext.setViewport",
        // network
        "network.addIntercept",
        "network.continueRequest",
        "network.continueResponse",
        "network.continueWithAuth",
        "network.failRequest",
        "network.provideResponse",
        "network.removeIntercept",
        // script
        "script.addPreloadScript",
        "script.disown",
        "script.callFunction",
        "script.evaluate",
        "script.getRealms",
        "script.removePreloadScript",
        // input
        "input.performActions",
        "input.releaseActions",
    });

std::optional<base::Value> Clone(const std::optional<base::Value>& original) {
  if (!original.has_value()) {
    return std::nullopt;
  }
  return std::make_optional(original->Clone());
}

// Lets a session thread wait for a callback that runs on the BiDi thread.
//
// The first result wins. If a callback of this class is destroyed before it
// runs, the waiter receives an error. Thus the session thread does not wait
// for the full timeout if the BiDi thread or the router drops the request.
class BlockingWaiter : public base::RefCountedThreadSafe<BlockingWaiter> {
 public:
  BlockingWaiter() = default;

  // Returns the callback for BidiRouter::RegisterSession().
  BidiRouter::StatusCallback CreateStatusCallback() {
    return base::BindOnce(
        [](scoped_refptr<BlockingWaiter> waiter,
           base::ScopedClosureRunner on_dropped, const Status& status) {
          waiter->SetResult(status, base::DictValue());
        },
        scoped_refptr<BlockingWaiter>(this), CreateDropGuard());
  }

  // Returns the callback for BidiRouter::SendInternalCommand().
  BidiRouter::BidiResponseCallback CreateResponseCallback() {
    return base::BindOnce(
        [](scoped_refptr<BlockingWaiter> waiter,
           base::ScopedClosureRunner on_dropped, const Status& status,
           base::DictValue response) {
          waiter->SetResult(status, std::move(response));
        },
        scoped_refptr<BlockingWaiter>(this), CreateDropGuard());
  }

  enum class WaitResult {
    // A result arrived.
    kDone,
    // No result arrived before the end of the timeout.
    kTimeout,
    // The browser transport closed before a result arrived.
    kDisconnected,
  };

  // Waits for the result on a session thread. If `is_connected` is not null,
  // the method calls it at intervals and stops to wait when it returns false.
  // A closed transport cannot deliver the CDP messages that complete the
  // request, so the session thread must not wait for the full timeout.
  WaitResult Wait(const Timeout& timeout,
                  const BidiRouterHandle::IsConnectedCallback& is_connected,
                  Status* status,
                  base::DictValue* response) {
    while (true) {
      base::TimeDelta wait_time = timeout.GetRemainingTime();
      if (is_connected) {
        wait_time = std::min(wait_time, kConnectionCheckInterval);
      }
      if (event_.TimedWait(wait_time)) {
        break;
      }
      if (timeout.IsExpired()) {
        return WaitResult::kTimeout;
      }
      if (is_connected && !is_connected.Run()) {
        return WaitResult::kDisconnected;
      }
    }
    base::AutoLock lock(lock_);
    *status = status_;
    if (response) {
      *response = std::move(response_);
    }
    return WaitResult::kDone;
  }

 private:
  friend class base::RefCountedThreadSafe<BlockingWaiter>;
  ~BlockingWaiter() = default;

  // Returns an object that gives an error to the waiter at its destruction.
  // The callbacks own this object. The error has no effect if the callback
  // ran, because the first result wins.
  base::ScopedClosureRunner CreateDropGuard() {
    return base::ScopedClosureRunner(base::BindOnce(
        &BlockingWaiter::SetResult, scoped_refptr<BlockingWaiter>(this),
        Status{kUnknownError, "the BiDi router dropped the request"},
        base::DictValue()));
  }

  void SetResult(const Status& status, base::DictValue response) {
    {
      base::AutoLock lock(lock_);
      if (has_result_) {
        return;
      }
      has_result_ = true;
      status_ = status;
      response_ = std::move(response);
    }
    event_.Signal();
  }

  base::WaitableEvent event_;
  base::Lock lock_;
  bool has_result_ GUARDED_BY(lock_) = false;
  Status status_ GUARDED_BY(lock_){kOk};
  base::DictValue response_ GUARDED_BY(lock_);
};

}  // namespace

BidiSessionRegistration::BidiSessionRegistration() = default;

BidiSessionRegistration::BidiSessionRegistration(
    const BidiSessionRegistration& other) = default;

BidiSessionRegistration::BidiSessionRegistration(
    BidiSessionRegistration&& other) = default;

BidiSessionRegistration& BidiSessionRegistration::operator=(
    const BidiSessionRegistration& other) = default;

BidiSessionRegistration& BidiSessionRegistration::operator=(
    BidiSessionRegistration&& other) = default;

BidiSessionRegistration::~BidiSessionRegistration() = default;

bool BidiRouter::ConnectionKeyLess::operator()(const ConnectionKey& lhs,
                                               const ConnectionKey& rhs) const {
  if (lhs.http_server.get() != rhs.http_server.get()) {
    return std::less<HttpServerInterface*>()(lhs.http_server.get(),
                                             rhs.http_server.get());
  }
  return lhs.connection_id < rhs.connection_id;
}

BidiRouter::PendingCdpCommand::PendingCdpCommand() = default;

BidiRouter::PendingCdpCommand::PendingCdpCommand(PendingCdpCommand&& other) =
    default;

BidiRouter::PendingCdpCommand& BidiRouter::PendingCdpCommand::operator=(
    PendingCdpCommand&& other) = default;

BidiRouter::PendingCdpCommand::~PendingCdpCommand() = default;

BidiRouter::InternalWaiter::InternalWaiter() = default;

BidiRouter::InternalWaiter::InternalWaiter(InternalWaiter&& other) = default;

BidiRouter::InternalWaiter& BidiRouter::InternalWaiter::operator=(
    InternalWaiter&& other) = default;

BidiRouter::InternalWaiter::~InternalWaiter() = default;

BidiRouter::SessionEntry::SessionEntry() = default;

BidiRouter::SessionEntry::SessionEntry(SessionEntry&& other) = default;

BidiRouter::SessionEntry& BidiRouter::SessionEntry::operator=(
    SessionEntry&& other) = default;

BidiRouter::SessionEntry::~SessionEntry() = default;

BidiRouter::BidiRouter(scoped_refptr<base::SequencedTaskRunner> io_task_runner)
    : io_task_runner_(std::move(io_task_runner)) {
  // The router is created on the main thread and used on the BiDi thread.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

BidiRouter::~BidiRouter() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // A callback below must not call the router through a weak pointer.
  weak_ptr_factory_.InvalidateWeakPtrs();
  // Give an error to each pending callback. A session thread that waits for
  // the router then returns immediately.
  const Status destroyed{kUnknownError, "BiDi router is destroyed"};
  std::map<std::string, SessionEntry> sessions = std::exchange(sessions_, {});
  for (auto& [session_id, session] : sessions) {
    FailPendingCallbacks(session, destroyed);
  }
}

base::WeakPtr<BidiRouter> BidiRouter::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void BidiRouter::SetSessionCommands(Command new_session_command,
                                    Command end_session_command) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  new_session_command_ = std::move(new_session_command);
  end_session_command_ = std::move(end_session_command);
}

void BidiRouter::OnWebSocketRequest(HttpServerInterface* http_server,
                                    int connection_id,
                                    const net::HttpServerRequestInfo& info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ConnectionKey key{http_server, connection_id};

  std::vector<std::string> path_parts = base::SplitString(
      info.path, "/", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);

  if (path_parts.size() == 1 && path_parts[0] == "session") {
    OnWebSocketUnboundConnectionRequest(key, info);
    return;
  }

  if (path_parts.size() == 2 && path_parts[0] == "session") {
    OnWebSocketAttachToSessionRequest(key, path_parts[1], info);
    return;
  }

  SendWebSocketRejectResponse(key, "bad request received path " + info.path);
}

void BidiRouter::OnWebSocketAttachToSessionRequest(
    const ConnectionKey& key,
    const std::string& session_id,
    const net::HttpServerRequestInfo& info) {
  auto it = sessions_.find(session_id);
  if (it == sessions_.end() || it->second.is_ending) {
    SendWebSocketRejectResponse(key,
                                "bad request invalid session id " + session_id);
    return;
  }
  if (channel_ids_.contains(key)) {
    // This should never happen. The block exists just for diagnostics purposes.
    SendWebSocketRejectResponse(key, "connection is already bound");
    return;
  }

  AddConnection(key, session_id);
  io_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&HttpServerInterface::AcceptWebSocket,
                                base::Unretained(key.http_server.get()),
                                key.connection_id, info));
}

void BidiRouter::OnWebSocketUnboundConnectionRequest(
    const ConnectionKey& key,
    const net::HttpServerRequestInfo& info) {
  if (channel_ids_.contains(key)) {
    // This should never happen. The block exists just for diagnostics purposes.
    SendWebSocketRejectResponse(key, "connection is already bound");
    return;
  }

  AddConnection(key, std::string());
  io_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&HttpServerInterface::AcceptWebSocket,
                                base::Unretained(key.http_server.get()),
                                key.connection_id, info));
}

int BidiRouter::AddConnection(const ConnectionKey& key,
                              const std::string& session_id) {
  int channel_id = next_channel_id_++;
  connections_.emplace(channel_id, Connection{key, session_id});
  channel_ids_.emplace(key, channel_id);
  if (!session_id.empty()) {
    sessions_[session_id].channel_ids.push_back(channel_id);
  }
  return channel_id;
}

void BidiRouter::OnWebSocketMessage(HttpServerInterface* http_server,
                                    int connection_id,
                                    const std::string& data) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ConnectionKey key{http_server, connection_id};

  base::DictValue parsed;
  Status status = internal::ParseBidiCommand(data, parsed);

  base::Value* maybe_id_as_value = parsed.Find("id");
  std::optional<base::Value> maybe_id =
      maybe_id_as_value ? std::make_optional(maybe_id_as_value->Clone())
                        : std::nullopt;

  auto channel_it = channel_ids_.find(key);
  if (channel_it == channel_ids_.end()) {
    // Session was terminated but the connection is not yet closed
    SendResponse(key, maybe_id, Status{kInvalidSessionId, "session not found"},
                 nullptr);
    return;
  }
  const int channel_id = channel_it->second;

  // Invalid session id must be handled first and it has been.
  // Now we can handle other errors.
  if (status.IsError()) {
    SendResponse(key, maybe_id, status, nullptr);
    return;
  }

  const std::string session_id = connections_.at(channel_id).session_id;
  // ParseBidiCommand() checked that "method" is a string.
  const std::string_view method = parsed.FindStr("method").value_or("");

  // Static commands are handled first.
  if (method == "session.status") {
    // This command needs no session state. Handle it on the BiDi thread.
    ExecuteBidiSessionStatus(
        parsed, session_id,
        base::BindRepeating(&BidiRouter::OnCommandResult,
                            weak_ptr_factory_.GetWeakPtr(), channel_id,
                            std::move(maybe_id)));
    return;
  }

  if (method == "session.new") {
    if (!new_session_command_) {
      SendResponse(key, maybe_id,
                   Status{kSessionNotCreated, "session creation is disabled"},
                   nullptr);
      return;
    }
    Connection& connection = connections_.at(channel_id);
    if (connection.is_creating_session) {
      // The connection has no session id until the first command returns its
      // result. A second command creates a second session, and the connection
      // can have one session only.
      SendResponse(key, maybe_id,
                   Status{kSessionNotCreated,
                          "a session.new command of this connection is in "
                          "progress"},
                   nullptr);
      return;
    }
    connection.is_creating_session = true;
    // The command thread creates the session. The result returns to the BiDi
    // thread.
    new_session_command_.Run(
        parsed, session_id,
        base::BindPostTask(
            base::SequencedTaskRunner::GetCurrentDefault(),
            base::BindRepeating(&BidiRouter::OnNewSessionResult,
                                weak_ptr_factory_.GetWeakPtr(), channel_id,
                                std::move(maybe_id))));
    return;
  }

  // The case #6 "Match parsed against the remote end definition" of
  // https://w3c.github.io/webdriver-bidi/#handle-an-incoming-message is
  // conducted in ChromeDriver only if there is no active session.
  // Otherwise it is delegated to BiDiMapper.
  if (session_id.empty()) {
    if (kKnownBidiSessionCommands.contains(method)) {
      SendResponse(key, maybe_id,
                   Status{kInvalidSessionId, "session not found"}, nullptr);
    } else {
      SendResponse(key, maybe_id, Status{kUnknownCommand, std::string(method)},
                   nullptr);
    }
    return;
  }

  auto session_it = sessions_.find(session_id);
  if (session_it == sessions_.end() || session_it->second.is_ending) {
    // The session teardown has started.
    SendResponse(key, maybe_id, Status{kInvalidSessionId, "session not found"},
                 nullptr);
    return;
  }
  SessionEntry& session = session_it->second;

  if (method == "session.end") {
    if (!end_session_command_) {
      SendResponse(key, maybe_id,
                   Status{kUnknownError, "session termination is disabled"},
                   nullptr);
      return;
    }
    // Do not forward new client commands to the session from now on. The
    // responses and the events of the BiDi Mapper still go to the clients
    // until UnregisterSession() runs.
    session.is_ending = true;
    session.pending_end_channel_id = channel_id;
    session.pending_end_command_id = Clone(maybe_id);
    // The command thread ends the session. The result returns to the BiDi
    // thread. UnregisterSession() arrives after the result and closes the
    // connections.
    end_session_command_.Run(
        parsed, session_id,
        base::BindPostTask(
            base::SequencedTaskRunner::GetCurrentDefault(),
            base::BindRepeating(&BidiRouter::OnEndSessionResult,
                                weak_ptr_factory_.GetWeakPtr(), session_id,
                                channel_id, std::move(maybe_id))));
    return;
  }

  // Session command handling is delegated to BiDiMapper.
  // The channel carries the channel id, so that the response and the events
  // return to the same connection.
  std::string channel = base::StrCat(
      {parsed.FindStr("goog:channel").value_or(""), "/",
       base::NumberToString(channel_id), ::Session::kChannelSuffix});
  parsed.Set("goog:channel", std::move(channel));

  PendingCdpCommand pending;
  pending.kind = PendingCdpCommand::Kind::kClientCommand;
  pending.channel_id = channel_id;
  pending.bidi_command_id = Clone(maybe_id);
  status = PostBidiCommandToMapper(session, parsed, std::move(pending));
  if (status.IsError()) {
    SendResponse(key, maybe_id, status, nullptr);
  }
}

void BidiRouter::OnClose(HttpServerInterface* http_server, int connection_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ConnectionKey key{http_server, connection_id};
  auto channel_it = channel_ids_.find(key);
  if (channel_it == channel_ids_.end()) {
    // Either the connection is not a WebSocket, or UnregisterSession() has
    // removed it.
    return;
  }
  const int channel_id = channel_it->second;
  channel_ids_.erase(channel_it);

  auto connection_it = connections_.find(channel_id);
  if (connection_it == connections_.end()) {
    return;
  }
  auto session_it = sessions_.find(connection_it->second.session_id);
  if (session_it != sessions_.end()) {
    std::erase(session_it->second.channel_ids, channel_id);
  }
  connections_.erase(connection_it);
}

void BidiRouter::RegisterSession(BidiSessionRegistration registration,
                                 StatusCallback done) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const std::string session_id = registration.session_id;
  // Remove the stale entry, if any. A callback of the stale entry can destroy
  // the router.
  base::WeakPtr<BidiRouter> weak_this = weak_ptr_factory_.GetWeakPtr();
  UnregisterSession(session_id);
  if (!weak_this) {
    std::move(done).Run(Status{kUnknownError, "BiDi router is destroyed"});
    return;
  }

  SessionEntry& session = sessions_[session_id];
  session.registration = std::move(registration);
  session.setup_done = std::move(done);

  // All commands of this CDP session go through the same writer thread in the
  // FIFO order. The browser handles the commands of one CDP session in the
  // order of arrival. Therefore the binding exists before the BiDi Mapper
  // handles the first BiDi command.
  PendingCdpCommand enable;
  enable.kind = PendingCdpCommand::Kind::kSetup;
  Status status = SendCdpCommand(session, "Runtime.enable", base::DictValue(),
                                 std::move(enable));
  if (status.IsOk()) {
    base::DictValue params;
    params.Set("name", kSendBidiResponseBinding);
    PendingCdpCommand add_binding;
    add_binding.kind = PendingCdpCommand::Kind::kLastSetup;
    status = SendCdpCommand(session, "Runtime.addBinding", std::move(params),
                            std::move(add_binding));
  }
  if (status.IsError()) {
    FailRegistration(session_id, status);
  }
}

void BidiRouter::FailRegistration(std::string session_id,
                                  const Status& status) {
  // Remove the entry. The session has no "sendBidiResponse" binding, so the
  // router cannot forward its BiDi messages and must not accept WebSocket
  // clients for it.
  std::optional<SessionEntry> session = RemoveSession(session_id);
  if (!session) {
    return;
  }
  // Run the callbacks last. A callback can call the router or destroy it.
  FailPendingCallbacks(*session, status);
}

// static
void BidiRouter::FailPendingCallbacks(SessionEntry& session,
                                      const Status& status) {
  if (session.setup_done) {
    std::move(session.setup_done).Run(status);
  }
  std::map<std::string, InternalWaiter> waiters =
      std::exchange(session.internal_waiters, {});
  for (auto& [channel, waiter] : waiters) {
    std::move(waiter.callback).Run(status, base::DictValue());
  }
}

void BidiRouter::UnregisterSession(const std::string& session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<SessionEntry> session = RemoveSession(session_id);
  if (!session) {
    return;
  }
  // Run the callbacks last. A callback can call the router or destroy it.
  FailPendingCallbacks(*session,
                       Status{kInvalidSessionId, "BiDi session is closed"});
}

std::optional<BidiRouter::SessionEntry> BidiRouter::RemoveSession(
    const std::string& session_id) {
  auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    return std::nullopt;
  }
  SessionEntry session = std::move(it->second);
  sessions_.erase(it);

  if (session.pending_end_channel_id != 0) {
    // The session ended before the "session.end" command returned its result.
    // This occurs if the teardown aborted a command or event-polling task:
    // that task deletes the session, and the Quit command finds no session.
    // Send the response now, before the connections are closed.
    auto connection_it = connections_.find(session.pending_end_channel_id);
    if (connection_it != connections_.end()) {
      SendResponse(connection_it->second.key, session.pending_end_command_id,
                   Status{kOk},
                   std::make_unique<base::Value>(base::DictValue()));
    }
  }

  for (int channel_id : session.channel_ids) {
    auto connection_it = connections_.find(channel_id);
    if (connection_it == connections_.end()) {
      continue;
    }
    const ConnectionKey key = connection_it->second.key;
    channel_ids_.erase(key);
    connections_.erase(connection_it);
    // If the connection is already closed, the HTTP server ignores the call.
    io_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&HttpServerInterface::Close,
                                  base::Unretained(key.http_server.get()),
                                  key.connection_id));
  }
  return session;
}

void BidiRouter::SendInternalCommand(const std::string& session_id,
                                     base::DictValue command,
                                     BidiResponseCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    std::move(callback).Run(
        Status{kInvalidSessionId, "BiDi session is not registered"},
        base::DictValue());
    return;
  }
  SessionEntry& session = it->second;

  // The BiDi "id" is a js-uint. The JSON parser gives an integer or a double,
  // so the router compares the ids as numbers.
  const std::optional<double> command_id = command.FindDouble("id");
  if (!command_id) {
    std::move(callback).Run(
        Status{kUnknownError, "BiDi command has no 'id' of type js-uint"},
        base::DictValue());
    return;
  }
  std::optional<std::string_view> maybe_channel =
      command.FindStr("goog:channel");
  if (!maybe_channel || !maybe_channel->starts_with("/") ||
      base::EndsWith(*maybe_channel, ::Session::kChannelSuffix)) {
    std::move(callback).Run(
        Status{kUnknownError,
               "BiDi command does not contain a valid internal 'goog:channel' "
               "with a leading '/'"},
        base::DictValue());
    return;
  }
  const std::string channel(*maybe_channel);

  PendingCdpCommand pending;
  pending.kind = PendingCdpCommand::Kind::kInternalCommand;
  pending.internal_channel = channel;
  pending.bidi_command_id = base::Value(*command_id);

  // A channel has one waiter. If a command still waits in this channel, its
  // caller stopped to wait or made an error. Do not drop its callback
  // silently.
  BidiResponseCallback replaced;
  auto old_waiter_it = session.internal_waiters.find(channel);
  if (old_waiter_it != session.internal_waiters.end()) {
    replaced = std::move(old_waiter_it->second.callback);
    session.internal_waiters.erase(old_waiter_it);
  }

  InternalWaiter waiter;
  waiter.command_id = *command_id;
  waiter.callback = std::move(callback);
  auto [waiter_it, inserted] =
      session.internal_waiters.insert_or_assign(channel, std::move(waiter));

  BidiResponseCallback failed;
  Status status = PostBidiCommandToMapper(session, command, std::move(pending));
  if (status.IsError()) {
    failed = std::move(waiter_it->second.callback);
    session.internal_waiters.erase(waiter_it);
  }

  // Run the callbacks last, after the last use of `session`. A callback can
  // remove the session or destroy the router.
  if (replaced) {
    std::move(replaced).Run(
        Status{kUnknownError,
               "a new internal BiDi command uses the same 'goog:channel'"},
        base::DictValue());
  }
  if (failed) {
    std::move(failed).Run(status, base::DictValue());
  }
}

void BidiRouter::OnCdpMessage(const std::string& session_id,
                              std::string message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    // The session is unregistered. The message is not needed.
    return;
  }
  SessionEntry& session = it->second;

  // We want to allow invalid characters in case they are valid ECMAScript
  // strings. For example, webplatform tests use this to check string handling
  std::optional<base::Value> message_value =
      base::JSONReader::Read(message, base::JSON_REPLACE_INVALID_CHARACTERS);
  base::DictValue* message_dict =
      message_value ? message_value->GetIfDict() : nullptr;
  if (!message_dict) {
    LOG(ERROR) << "Bad inspector message: " << message;
    return;
  }

  if (const base::Value* id = message_dict->Find("id")) {
    if (id->is_int()) {
      OnCdpResponse(session, id->GetInt(), *message_dict);
    }
    return;
  }

  std::optional<std::string_view> method = message_dict->FindStr("method");
  if (!method) {
    LOG(ERROR) << "Bad inspector message: " << message;
    return;
  }
  base::DictValue* params = message_dict->FindDict("params");
  std::optional<std::string_view> binding_name;
  if (*method == "Runtime.bindingCalled" && params) {
    binding_name = params->FindStr("name");
  }
  if (!binding_name || *binding_name != kSendBidiResponseBinding) {
    // The Runtime domain sends other events too. The router does not need
    // them.
    if (IsVLogOn(1)) {
      VLOG(1) << "DevTools WebSocket Event: " << *method
              << " (session_id=" << session.registration.cdp_session_id << ") "
              << session.registration.mapper_target_id << " "
              << (params ? FormatValueForDisplay(base::Value(params->Clone()))
                         : std::string("{}"));
    }
    return;
  }

  std::optional<std::string_view> payload = params->FindStr("payload");
  if (!payload) {
    LOG(WARNING) << "payload is missing in the Runtime.bindingCalled params";
    return;
  }
  std::optional<base::Value> payload_value =
      base::JSONReader::Read(*payload, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!payload_value || !payload_value->is_dict()) {
    LOG(WARNING) << "unable to deserialize the BiDi payload";
    return;
  }
  if (IsVLogOn(1)) {
    // Log the deserialized payload. A long payload string would be truncated
    // to its first characters.
    base::DictValue log_params;
    log_params.Set("name", *binding_name);
    log_params.Set("payload", payload_value->Clone());
    VLOG(1) << "DevTools WebSocket Event: " << *method
            << " (session_id=" << session.registration.cdp_session_id << ") "
            << session.registration.mapper_target_id << " "
            << FormatValueForDisplay(base::Value(std::move(log_params)));
  }
  OnBidiMessage(session, std::move(payload_value->GetDict()));
}

void BidiRouter::OnNewSessionResult(int channel_id,
                                    const std::optional<base::Value>& maybe_id,
                                    const Status& status,
                                    std::unique_ptr<base::Value> result,
                                    const std::string& session_id,
                                    bool w3c) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto connection_it = connections_.find(channel_id);
  if (connection_it == connections_.end()) {
    // The client closed the connection before the session was created.
    return;
  }
  Connection& connection = connection_it->second;
  connection.is_creating_session = false;
  if (status.IsOk() && !session_id.empty() && connection.session_id.empty()) {
    // The session thread registers the session before it reports the result.
    auto session_it = sessions_.find(session_id);
    if (session_it == sessions_.end() || session_it->second.is_ending) {
      // The session is not registered, or its teardown has started. The
      // router cannot forward the commands of this connection to it. Do not
      // report a success for a session that the client cannot use.
      VLOG(0) << "BiDi session is not registered, session_id=" << session_id;
      SendResponse(
          connection.key, maybe_id,
          Status{kSessionNotCreated, "the BiDi session is not available"},
          nullptr);
      return;
    }
    connection.session_id = session_id;
    session_it->second.channel_ids.push_back(channel_id);
  }
  SendResponse(connection.key, maybe_id, status, std::move(result));
}

void BidiRouter::OnCommandResult(int channel_id,
                                 const std::optional<base::Value>& maybe_id,
                                 const Status& status,
                                 std::unique_ptr<base::Value> result,
                                 const std::string& session_id,
                                 bool w3c) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto connection_it = connections_.find(channel_id);
  if (connection_it == connections_.end()) {
    // The connection is closed.
    return;
  }
  SendResponse(connection_it->second.key, maybe_id, status, std::move(result));
}

void BidiRouter::OnEndSessionResult(const std::string& ended_session_id,
                                    int channel_id,
                                    const std::optional<base::Value>& maybe_id,
                                    const Status& status,
                                    std::unique_ptr<base::Value> result,
                                    const std::string& session_id,
                                    bool w3c) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto session_it = sessions_.find(ended_session_id);
  if (session_it == sessions_.end() ||
      session_it->second.pending_end_channel_id != channel_id) {
    // UnregisterSession() has sent the response and closed the connections.
    return;
  }
  if (status.IsOk() && !result) {
    // The Quit command found no session. UnregisterSession() sends the
    // response when the command thread reports the end of the session.
    return;
  }
  session_it->second.pending_end_channel_id = 0;
  session_it->second.pending_end_command_id.reset();
  OnCommandResult(channel_id, maybe_id, status, std::move(result), session_id,
                  w3c);
}

Status BidiRouter::PostBidiCommandToMapper(SessionEntry& session,
                                           const base::DictValue& bidi_command,
                                           PendingCdpCommand pending) {
  std::string json;
  Status status = SerializeAsJson(bidi_command, &json);
  if (status.IsError()) {
    return status;
  }
  std::string arg;
  status = SerializeAsJson(json, &arg);
  if (status.IsError()) {
    return status;
  }
  base::DictValue params;
  params.Set("expression", "onBidiMessage(" + arg + ")");
  return SendCdpCommand(session, "Runtime.evaluate", std::move(params),
                        std::move(pending));
}

Status BidiRouter::SendCdpCommand(SessionEntry& session,
                                  const std::string& method,
                                  base::DictValue params,
                                  PendingCdpCommand pending) {
  if (!session.registration.post_message) {
    return Status{kDisconnected, "no transport for the BiDi session"};
  }
  const int command_id = session.next_cdp_command_id++;
  if (IsVLogOn(1)) {
    VLOG(1) << "DevTools WebSocket Command: " << method << " (id=" << command_id
            << ") (session_id=" << session.registration.cdp_session_id << ") "
            << session.registration.mapper_target_id << " "
            << FormatValueForDisplay(base::Value(params.Clone()));
  }

  base::DictValue command;
  command.Set("id", command_id);
  command.Set("method", method);
  command.Set("params", std::move(params));
  command.Set("sessionId", session.registration.cdp_session_id);
  std::string message;
  Status status = SerializeAsJson(command, &message);
  if (status.IsError()) {
    return status;
  }

  pending.method = method;
  session.pending_cdp_commands.insert_or_assign(command_id, std::move(pending));
  // The callback posts the write to the writer thread of the transport. It
  // does not wait, and it does nothing if the transport is gone.
  session.registration.post_message.Run(std::move(message));
  return Status{kOk};
}

void BidiRouter::OnCdpResponse(SessionEntry& session,
                               int id,
                               const base::DictValue& message) {
  auto pending_it = session.pending_cdp_commands.find(id);
  if (pending_it == session.pending_cdp_commands.end()) {
    LOG(WARNING) << "unexpected CDP response in the BiDi session, id=" << id;
    return;
  }
  PendingCdpCommand pending = std::move(pending_it->second);
  session.pending_cdp_commands.erase(pending_it);

  const base::DictValue* error = message.FindDict("error");
  const base::DictValue* result = message.FindDict("result");
  if (IsVLogOn(1)) {
    std::string details;
    if (result) {
      details = FormatValueForDisplay(base::Value(result->Clone()));
    } else if (error) {
      details = base::WriteJson(*error).value_or("");
    }
    VLOG(1) << "DevTools WebSocket Response: " << pending.method
            << " (id=" << id
            << ") (session_id=" << session.registration.cdp_session_id << ") "
            << session.registration.mapper_target_id << " " << details;
  }

  // A successful response has no data for the router. A failed command means
  // that the BiDi Mapper did not receive the BiDi command.
  Status status{kOk};
  if (error) {
    status = Status{
        kUnknownError,
        base::StrCat({pending.method, " failed in the BiDi Mapper session: ",
                      error->FindStr("message").value_or("unknown error")})};
  } else if (result && result->contains("exceptionDetails")) {
    std::string_view description = "unknown";
    if (std::optional<std::string_view> maybe_description =
            result->FindStrByDottedPath("result.description")) {
      description = *maybe_description;
    } else if (std::optional<std::string_view> maybe_text =
                   result->FindStrByDottedPath("exceptionDetails.text")) {
      description = *maybe_text;
    }
    status = Status{kUnknownError,
                    base::StrCat({"BiDi Mapper did not accept the message: ",
                                  description})};
  }

  switch (pending.kind) {
    case PendingCdpCommand::Kind::kSetup:
      if (status.IsError()) {
        // This call removes `session`.
        FailRegistration(session.registration.session_id, status);
        return;
      }
      break;
    case PendingCdpCommand::Kind::kLastSetup:
      if (status.IsError()) {
        // This call removes `session`.
        FailRegistration(session.registration.session_id, status);
        return;
      }
      if (session.setup_done) {
        std::move(session.setup_done).Run(status);
      }
      break;
    case PendingCdpCommand::Kind::kClientCommand: {
      if (status.IsOk()) {
        break;
      }
      LOG(WARNING) << status.message();
      auto connection_it = connections_.find(pending.channel_id);
      if (connection_it != connections_.end()) {
        SendResponse(connection_it->second.key, pending.bidi_command_id, status,
                     nullptr);
      }
      break;
    }
    case PendingCdpCommand::Kind::kInternalCommand: {
      if (status.IsOk()) {
        break;
      }
      LOG(WARNING) << status.message();
      auto waiter_it = session.internal_waiters.find(pending.internal_channel);
      // A later command can use the same channel. Fail the waiter only if it
      // waits for the command of this CDP response.
      if (waiter_it != session.internal_waiters.end() &&
          pending.bidi_command_id &&
          pending.bidi_command_id->GetIfDouble() ==
              waiter_it->second.command_id) {
        BidiResponseCallback callback = std::move(waiter_it->second.callback);
        session.internal_waiters.erase(waiter_it);
        std::move(callback).Run(status, base::DictValue());
      }
      break;
    }
  }
}

void BidiRouter::OnBidiMessage(SessionEntry& session, base::DictValue payload) {
  std::optional<std::string_view> maybe_channel =
      payload.FindStr("goog:channel");
  if (!maybe_channel || maybe_channel->empty()) {
    // The router sets a non-empty channel in each BiDi command.
    // Missing or empty channel in the response means that there is a bug.
    LOG(WARNING) << "goog:channel is missing in the BiDi payload";
    return;
  }
  std::string channel(*maybe_channel);

  // A response to a command that ChromeDriver itself issued.
  auto waiter_it = session.internal_waiters.find(channel);
  if (waiter_it != session.internal_waiters.end()) {
    const std::optional<double> response_id = payload.FindDouble("id");
    if (response_id && *response_id == waiter_it->second.command_id) {
      BidiResponseCallback callback = std::move(waiter_it->second.callback);
      session.internal_waiters.erase(waiter_it);
      std::move(callback).Run(Status{kOk}, std::move(payload));
    }
    return;
  }

  if (!base::EndsWith(channel, ::Session::kChannelSuffix)) {
    // The waiter of an internal command stopped to wait, or the message is
    // not for the clients.
    VLOG(1) << "Skipping the BiDiMapper message in channel " << channel;
    return;
  }

  // Extract the channel id and remove the internal suffixes.
  int channel_id = -1;
  std::string suffix;
  Status status = internal::SplitChannel(&channel, &channel_id, &suffix);
  if (status.IsError()) {
    LOG(WARNING) << status.message();
    return;
  }
  // `channel` is the channel of the client now.
  if (channel.empty()) {
    payload.Remove("goog:channel");
  } else {
    payload.Set("goog:channel", std::move(channel));
  }

  std::string message;
  // `OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION` is needed to keep the BiDi format.
  // crbug.com/chromedriver/4297.
  if (!base::JSONWriter::WriteWithOptions(
          payload, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION,
          &message)) {
    LOG(WARNING) << "unable to serialize a BiDi response";
    return;
  }

  auto connection_it = connections_.find(channel_id);
  if (connection_it == connections_.end() ||
      connection_it->second.session_id != session.registration.session_id) {
    // It can happen that we receive a message from the mapper designated to the
    // channel that has recently been closed.
    LOG(INFO) << "BiDi connection is closed. Skipping the BiDiMapper message: "
              << message;
    return;
  }
  SendOverWebSocket(connection_it->second.key, std::move(message));
}

void BidiRouter::SendResponse(const ConnectionKey& key,
                              const std::optional<base::Value>& maybe_id,
                              const Status& status,
                              std::unique_ptr<base::Value> result) {
  base::DictValue response;
  if (status.IsOk()) {
    if (!result) {
      return;
    }
    response.Set("type", "success");
    if (maybe_id.has_value()) {
      response.Set("id", maybe_id->Clone());
    }
    response.Set("result", std::move(*result));
  } else {
    response = internal::CreateBidiErrorResponse(status, Clone(maybe_id));
  }
  std::string message;
  // `OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION` keeps the BiDi format of a large
  // "id". The JSON parser reads an integer above INT32_MAX as a double, and
  // the default writer adds ".0" to such a value.
  if (base::JSONWriter::WriteWithOptions(
          response, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION,
          &message)) {
    SendOverWebSocket(key, std::move(message));
  } else {
    LOG(WARNING) << "unable to serialize BiDi response";
  }
}

void BidiRouter::SendOverWebSocket(const ConnectionKey& key,
                                   std::string message) {
  io_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&HttpServerInterface::SendOverWebSocket,
                                base::Unretained(key.http_server.get()),
                                key.connection_id, std::move(message)));
}

void BidiRouter::SendWebSocketRejectResponse(const ConnectionKey& key,
                                             const std::string& message) {
  VLOG(0) << "BidiRouter WebSocketRequest error " << message;
  net::HttpServerResponseInfo response(net::HTTP_BAD_REQUEST);
  response.AddHeader("X-WebSocket-Reject-Reason", message);
  io_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&HttpServerInterface::SendResponse,
                     base::Unretained(key.http_server.get()), key.connection_id,
                     std::move(response), TRAFFIC_ANNOTATION_FOR_TESTS));
}

BidiRouterHandle::BidiRouterHandle() = default;

BidiRouterHandle::BidiRouterHandle(
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    base::WeakPtr<BidiRouter> router)
    : task_runner_(std::move(task_runner)), router_(std::move(router)) {}

BidiRouterHandle::BidiRouterHandle(const BidiRouterHandle& other) = default;

BidiRouterHandle& BidiRouterHandle::operator=(const BidiRouterHandle& other) =
    default;

BidiRouterHandle::~BidiRouterHandle() = default;

bool BidiRouterHandle::IsValid() const {
  return task_runner_ != nullptr;
}

void BidiRouterHandle::SetSessionCommands(Command new_session_command,
                                          Command end_session_command) const {
  if (!IsValid()) {
    return;
  }
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&BidiRouter::SetSessionCommands, router_,
                                std::move(new_session_command),
                                std::move(end_session_command)));
}

void BidiRouterHandle::OnWebSocketRequest(
    HttpServerInterface* http_server,
    int connection_id,
    const net::HttpServerRequestInfo& info) const {
  if (!IsValid()) {
    return;
  }
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&BidiRouter::OnWebSocketRequest, router_,
                     base::Unretained(http_server), connection_id, info));
}

void BidiRouterHandle::OnWebSocketMessage(HttpServerInterface* http_server,
                                          int connection_id,
                                          std::string data) const {
  if (!IsValid()) {
    return;
  }
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&BidiRouter::OnWebSocketMessage, router_,
                                base::Unretained(http_server), connection_id,
                                std::move(data)));
}

void BidiRouterHandle::OnClose(HttpServerInterface* http_server,
                               int connection_id) const {
  if (!IsValid()) {
    return;
  }
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&BidiRouter::OnClose, router_,
                                base::Unretained(http_server), connection_id));
}

void BidiRouterHandle::UnregisterSession(const std::string& session_id) const {
  if (!IsValid()) {
    return;
  }
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&BidiRouter::UnregisterSession, router_, session_id));
}

SyncWebSocket::MessageCallback BidiRouterHandle::CreateCdpMessageCallback(
    const std::string& session_id) const {
  if (!IsValid()) {
    return base::DoNothing();
  }
  return base::BindPostTask(
      task_runner_,
      base::BindRepeating(&BidiRouter::OnCdpMessage, router_, session_id));
}

Status BidiRouterHandle::RegisterSession(
    BidiSessionRegistration registration,
    const Timeout& timeout,
    const IsConnectedCallback& is_connected) const {
  if (!IsValid()) {
    return Status{kUnknownError, "BiDi router is not available"};
  }
  // This method waits for the BiDi thread. On the BiDi thread it waits until
  // the timeout, because the posted task cannot run.
  DCHECK(!task_runner_->RunsTasksInCurrentSequence());
  scoped_refptr<BlockingWaiter> waiter = base::MakeRefCounted<BlockingWaiter>();
  const std::string session_id = registration.session_id;
  // If the BiDi thread or the router drops the task, the callback is
  // destroyed and the waiter receives an error.
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&BidiRouter::RegisterSession, router_,
                     std::move(registration), waiter->CreateStatusCallback()));
  Status status{kOk};
  switch (waiter->Wait(timeout, is_connected, &status, nullptr)) {
    case BlockingWaiter::WaitResult::kDone:
      return status;
    case BlockingWaiter::WaitResult::kTimeout:
      // Remove the entry of the incomplete registration from the router.
      UnregisterSession(session_id);
      return Status{kTimeout, "timed out while registering the BiDi session"};
    case BlockingWaiter::WaitResult::kDisconnected:
      UnregisterSession(session_id);
      return Status{kDisconnected,
                    "not connected to DevTools while registering the BiDi "
                    "session"};
  }
  NOTREACHED();
}

Status BidiRouterHandle::SendInternalCommand(
    const std::string& session_id,
    base::DictValue command,
    const Timeout& timeout,
    const IsConnectedCallback& is_connected,
    base::DictValue* response) const {
  if (!IsValid()) {
    return Status{kUnknownError, "BiDi router is not available"};
  }
  // This method waits for the BiDi thread. On the BiDi thread it waits until
  // the timeout, because the posted task cannot run.
  DCHECK(!task_runner_->RunsTasksInCurrentSequence());
  scoped_refptr<BlockingWaiter> waiter = base::MakeRefCounted<BlockingWaiter>();
  // If the BiDi thread or the router drops the task, the callback is
  // destroyed and the waiter receives an error.
  task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&BidiRouter::SendInternalCommand, router_, session_id,
                     std::move(command), waiter->CreateResponseCallback()));
  Status status{kOk};
  switch (waiter->Wait(timeout, is_connected, &status, response)) {
    case BlockingWaiter::WaitResult::kDone:
      return status;
    case BlockingWaiter::WaitResult::kTimeout:
      return Status{kTimeout, "timed out while waiting for the BiDi response"};
    case BlockingWaiter::WaitResult::kDisconnected:
      return Status{kDisconnected,
                    "not connected to DevTools while waiting for the BiDi "
                    "response"};
  }
  NOTREACHED();
}
