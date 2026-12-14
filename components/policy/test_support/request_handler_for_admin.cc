// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/test_support/request_handler_for_admin.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "components/enterprise/connectors/core/reporting_event_mappings.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/test_support/client_storage.h"
#include "components/policy/test_support/embedded_policy_test_server.h"
#include "components/policy/test_support/remote_commands_state.h"
#include "components/policy/test_support/report_storage.h"
#include "components/policy/test_support/test_server_helpers.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "url/gurl.h"

namespace policy {

namespace em = enterprise_management;

namespace {

using net::test_server::HttpResponse;

// The dashboard is listed in `data` of the BUILD.gn target, which keeps its
// path relative to the source root.
std::unique_ptr<HttpResponse> CreateDashboardResponse() {
  base::FilePath root_dir;
  std::string html;
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &root_dir) ||
      !base::ReadFileToString(
          root_dir.AppendASCII(
              "components/policy/test_support/admin_dashboard.html"),
          &html)) {
    return CreateHttpResponse(net::HTTP_NOT_FOUND, "Dashboard not found.");
  }
  return CreateHttpResponse(net::HTTP_OK, html, "text/html; charset=utf-8");
}

std::string_view RemoteCommandTypeToString(em::RemoteCommand::Type type) {
  switch (type) {
    case em::RemoteCommand::COMMAND_ECHO_TEST:
      return "COMMAND_ECHO_TEST";
    case em::RemoteCommand::DEVICE_REBOOT:
      return "DEVICE_REBOOT";
    case em::RemoteCommand::DEVICE_SCREENSHOT:
      return "DEVICE_SCREENSHOT";
    case em::RemoteCommand::DEVICE_SET_VOLUME:
      return "DEVICE_SET_VOLUME";
    case em::RemoteCommand::DEVICE_FETCH_STATUS:
      return "DEVICE_FETCH_STATUS";
    case em::RemoteCommand::USER_ARC_COMMAND:
      return "USER_ARC_COMMAND";
    case em::RemoteCommand::DEVICE_WIPE_USERS:
      return "DEVICE_WIPE_USERS";
    case em::RemoteCommand::DEVICE_START_CRD_SESSION:
      return "DEVICE_START_CRD_SESSION";
    case em::RemoteCommand::DEVICE_REMOTE_POWERWASH:
      return "DEVICE_REMOTE_POWERWASH";
    case em::RemoteCommand::DEVICE_REFRESH_ENTERPRISE_MACHINE_CERTIFICATE:
      return "DEVICE_REFRESH_ENTERPRISE_MACHINE_CERTIFICATE";
    case em::RemoteCommand::DEVICE_GET_AVAILABLE_DIAGNOSTIC_ROUTINES:
      return "DEVICE_GET_AVAILABLE_DIAGNOSTIC_ROUTINES";
    case em::RemoteCommand::DEVICE_RUN_DIAGNOSTIC_ROUTINE:
      return "DEVICE_RUN_DIAGNOSTIC_ROUTINE";
    case em::RemoteCommand::DEVICE_GET_DIAGNOSTIC_ROUTINE_UPDATE:
      return "DEVICE_GET_DIAGNOSTIC_ROUTINE_UPDATE";
    case em::RemoteCommand::BROWSER_CLEAR_BROWSING_DATA:
      return "BROWSER_CLEAR_BROWSING_DATA";
    case em::RemoteCommand::DEVICE_RESET_EUICC:
      return "DEVICE_RESET_EUICC";
    case em::RemoteCommand::BROWSER_ROTATE_ATTESTATION_CREDENTIAL:
      return "BROWSER_ROTATE_ATTESTATION_CREDENTIAL";
    case em::RemoteCommand::FETCH_CRD_AVAILABILITY_INFO:
      return "FETCH_CRD_AVAILABILITY_INFO";
    case em::RemoteCommand::FETCH_SUPPORT_PACKET:
      return "FETCH_SUPPORT_PACKET";
    case em::RemoteCommand::QUERY_GEOLOCATION:
      return "QUERY_GEOLOCATION";
    case em::RemoteCommand::BROWSER_EXTENSION_UPDATE_CHECK:
      return "BROWSER_EXTENSION_UPDATE_CHECK";
  }
  return "UNKNOWN";
}

