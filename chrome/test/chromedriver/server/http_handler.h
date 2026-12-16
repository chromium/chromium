// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_CHROMEDRIVER_SERVER_HTTP_HANDLER_H_
#define CHROME_TEST_CHROMEDRIVER_SERVER_HTTP_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/threading/thread_checker.h"
#include "chrome/test/chromedriver/command.h"
#include "chrome/test/chromedriver/commands.h"
#include "chrome/test/chromedriver/connection_session_map.h"
#include "chrome/test/chromedriver/element_commands.h"
#include "chrome/test/chromedriver/net/sync_websocket_factory.h"
#include "chrome/test/chromedriver/server/bidi_router.h"
#include "chrome/test/chromedriver/session_commands.h"
#include "chrome/test/chromedriver/session_connection_map.h"
#include "chrome/test/chromedriver/session_thread_map.h"
#include "chrome/test/chromedriver/window_commands.h"
#include "net/http/http_status_code.h"

namespace base {
class SingleThreadTaskRunner;
}

namespace net {
class HttpServerRequestInfo;
class HttpServerResponseInfo;
}

namespace network {
class TransitionalURLLoaderFactoryOwner;
}

class Adb;
class DeviceManager;
class URLRequestContextGetter;
class WrapperURLLoaderFactory;

class HttpServer;
class HttpServerInterface;

enum HttpMethod {
  kGet,
  kPost,
  kDelete,
};

struct CommandMapping {
  CommandMapping(HttpMethod method,
                 const std::string& path_pattern,
                 const Command& command);
  CommandMapping(const CommandMapping& other);
  ~CommandMapping();

  HttpMethod method;
  std::string path_pattern;
  Command command;
};

extern const char kCreateWebSocketPath[];
extern const char kSendCommandFromWebSocket[];

typedef base::RepeatingCallback<void(
    std::unique_ptr<net::HttpServerResponseInfo>)>
    HttpResponseSenderFunc;

class HttpHandler {
 public:
  explicit HttpHandler(const std::string& url_base);
  HttpHandler(const base::RepeatingClosure& quit_func,
              const scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
              const scoped_refptr<base::SingleThreadTaskRunner> cmd_task_runner,
              const std::string& url_base,
              int adb_port,
              BidiRouterHandle bidi_router = BidiRouterHandle());

  HttpHandler(const HttpHandler&) = delete;
  HttpHandler& operator=(const HttpHandler&) = delete;

  ~HttpHandler();

  void Handle(const net::HttpServerRequestInfo& request,
              const HttpResponseSenderFunc& send_response_func);

  // Creates a WebDriver session for the BiDi command "session.new".
  // `bidi_command` is the complete BiDi command. Call this method on the
  // command thread.
  void HandleBidiSessionNew(const base::DictValue& bidi_command,
                            const std::string& session_id,
                            const CommandCallback& callback);

  // Ends the WebDriver session `session_id` for the BiDi command
  // "session.end". Call this method on the command thread.
  void HandleBidiSessionEnd(const base::DictValue& bidi_command,
                            const std::string& session_id,
                            const CommandCallback& callback);

  // Return thread-safe commands for the BidiRouter. Each command posts the
  // call of the method above to the command thread. The callback of the
  // command runs on the command thread.
  Command CreateBidiSessionNewCommand();
  Command CreateBidiSessionEndCommand();

  void OnWebSocketMessage(HttpServerInterface* http_server,
                          int connection_id,
                          const std::string& data);

  void OnWebSocketRequest(HttpServerInterface* http_server,
                          int connection_id,
                          const net::HttpServerRequestInfo& info);

  base::WeakPtr<HttpHandler> WeakPtr();

