// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_TEST_SUPPORT_FAKE_DMSERVER_H_
#define COMPONENTS_POLICY_TEST_SUPPORT_FAKE_DMSERVER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/policy/test_support/client_storage.h"
#include "components/policy/test_support/embedded_policy_test_server.h"
#include "components/policy/test_support/policy_invalidator.h"
#include "components/policy/test_support/remote_commands_grpc_server.h"
#include "components/policy/test_support/request_handler_for_admin.h"
#include "net/test/embedded_test_server/http_request.h"

/*
A bare-bones test server for testing cloud policy support.

This implements a simple cloud policy test server that can be used to test
Chrome's device management service client. The policy information is read from
the file named policy.json in the server's data directory. It contains
policies for the device and user scope, and a list of managed users. The format
of the file is JSON.
The root dictionary contains a list under the key
"managed_users". It contains auth tokens for which the server will claim that
the user is managed. The token string "*" indicates that all users are claimed
to be managed.
The root dictionary also contains a list under the key "policies". It contains
all the policies to be set, each policy has 3 fields, "policy_type" is the type
or scope of the policy (user, device or publicaccount), "entity_id" is the
account id used for public account policies, "value" is the seralized proto
message of the policies value encoded in base64.
The root dictionary also contains a "policy_user" key which indicates the
current user.
All the fields are described in the device_management_backend.proto
(https://source.chromium.org/chromium/chromium/src/+/main:components/policy/proto/device_management_backend.proto;l=516?q=PolicyData)

Example:
{
  "policies" : [
    {
      "policy_type" : "google/chromeos/user",
      "value" : "base64 encoded proto message",
    },
    {
      "policy_type" : "google/chromeos/device",
      "value" : "base64 encoded proto message",
    },
    {
      "policy_type" : "google/chromeos/publicaccount",
      "entity_id" : "accountid@managedchrome.com",
      "value" : "base64 encoded proto message",
    }
  ],
  "external_policies" : [
    {
      "policy_type" : "google/chrome/extension",
      "entity_id" : "extension_id",
      "value" : "base64 encoded raw json value",
    }
  ],
  "managed_users" : [
    "secret123456"
  ],
  "policy_user" : "tast-user@managedchrome.com",
  "current_key_index": 0,
  "robot_api_auth_code": "code",
  "directory_api_id": "id",
  "request_errors": {
    "register": 500,
  }
  "device_affiliation_ids" : [
    "device_id"
  ],
  "user_affiliation_ids" : [
    "user_id"
  ],
  "allow_set_device_attributes" : false,
  "initial_enrollment_state": {
    "TEST_serial": {
      "initial_enrollment_mode": 2,
      "management_domain": "test-domain.com"
    }
  }
}
*/