std::string_view RemoteCommandResultTypeToString(
    em::RemoteCommandResult::ResultType result) {
  switch (result) {
    case em::RemoteCommandResult::RESULT_IGNORED:
      return "RESULT_IGNORED";
    case em::RemoteCommandResult::RESULT_FAILURE:
      return "RESULT_FAILURE";
    case em::RemoteCommandResult::RESULT_SUCCESS:
      return "RESULT_SUCCESS";
  }
  return "UNKNOWN";
}

std::unique_ptr<HttpResponse> CreateJsonResponse(net::HttpStatusCode code,
                                                 base::ValueView value) {
  return CreateHttpResponse(code, base::WriteJson(value).value_or(""),
                            "application/json");
}

std::unique_ptr<HttpResponse> CreateJsonListResponse(std::string_view key,
                                                     base::ListValue list) {
  return CreateJsonResponse(net::HTTP_OK,
                            base::DictValue().Set(key, std::move(list)));
}

std::unique_ptr<HttpResponse> CreateJsonError(net::HttpStatusCode code,
                                              std::string_view error) {
  return CreateJsonResponse(code, base::DictValue().Set("error", error));
}

// Rejects cross-origin POST requests. They must have a JSON content type and,
// if present, a localhost origin.
std::unique_ptr<HttpResponse> CheckPostRequest(
    const net::test_server::HttpRequest& request) {
  if (auto it = request.headers.find("Origin"); it != request.headers.end()) {
    GURL origin(it->second);
    if (!origin.is_valid() || !net::IsLocalhost(origin)) {
      return CreateJsonError(net::HTTP_FORBIDDEN, "Forbidden Origin");
    }
  }
  auto it = request.headers.find("Content-Type");
  if (it == request.headers.end() ||
      !base::StartsWith(base::ToLowerASCII(it->second), "application/json")) {
    return CreateJsonError(net::HTTP_UNSUPPORTED_MEDIA_TYPE,
                           "Unsupported Media Type");
  }
  return nullptr;
}

void AddFilePath(const base::FilePath& file_path, base::DictValue& dict) {
  if (!file_path.empty()) {
    dict.Set("file_path", file_path.AsUTF8Unsafe());
  }
}

template <typename EntryType, typename FieldExtractor>
base::ListValue BuildReportList(const std::vector<EntryType>& reports,
                                FieldExtractor extract_fields) {
  base::ListValue list;
  for (const auto& entry : reports) {
    base::DictValue dict;
    dict.Set("device_id", entry.device_id);
    dict.Set(
        "timestamp_ms",
        static_cast<double>(entry.timestamp.InMillisecondsSinceUnixEpoch()));
    AddFilePath(entry.file_path, dict);
    extract_fields(entry, dict);
    list.Append(std::move(dict));
  }
  return list;
}

base::ListValue BuildBrowserReportsList(
    const std::vector<ReportStorage::BrowserReportEntry>& reports) {
  return BuildReportList(reports, [](const auto& entry, base::DictValue& dict) {
    const auto& r = entry.report;
    dict.Set("computer_name", r.has_computer_name()  ? r.computer_name()
                              : r.has_machine_name() ? r.machine_name()
                                                     : "");
    dict.Set("os_user", r.has_os_user_name() ? r.os_user_name()
                        : r.has_os_user()    ? r.os_user()
                                             : "");
    dict.Set("serial_number", r.has_serial_number() ? r.serial_number() : "");
    dict.Set("browser_version",
             r.has_browser_report() && r.browser_report().has_browser_version()
                 ? r.browser_report().browser_version()
                 : "");
  });
}