 private:
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, HandleUnknownCommand);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, HandleNewSession);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, HandleInvalidPost);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, HandleUnimplementedCommand);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, HandleCommand);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest, StandardResponse_ErrorNoMessage);
  FRIEND_TEST_ALL_PREFIXES(HttpHandlerTest,
                           OnSessionTerminatedForUnknownSession);
  typedef std::vector<CommandMapping> CommandMap;

  friend class HttpServer;
  friend class WebSocketMessageTest;
  friend class WebSocketRequestTest;

  Command WrapToCommand(const char* name,
                        const SessionCommand& session_command,
                        bool w3c_standard_command = true);
  Command WrapToCommand(const char* name,
                        const WindowCommand& window_command,
                        bool w3c_standard_command = true);
  Command WrapToCommand(const char* name,
                        const ElementCommand& element_command,
                        bool w3c_standard_command = true);
  void HandleCommand(const net::HttpServerRequestInfo& request,
                     const std::string& trimmed_path,
                     const HttpResponseSenderFunc& send_response_func);
  void PrepareResponse(const std::string& trimmed_path,
                       const HttpResponseSenderFunc& send_response_func,
                       const Status& status,
                       std::unique_ptr<base::Value> value,
                       const std::string& session_id,
                       bool w3c_compliant);
  std::unique_ptr<net::HttpServerResponseInfo> PrepareLegacyResponse(
      const std::string& trimmed_path,
      const Status& status,
      std::unique_ptr<base::Value> value,
      const std::string& session_id);

  std::unique_ptr<net::HttpServerResponseInfo> PrepareStandardResponse(
      const std::string& trimmed_path,
      const Status& status,
      std::unique_ptr<base::Value> value,
      const std::string& session_id);

  void OnWebSocketAttachToSessionRequest(
      HttpServerInterface* http_server,
      int connection_id,
      const std::string& session_id,
      const net::HttpServerRequestInfo& info);

  void OnWebSocketUnboundConnectionRequest(
      HttpServerInterface* http_server,
      int connection_id,
      const net::HttpServerRequestInfo& info);

  void SendResponseOverWebSocket(HttpServerInterface* http_server,
                                 int connection_id,
                                 const std::optional<base::Value>& maybe_id,
                                 const Status& status,
                                 std::unique_ptr<base::Value> result,
                                 const std::string& session_id,
                                 bool w3c);

  void CloseConnectionOnCommandThread(HttpServerInterface* http_server,
                                      int connection_id);

  void SendForwardedResponseOnCommandThread(HttpServerInterface* http_server,
                                            int connection_id,
                                            std::string message);

  void OnWebSocketResponseOnCmdThread(HttpServerInterface* http_server,
                                      int connection_id,
                                      const std::string& data);

  void OnWebSocketResponseOnSessionThread(HttpServerInterface* http_server,
                                          int connection_id,
                                          const std::string& data);
  Command WrapCreateNewSessionCommand(Command command);
  void OnNewSessionCreated(const CommandCallback& next_callback,
                           const Status& status,
                           std::unique_ptr<base::Value> result,
                           const std::string& session_id,
                           bool w3c);
  // Handles DELETE /session/{id}.
  void ExecuteQuitSession(const base::DictValue& params,
                          const std::string& session_id,
                          const CommandCallback& callback);
  // Wakes the command that blocks the thread of the session `session_id`, if
  // any, so that the session thread can run the Quit command.
  void AbortRunningCommand(const std::string& session_id);
  void OnSessionTerminated(std::string session_id);
  void OnNewBidiSessionOnCmdThread(HttpServerInterface* http_server,
                                   int connection_id,
                                   const std::optional<base::Value>& maybe_id,
                                   const Status& status,
                                   std::unique_ptr<base::Value> result,
                                   const std::string& session_id,
                                   bool w3c);

  void OnClose(HttpServerInterface* http_server, int connection_id);

  void SendWebSocketRejectResponse(
      base::RepeatingCallback<void(int,
                                   const net::HttpServerResponseInfo&,
                                   const net::NetworkTrafficAnnotationTag&)>
          send_http_response,
      int connection_id,
      net::HttpStatusCode code,
      const std::string& msg);

  base::ThreadChecker thread_checker_;
  base::RepeatingClosure quit_func_;
  scoped_refptr<base::SingleThreadTaskRunner> io_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> cmd_task_runner_;
  std::string url_base_;
  bool received_shutdown_;
  scoped_refptr<URLRequestContextGetter> context_getter_;
  std::unique_ptr<network::TransitionalURLLoaderFactoryOwner>
      url_loader_factory_owner_;
  std::unique_ptr<WrapperURLLoaderFactory> wrapper_url_loader_factory_;
  SyncWebSocketFactory socket_factory_;
  SessionThreadMap session_thread_map_;
  SessionConnectionMap session_connection_map_;
  ConnectionSessionMap connection_session_map_;
  std::unique_ptr<CommandMap> command_map_;
  std::unique_ptr<Adb> adb_;
  std::unique_ptr<DeviceManager> device_manager_;
  // The router owns the client WebSocket connections and the BiDi traffic.
  BidiRouterHandle bidi_router_;
  Command quit_session_command_;
  Command bidi_session_new_command_;
  Command bidi_session_end_command_;
  std::map<std::string, Command> static_bidi_command_map_;
  std::map<std::string, Command> session_bidi_command_map_;
  Command forward_session_command_;

  base::WeakPtrFactory<HttpHandler> weak_ptr_factory_{this};
};

namespace internal {

extern const char kNewSessionPathPattern[];

bool MatchesCommand(const std::string& method,
                    const std::string& path,
                    const CommandMapping& command,
                    std::string* session_id,
                    base::DictValue* out_params);

bool IsNewSession(const CommandMapping& command);

Status ParseBidiCommand(const std::string& data, base::DictValue& parsed);

base::DictValue CreateBidiErrorResponse(
    Status status,
    std::optional<base::Value> maybe_id = std::nullopt);

}  // namespace internal

#endif  // CHROME_TEST_CHROMEDRIVER_SERVER_HTTP_HANDLER_H_