namespace fakedms {

enum class ParseFlagsResult {
  kSuccess,
  kHelp,
  kError,
};

void InitLogging(const std::optional<base::FilePath>& log_path,
                 bool log_to_console,
                 int min_log_level);
void PrintHelp();

struct FakeServerConfig {
  base::FilePath policy_blob_path;
  base::FilePath client_state_path;
  std::string grpc_unix_socket_uri;
  std::optional<base::FilePath> log_path;
  base::File startup_pipe;
  bool log_to_console = false;
  int min_log_level = 0;
  int port = 0;
  // std::nullopt disables the fake FCM/GCM server.
  std::optional<int> fcm_port;
};

ParseFlagsResult ParseFlags(const base::CommandLine& command_line,
                            FakeServerConfig& config);

// Cloud policy test server for device management, FCM push invalidations, and
// gRPC remote commands.
//
// Threading model:
// - The main sequence owns server lifecycle, request handling, gRPC requests,
//   gcm::FakeGCMServer, and PolicyInvalidator. Destruction stops the HTTP
//   server first so no HTTP tasks can be posted during teardown.
// - EmbeddedTestServer invokes HandleRequest() on its internal IO thread, which
//   returns an async HttpResponse wrapper that hops to `main_task_runner_` and
//   replies back on the IO thread.
// - `RemoteCommandsState` still uses its own lock because it is shared with
//   EmbeddedPolicyTestServer browser tests.
class FakeDMServer : public policy::EmbeddedPolicyTestServer,
                     public policy::RequestHandlerForAdmin::Delegate {
 public:
  FakeDMServer(const base::FilePath& policy_blob_path,
               const base::FilePath& client_state_path,
               const std::string& grpc_unix_socket_path,
               scoped_refptr<base::SequencedTaskRunner> debounce_task_runner,
               base::OnceClosure shutdown_cb = base::DoNothing());
  ~FakeDMServer() override;

  // Starts the EmbeddedPolicyTestServer on a different thread other than the
  // fake_dmserver_main thread, note that the EmbeddedPolicyTestServer will
  // shut down on its own when the destructor is called.
  // On ChromeOS, starts the gRPC server on the same thread as the
  // fake_dmserver_main thread.
  // Starts `gcm::FakeGCMServer`; an FCM port conflict logs a warning and
  // starts without FCM. Creates the directories of the policy blob file and of
  // the client state file, and writes a policy blob file with no policies if
  // there is none. Returns true if the files are ready and the HTTP server
  // starts, and false otherwise. If `port` or `fcm_port` is 0, the server
  // listens on a random port. If `fcm_port` is `std::nullopt`,
  // `gcm::FakeGCMServer` does not start.
  bool StartFakeServer(int port = 0, std::optional<int> fcm_port = 0);

  // Returns the listening FCM/MCS port, or 0 if FCM is disabled or failed to
  // start.
  int GetFcmPort() const { return policy_invalidator_.GetFcmPort(); }

  // Writes server connection info as JSON to `startup_pipe` (see
  // WriteURLsToPipe() for fields). Returns true on success.
  bool WriteURLsToPipe(base::File startup_pipe);

  // Overrides the EmbeddedPolicyTestServer request handler.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override;

 private:
  class DeferredHttpResponse;

  struct MainThreadResponse {
    MainThreadResponse();
    MainThreadResponse(MainThreadResponse&&);
    MainThreadResponse& operator=(MainThreadResponse&&);
    ~MainThreadResponse();

    std::unique_ptr<net::test_server::HttpResponse> response;
    base::OnceClosure after_send;
  };

  static MainThreadResponse RunRequestOnMainThread(
      base::WeakPtr<FakeDMServer> server,
      net::test_server::HttpRequest request);

  // policy::RequestHandlerForAdmin::Delegate:
  base::FilePath GetPoliciesFilePath() const override;
  std::optional<bool> TriggerPolicyInvalidation() override;
  std::string GetPoliciesJson() const override;
  bool UpdatePoliciesJson(const std::string& json_content) override;

  // Handles `request` on the main sequence. `after_send` is optionally set to
  // a main-sequence closure that runs after the HTTP response is sent.
  std::unique_ptr<net::test_server::HttpResponse> HandleRequestOnMainThread(
      const net::test_server::HttpRequest& request,
      base::OnceClosure& after_send);

  // Resets the server state and reloads policies from `policy_blob_path_`.
  bool ReloadPoliciesFromFile();

  // Loads previously persisted binary reports from the data directory.
  void LoadPersistedReports(const base::FilePath& data_dir);

  // Loads previously persisted real-time reports from the reports directory.
  void LoadPersistedRealtimeReports(const base::FilePath& reports_dir);

  // Sets the policy payload in the policy storage, it will return true if it's
  // able to set the policy and false otherwise.
  bool SetPolicyPayload(const std::string* policy_type,
                        const std::string* entity_id,
                        const std::string* serialized_proto);
  // Sets the external policy payload in the policy storage, it will return true
  // if it's able to set the policy and false otherwise.
  bool SetExternalPolicyPayload(const std::string* policy_type,
                                const std::string* entity_id,
                                const std::string* serialized_raw_policy);

  // Parses regular and external policies from the JSON dict. Policies in this
  // dict should be defined as plain JSON values, for example:
  //   {"user": {"AllowDinosaurEasterEgg": true}}
  bool ParsePoliciesJson(const base::DictValue* dict);

  // Parses regular and external policy from the JSON dict. Policies in this
  // dict should be defined as baked-in blobs generated by blob_generator.py,
  // for example:
  //   {"policies": [{"policy_type": "google/chrome/user",
  //                  "value": "<base64-encoded policy proto>"}]}
  bool ParsePolicyBlobs(const base::DictValue* dict);

  // Reads and sets the values in the policy blob file, it will return true if
  // all the values are read correctly, and false otherwise. A file that does
  // not exist is the same as an empty dict.
  bool ReadPolicyBlobFile();

  // Sets the values of the policy `blob` in the server state. Returns false if
  // a value is invalid.
  bool ParsePolicyBlob(const base::DictValue& blob);

  // Writes all the clients to the client state file, it will return true if
  // it's able to write the client storage to the state file, and false
  // otherwise.
  bool WriteClientStateFile();
  // Reads the client state file and registers the clients, it will return true
  // if the state file doesn't exist yet or all the values are read
  // correctly, and false otherwise.
  bool ReadClientStateFile();

  // Returns true if the key of the specific type is in the dictionary.
  static bool FindKey(const base::DictValue& dict,
                      const std::string& key,
                      base::Value::Type type);

  // Converts the client to Dictionary.
  static base::DictValue GetValueFromClient(
      const policy::ClientStorage::ClientInfo& c);
  // Converts the value to Client.
  static std::optional<policy::ClientStorage::ClientInfo> GetClientFromValue(
      const base::Value& v);

  // Resolves `path` to an absolute path if non-empty, returning `path`
  // unchanged on failure.
  static base::FilePath ResolveAbsolutePath(const base::FilePath& path);

  // Resets the gRPC server and shuts down the fake_dmserver_main.
  void OnShutdownGrpcServerDone(base::OnceClosure);

  // Triggers shutting down the fake_dmserver_main. On ChromeOS, this stops the
  // gRPC server first.
  void TriggerShutdown();

  const base::FilePath policy_blob_path_;
  const base::FilePath client_state_path_;
  std::string grpc_unix_socket_uri_;

  const scoped_refptr<base::SequencedTaskRunner> main_task_runner_;

  // Sequence checker for fake_dmserver main IO thread.
  SEQUENCE_CHECKER(fake_dmserver_main_sequence_checker_);

  std::unique_ptr<RemoteCommandsGrpcServer> grpc_server_;
  // Callback to reset the grpc server then shut down the fake_dmserver main.
  base::OnceClosure shut_down_server_;

  PolicyInvalidator policy_invalidator_;

  base::WeakPtr<FakeDMServer> main_weak_ptr_;
  base::WeakPtrFactory<FakeDMServer> weak_ptr_factory_{this};
};

namespace internal {

// Platform-specific filename of the `protoc` binary.
extern const base::FilePath::CharType kProtocBinaryName[];

// Launches `cmd` with `input` piped to stdin and stdout redirected to
// `output_path`. Returns true if the process exits with code 0.
bool RunCommandWithInputToFile(const base::CommandLine& cmd,
                               std::string_view input,
                               const base::FilePath& output_path);

#if BUILDFLAG(IS_POSIX)
inline constexpr char kStartupPipeSwitch[] = "startup-pipe";

// Parses the file descriptor number from `--startup-pipe` in `command_line` and
// returns the corresponding `base::File`.
base::File ParseStartupPipe(const base::CommandLine& command_line);
#endif

}  // namespace internal

}  // namespace fakedms

#endif  // COMPONENTS_POLICY_TEST_SUPPORT_FAKE_DMSERVER_H_