base::ListValue BuildClientsList(
    const std::vector<ClientStorage::ClientInfo>& clients) {
  base::ListValue list;
  for (const auto& client : clients) {
    base::DictValue dict;
    dict.Set("device_id", client.device_id);
    dict.Set("device_token", client.device_token);
    dict.Set("machine_name", client.machine_name);
    dict.Set("username", client.username.value_or(""));
    list.Append(std::move(dict));
  }
  return list;
}

base::ListValue BuildProfileReportsList(
    const std::vector<ReportStorage::ProfileReportEntry>& reports) {
  return BuildReportList(reports, [](const auto& entry, base::DictValue& dict) {
    std::string name;
    std::string id;
    std::string profile_path;
    if (entry.report.has_browser_report() &&
        !entry.report.browser_report().chrome_user_profile_infos().empty()) {
      const auto& info =
          entry.report.browser_report().chrome_user_profile_infos(0);
      if (info.has_name()) {
        name = info.name();
      }
      if (info.has_id()) {
        profile_path = info.id();
      }
      id = info.has_profile_id() ? info.profile_id() : info.id();
    }
    dict.Set("name", name);
    dict.Set("id", id);
    dict.Set("profile_path", profile_path);
  });
}

std::string_view IssuedCommandStatusToString(
    IssuedRemoteCommand::Status status) {
  switch (status) {
    case IssuedRemoteCommand::Status::kPending:
      return "PENDING";
    case IssuedRemoteCommand::Status::kFetched:
      return "FETCHED";
    case IssuedRemoteCommand::Status::kResultAvailable:
      return "RESULT_AVAILABLE";
  }
}

base::DictValue BuildCommandDict(const IssuedRemoteCommand& issued) {
  const em::RemoteCommand& command = issued.command;
  base::DictValue dict;
  dict.Set("command_id", static_cast<double>(command.command_id()));
  dict.Set("type", RemoteCommandTypeToString(command.type()));
  dict.Set("payload", command.payload());
  dict.Set("status", IssuedCommandStatusToString(issued.status));
  if (issued.result) {
    dict.Set("result",
             RemoteCommandResultTypeToString(issued.result->result()));
    dict.Set("result_payload", issued.result->payload());
    dict.Set("timestamp_ms", static_cast<double>(issued.result->timestamp()));
  }
  return dict;
}

}  // namespace

RequestHandlerForAdmin::RequestHandlerForAdmin(
    EmbeddedPolicyTestServer* test_server,
    Delegate& delegate)
    : EmbeddedPolicyTestServer::RequestHandler(test_server),
      delegate_(delegate) {}

RequestHandlerForAdmin::~RequestHandlerForAdmin() = default;

std::string RequestHandlerForAdmin::RequestType() {
  return kAdminRequestType;
}

std::unique_ptr<HttpResponse> RequestHandlerForAdmin::HandleRequest(
    const net::test_server::HttpRequest& request) {
  std::string path = request.GetURL().GetPath();

  if (request.method == net::test_server::METHOD_POST) {
    if (auto error = CheckPostRequest(request)) {
      return error;
    }
  }

  if (path == "/admin" || path == "/admin/") {
    return CreateDashboardResponse();
  }

  if (path == "/admin/api/reports/browser") {
    return CreateJsonListResponse(
        "reports",
        BuildBrowserReportsList(report_storage()->GetBrowserReports()));
  }

  if (path == "/admin/api/reports/profile") {
    return CreateJsonListResponse(
        "reports",
        BuildProfileReportsList(report_storage()->GetProfileReports()));
  }

  if (path == "/admin/api/reports/events") {
    base::ListValue events_list;
    for (const auto& entry : report_storage()->GetRealtimeEventEntries()) {
      base::DictValue dict;
      dict.Set("event_type",
               enterprise_connectors::GetEventName(entry.event.event_case()));
      AddFilePath(entry.file_path, dict);
      events_list.Append(std::move(dict));
    }
    return CreateJsonListResponse("events", std::move(events_list));
  }

  static constexpr std::string_view kFilesPrefix = "/admin/api/files/";
  if (base::StartsWith(path, kFilesPrefix)) {
    if (request.method != net::test_server::METHOD_GET) {
      return CreateHttpResponse(net::HTTP_METHOD_NOT_ALLOWED, "");
    }
    base::FilePath file_path = report_storage()->FindReportFile(
        std::string_view(path).substr(kFilesPrefix.size()));
    std::string contents;
    if (file_path.empty() || !base::ReadFileToString(file_path, &contents)) {
      return CreateHttpResponse(net::HTTP_NOT_FOUND, "File not found.");
    }
    return CreateHttpResponse(net::HTTP_OK, contents,
                              "text/plain; charset=utf-8");
  }

  if (path == "/admin/api/clients") {
    return CreateJsonListResponse(
        "clients", BuildClientsList(client_storage()->GetAllClients()));
  }

  if (path == "/admin/api/commands") {
    if (request.method == net::test_server::METHOD_GET) {
      base::ListValue commands_list;
      for (const IssuedRemoteCommand& issued :
           remote_commands_state()->GetIssuedCommands()) {
        commands_list.Append(BuildCommandDict(issued));
      }
      return CreateJsonListResponse("commands", std::move(commands_list));
    }

    if (request.method != net::test_server::METHOD_POST) {
      return CreateHttpResponse(net::HTTP_METHOD_NOT_ALLOWED, "");
    }

    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(request.content, base::JSON_PARSE_RFC);
    if (!dict) {
      return CreateJsonError(net::HTTP_BAD_REQUEST, "Invalid JSON");
    }

    const std::string* scope = dict->FindString("scope");
    if (!scope || (*scope != "browser" && *scope != "profile")) {
      return CreateJsonError(net::HTTP_BAD_REQUEST, "Invalid scope");
    }

    std::optional<int> command_type = dict->FindInt("command_type");
    if (!command_type.has_value() ||
        !em::RemoteCommand::Type_IsValid(*command_type)) {
      return CreateJsonError(net::HTTP_BAD_REQUEST, "Invalid command_type");
    }

    enterprise_management::RemoteCommand command;
    command.set_type(
        static_cast<enterprise_management::RemoteCommand::Type>(*command_type));
    if (const std::string* payload = dict->FindString("payload")) {
      command.set_payload(*payload);
    }
    int64_t command_id = remote_commands_state()->AddPendingRemoteCommand(
        command, *scope == "profile" ? RemoteCommandScope::kProfile
                                     : RemoteCommandScope::kBrowser);

    return CreateJsonResponse(
        net::HTTP_OK, base::DictValue()
                          .Set("success", true)
                          .Set("command_id", static_cast<double>(command_id)));
  }

  if (path == "/admin/api/policies") {
    if (request.method == net::test_server::METHOD_GET) {
      auto response = std::make_unique<CustomHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/json");
      response->set_content(delegate_->GetPoliciesJson());
      response->AddCustomHeader(
          "X-Policy-Path", delegate_->GetPoliciesFilePath().AsUTF8Unsafe());
      return response;
    }

    if (request.method == net::test_server::METHOD_POST) {
      if (!delegate_->UpdatePoliciesJson(request.content)) {
        return CreateJsonError(net::HTTP_BAD_REQUEST, "Invalid policies");
      }
      return CreateJsonResponse(net::HTTP_OK,
                                base::DictValue().Set("success", true));
    }

    return CreateHttpResponse(net::HTTP_METHOD_NOT_ALLOWED, "");
  }

  if (path == "/admin/api/policies/invalidate") {
    if (request.method != net::test_server::METHOD_POST) {
      return CreateHttpResponse(net::HTTP_METHOD_NOT_ALLOWED, "");
    }

    std::optional<bool> sent = delegate_->TriggerPolicyInvalidation();
    if (!sent.has_value()) {
      return CreateJsonError(net::HTTP_BAD_REQUEST, "Invalid policy file");
    }
    return CreateJsonResponse(
        net::HTTP_OK,
        base::DictValue().Set("success", true).Set("sent", *sent));
  }

  return CreateHttpResponse(net::HTTP_NOT_FOUND, "");
}

}  // namespace policy
