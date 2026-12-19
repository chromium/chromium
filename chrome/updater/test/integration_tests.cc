// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/files/scoped_temp_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/json/json_file_value_serializer.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/numerics/checked_math.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/global_constants.h"
#include "chrome/enterprise_companion/installer_paths.h"
#include "chrome/enterprise_companion/telemetry_logger/proto/log_request.pb.h"
#include "chrome/updater/branded_constants.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/external_constants.h"
#include "chrome/updater/ipc/ipc_support.h"
#include "chrome/updater/ping_configurator.h"
#include "chrome/updater/policy/dm_policy_manager.h"
#include "chrome/updater/protos/omaha_settings.pb.h"
#include "chrome/updater/registration_data.h"
#include "chrome/updater/service_proxy_factory.h"
#include "chrome/updater/test/dm_policy_builder.h"
#include "chrome/updater/test/http_request.h"
#include "chrome/updater/test/integration_test_commands.h"
#include "chrome/updater/test/integration_tests_impl.h"
#include "chrome/updater/test/json_matchers.h"
#include "chrome/updater/test/request_matcher.h"
#include "chrome/updater/test/server.h"
#include "chrome/updater/test/test_scope.h"
#include "chrome/updater/test/unit_test_util.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/updater_branding.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/updater_version.h"
#include "chrome/updater/util/util.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include <unistd.h>

#include "base/containers/span.h"
#include "base/environment.h"
#include "base/files/scoped_file.h"
#include "base/process/process_handle.h"
#include "base/process/process_iterator.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/updater/util/linux_util.h"
#include "chrome/updater/util/posix_util.h"
#endif

#if BUILDFLAG(IS_MAC)
#include <sys/stat.h>

#include "chrome/updater/test/integration_tests_mac.h"
#include "chrome/updater/util/mac_util.h"
#endif

#if BUILDFLAG(IS_WIN)
#include <objbase.h>

#include <windows.h>

#include <shlobj.h>
#include <wrl/client.h>
#include <wtypes.h>

#include "base/win/com_init_util.h"
#include "base/win/registry.h"
#include "base/win/scoped_bstr.h"
#include "base/win/security_util.h"
#include "base/win/sid.h"
#include "base/win/windows_version.h"
#include "chrome/updater/app/server/win/updater_idl.h"
#include "chrome/updater/app/server/win/updater_internal_idl.h"
#include "chrome/updater/app/server/win/updater_legacy_idl.h"
#include "chrome/updater/ipc/ipc_names.h"
#include "chrome/updater/ipc/update_service_internal_proxy_mojo.h"
#include "chrome/updater/update_service_internal.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/setup/setup_util.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"
#include "chrome/updater/win/win_constants.h"
#include "mojo/public/cpp/platform/named_platform_channel.h"
#endif  // BUILDFLAG(IS_WIN)

namespace updater::test {
namespace {

namespace enterprise_management =
    ::wireless_android_enterprise_devicemanagement;
using enterprise_management::ApplicationSettings;
using enterprise_management::OmahaSettingsClientProto;

void ExpectNoUpdateSequence(
    ScopedServer& test_server,
    const std::string& app_id,
    const base::Version& updater_version = base::Version(kUpdaterVersion),
    std::optional<base::Version> app_version = std::nullopt) {
  test_server.ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(updater_version),
       request::GetJSONContentMatcher(
           app_version
               ? json::HasApp(app_id,
                              json::HasKey("version", app_version->GetString()))
               : json::HasApp(app_id))},
      base::BindRepeating(
          [](const std::string& app_id, ProtocolVersion protocol_version) {
            if (protocol_version == ProtocolVersion::kV4) {
              return absl::StrFormat(
                  ")]}'\n"
                  R"({"response":{)"
                  R"(  "protocol":"4.0",)"
                  R"(  "apps":[)"
                  R"(    {)"
                  R"(      "appid":"%s",)"
                  R"(      "status":"ok",)"
                  R"(      "updatecheck":{)"
                  R"(        "status":"noupdate")"
                  R"(      })"
                  R"(    })"
                  R"(  ])"
                  R"(}})",
                  app_id);
            }
            return absl::StrFormat(
                ")]}'\n"
                R"({"response":{)"
                R"(  "protocol":"3.1",)"
                R"(  "app":[)"
                R"(    {)"
                R"(      "appid":"%s",)"
                R"(      "status":"ok",)"
                R"(      "updatecheck":{)"
                R"(        "status":"noupdate")"
                R"(      })"
                R"(    })"
                R"(  ])"
                R"(}})",
                app_id);
          },
          app_id));
}

ScopedServer::Expectation MakePingRequestExpectation(
    const ScopedServer& test_server,
    const std::string& app_id,
    const update_client::UpdateClient::PingParams& ping_params,
    const base::Version& version = base::Version(kUpdaterVersion)) {
  std::vector<json::ValueMatcher> event_matchers = {
      json::HasKey("errorcode", ping_params.error_code),
      json::HasKey("eventresult", ping_params.result),
      json::HasKey("eventtype", ping_params.event_type)};
  if (ping_params.extra_code1) {
    event_matchers.push_back(
        json::HasKey("extracode1", ping_params.extra_code1));
  }
  return ScopedServer::Expectation(
      {request::GetPathMatcher(test_server.update_path()),
       request::GetUpdaterUserAgentMatcher(version),
       request::GetJSONContentMatcher(json::HasApp(
           app_id, json::HasEvent(testing::AllOfArray(event_matchers))))},
      absl::StrFormat(")]}'\n"
                      R"({"response":{)"
                      R"(  "protocol":"4.0",)"
                      R"(  "apps":[)"
                      R"(    {)"
                      R"(      "appid":"%s",)"
                      R"(      "status":"ok")"
                      R"(    })"
                      R"(  ])"
                      R"(}})",
                      app_id.c_str()));
}

void ExpectPingRequest(
    ScopedServer& test_server,
    const std::string& app_id,
    const update_client::UpdateClient::PingParams& ping_params,
    const base::Version& version = base::Version(kUpdaterVersion)) {
  test_server.ExpectOnce(
      MakePingRequestExpectation(test_server, app_id, ping_params, version));
}

void ExpectInstallEvent(
    ScopedServer& test_server,
    const std::string& app_id,
    std::optional<int> event_result = std::nullopt,
    std::optional<std::string> prev_version = std::nullopt) {
  std::vector<json::ValueMatcher> event_matchers = {
      json::HasKey("eventtype", 2)};
  if (event_result) {
    event_matchers.push_back(json::HasKey("eventresult", *event_result));
  }
  if (prev_version) {
    event_matchers.push_back(json::HasKey("previousversion", *prev_version));
  }
  test_server.ExpectOnce(
      {request::GetJSONContentMatcher(json::HasApp(
          app_id, json::HasEvent(testing::AllOfArray(event_matchers))))},
      absl::StrFormat(")]}'\n"
                      R"({"response":{)"
                      R"(  "protocol":"3.1",)"
                      R"(  "app":[)"
                      R"(    {)"
                      R"(      "appid":"%s",)"
                      R"(      "status":"ok")"
                      R"(    })"
                      R"(  ])"
                      R"(}})",
                      app_id));
}

#if BUILDFLAG(IS_WIN)
void ExpectAppErrorEvent(ScopedServer& test_server,
                         const std::string& app_id,
                         const int error_code,
                         const int event_type) {
  test_server.ExpectOnce(
      {request::GetPathMatcher(test_server.update_path()),
       request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(
           json::HasApp(app_id, json::HasEvent(testing::AllOf(
                                    json::HasKey("errorcode", error_code),
                                    json::HasKey("eventresult", 0),
                                    json::HasKey("eventtype", event_type)))))},
      ")]}'\n");
}

void ExpectUninstallPingPreviousVersion(ScopedServer& test_server,
                                        const base::Version& previous_version) {
  test_server.ExpectOnce(
      {request::GetJSONContentMatcher(json::HasApp(
          kUpdaterAppId, json::HasEvent(testing::AllOf(
                             json::HasKey("eventtype", 4),
                             json::HasKey("previousversion",
                                          previous_version.GetString())))))},
      absl::StrFormat(")]}'\n"
                      R"({"response":{)"
                      R"(  "protocol":"3.1",)"
                      R"(  "app":[)"
                      R"(    {)"
                      R"(      "appid":"%s",)"
                      R"(      "status":"ok")"
                      R"(    })"
                      R"(  ])"
                      R"(}})",
                      kUpdaterAppId));
}
#endif  // BUILDFLAG(IS_WIN)

// Expects that the file at `path` is readable by other users.
void ExpectUserReadable(const base::FilePath& path) {
#if BUILDFLAG(IS_POSIX)
  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(path, &mode));
  EXPECT_TRUE(mode & base::FILE_PERMISSION_READ_BY_OTHERS);
#else
  std::vector<base::win::Sid> sids;
  sids.push_back(base::win::Sid(base::win::WellKnownSid::kBuiltinUsers));
  EXPECT_TRUE(base::win::HasAccessToPath(path, sids, FILE_GENERIC_READ,
                                         /*inheritance=*/0));
#endif
}

base::FilePath GetInstallerPath(const std::string& installer) {
  return base::FilePath::FromUTF8Unsafe("test_installer").AppendUTF8(installer);
}

struct TestApp {
  std::string appid;
  base::Version v1;
  std::string v1_crx;
  base::Version v2;
  std::string v2_crx;

  base::CommandLine GetInstallCommandSwitches(bool install_v1) const {
    base::CommandLine command(base::CommandLine::NO_PROGRAM);
    if (IsSystemInstall(GetUpdaterScopeForTesting())) {
      command.AppendArg("--system");
    }
    command.AppendSwitchUTF8("--appid", appid);
    command.AppendSwitchUTF8("--company", COMPANY_SHORTNAME_STRING);
    command.AppendSwitchUTF8("--product_version",
                             install_v1 ? v1.GetString() : v2.GetString());
    return command;
  }

  std::string GetInstallCommandLineArgs(bool install_v1) const {
    return update_client::StringTypeToUTF8(
        GetInstallCommandSwitches(install_v1).GetCommandLineString());
  }

  base::CommandLine GetInstallCommandLine(bool install_v1) const {
    base::FilePath exe_path;
    base::PathService::Get(base::DIR_EXE, &exe_path);
    const base::FilePath installer_path =
        GetInstallerPath(install_v1 ? v1_crx : v2_crx);
    base::CommandLine command = GetInstallCommandSwitches(install_v1);
#if BUILDFLAG(IS_WIN)
    command.SetProgram(exe_path.Append(
        installer_path.ReplaceExtension(FILE_PATH_LITERAL(".exe"))));
#else
    command.SetProgram(exe_path.Append(
        installer_path.DirName().AppendUTF8(kTestAppSetupScript)));
#endif
    return command;
  }
};

base::ListValue SetToList(const base::flat_set<std::string>& set) {
  base::ListValue list;
  for (const auto& elem : set) {
    list.Append(elem);
  }
  return list;
}

// Expects one update check that reports app `test1` as active and app `test2`
// as inactive, and replies with no update for both apps.
void ExpectReportsActiveUpdateCheck(ScopedServer& test_server) {
  test_server.ExpectOnce(
      {request::GetPathMatcher(test_server.update_path()),
       request::GetUpdaterUserAgentMatcher(),
       request::GetScopeMatcher(GetUpdaterScopeForTesting()),
       request::GetUpdaterEnableUpdatesMatcher(),
       request::GetJSONContentMatcher(testing::AllOf(
           json::HasApp("test1", testing::AllOf(json::HasKey("enabled", true),
                                                json::HasKey("installdate", -1),
                                                json::HasPath("ping.ad", -1))),
           json::HasApp("test2",
                        testing::AllOf(
                            json::HasKey("enabled", true),
                            json::HasKey("installdate", -1),
                            json::HasKey("ping", testing::AllOf(
                                                     json::LacksKey("ad"),
                                                     json::LacksKey("a")))))))},
      R"()]}')"
      "\n"
      R"({"response":{"protocol":"4.0","daystart":{"elapsed_)"
      R"(days":5098}},"apps":[{"appid":"test1","status":"ok",)"
      R"("updatecheck":{"status":"noupdate"}},{"appid":"test2",)"
      R"("status":"ok","updatecheck":{"status":"noupdate"}}]})");
}

#if BUILDFLAG(IS_MAC)
// Returns the inode of the wake plist, which changes if setup rewrites it.
ino_t GetWakePlistInode() {
  const std::optional<base::FilePath> path =
      GetWakeTaskPlistPath(GetUpdaterScopeForTesting());
  struct stat info = {};
  EXPECT_TRUE(path && !stat(path->value().c_str(), &info)) << path;
  return info.st_ino;
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace

class IntegrationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    logging::SetLogItems(/*enable_process_id=*/true,
                         /*enable_thread_id=*/true,
                         /*enable_timestamp=*/true,
                         /*enable_tickcount=*/false);
    VLOG(2) << __func__ << " entered.";
#if BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)
    if (IsSystemInstall(GetUpdaterScopeForTesting())) {
      // TODO(crbug.com/366973330): updater_tests_system fail under Win/ASan.
      GTEST_SKIP() << "Skipping on Windows/ASan";
    }
#endif

    ASSERT_NO_FATAL_FAILURE(CleanProcesses());
    ASSERT_TRUE(WaitForUpdaterExit());
    ASSERT_NO_FATAL_FAILURE(Clean());
    ASSERT_NO_FATAL_FAILURE(ExpectClean());
    ASSERT_NO_FATAL_FAILURE(EnterTestMode(
        GURL("http://localhost:1234"), GURL("http://localhost:1235"),
        /*app_logo_url=*/{}, /*event_logging_url=*/{}, base::Minutes(5)));
    ASSERT_NO_FATAL_FAILURE(SetMachineManaged(false));
#if BUILDFLAG(IS_LINUX)
    // On LUCI the XDG_RUNTIME_DIR and DBUS_SESSION_BUS_ADDRESS environment
    // variables may not be set. These are required for systemctl to connect to
    // its bus in user mode.
    std::unique_ptr<base::Environment> env = base::Environment::Create();
    const std::string xdg_runtime_dir =
        base::StrCat({"/run/user/", base::NumberToString(getuid())});
    if (!env->HasVar("XDG_RUNTIME_DIR")) {
      ASSERT_TRUE(env->SetVar("XDG_RUNTIME_DIR", xdg_runtime_dir));
    }
    if (!env->HasVar("DBUS_SESSION_BUS_ADDRESS")) {
      ASSERT_TRUE(
          env->SetVar("DBUS_SESSION_BUS_ADDRESS",
                      base::StrCat({"unix:path=", xdg_runtime_dir, "/bus"})));
    }
#endif

    // Mark the device as de-registered. This stops sending DM requests
    // that mess up the request expectations in the mock server.
    ASSERT_NO_FATAL_FAILURE(DMDeregisterDevice());

    // Abandon the test if there are any non-fatal errors during setup.
    ASSERT_FALSE(HasFailure());

    VLOG(2) << __func__ << "completed.";
  }

  void TearDown() override {
    VLOG(2) << __func__ << " entered.";
    if (IsSkipped()) {
      return;
    }

    ExitTestMode();
    if (!HasFailure()) {
      ExpectClean();
    }
    ExpectNoCrashes();

    PrintLog();
    CopyLog();

    // Updater process must not be running for `Clean()` to succeed. If a
    // process is still hung after `WaitForUpdaterExit()`, record a non-fatal
    // failure and proceed directly to `Clean()` (which runs elevated on system
    // scope and calls `CleanProcesses()`) so subsequent tests in the batch do
    // not fail `ExpectClean()`. Skip a redundant wait if `WaitForUpdaterExit()`
    // already timed out earlier in this test.
    if (!updater_exit_timed_out_ && !WaitForUpdaterExit()) {
      ADD_FAILURE() << "Timed out waiting for updater processes to exit in "
                       "TearDown; proceeding to Clean().";
    }
    Clean();

    VLOG(2) << __func__ << "completed.";
  }

  [[nodiscard]] bool WaitForUpdaterExit() {
    const bool exited = updater::test::WaitForUpdaterExit();
    updater_exit_timed_out_ = !exited;
    return exited;
  }

  void ExpectNoCrashes() { test_commands_->ExpectNoCrashes(); }

  void CopyLog() { test_commands_->CopyLog(/*infix=*/""); }

  void PrintLog() { test_commands_->PrintLog(); }

  void Install(const base::flat_set<std::string>& switches = {}) {
    test_commands_->Install(SetToList(switches));
  }

  void InstallUpdaterAndApp(
      const std::string& app_id,
      const bool is_silent_install,
      const std::string& tag,
      const std::string& child_window_text_to_find = {},
      const bool always_launch_cmd = false,
      const bool verify_app_logo_loaded = false,
      const bool wait_for_the_installer = true,
      const int expected_exit_code = 0,
      const base::flat_set<std::string>& additional_switches = {},
      const base::FilePath& updater_path = GetSetupExecutablePath()) {
    test_commands_->InstallUpdaterAndApp(
        app_id, is_silent_install, tag, child_window_text_to_find,
        always_launch_cmd, verify_app_logo_loaded, wait_for_the_installer,
        expected_exit_code, SetToList(additional_switches), updater_path);
  }

  void ExpectInstalled() { test_commands_->ExpectInstalled(); }

  void Uninstall() {
    ASSERT_TRUE(WaitForUpdaterExit());
    ExpectNoCrashes();
    PrintLog();
    CopyLog();
    test_commands_->Uninstall();
    ASSERT_TRUE(WaitForUpdaterExit());
  }

  void ExpectCandidateUninstalled() {
    test_commands_->ExpectCandidateUninstalled();
  }

  void Clean() { test_commands_->Clean(); }

  void ExpectClean() { test_commands_->ExpectClean(); }

  void EnterTestMode(const GURL& update_url,
                     const GURL& crash_upload_url,
                     const GURL& app_logo_url,
                     const GURL& event_logging_url,
                     base::TimeDelta idle_timeout,
                     base::TimeDelta server_keep_alive_time = base::Seconds(2),
                     std::optional<EventLoggingPermissionProvider>
                         event_logging_permission_provider = std::nullopt) {
    test_commands_->EnterTestMode(update_url, crash_upload_url, app_logo_url,
                                  event_logging_url, idle_timeout,
                                  server_keep_alive_time,
                                  event_logging_permission_provider);
  }

  void ExitTestMode() { test_commands_->ExitTestMode(); }

  void SetDictPolicies(const base::DictValue& values) {
    test_commands_->SetDictPolicies(values);
  }

  void SetPlatformPolicies(const base::DictValue& values) {
    test_commands_->SetPlatformPolicies(values);
  }

  void SetMachineManaged(bool is_managed_device) {
    test_commands_->SetMachineManaged(is_managed_device);
  }

  void ExpectVersionActive(const std::string& version) {
    test_commands_->ExpectVersionActive(version);
  }

  void ExpectVersionNotActive(const std::string& version) {
    test_commands_->ExpectVersionNotActive(version);
  }

#if BUILDFLAG(IS_WIN)
  void ExpectInterfacesRegistered() {
    test_commands_->ExpectInterfacesRegistered();
  }

  void ExpectMarshalInterfaceSucceeds() {
    test_commands_->ExpectMarshalInterfaceSucceeds();
  }

  void ExpectLegacyUpdate3WebSucceeds(
      const std::string& app_id,
      AppBundleWebCreateMode app_bundle_web_create_mode,
      int expected_final_state,
      int expected_error_code,
      bool cancel_when_downloading = false) {
    test_commands_->ExpectLegacyUpdate3WebSucceeds(
        app_id, app_bundle_web_create_mode, expected_final_state,
        expected_error_code, cancel_when_downloading);
  }

  void ExpectLegacyProcessLauncherSucceeds() {
    test_commands_->ExpectLegacyProcessLauncherSucceeds();
  }

  void ExpectProcessLauncherLaunchCmdLineSucceeds() {
    test_commands_->ExpectProcessLauncherLaunchCmdLineSucceeds();
  }

  void ExpectLegacyAppCommandWebSucceeds(const std::string& app_id,
                                         const std::string& command_id,
                                         const base::ListValue& parameters,
                                         int expected_exit_code) {
    test_commands_->ExpectLegacyAppCommandWebSucceeds(
        app_id, command_id, parameters, expected_exit_code);
  }

  void ExpectLegacyPolicyStatusSucceeds(
      const base::Version& updater_version = base::Version(kUpdaterVersion)) {
    test_commands_->ExpectLegacyPolicyStatusSucceeds(updater_version);
  }

  void LegacyInstallApp(const std::string& app_id,
                        const base::Version& version = base::Version("0.1")) {
    test_commands_->LegacyInstallApp(app_id, version);
  }

  void RunUninstallCmdLine() { test_commands_->RunUninstallCmdLine(); }

  void RunHandoff(const std::string& app_id) {
    test_commands_->RunHandoff(app_id);
  }

  void InstallScheduledTask(bool run_elevated,
                            const std::string& task_name,
                            bool use_task_subfolders) {
    test_commands_->InstallScheduledTask(run_elevated, task_name,
                                         use_task_subfolders);
  }
  void IsScheduledTaskRegistered(bool run_elevated,
                                 const std::string& task_name,
                                 bool use_task_subfolders) {
    test_commands_->IsScheduledTaskRegistered(run_elevated, task_name,
                                              use_task_subfolders);
  }
  void DeleteScheduledTask(bool run_elevated,
                           const std::string& task_name,
                           bool use_task_subfolders) {
    test_commands_->DeleteScheduledTask(run_elevated, task_name,
                                        use_task_subfolders);
  }

#endif  // BUILDFLAG(IS_WIN)

  void InstallAppViaService(const std::string& app_id,
                            const base::DictValue& expected_final_values = {}) {
    test_commands_->InstallAppViaService(app_id, expected_final_values);
  }

  void SetupFakeUpdaterHigherVersion() {
    test_commands_->SetupFakeUpdaterHigherVersion();
  }

  void SetupFakeUpdaterLowerVersion() {
    test_commands_->SetupFakeUpdaterLowerVersion();
  }

  void SetupRealUpdater(const base::FilePath& updater_path,
                        const base::flat_set<std::string>& switches = {}) {
    test_commands_->SetupRealUpdater(updater_path, SetToList(switches));
  }

  void SetActive(const std::string& app_id) {
    test_commands_->SetActive(app_id);
  }

  void ExpectActive(const std::string& app_id) {
    test_commands_->ExpectActive(app_id);
  }

  void ExpectNotActive(const std::string& app_id) {
    test_commands_->ExpectNotActive(app_id);
  }

  void SetExistenceCheckerPath(const std::string& app_id,
                               const base::FilePath& path) {
    test_commands_->SetExistenceCheckerPath(app_id, path);
  }

  void SetServerStarts(int value) { test_commands_->SetServerStarts(value); }

  void FillLog() { test_commands_->FillLog(); }

  void ExpectLogRotated() { test_commands_->ExpectLogRotated(); }

  void ExpectRegistered(const std::string& app_id) {
    test_commands_->ExpectRegistered(app_id);
  }

  void ExpectNotRegistered(const std::string& app_id) {
    test_commands_->ExpectNotRegistered(app_id);
  }

  void ExpectAppTag(const std::string& app_id, const std::string& tag) {
    test_commands_->ExpectAppTag(app_id, tag);
  }

  void SetAppTag(const std::string& app_id, const std::string& tag) {
    test_commands_->SetAppTag(app_id, tag);
  }

  void ExpectAppVersion(const std::string& app_id,
                        const base::Version& version) {
    test_commands_->ExpectAppVersion(app_id, version);
  }

  void InstallApp(const std::string& app_id,
                  const base::Version& version = base::Version("0.1")) {
    test_commands_->InstallApp(app_id, version);
  }

  void UninstallApp(const std::string& app_id) {
    test_commands_->UninstallApp(app_id);
  }

  void RunWake(int exit_code,
               const base::Version& version = base::Version(kUpdaterVersion)) {
    ASSERT_TRUE(WaitForUpdaterExit());
    test_commands_->RunWake(exit_code, version);
  }

  void RunWakeAll() {
    ASSERT_TRUE(WaitForUpdaterExit());
    test_commands_->RunWakeAll();
  }

  void RunCrashMe() { test_commands_->RunCrashMe(); }

  void RunWakeActive(int exit_code) {
    ASSERT_TRUE(WaitForUpdaterExit());
    test_commands_->RunWakeActive(exit_code);
  }

  void RunServer(int exit_code, bool internal) {
    ASSERT_TRUE(WaitForUpdaterExit());
    test_commands_->RunServer(exit_code, internal);
  }

  void RunUpdateApps(
      int exit_code,
      const base::Version& version = base::Version(kUpdaterVersion)) {
    ASSERT_TRUE(WaitForUpdaterExit());
    test_commands_->RunUpdateApps(exit_code, version);
  }

  void CheckForUpdate(const std::string& app_id) {
    test_commands_->CheckForUpdate(app_id);
  }

  void ExpectCheckForUpdateOppositeScopeFails(const std::string& app_id) {
    test_commands_->ExpectCheckForUpdateOppositeScopeFails(app_id);
  }

  void Update(const std::string& app_id,
              const std::string& install_data_index) {
    test_commands_->Update(app_id, install_data_index);
  }

  void UpdateAll() { test_commands_->UpdateAll(); }

  void GetAppStates(const base::DictValue& expected_app_states) {
    test_commands_->GetAppStates(expected_app_states);
  }

  void DeleteUpdaterDirectory() { test_commands_->DeleteUpdaterDirectory(); }

  void DeleteActiveUpdaterExecutable() {
    test_commands_->DeleteActiveUpdaterExecutable();
  }

  void DeleteFile(const base::FilePath& path) {
    test_commands_->DeleteFile(path);
  }

  base::FilePath GetDifferentUserPath() {
    return test_commands_->GetDifferentUserPath();
  }

  void ExpectUpdateCheckRequest(ScopedServer& test_server) {
    test_commands_->ExpectUpdateCheckRequest(test_server);
  }

  void ExpectUpdateCheckSequence(
      ScopedServer& test_server,
      const std::string& app_id,
      UpdateService::Priority priority,
      const base::Version& from_version,
      const base::Version& to_version,
      const base::Version& updater_version = base::Version(kUpdaterVersion)) {
    test_commands_->ExpectUpdateCheckSequence(test_server, app_id, priority,
                                              from_version, to_version,
                                              updater_version);
  }

  // Expects the updater's uninstall ping.
  void ExpectUninstallPing(ScopedServer& test_server,
                           std::optional<GURL> target_url = {}) {
    test_commands_->ExpectPing(test_server, kUpdaterAppId,
                               update_client::protocol_request::kEventUninstall,
                               target_url);
  }

  // Expects the uninstall ping that the updater sends for `app_id` when it
  // removes the app's registration.
  void ExpectAppUninstallPing(ScopedServer& test_server,
                              const std::string& app_id) {
    test_commands_->ExpectPing(test_server, app_id,
                               update_client::protocol_request::kEventUninstall,
                               /*target_url=*/{});
  }

  void ExpectInstallSource(ScopedServer& test_server,
                           const std::string& app_id,
                           const std::string& install_source) {
    test_commands_->ExpectInstallSource(test_server, app_id, install_source);
  }

  void ExpectAppCommandPing(
      ScopedServer& test_server,
      const std::string& appid,
      const std::string& appcommandid,
      int errorcode,
      int eventresult,
      int event_type,
      const base::Version& version,
      const base::Version& updater_version = base::Version(kUpdaterVersion)) {
    test_commands_->ExpectAppCommandPing(test_server, appid, appcommandid,
                                         errorcode, eventresult, event_type,
                                         version, updater_version);
  }

  void ExpectUpdateSequence(
      ScopedServer& test_server,
      const std::string& app_id,
      const std::string& install_data_index,
      UpdateService::Priority priority,
      const base::Version& from_version,
      const base::Version& to_version,
      bool do_fault_injection = false,
      bool skip_download = false,
      const base::Version& updater_version = base::Version(kUpdaterVersion),
      std::optional<json::ValueMatcher> ping_app_matcher = std::nullopt,
      bool use_xz = false) {
    test_commands_->ExpectUpdateSequence(
        test_server, app_id, install_data_index, priority, from_version,
        to_version, do_fault_injection, skip_download, updater_version,
        std::move(ping_app_matcher), use_xz);
  }

  void ExpectUpdateSequenceBadHash(ScopedServer& test_server,
                                   const std::string& app_id,
                                   const std::string& install_data_index,
                                   UpdateService::Priority priority,
                                   const base::Version& from_version,
                                   const base::Version& to_version) {
    test_commands_->ExpectUpdateSequenceBadHash(test_server, app_id,
                                                install_data_index, priority,
                                                from_version, to_version);
  }

  void ExpectSelfUpdateSequence(ScopedServer& test_server) {
    test_commands_->ExpectSelfUpdateSequence(test_server);
  }

  void ExpectInstallSequence(
      ScopedServer& test_server,
      const std::string& app_id,
      const std::string& install_data_index,
      UpdateService::Priority priority,
      const base::Version& from_version,
      const base::Version& to_version,
      bool do_fault_injection = false,
      bool skip_download = false,
      const base::Version& updater_version = base::Version(kUpdaterVersion),
      std::optional<json::ValueMatcher> ping_app_matcher = std::nullopt) {
    test_commands_->ExpectInstallSequence(
        test_server, app_id, install_data_index, priority, from_version,
        to_version, do_fault_injection, skip_download, updater_version,
        std::move(ping_app_matcher));
  }

  void StressUpdateService() { test_commands_->StressUpdateService(); }

  void CallServiceUpdate(
      const std::string& app_id,
      const std::string& install_data_index,
      UpdateService::PolicySameVersionUpdate policy_same_version_update) {
    test_commands_->CallServiceUpdate(app_id, install_data_index,
                                      policy_same_version_update);
  }

  void SetupFakeLegacyUpdater() { test_commands_->SetupFakeLegacyUpdater(); }

#if BUILDFLAG(IS_WIN)
  void RunFakeLegacyUpdater() { test_commands_->RunFakeLegacyUpdater(); }
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
  void PrivilegedHelperInstall() { test_commands_->PrivilegedHelperInstall(); }
  void DeleteLegacyUpdater() { test_commands_->DeleteLegacyUpdater(); }
  void ExpectPrepareToRunBundleSuccess(const base::FilePath& bundle_path) {
    test_commands_->ExpectPrepareToRunBundleSuccess(bundle_path);
  }

  void QuarantineWakePlist() { test_commands_->QuarantineWakePlist(); }

  void ExpectWakeJobLoaded() { test_commands_->ExpectWakeJobLoaded(); }

  void ExpectKSAdminFetchTag(bool elevate,
                             const std::string& product_id,
                             const base::FilePath& xc_path,
                             std::optional<UpdaterScope> store_flag,
                             std::optional<std::string> want_tag) {
    test_commands_->ExpectKSAdminFetchTag(elevate, product_id, xc_path,
                                          store_flag, want_tag);
  }

  void ExpectKSAdminXattrBrand(bool elevate,
                               const base::FilePath& path,
                               std::optional<std::string> want_brand) {
    test_commands_->ExpectKSAdminXattrBrand(elevate, path,
                                            std::move(want_brand));
  }

  void ExpectCRURegistrationChecksForUpdate(
      const std::string& app_id,
      const base::FilePath& xc_path,
      const std::string& expected_version) {
    test_commands_->ExpectCRURegistrationChecksForUpdate(app_id, xc_path,
                                                         expected_version);
  }

#endif  // BUILDFLAG(IS_MAC)

  void ExpectAppInstalled(const std::string& appid,
                          const base::Version& expected_version) {
    ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(appid, expected_version));

    // Verify installed app artifacts.
#if BUILDFLAG(IS_WIN)
    std::wstring pv;
    EXPECT_EQ(
        ERROR_SUCCESS,
        base::win::RegKey(UpdaterScopeToHKeyRoot(GetUpdaterScopeForTesting()),
                          GetAppClientsKey(appid).c_str(), Wow6432(KEY_READ))
            .ReadValue(kRegValuePV, &pv));
    EXPECT_EQ(pv, base::UTF8ToWide(expected_version.GetString()));
#else
    const base::FilePath app_json_path =
        GetInstallDirectory(GetUpdaterScopeForTesting())
            ->DirName()
            .AppendUTF8(appid)
            .AppendUTF8("app.json");
    JSONFileValueDeserializer parser(app_json_path,
                                     base::JSON_ALLOW_TRAILING_COMMAS);
    int error_code = 0;
    std::string error_message;
    std::unique_ptr<base::Value> app_data(
        parser.Deserialize(&error_code, &error_message));
    EXPECT_EQ(error_code, 0)
        << "Failed to load app json file at: " << app_json_path;
    EXPECT_TRUE(app_data);
    EXPECT_TRUE(app_data->is_dict());
    const base::DictValue& app_info = app_data->GetDict();
    EXPECT_EQ(*app_info.FindString("app"), appid);
    EXPECT_EQ(*app_info.FindString("company"), COMPANY_SHORTNAME_STRING);
    EXPECT_EQ(*app_info.FindString("pv"), expected_version.GetString());
#endif  // BUILDFLAG(IS_WIN)
  }

  void InstallTestApp(const TestApp& app, bool install_v1 = true) {
    const base::Version version = install_v1 ? app.v1 : app.v2;
    InstallApp(app.appid, version);
    base::FilePath exe_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_path));
    const base::CommandLine command = app.GetInstallCommandLine(install_v1);
    VLOG(2) << "Launch app setup command: " << command.GetCommandLineString();
    const base::Process process = base::LaunchProcess(
        IsSystemInstall(GetUpdaterScopeForTesting()) ? MakeElevated(command)
                                                     : command,
        {});
    if (!process.IsValid()) {
      VLOG(2) << "Failed to launch the app setup command.";
    }
    int exit_code = -1;
    EXPECT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_timeout(),
                                               &exit_code));
    EXPECT_EQ(0, exit_code);
#if !BUILDFLAG(IS_WIN)
    SetExistenceCheckerPath(app.appid,
                            GetInstallDirectory(GetUpdaterScopeForTesting())
                                ->DirName()
                                .AppendUTF8(app.appid));
#endif

    ExpectAppInstalled(app.appid, version);
  }

  void ExpectLegacyUpdaterMigrated() {
    test_commands_->ExpectLegacyUpdaterMigrated();
  }

  void RunRecoveryComponent(const std::string& app_id,
                            const base::Version& version) {
    test_commands_->RunRecoveryComponent(app_id, version);
  }

  void SetLastChecked(base::Time time) { test_commands_->SetLastChecked(time); }

  void ExpectLastChecked() { test_commands_->ExpectLastChecked(); }

  void ExpectLastStarted() { test_commands_->ExpectLastStarted(); }

  void RunOfflineInstall(bool is_legacy_install,
                         bool is_silent_install,
                         int installer_result = 0,
                         int installer_error = 0,
                         const std::string& install_source = "") {
    test_commands_->RunOfflineInstall(is_legacy_install, is_silent_install,
                                      installer_result, installer_error,
                                      install_source);
  }

  void RunOfflineInstallOsNotSupported(bool is_legacy_install,
                                       bool is_silent_install,
                                       const std::string& language = "en") {
    test_commands_->RunOfflineInstallOsNotSupported(
        is_legacy_install, is_silent_install, language);
  }

  void RunMockOfflineMetaInstall(const std::string& app_id,
                                 const base::Version& version,
                                 const std::string& tag,
                                 const base::FilePath& installer_path,
                                 const std::string& arguments,
                                 bool is_silent_install,
                                 const std::string& platform,
                                 const std::string& installer_text,
                                 const bool always_launch_cmd,
                                 const int expected_exit_code) {
    test_commands_->RunMockOfflineMetaInstall(
        app_id, version, tag, installer_path, arguments, is_silent_install,
        platform, installer_text, always_launch_cmd, expected_exit_code);
  }

  void DMPushEnrollmentToken(const std::string& enrollment_token) {
    test_commands_->DMPushEnrollmentToken(enrollment_token);
  }

  void DMDeregisterDevice() { test_commands_->DMDeregisterDevice(); }

  void DMCleanup() { test_commands_->DMCleanup(); }

  void InstallEnterpriseCompanionApp() {
    test_commands_->InstallEnterpriseCompanionApp();
  }

  void InstallEnterpriseCompanionAppOverrides(
      const base::DictValue& external_overrides) {
    test_commands_->InstallEnterpriseCompanionAppOverrides(external_overrides);
  }

  void ExpectEnterpriseCompanionAppNotInstalled() {
    test_commands_->ExpectEnterpriseCompanionAppNotInstalled();
  }

  void UninstallEnterpriseCompanionApp() {
    test_commands_->UninstallEnterpriseCompanionApp();
  }

  scoped_refptr<IntegrationTestCommands> test_commands_ =
      CreateIntegrationTestCommands();

#if BUILDFLAG(IS_WIN)
  static constexpr char kGlobalPolicyKey[] = "";
  const TestApp kApp1 = {.appid = "test1",
                         .v1 = base::Version("1.0.0.0"),
                         .v1_crx = "Testapp2Setup.crx3",
                         .v2 = base::Version("2.0.0.0"),
                         .v2_crx = "Testapp2Setup.crx3"};
  const TestApp kApp2 = {.appid = "test2",
                         .v1 = base::Version("100.0.0.0"),
                         .v1_crx = "Testapp2Setup.crx3",
                         .v2 = base::Version("101.0.0.0"),
                         .v2_crx = "Testapp2Setup.crx3"};
  const TestApp kApp3 = {.appid = "test3",
                         .v1 = base::Version("1.0"),
                         .v1_crx = "Testapp2Setup.crx3",
                         .v2 = base::Version("1.1"),
                         .v2_crx = "Testapp2Setup.crx3"};
#else
  static constexpr char kGlobalPolicyKey[] = "global";
  const TestApp kApp1 = {.appid = "test1",
                         .v1 = base::Version("1.0.0.0"),
                         .v1_crx = "test_installer_test1_v1.crx3",
                         .v2 = base::Version("2.0.0.0"),
                         .v2_crx = "test_installer_test1_v2.crx3"};
  const TestApp kApp2 = {.appid = "test2",
                         .v1 = base::Version("100.0.0.0"),
                         .v1_crx = "test_installer_test2_v1.crx3",
                         .v2 = base::Version("101.0.0.0"),
                         .v2_crx = "test_installer_test2_v2.crx3"};
  const TestApp kApp3 = {.appid = "test3",
                         .v1 = base::Version("1.0"),
                         .v1_crx = "test_installer_test3_v1.crx3",
                         .v2 = base::Version("1.1"),
                         .v2_crx = "test_installer_test3_v2.crx3"};
#endif  // BUILDFLAG(IS_WIN)

 private:
  base::test::TaskEnvironment environment_;
  ScopedIPCSupportWrapper ipc_support_;
  bool updater_exit_timed_out_ = false;
};

#if defined(ADDRESS_SANITIZER)
#define MAYBE_UpdateServiceStress DISABLED_UpdateServiceStress
#else
#define MAYBE_UpdateServiceStress UpdateServiceStress
#endif

// Tests the setup and teardown of the fixture.
TEST_F(IntegrationTest, DoNothing) {}

TEST_F(IntegrationTest, Install) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
#if BUILDFLAG(IS_WIN)
  // Tests the COM registration after the install. For now, tests that the
  // COM interfaces are registered, which is indirectly testing the type
  // library separation for the public, private, and legacy interfaces.
  ASSERT_NO_FATAL_FAILURE(ExpectInterfacesRegistered());
#endif  // BUILDFLAG(IS_WIN)
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Tests running the installer when the updater is already installed at the
// same version. It should have no notable effect.
TEST_F(IntegrationTest, OverinstallRedundant) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationLowerVersionTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTest {};

INSTANTIATE_TEST_SUITE_P(IntegrationLowerVersionTestCases,
                         IntegrationLowerVersionTest,
                         ::testing::ValuesIn(GetRealUpdaterLowerVersions()));
#if BUILDFLAG(IS_WIN)
// TODO(crbug.com/579543435): Remove once `old_updater` is rolled; see
// `GetRealUpdaterLowerVersions()`.
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(IntegrationLowerVersionTest);
#endif

TEST_P(IntegrationLowerVersionTest, OverinstallWorking) {
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  // A new version hands off installation to the old version, and doesn't
  // change the active version of the updater.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  // After two wakes, the new updater is active.
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(test_server, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kUpdaterAppId));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_P(IntegrationLowerVersionTest, OverinstallBroken) {
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(DeleteActiveUpdaterExecutable());

  // Since the old version is not working, the new version should install and
  // become active.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());

  // Cleanup the older version by reinstalling and uninstalling.
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if BUILDFLAG(IS_WIN)
TEST_P(IntegrationLowerVersionTest,
       ForceInstallWorkingAndInstallUpdaterAndApp) {
  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  ASSERT_TRUE(WaitForUpdaterExit());

  ScopedServer test_server(test_commands_);
  ExpectUninstallPingPreviousVersion(test_server, GetParam().version);
  const base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.1"), v1));

  // With "--force-install", the new version should install and become active.
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      /*tag=*/
      base::StrCat(
          {"appguid=", kAppId, "&needsadmin=",
           IsSystemInstall(GetUpdaterScopeForTesting()) ? "true" : "false",
           "&usagestats=1"}),
      /*child_window_text_to_find=*/{},
      /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/0,
      /*additional_switches=*/{"force-install"}));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_P(IntegrationLowerVersionTest, ForceInstallBrokenAndInstallUpdaterAndApp) {
  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(DeleteActiveUpdaterExecutable());

  ScopedServer test_server(test_commands_);
  ExpectUninstallPingPreviousVersion(test_server, GetParam().version);
  const base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.1"), v1));

  // With "--force-install", the new version should install and become active.
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      /*tag=*/
      base::StrCat(
          {"appguid=", kAppId, "&needsadmin=",
           IsSystemInstall(GetUpdaterScopeForTesting()) ? "true" : "false",
           "&usagestats=1"}),
      /*child_window_text_to_find=*/{},
      /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/0,
      /*additional_switches=*/{"force-install"}));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());

  // Cleanup the broken older version by reinstalling and uninstalling.
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(IntegrationTest, OverinstallBrokenSameVersion) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(DeleteActiveUpdaterExecutable());

  // Since the existing version is now not working, it should reinstall. This
  // will ultimately result in no visible change to the prefs file since the
  // new active version number will be the same as the old one.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SelfUninstallOutdatedUpdater) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(SetupFakeUpdaterHigherVersion());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectCandidateUninstalled());
  // The candidate uninstall should not have altered global prefs.
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive("0.0.0.0"));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  // Do not call `Uninstall()` since the outdated updater uninstalled itself.
  // Additional clean up is needed because of how this test is set up. After
  // the outdated instance uninstalls, a few files are left in the product
  // directory: prefs.json, updater.log, and overrides.json. These files are
  // owned by the active instance of the updater but in this case there is
  // no active instance left; therefore, explicit clean up is required.
  PrintLog();
  CopyLog();
  Clean();
}

#if BUILDFLAG(IS_LINUX)
TEST(IntegrationTestLinux, UpdaterProcessFilterIncludesChecksProcessEntry) {
  const UpdaterProcessFilter filter;
  const base::FilePath::StringType updater_name =
      GetExecutableRelativePath().BaseName().value();

  EXPECT_THAT(
      GetTestProcessNames(),
      testing::UnorderedElementsAre(
          updater_name, base::StrCat({updater_name, kDeletedExeSuffix}),
          kLauncherName, base::StrCat({kLauncherName, kDeletedExeSuffix})));

  base::ProcessEntry entry;
  entry.pid_ = base::GetCurrentProcId();
  for (const base::FilePath::StringType& name : GetTestProcessNames()) {
    entry.exe_file_ = name;
    EXPECT_FALSE(filter.Includes(entry)) << name;
  }
  entry.exe_file_ = "other_binary";
  EXPECT_FALSE(filter.Includes(entry));
  entry.pid_ = base::kNullProcessId;
  entry.exe_file_ = updater_name;
  EXPECT_FALSE(filter.Includes(entry));
}

TEST(IntegrationTestLinux, UpdaterProcessFilterMatchesInstallAndLauncherPaths) {
  const UpdaterProcessFilter filter;
  const base::FilePath::StringType updater_name =
      GetExecutableRelativePath().BaseName().value();

  for (UpdaterScope scope : {UpdaterScope::kUser, UpdaterScope::kSystem}) {
    const std::optional<base::FilePath> install_dir =
        GetInstallDirectory(scope);
    ASSERT_TRUE(install_dir);
    const base::FilePath versioned_exe =
        install_dir->Append("1.2.3.4").Append(updater_name);
    EXPECT_TRUE(filter.IncludesExecutablePath(versioned_exe));
    EXPECT_TRUE(filter.IncludesExecutablePath(base::FilePath(
        base::StrCat({versioned_exe.value(), kDeletedExeSuffix}))));
    EXPECT_FALSE(filter.IncludesExecutablePath(base::FilePath(base::StrCat(
        {versioned_exe.value(), kDeletedExeSuffix, kDeletedExeSuffix}))));
    EXPECT_FALSE(filter.IncludesExecutablePath(
        base::FilePath(base::StrCat({versioned_exe.value(), "(deleted)"}))));
    EXPECT_FALSE(filter.IncludesExecutablePath(base::FilePath(
        base::StrCat({versioned_exe.value(), kDeletedExeSuffix, "x"}))));

    const std::optional<base::FilePath> launcher =
        GetUpdateServiceLauncherPath(scope);
    ASSERT_TRUE(launcher);
    EXPECT_TRUE(filter.IncludesExecutablePath(*launcher));
    EXPECT_TRUE(filter.IncludesExecutablePath(
        base::FilePath(base::StrCat({launcher->value(), kDeletedExeSuffix}))));

    // Launcher is only valid at the exact install-dir root, and directory
    // matching must respect path-component boundaries.
    EXPECT_FALSE(filter.IncludesExecutablePath(
        install_dir->Append("1.2.3.4").Append(kLauncherName)));
    EXPECT_FALSE(filter.IncludesExecutablePath(
        base::FilePath(base::StrCat({install_dir->value(), "_other"}))
            .Append(updater_name)));

    // Substring/superstring names and unrelated binaries in the install dir
    // must not match.
    EXPECT_FALSE(
        filter.IncludesExecutablePath(install_dir->Append(kExecutableName)));
    EXPECT_FALSE(filter.IncludesExecutablePath(install_dir->Append("launch")));
    EXPECT_FALSE(
        filter.IncludesExecutablePath(install_dir->Append("updater_tests")));
    EXPECT_FALSE(filter.IncludesExecutablePath(
        install_dir->Append(base::StrCat({"my_", updater_name}))));
    EXPECT_FALSE(
        filter.IncludesExecutablePath(install_dir->Append("other_binary")));
  }

  // Unrelated processes outside updater paths must not match.
  EXPECT_FALSE(filter.IncludesExecutablePath(base::FilePath()));
  EXPECT_FALSE(
      filter.IncludesExecutablePath(base::FilePath(kDeletedExeSuffix)));
  EXPECT_FALSE(
      filter.IncludesExecutablePath(base::FilePath("/usr/bin/updater")));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      base::FilePath("/usr/bin").Append(updater_name)));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      base::FilePath("/usr/bin").Append(kLauncherName)));
  EXPECT_FALSE(filter.IncludesExecutablePath(base::FilePath(
      base::StrCat({"/usr/bin/", kLauncherName, kDeletedExeSuffix}))));
}

TEST(IntegrationTestLinux, UpdaterProcessFilterMatchesExeAndTempPaths) {
  const UpdaterProcessFilter filter;
  const base::FilePath::StringType updater_name =
      GetExecutableRelativePath().BaseName().value();

  base::FilePath exe_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_dir));
  EXPECT_TRUE(filter.IncludesExecutablePath(exe_dir.Append(updater_name)));
  for (const auto& arch_suffix : {"", "_sans_iid"}) {
    for (const TestUpdaterVersion& version :
         GetRealUpdaterLowerVersions(arch_suffix)) {
      if (base::PathExists(version.updater_setup_path)) {
        const base::FilePath resolved =
            base::MakeAbsoluteFilePath(version.updater_setup_path);
        ASSERT_FALSE(resolved.empty());
        EXPECT_TRUE(filter.IncludesExecutablePath(resolved));
        EXPECT_TRUE(filter.IncludesExecutablePath(base::FilePath(
            base::StrCat({resolved.value(), kDeletedExeSuffix}))));
      }
    }
  }
  // `launcher` is only valid at the updater install path, not in `DIR_EXE`.
  EXPECT_FALSE(filter.IncludesExecutablePath(exe_dir.Append(kLauncherName)));

  base::FilePath temp_dir;
  ASSERT_TRUE(base::GetTempDir(&temp_dir));
  const base::FilePath unpacked_exe =
      temp_dir.Append("updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name);
  EXPECT_TRUE(filter.IncludesExecutablePath(unpacked_exe));
  EXPECT_TRUE(filter.IncludesExecutablePath(
      base::FilePath(base::StrCat({unpacked_exe.value(), kDeletedExeSuffix}))));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      temp_dir.Append("unrelated").Append(updater_name)));
  EXPECT_TRUE(filter.IncludesExecutablePath(
      base::FilePath("/tmp/updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name)));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      base::FilePath("/tmp/unrelated").Append(updater_name)));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      base::FilePath("/tmp").Append(updater_name)));
  EXPECT_FALSE(filter.IncludesExecutablePath(
      base::FilePath("/tmp_other/updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name)));
}

TEST(IntegrationTestLinux, UpdaterProcessFilterCanonicalizesSymlinkedTempDir) {
  const base::FilePath::StringType updater_name =
      GetExecutableRelativePath().BaseName().value();

  // Verify non-existent multi-component paths through a symlinked `TMPDIR`
  // canonicalize in component order independently from `/tmp`.
  base::ScopedTempDir temp_root;
  ASSERT_TRUE(temp_root.CreateUniqueTempDir());
  const base::FilePath real_dir = temp_root.GetPath().Append("real");
  ASSERT_TRUE(base::CreateDirectory(real_dir));
  const base::FilePath canonical_real_dir =
      base::MakeAbsoluteFilePath(real_dir);
  ASSERT_FALSE(canonical_real_dir.empty());
  const base::FilePath link_dir = temp_root.GetPath().Append("link");
  ASSERT_TRUE(base::CreateSymbolicLink(real_dir, link_dir));

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  const std::optional<std::string> prev_tmpdir = env->GetVar("TMPDIR");
  absl::Cleanup restore_tmpdir = [&] {
    if (prev_tmpdir) {
      EXPECT_TRUE(env->SetVar("TMPDIR", *prev_tmpdir));
    } else {
      EXPECT_TRUE(env->UnSetVar("TMPDIR"));
    }
  };
  const base::FilePath logical_tmpdir = link_dir.Append("sub1").Append("sub2");
  ASSERT_TRUE(
      env->SetVar("TMPDIR", base::StrCat({logical_tmpdir.value(), "/"})));

  const UpdaterProcessFilter symlink_filter;
  EXPECT_TRUE(symlink_filter.IncludesExecutablePath(
      canonical_real_dir.Append("sub1")
          .Append("sub2")
          .Append("updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name)));
  EXPECT_FALSE(symlink_filter.IncludesExecutablePath(
      canonical_real_dir.Append("sub2")
          .Append("sub1")
          .Append("updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name)));
  EXPECT_TRUE(symlink_filter.IncludesExecutablePath(
      base::FilePath("/tmp/updater_chrome_Unpacker_BeginUnzipping.abc")
          .Append(updater_name)));
}

namespace {

// Manages a test child process backed by `/bin/cat` that stays alive until
// `CloseStdin()`, `WaitForExit()`, or destruction.
class ScopedPipeBlockedProcess {
 public:
  ScopedPipeBlockedProcess() = default;
  ScopedPipeBlockedProcess(const ScopedPipeBlockedProcess&) = delete;
  ScopedPipeBlockedProcess& operator=(const ScopedPipeBlockedProcess&) = delete;
  ~ScopedPipeBlockedProcess() { Stop(/*expect_clean_exit=*/false); }

  void Start(const base::FilePath& exe_path) {
    ASSERT_FALSE(process_.IsValid());
    ASSERT_TRUE(base::CreateDirectory(exe_path.DirName()));
    ASSERT_TRUE(base::CopyFile(base::FilePath("/bin/cat"), exe_path));
    ASSERT_TRUE(base::SetPosixFilePermissions(exe_path, 0755));

    base::ScopedFD stdin_read;
    base::ScopedFD stdout_write;
    ASSERT_TRUE(base::CreatePipe(&stdin_read, &stdin_write_fd_));
    ASSERT_TRUE(base::CreatePipe(&stdout_read_fd_, &stdout_write));

    base::LaunchOptions options;
    options.kill_on_parent_death = true;
    options.fds_to_remap.emplace_back(stdin_read.get(), STDIN_FILENO);
    options.fds_to_remap.emplace_back(stdout_write.get(), STDOUT_FILENO);
    process_ = base::LaunchProcess(base::CommandLine(exe_path), options);
    ASSERT_TRUE(process_.IsValid());

    stdin_read.reset();
    stdout_write.reset();

    // Confirm `exec` finished so `/proc/<pid>/exe` reflects `exe_path`.
    ASSERT_TRUE(base::WriteFileDescriptor(stdin_write_fd_.get(),
                                          std::string_view("x")));
    char ack = 0;
    ASSERT_TRUE(
        base::ReadFromFD(stdout_read_fd_.get(), base::span_from_ref(ack)));
    ASSERT_EQ(ack, 'x');
  }

  // Requires a successful `Start()` and no prior `WaitForExit()` call.
  base::ProcessId pid() const { return process_.Pid(); }

  bool IsRunning() const {
    return process_.IsValid() &&
           base::GetParentProcessId(process_.Handle()) ==
               base::GetCurrentProcId() &&
           !process_.WaitForExitWithTimeout(base::TimeDelta(), nullptr);
  }

  void CloseStdin() { stdin_write_fd_.reset(); }

  void WaitForExit() { Stop(/*expect_clean_exit=*/true); }

 private:
  void Stop(bool expect_clean_exit) {
    CloseStdin();
    stdout_read_fd_.reset();
    if (!process_.IsValid()) {
      return;
    }
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_blocking;
    if (base::GetParentProcessId(process_.Handle()) ==
        base::GetCurrentProcId()) {
      const bool exited = process_.WaitForExitWithTimeout(
          TestTimeouts::action_timeout(), nullptr);
      if (expect_clean_exit) {
        EXPECT_TRUE(exited);
      }
      if (!exited) {
        process_.Terminate(-1, /*wait=*/true);
      }
    }
    process_.Close();
  }

  base::Process process_;
  base::ScopedFD stdin_write_fd_;
  base::ScopedFD stdout_read_fd_;
};

}  // namespace

class IntegrationTestLinuxUser : public IntegrationTest {
 protected:
  void SetUp() override {
    if (IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP() << "User-scope install paths and /proc/<pid>/exe "
                      "inspection require user scope on Linux.";
    }
    IntegrationTest::SetUp();
  }
};

TEST_F(IntegrationTestLinuxUser, WaitForUpdaterExitBlocksUntilUnlinkedExit) {
  const std::optional<base::FilePath> install_dir =
      GetInstallDirectory(UpdaterScope::kUser);
  ASSERT_TRUE(install_dir);
  const base::FilePath::StringType updater_name =
      GetExecutableRelativePath().BaseName().value();
  const base::FilePath::StringType deleted_updater_name =
      base::StrCat({updater_name, kDeletedExeSuffix});
  const base::FilePath fake_exe =
      install_dir->Append("1.2.3.4").Append(updater_name);

  ScopedPipeBlockedProcess child;
  ASSERT_NO_FATAL_FAILURE(child.Start(fake_exe));

  const UpdaterProcessFilter filter;
  ASSERT_TRUE(IsProcessRunning(updater_name, &filter));
  ASSERT_TRUE(base::DeleteFile(fake_exe));
  EXPECT_FALSE(IsProcessRunning(updater_name, &filter));
  ASSERT_TRUE(IsProcessRunning(deleted_updater_name, &filter));

  base::test::TestFuture<bool> wait_result;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&updater::test::WaitForUpdaterExit),
      wait_result.GetCallback());

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), 2 * TestTimeouts::tiny_timeout());
  run_loop.Run();
  EXPECT_FALSE(wait_result.IsReady());

  child.CloseStdin();
  ASSERT_TRUE(wait_result.Wait());
  EXPECT_TRUE(wait_result.Get());
  EXPECT_FALSE(IsProcessRunning(deleted_updater_name, &filter));
  child.WaitForExit();
  Clean();
}

TEST_F(IntegrationTestLinuxUser,
       WaitForUpdaterExitAndCleanProcessesFilterLauncher) {
  const base::FilePath::StringType deleted_launcher_name =
      base::StrCat({kLauncherName, kDeletedExeSuffix});
  const UpdaterProcessFilter filter;

  // An unrelated `launcher` outside updater install paths must be ignored by
  // `UpdaterProcessFilter` both before and after unlinking.
  {
    base::ScopedTempDir unrelated_dir;
    ASSERT_TRUE(unrelated_dir.CreateUniqueTempDir());
    const base::FilePath unrelated_launcher =
        unrelated_dir.GetPath().Append(kLauncherName);
    ScopedPipeBlockedProcess unrelated_child;
    ASSERT_NO_FATAL_FAILURE(unrelated_child.Start(unrelated_launcher));

    EXPECT_TRUE(IsProcessRunning(kLauncherName));
    EXPECT_FALSE(IsProcessRunning(kLauncherName, &filter));
    EXPECT_TRUE(WaitForUpdaterExit());
    ASSERT_NO_FATAL_FAILURE(ExpectCleanProcesses());
    ASSERT_NO_FATAL_FAILURE(CleanProcesses());
    EXPECT_TRUE(unrelated_child.IsRunning());
    EXPECT_TRUE(IsProcessRunning(kLauncherName));

    ASSERT_TRUE(base::DeleteFile(unrelated_launcher));
    EXPECT_TRUE(IsProcessRunning(deleted_launcher_name));
    EXPECT_FALSE(IsProcessRunning(deleted_launcher_name, &filter));
    EXPECT_TRUE(WaitForUpdaterExit());
    ASSERT_NO_FATAL_FAILURE(ExpectCleanProcesses());
    ASSERT_NO_FATAL_FAILURE(CleanProcesses());
    EXPECT_TRUE(unrelated_child.IsRunning());
    EXPECT_TRUE(IsProcessRunning(deleted_launcher_name));

    unrelated_child.WaitForExit();
  }

  // A `launcher` at the exact user install path must be matched both live and
  // unlinked, and terminated by `CleanProcesses()`.
  {
    const std::optional<base::FilePath> user_launcher =
        GetUpdateServiceLauncherPath(UpdaterScope::kUser);
    ASSERT_TRUE(user_launcher);
    ScopedPipeBlockedProcess user_launcher_child;
    ASSERT_NO_FATAL_FAILURE(user_launcher_child.Start(*user_launcher));

    EXPECT_TRUE(IsProcessRunning(kLauncherName, &filter));
    ASSERT_TRUE(base::DeleteFile(*user_launcher));
    EXPECT_FALSE(IsProcessRunning(kLauncherName, &filter));
    ASSERT_TRUE(IsProcessRunning(deleted_launcher_name, &filter));

    ASSERT_NO_FATAL_FAILURE(CleanProcesses());
    EXPECT_FALSE(user_launcher_child.IsRunning());
    EXPECT_FALSE(IsProcessRunning(deleted_launcher_name, &filter));
  }
  Clean();
}

// Verifies that Linux `WaitForUpdaterExit()` confirms an empty `/proc` scan
// with a second fresh pass so a mid-scan launcher-to-uninstaller handoff cannot
// cause an early return while the uninstaller is still running.
TEST_F(IntegrationTestLinuxUser, WaitForUpdaterExitTracksParentToChildHandoff) {
  const std::optional<base::FilePath> install_dir =
      GetInstallDirectory(UpdaterScope::kUser);
  ASSERT_TRUE(install_dir);
  const std::optional<base::FilePath> launcher_path =
      GetUpdateServiceLauncherPath(UpdaterScope::kUser);
  ASSERT_TRUE(launcher_path);
  const base::FilePath updater_path =
      install_dir->Append("1.2.3.4").Append(GetExecutableRelativePath());

  ScopedPipeBlockedProcess launcher_child;
  ASSERT_NO_FATAL_FAILURE(launcher_child.Start(*launcher_path));
  const base::ProcessId launcher_pid = launcher_child.pid();
  ScopedPipeBlockedProcess uninstall_child;

  const UpdaterProcessFilter inner_filter;
  base::ProcessId last_pid = base::kNullProcessId;
  base::ProcessId uninstall_pid = base::kNullProcessId;
  bool handoff_started = false;
  bool in_post_handoff_scan = false;
  int post_handoff_matches = 0;

  // Simulate a mid-scan handoff on the calling thread: Pass 1 swaps
  // `launcher_child` for `uninstall_child` and returns empty, Pass 2 and a
  // subsequent poll observe `uninstall_child`, and the second match closes its
  // stdin so `WaitForUpdaterExitWithMatcher()` finishes.
  const bool exited =
      WaitForUpdaterExitWithMatcher([&](const base::ProcessEntry& entry) {
        if (handoff_started && !in_post_handoff_scan &&
            entry.pid() <= last_pid) {
          in_post_handoff_scan = true;
        }
        last_pid = entry.pid();

        if (!handoff_started && entry.pid() == launcher_pid) {
          handoff_started = true;
          uninstall_child.Start(updater_path);
          if (testing::Test::HasFatalFailure()) {
            launcher_child.WaitForExit();
            return false;
          }
          uninstall_pid = uninstall_child.pid();
          launcher_child.WaitForExit();
          // Model `launcher_pid` exiting before this pass matches it so Pass 1
          // returns empty and only Pass 2 catches `uninstall_pid`.
          return false;
        }

        // Suppress `uninstall_pid` for the remainder of Pass 1 to mirror a
        // buffered `readdir()` chunk filled before the child was forked.
        if (!in_post_handoff_scan && uninstall_pid != base::kNullProcessId &&
            entry.pid() == uninstall_pid) {
          return false;
        }

        const bool matched = inner_filter.Includes(entry);
        // After Pass 2 and a subsequent poll both match `uninstall_pid`, let
        // `uninstall_child` exit so the wait completes.
        if (matched && in_post_handoff_scan &&
            uninstall_pid != base::kNullProcessId &&
            entry.pid() == uninstall_pid && ++post_handoff_matches == 2) {
          EXPECT_TRUE(uninstall_child.IsRunning());
          uninstall_child.CloseStdin();
        }
        return matched;
      });

  ASSERT_FALSE(HasFatalFailure());
  EXPECT_TRUE(exited);
  EXPECT_TRUE(handoff_started);
  EXPECT_GE(post_handoff_matches, 2);

  uninstall_child.WaitForExit();
  Clean();
}
#endif  // BUILDFLAG(IS_LINUX)

TEST_F(IntegrationTest, QualifyUpdater) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(SetupFakeUpdaterLowerVersion());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));

  ExpectInstallEvent(test_server, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(test_server, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // This instance is now qualified and should activate itself and check itself
  // for updates on the next check.
  test_server.ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(json::HasApp(kUpdaterAppId))},
      ")]}'\n");
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationCleanupOldVersionTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTest {};

INSTANTIATE_TEST_SUITE_P(IntegrationCleanupOldVersionTestCases,
                         IntegrationCleanupOldVersionTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationCleanupOldVersionTest, VariousArchitectures) {
  if (!GetParam().version.IsValid()) {
    GTEST_SKIP() << "Skipping test since the version for "
                 << GetParam().updater_setup_path << " is not valid";
  }

  ASSERT_NO_FATAL_FAILURE(SetupFakeUpdaterLowerVersion());

  // Since the old version is not working, the real version should install and
  // become active, even if the real version is a different architecture from
  // the native architecture.
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(GetParam().version.GetString()));

  // Waking the new version should clean up the old.
  ASSERT_NO_FATAL_FAILURE(RunWake(0, GetParam().version));
  ASSERT_TRUE(WaitForUpdaterExit());
  std::optional<base::FilePath> path =
      GetInstallDirectory(GetUpdaterScopeForTesting());
  ASSERT_TRUE(path);
  int dirs = 0;
  base::FileEnumerator(*path, false, base::FileEnumerator::DIRECTORIES)
      .ForEach([&dirs](const base::FilePath& path) {
        if (base::Version(path.BaseName().AsUTF8Unsafe()).IsValid()) {
          ++dirs;
        }
      });
  EXPECT_EQ(dirs, 1);

  // Cleanup by overinstalling the current version and uninstalling.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SelfUpdate) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ScopedServer test_server(test_commands_);
  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SelfUpdateWithWakeAll) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));

  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));

  ASSERT_NO_FATAL_FAILURE(RunWakeAll());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, NoSelfUpdateIfNoEula) {
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kEulaRequiredSwitch}));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(
      ExpectAppVersion(kUpdaterAppId, base::Version(kUpdaterVersion)));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if BUILDFLAG(IS_WIN)
TEST_F(IntegrationTest, UninstallWithoutPingIfNoEula) {
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kEulaRequiredSwitch}));
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));
  ASSERT_NO_FATAL_FAILURE(
      UninstallApp("{CDABE316-39CD-43BA-8440-6D1E0547AEE6}"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectClean());
}

TEST_F(IntegrationTest, SelfUpdateAfterEulaAcceptedViaRegistry) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "HKLM/CSM only exists in system scope.";
  }
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kEulaRequiredSwitch}));

  // Set EULA accepted on the updater app itself.
  ASSERT_EQ(
      base::win::RegKey(UpdaterScopeToHKeyRoot(GetUpdaterScopeForTesting()),
                        base::StrCat({CLIENT_STATE_MEDIUM_KEY,
                                      base::UTF8ToWide(kUpdaterAppId)})
                            .c_str(),
                        Wow6432(KEY_WRITE))
          .WriteValue(L"eulaaccepted", 1),
      ERROR_SUCCESS);

  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, TaskSchedulerHighToMedium) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }

  // Install the scheduled task at high integrity, then test that the task is
  // visible and can be deleted from medium integrity.
  ASSERT_NO_FATAL_FAILURE(
      InstallScheduledTask(/*run_elevated=*/true, "Task1", true));
  ASSERT_NO_FATAL_FAILURE(
      IsScheduledTaskRegistered(/*run_elevated=*/false, "Task1", true));
  ASSERT_NO_FATAL_FAILURE(
      DeleteScheduledTask(/*run_elevated=*/false, "Task1", true));
  ASSERT_NO_FATAL_FAILURE(
      DeleteScheduledTask(/*run_elevated=*/true, "Task1", true));
}

#endif  // BUILDFLAG(IS_WIN)

#if !BUILDFLAG(IS_LINUX)
// InstallAppViaService does not work on Linux.
TEST_F(IntegrationTest, SelfUpdateAfterEulaAcceptedViaInstall) {
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kEulaRequiredSwitch}));

  // Installing an app implies EULA accepted.
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      GetUpdaterScopeForTesting(), test_server,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
              .app_id = kApp1.appid,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kApp1.v1,
              .is_install = true,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp1.v1_crx)},
      }));

  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kApp1.appid));

  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // !BUILDFLAG(IS_LINUX)

TEST_F(IntegrationTest, ReportsActive) {
  // A longer than usual timeout is needed for this test because the macOS
  // UpdateServiceInternal server takes at least 10 seconds to shut down after
  // Install, and InstallApp cannot make progress until it shut downs and
  // releases the global prefs lock.
  ASSERT_GE(TestTimeouts::action_timeout(), base::Seconds(18));
  base::test::ScopedRunLoopTimeout timeout(FROM_HERE,
                                           TestTimeouts::action_timeout());
  ScopedServer test_server(test_commands_);

  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // Register apps test1 and test2. Expect pings for each.
  ExpectInstallEvent(test_server, "test1");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  ExpectInstallEvent(test_server, "test2");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test2"));

  // Set test1 to be active and do a background updatecheck.
  ASSERT_NO_FATAL_FAILURE(SetActive("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectActive("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test2"));
  ExpectReportsActiveUpdateCheck(test_server);
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  // The updater has cleared the active bits.
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test2"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Tests calling `CheckForUpdate` when the updater is not installed.
TEST_F(IntegrationTest, CheckForUpdate_UpdaterNotInstalled) {
  scoped_refptr<UpdateService> update_service =
      CreateUpdateServiceProxy(GetUpdaterScopeForTesting());
  base::RunLoop loop;
  update_service->CheckForUpdate(
      "test", UpdateService::Priority::kForeground,
      UpdateService::PolicySameVersionUpdate::kNotAllowed,
      /*language=*/{}, base::DoNothing(),
      base::BindLambdaForTesting([&loop](UpdateService::Result result) {
        EXPECT_TRUE(result == UpdateService::Result::kServiceFailed ||
                    result == UpdateService::Result::kIPCConnectionFailed)
            << "result == " << result;
        loop.Quit();
      }));
  loop.Run();
}

TEST_F(IntegrationTest, CheckForUpdate) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ExpectInstallEvent(test_server, kAppId);
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      test_server, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("1")));
  ASSERT_NO_FATAL_FAILURE(CheckForUpdate(kAppId));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if BUILDFLAG(IS_WIN)
TEST_F(IntegrationTest, CheckForUpdateAndInstallAppViaMojo) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ExpectInstallEvent(test_server, kAppId);
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      test_server, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("1")));

  {
    scoped_refptr<UpdateService> update_service =
        CreateUpdateServiceProxyMojo(GetUpdaterScopeForTesting());
    {
      base::RunLoop loop;
      update_service->CheckForUpdate(
          "test", UpdateService::Priority::kForeground,
          UpdateService::PolicySameVersionUpdate::kNotAllowed,
          /*language=*/{}, base::DoNothing(),
          base::BindLambdaForTesting([&](UpdateService::Result result) {
            EXPECT_EQ(result, UpdateService::Result::kSuccess)
                << "result == " << result;
            loop.Quit();
          }));
      loop.Run();
    }

    {
      if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
        ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
            GetUpdaterScopeForTesting(), test_server,
            {
                AppUpdateExpectation{
                    .args =
                        kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
                    .app_id = kApp1.appid,
                    .from_version = base::Version({0, 0, 0, 0}),
                    .to_version = kApp1.v1,
                    .is_install = true,
                    .should_update = true,
                    .crx_relative_path = GetInstallerPath(kApp1.v1_crx)},
            }));
      }

      RegistrationRequest registration;
      registration.app_id = kApp1.appid;
      registration.version = kNullVersion;
      base::RunLoop loop;
      update_service->Install(
          registration, /*client_install_data=*/"", /*install_data_index=*/"",
          UpdateService::Priority::kForeground,
          /*language=*/{}, base::DoNothing(),
          base::BindLambdaForTesting([&](UpdateService::Result result) {
            if (IsSystemInstall(GetUpdaterScopeForTesting())) {
              // TODO(crbug.com/456542123): the system case will change after
              // the client proxy allows impersonation and the server stub gates
              // method calls based on the client's integrity levels.
              EXPECT_EQ(result, UpdateService::Result::kPermissionDenied)
                  << "result == " << result;
            } else {
              EXPECT_EQ(result, UpdateService::Result::kSuccess)
                  << "result == " << result;
            }
            loop.Quit();
          }));
      loop.Run();
    }
  }

  ASSERT_TRUE(WaitForUpdaterExit());
  {
    const UpdaterScope scope = GetUpdaterScopeForTesting();
    std::optional<mojo::NamedPlatformChannel> legacy_pipe_squatter;
    if (IsSystemInstall(scope) &&
        base::win::GetVersion() >= base::win::Version::WIN10_RS3) {
      // Occupy `kDefault` with a deny-all DACL so `Hello()` can succeed only if
      // the server listens on and the dialer selects `kAdminProtected` without
      // falling back.
      mojo::NamedPlatformChannel::Options options;
      options.server_name = GetUpdateServiceInternalServerName(scope);
      options.pipe_name_type =
          mojo::NamedPlatformChannel::PipeNameType::kDefault;
      options.security_descriptor = L"D:(D;;GA;;;WD)";
      legacy_pipe_squatter.emplace(options);
      ASSERT_TRUE(legacy_pipe_squatter->server_endpoint().is_valid());
    }

    auto update_service_internal =
        base::MakeRefCounted<UpdateServiceInternalProxyMojoImpl>(scope);
    base::RunLoop loop;
    update_service_internal->Hello(
        base::BindLambdaForTesting([&](std::optional<RpcError> error) {
          EXPECT_EQ(error, std::nullopt);
          loop.Quit();
        }));
    loop.Run();

    if (legacy_pipe_squatter) {
      // Release the squatter while `update_service_internal` still holds the
      // server alive, and verify the server did not open the legacy pipe.
      legacy_pipe_squatter.reset();
      const std::wstring legacy_pipe_name =
          mojo::NamedPlatformChannel::GetPipeNameFromServerName(
              GetUpdateServiceInternalServerName(scope),
              mojo::NamedPlatformChannel::PipeNameType::kDefault);
      EXPECT_FALSE(::WaitNamedPipeW(legacy_pipe_name.c_str(), 1));
      EXPECT_EQ(::GetLastError(), DWORD{ERROR_FILE_NOT_FOUND});
    }
  }

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(IntegrationTest, GetUpdaterState) {
#if !BUILDFLAG(IS_MAC)
  ASSERT_NO_FATAL_FAILURE(SetupFakeUpdaterLowerVersion());
  ASSERT_NO_FATAL_FAILURE(SetupFakeUpdaterHigherVersion());
#endif  // !BUILDFLAG(IS_MAC)

  ASSERT_NO_FATAL_FAILURE(SetLastChecked(base::Time::Now() - base::Minutes(1)));
  ASSERT_NO_FATAL_FAILURE(Install());

  {
    scoped_refptr<UpdateService> update_service =
#if BUILDFLAG(IS_WIN)
        CreateUpdateServiceProxyMojo(GetUpdaterScopeForTesting());
#else   // BUILDFLAG(IS_WIN)
        CreateUpdateServiceProxy(GetUpdaterScopeForTesting());
#endif  // BUILDFLAG(IS_WIN)
    base::RunLoop loop;
    update_service->GetUpdaterState(base::BindLambdaForTesting(
        [&](const UpdateService::UpdaterState& result) {
          EXPECT_EQ(result.active_version, kUpdaterVersion);

#if !BUILDFLAG(IS_MAC)
          std::vector<uint32_t> components =
              base::Version(kUpdaterVersion).components();
          const base::CheckedNumeric<uint32_t> new_version = components[0] + 1;
          ASSERT_TRUE(new_version.AssignIfValid(components.data()));

          EXPECT_THAT(result.inactive_versions,
                      testing::UnorderedElementsAre(
                          "100.0.0.0",
                          base::Version(std::move(components)).GetString()));
#endif  // !BUILDFLAG(IS_MAC)

          EXPECT_THAT(result.last_checked,
                      testing::AllOf(
                          testing::Lt(base::Time::Now()),
                          testing::Gt(base::Time::Now() - base::Minutes(2))));
          EXPECT_GE(base::Time::Now(), result.last_started);
          loop.Quit();
        }));
    loop.Run();
  }

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, GetPoliciesJson) {
  base::DictValue dict_policies;
  dict_policies.Set("autoupdatecheckperiodminutes",
                    base::Seconds(64800).InMinutes());
  dict_policies.Set("updatessuppressedstarthour", 15);
  dict_policies.Set("updatessuppressedstartmin", 0);
  dict_policies.Set("updatessuppresseddurationmin", 120);

  // Set app policy for `test1` to force install.
  dict_policies.Set("installtest1", 6);

  // Set app policy for `test2` to allow automatic updates only.
  dict_policies.Set("updatetest2", 3);
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));
  ASSERT_NO_FATAL_FAILURE(Install());

  {
    scoped_refptr<UpdateService> update_service =
#if BUILDFLAG(IS_WIN)
        CreateUpdateServiceProxyMojo(GetUpdaterScopeForTesting());
#else   // BUILDFLAG(IS_WIN)
        CreateUpdateServiceProxy(GetUpdaterScopeForTesting());
#endif  // BUILDFLAG(IS_WIN)
    base::test::TestFuture<const std::string&> policies_json;
    update_service->GetPoliciesJson(policies_json.GetCallback());
    ASSERT_TRUE(policies_json.Wait());
    const std::optional<base::Value> root = base::JSONReader::Read(
        policies_json.Get(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
    ASSERT_TRUE(root) << policies_json.Get();

    // Returns a matcher for a policy whose prevailing source,
    // `DictValuePolicy`, sets it to `value`.
    const auto set_by_dict_policy = [](const auto& value) {
      return testing::AllOf(
          json::HasKey("prevailingSource", "DictValuePolicy"),
          json::HasPath("valuesBySource.DictValuePolicy", value));
    };
    EXPECT_THAT(
        *root,
        testing::AllOf(
            json::HasPath("policiesByAppId.test1.Install",
                          set_by_dict_policy(6)),
            json::HasPath("policiesByAppId.test2.Update",
                          set_by_dict_policy(3)),
            json::HasPath("policiesByName.LastCheckPeriod",
                          set_by_dict_policy("64800000000")),
            json::HasPath("policiesByName.UpdatesSuppressed",
                          set_by_dict_policy(base::DictValue()
                                                 .Set("Duration", 120)
                                                 .Set("StartHour", 15)
                                                 .Set("StartMinute", 0)))));
  }

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateBadHash) {
  ASSERT_NO_FATAL_FAILURE(Install());
  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequenceBadHash(
      test_server, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), base::Version("1")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateErrorStatus) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));

  ScopedServer test_server(test_commands_);
  for (const char* app_response_status :
       {"noupdate", "error-internal", "error-hash", "error-osnotsupported",
        "error-hwnotsupported", "error-unsupportedprotocol"}) {
    ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
        GetUpdaterScopeForTesting(), test_server,
        {
            AppUpdateExpectation{
                .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
                .app_id = kApp1.appid,
                .from_version = kApp1.v1,
                .to_version = kApp1.v2,
                .crx_relative_path = GetInstallerPath(kApp1.v2_crx),
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .event_type = 0,
                .response_status = app_response_status},
        }));
    ASSERT_NO_FATAL_FAILURE(RunWake(0));
    ASSERT_TRUE(WaitForUpdaterExit());
    ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v1))
        << "App is unexpectedly updated with update check status: "
        << app_response_status;
    ASSERT_NO_FATAL_FAILURE(SetLastChecked(base::Time::Now() - base::Hours(9)))
        << "Failed to set last-checked to force next update check.";
  }

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateApp) {
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  base::Version v2("2");
  const std::string kInstallDataIndex("test_install_data_index");
  // Skip the download in this case, because it is already in cache from the
  // previous update sequence. A real update would use a different CRX for v2.
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, kInstallDataIndex,
      UpdateService::Priority::kForeground, v1, v2, false, true));
  ASSERT_NO_FATAL_FAILURE(Update(kAppId, kInstallDataIndex));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v2));
  ASSERT_NO_FATAL_FAILURE(ExpectLastChecked());
  ASSERT_NO_FATAL_FAILURE(ExpectLastStarted());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateAppXZ) {
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1, /*do_fault_injection=*/false,
      /*skip_download=*/false, base::Version(kUpdaterVersion),
      /*ping_app_matcher=*/std::nullopt, /*use_xz=*/true));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateApps) {
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.1"), v1));
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(
      test_server, kUpdaterAppId, base::Version(kUpdaterVersion),
      base::Version(kUpdaterVersion)));
  ASSERT_NO_FATAL_FAILURE(RunUpdateApps(0));

  base::Version v2("2");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground, v1, v2,
      false, true));
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(
      test_server, kUpdaterAppId, base::Version(kUpdaterVersion),
      base::Version(kUpdaterVersion)));
  ASSERT_NO_FATAL_FAILURE(RunUpdateApps(0));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v2));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SendPing) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }

  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const update_client::UpdateClient::PingParams ping_params{
      .event_type = update_client::protocol_request::kEventInstall,
      .result = 0,
      .error_code = 111,
      .extra_code1 = 222,
  };
  ASSERT_NO_FATAL_FAILURE(ExpectPingRequest(test_server, kAppId, ping_params));

  base::WaitableEvent ping_complete_event;
  base::ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::WithBaseSyncPrimitives()})
      ->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WaitableEvent& ping_complete_event,
                 const std::string& app_id,
                 const update_client::UpdateClient::PingParams& ping_params) {
                update_client::UpdateClientFactory(CreatePingConfigurator())
                    ->SendPing({.app_id = app_id,
                                .requires_network_encryption = false},
                               ping_params,
                               base::BindOnce(
                                   [](base::WaitableEvent& ping_complete_event,
                                      update_client::Error error) {
                                     ping_complete_event.Signal();
                                   },
                                   std::ref(ping_complete_event)));
              },
              std::ref(ping_complete_event), kAppId, ping_params));

  EXPECT_TRUE(ping_complete_event.TimedWait(TestTimeouts::action_timeout()));
}

#if BUILDFLAG(IS_WIN)
TEST_F(IntegrationTest, GZipUpdateResponses) {
  ScopedServer test_server(test_commands_);
  test_server.set_gzip_response(true);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  ExpectInstallEvent(test_server, kAppId);
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  base::Version v2("2");
  const std::string kInstallDataIndex("test_install_data_index");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, kInstallDataIndex,
      UpdateService::Priority::kForeground, v1, v2, false, true));
  ASSERT_NO_FATAL_FAILURE(Update(kAppId, kInstallDataIndex));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v2));
  ASSERT_NO_FATAL_FAILURE(ExpectLastChecked());
  ASSERT_NO_FATAL_FAILURE(ExpectLastStarted());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UpdateAppSucceedsEvenAfterDeletingInterfaces) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());

  const UpdaterScope scope = GetUpdaterScopeForTesting();
  ASSERT_TRUE(AreComInterfacesPresent(scope, true));
  ASSERT_TRUE(AreComInterfacesPresent(scope, false));
  // Delete IUpdaterXXX, used by `InstallApp` via `RegisterApp`.
  // Delete IUpdaterInternal, used by the `wake` task.
  {
    for (const IID& iid : [&scope]() -> std::vector<IID> {
           switch (scope) {
             case UpdaterScope::kUser:
               return {
                   __uuidof(IUpdaterUser),
                   __uuidof(IUpdaterCallbackUser),
                   __uuidof(IUpdaterInternalUser),
                   __uuidof(IUpdaterInternalCallbackUser),
               };
             case UpdaterScope::kSystem:
               return {
                   __uuidof(IUpdaterSystem),
                   __uuidof(IUpdaterCallbackSystem),
                   __uuidof(IUpdaterInternalSystem),
                   __uuidof(IUpdaterInternalCallbackSystem),
               };
           }
         }()) {
      LONG result =
          base::win::RegKey(UpdaterScopeToHKeyRoot(scope), L"", DELETE)
              .DeleteKey(GetComIidRegistryPath(iid).c_str());
      ASSERT_TRUE(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND);
    }
  }
  ASSERT_FALSE(AreComInterfacesPresent(scope, true));
  ASSERT_FALSE(AreComInterfacesPresent(scope, false));

  const std::string kAppId("test");
  ExpectInstallEvent(test_server, kAppId);
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  base::Version v2("2");
  const std::string kInstallDataIndex("test_install_data_index");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kAppId, kInstallDataIndex,
      UpdateService::Priority::kForeground, v1, v2, false, true));
  ASSERT_NO_FATAL_FAILURE(Update(kAppId, kInstallDataIndex));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v2));
  ASSERT_NO_FATAL_FAILURE(ExpectLastChecked());
  ASSERT_NO_FATAL_FAILURE(ExpectLastStarted());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationMetainstallerTest
    : public ::testing::WithParamInterface<std::string>,
      public IntegrationTest {
 protected:
  void SetUp() override {
    IntegrationTest::SetUp();
    test_server_ = std::make_unique<ScopedServer>(test_commands_);
  }

  void TearDown() override {
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  std::string appname() const { return GetParam(); }

  std::unique_ptr<ScopedServer> test_server_;
  static constexpr char kAppId[] = "test1";
};

INSTANTIATE_TEST_SUITE_P(IntegrationMetainstallerTestCases,
                         IntegrationMetainstallerTest,
                         ::testing::Values("&appname=MetainstallerUI%20Test",
                                           ""));

TEST_P(IntegrationMetainstallerTest, UIAndPings) {
  ASSERT_NO_FATAL_FAILURE(ExpectPingRequest(
      *test_server_, kUpdaterAppId,
      {
          .event_type = update_client::protocol_request::kEventInstall,
          .result = 0,
          .error_code = 73118,  // ExitCode::INVALID_OPTION
          .extra_code1 = 0,
      }));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/appname().empty(),
      /*tag=*/
      base::StrCat({"appguid=", kAppId, appname(), "&usagestats=0"}),
      /*child_window_text_to_find=*/appname().empty() ? "" : "INVALID_OPTION",
      /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/73118,
      /*additional_switches=*/{"invalid-switch"}));
}

class IntegrationMetainstallerLangTest
    : public ::testing::WithParamInterface<std::string>,
      public IntegrationTest {
 protected:
  void SetUp() override {
    IntegrationTest::SetUp();
    test_server_ = std::make_unique<ScopedServer>(test_commands_);
  }

  void TearDown() override {
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  std::string lang() const { return GetParam(); }

  std::unique_ptr<ScopedServer> test_server_;
  static constexpr char kAppId[] = "test1";
};

INSTANTIATE_TEST_SUITE_P(IntegrationMetainstallerLangTestCases,
                         IntegrationMetainstallerLangTest,
                         ::testing::Values("en", "de", "ar", "hi"));

TEST_P(IntegrationMetainstallerLangTest, Test) {
  ASSERT_NO_FATAL_FAILURE(ExpectPingRequest(
      *test_server_, kUpdaterAppId,
      {
          .event_type = update_client::protocol_request::kEventInstall,
          .result = 0,
          .error_code = 73118,  // ExitCode::INVALID_OPTION
          .extra_code1 = 0,
      }));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/false,
      /*tag=*/
      base::StrCat({"appguid=", kAppId, "&lang=", lang(), "&usagestats=0"}),
      /*child_window_text_to_find=*/
      base::WideToUTF8(GetLocalizedStringF(IDS_GENERIC_METAINSTALLER_ERROR_BASE,
                                           L"INVALID_OPTION",
                                           base::UTF8ToWide(lang()))),
      /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/73118,
      /*additional_switches=*/{"invalid-switch"}));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(IntegrationTest, NoCheckWhenLastCheckedRecently) {
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(SetLastChecked(base::Time::Now() - base::Minutes(5)));
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(test_server, "test");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, NoCheckWhenLastCheckedRecentlyPolicy) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  base::DictValue dict_policies;
  dict_policies.Set("autoupdatecheckperiodminutes", 60 * 18);
  ASSERT_NO_FATAL_FAILURE(SetLastChecked(base::Time::Now() - base::Hours(12)));
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));
  ExpectInstallEvent(test_server, "test");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, NoCheckWhenSuppressed) {
  ScopedServer test_server(test_commands_);
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  base::DictValue dict_policies;
  dict_policies.Set("updatessuppressedstarthour", (now.hour - 1 + 24) % 24);
  dict_policies.Set("updatessuppressedstartmin", 0);
  // Cover at least two hours past `now` so the suppression window stays active
  // even if the test starts near the end of an hour or crosses a DST jump.
  dict_policies.Set("updatessuppresseddurationmin", 240);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));
  ExpectInstallEvent(test_server, "test");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, InstallUpdaterAndApp) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  ASSERT_NO_FATAL_FAILURE(
      InstallUpdaterAndApp(kAppId, /*is_silent_install=*/true, "usagestats=1"));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

#if BUILDFLAG(IS_WIN)
  // TODO(crbug.com/445972566): call `ExpectCleanUpdateClientTempDirectories`
  // from `ExpectClean` for all integration tests once the older updater
  // versions are revised to a version higher than `142.0.7420.0`.
  ASSERT_NO_FATAL_FAILURE(
      ExpectCleanUpdateClientTempDirectories(GetUpdaterScopeForTesting()));
#endif  // BUILDFLAG(IS_WIN)

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, InstallUpdaterAndTwoApps) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const std::string kAppId2("test2");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&ap=foo&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());
  // The download is skipped because the CRX was cached when installing the
  // first app.
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId2, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1, false, true));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId2, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId2, "&ap=foo2&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId2, v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag(kAppId, "foo"));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag(kAppId2, "foo2"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// TODO(crbug.com/588180036): Run these tests on macOS and Linux once failed
// installs exit with an error there.
#if BUILDFLAG(IS_WIN)
// An install fails if the update server has no update for an app that isn't
// installed.
TEST_F(IntegrationTest, InstallUpdaterAndAppNoUpdate) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId = "test";
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kAppId));

  // The updater uninstalls itself, since it has no apps to manage.
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&usagestats=1"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/GOOPDATE_E_NO_UPDATE_RESPONSE));
  ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kAppId));
  ASSERT_TRUE(WaitForUpdaterExit());
}

// An install of an installed app succeeds if the update server has no update
// for it.
TEST_F(IntegrationTest, InstallUpdaterAndAppNoUpdateAppInstalled) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1));
  ASSERT_TRUE(WaitForUpdaterExit());

  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kApp1.appid, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kApp1.appid, "&usagestats=1"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/kErrorOk));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(IntegrationTest, ReferralId) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true, "referral=foobar&usagestats=1"));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

#if BUILDFLAG(IS_WIN)
  std::wstring referral_id;
  EXPECT_EQ(
      ERROR_SUCCESS,
      base::win::RegKey(UpdaterScopeToHKeyRoot(GetUpdaterScopeForTesting()),
                        GetAppClientStateKey(base::UTF8ToWide(kAppId)).c_str(),
                        Wow6432(KEY_READ))
          .ReadValue(kRegValueReferralId, &referral_id));
  EXPECT_EQ(referral_id, L"foobar");
#endif  // BUILDFLAG(IS_WIN)

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, ChangeTag) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&ap=foo&usagestats=1"})));
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({1}), v1, false, true));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&ap=foo2&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag(kAppId, "foo2"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SetTagRoundTrip) {
  ASSERT_NO_FATAL_FAILURE(Install());

  ASSERT_NO_FATAL_FAILURE(InstallApp("test"));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag("test", ""));

  ASSERT_NO_FATAL_FAILURE(SetAppTag("test", "abc"));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag("test", "abc"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if BUILDFLAG(IS_MAC)
TEST_F(IntegrationTest, XattrTagWriteRead) {
  base::ScopedTempFile tag_me;
  ASSERT_TRUE(tag_me.Create());
  EXPECT_TRUE(tagging::WriteTagStringToApplicationInstanceXattr(
      tag_me.path(),
      "brand=TEST&iid=TestInstallId&appguid=org.chromium.test&ap=example"));

  base::expected<tagging::TagArgs, tagging::ErrorCode> read_result =
      tagging::ReadTagFromApplicationInstanceXattr(tag_me.path());
  ASSERT_TRUE(read_result.has_value())
      << "couldn't read tag: " << read_result.error();

  EXPECT_EQ(read_result->brand_code, "TEST");
  EXPECT_EQ(read_result->installation_id, "TestInstallId");

  ASSERT_EQ(read_result->apps.size(), 1u);
  const tagging::AppArgs& app_args = read_result->apps[0];
  EXPECT_EQ(app_args.app_id, "org.chromium.test");
  EXPECT_EQ(app_args.ap, "example");
}

TEST_F(IntegrationTest, NoTagXattrRead) {
  base::ScopedTempFile dont_tag_me;
  ASSERT_TRUE(dont_tag_me.Create());
  base::expected<tagging::TagArgs, tagging::ErrorCode> read_result =
      tagging::ReadTagFromApplicationInstanceXattr(dont_tag_me.path());
  ASSERT_FALSE(read_result.has_value());
  EXPECT_EQ(read_result.error(), tagging::ErrorCode::kTagNotFound);
}

TEST_F(IntegrationTest, EmptyTagXattrRead) {
  base::ScopedTempFile tag_me;
  ASSERT_TRUE(tag_me.Create());
  EXPECT_TRUE(
      tagging::WriteTagStringToApplicationInstanceXattr(tag_me.path(), ""));

  base::expected<tagging::TagArgs, tagging::ErrorCode> read_result =
      tagging::ReadTagFromApplicationInstanceXattr(tag_me.path());

  ASSERT_FALSE(read_result.has_value());
  EXPECT_EQ(read_result.error(), tagging::ErrorCode::kTagNotFound);
}

TEST_F(IntegrationTest, NoXattrReadPath) {
  base::expected<tagging::TagArgs, tagging::ErrorCode> read_result =
      tagging::ReadTagFromApplicationInstanceXattr({});
  ASSERT_FALSE(read_result.has_value());
  EXPECT_EQ(read_result.error(), tagging::ErrorCode::kTagNotFound);
}

TEST_F(IntegrationTest, KSAdminXattrTagReadBrandSuccess) {
  ASSERT_NO_FATAL_FAILURE(Install());
  base::ScopedTempFile tag_me;
  ASSERT_TRUE(tag_me.Create());
  EXPECT_TRUE(tagging::WriteTagStringToApplicationInstanceXattr(
      tag_me.path(),
      "brand=TEST&iid=TestInstallId&appguid=org.chromium.test&ap=example"));
  ExpectKSAdminXattrBrand(false, tag_me.path(), "TEST");
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, KSAdminXattrTagReadNoBrandSuccess) {
  ASSERT_NO_FATAL_FAILURE(Install());
  base::ScopedTempFile tag_me_without_brand;
  ASSERT_TRUE(tag_me_without_brand.Create());
  EXPECT_TRUE(tagging::WriteTagStringToApplicationInstanceXattr(
      tag_me_without_brand.path(),
      "iid=TestInstallId&appguid=org.chromium.test&ap=example"));
  ExpectKSAdminXattrBrand(false, tag_me_without_brand.path(), "");
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, KSAdminXattrTagBrandNoXattrFailure) {
  ASSERT_NO_FATAL_FAILURE(Install());
  base::ScopedTempFile dont_tag_me;
  ASSERT_TRUE(dont_tag_me.Create());
  ExpectKSAdminXattrBrand(false, dont_tag_me.path(), std::nullopt);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif

TEST_F(IntegrationTest, InstallId) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), base::Version("1"),
      /*do_fault_injection=*/false, /*skip_download=*/false,
      base::Version(kUpdaterVersion),
      /*ping_app_matcher=*/json::HasKey("iid", "my_install_id")));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&iid=my_install_id"})));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationSansInstallIdTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTest {};

INSTANTIATE_TEST_SUITE_P(
    IntegrationSansInstallIdTestCases,
    IntegrationSansInstallIdTest,
    ::testing::ValuesIn(GetRealUpdaterLowerVersions("_sans_iid")));

TEST_P(IntegrationSansInstallIdTest, Test) {
  if (!GetParam().version.IsValid()) {
    GTEST_SKIP() << "Skipping test since the version for "
                 << GetParam().updater_setup_path << " is not valid";
  }

  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_TRUE(WaitForUpdaterExit());

  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");

  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), base::Version("1"), false, false,
      GetParam().version));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&iid=my_install_id"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/{},
      /*additional_switches=*/{}));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));

  // Cleanup by overinstalling the current version and uninstalling.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, MultipleWakesOneNetRequest) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // Only one sequence visible to the server despite multiple wakes.
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kUpdaterAppId));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, MultipleUpdateAllsMultipleNetRequests) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kUpdaterAppId));
  ASSERT_NO_FATAL_FAILURE(UpdateAll());
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, kUpdaterAppId));
  ASSERT_NO_FATAL_FAILURE(UpdateAll());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Tests `UpdateAll()` with several apps whose dict policies set a target
// channel, a target version prefix with rollback allowed, or disable updates.
// Each app's entry in the update check must carry only its own policies.
TEST_F(IntegrationTest, UpdateAllPerAppDictPolicies) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, kApp1.appid);
  ExpectInstallEvent(test_server, kApp2.appid);
  ExpectInstallEvent(test_server, kApp3.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp2, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp3, /*install_v1=*/true));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(
      base::DictValue()
          .Set("downloadpreference", "cacheable")
          .Set(base::StrCat({"targetchannel", kApp1.appid}), "beta")
          .Set(base::StrCat({"targetversionprefix", kApp1.appid}), "2.0.")
          .Set(base::StrCat({"rollbacktotargetversion", kApp1.appid}), 1)
          .Set(base::StrCat({"update", kApp2.appid}), kPolicyDisabled)
          .Set(base::StrCat({"targetchannel", kApp3.appid}), "canary")));

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      GetUpdaterScopeForTesting(), test_server,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp1.appid,
              .from_version = kApp1.v1,
              .to_version = kApp1.v2,
              .should_update = true,
              .allow_rollback = true,
              .target_version_prefix = "2.0.",
              .target_channel = "beta",
              .crx_relative_path = GetInstallerPath(kApp1.v2_crx)},
          AppUpdateExpectation{
              .args = kApp2.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp2.appid,
              .from_version = kApp2.v1,
              .to_version = kApp2.v2,
              .crx_relative_path = GetInstallerPath(kApp2.v2_crx),
              .update_disabled = true},
          AppUpdateExpectation{
              .args = kApp3.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp3.appid,
              .from_version = kApp3.v1,
              .to_version = kApp3.v2,
              .should_update = true,
              .target_channel = "canary",
              .crx_relative_path = GetInstallerPath(kApp3.v2_crx)},
      },
      /*request_matcher=*/json::HasKey("dlpref", "cacheable")));
  ASSERT_NO_FATAL_FAILURE(UpdateAll());
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp2.appid, kApp2.v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp3.appid, kApp3.v2));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp2.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp3.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationGetAppStatesTest : public ::testing::WithParamInterface<bool>,
                                    public IntegrationTest {
 public:
  bool UseLegacyInstallApp() const { return GetParam(); }

  void InstallAppId(const std::string& app_id) {
    if (UseLegacyInstallApp()) {
#if BUILDFLAG(IS_WIN)
      ASSERT_NO_FATAL_FAILURE(LegacyInstallApp(app_id));
#else
      FAIL();
#endif
    } else {
      ASSERT_NO_FATAL_FAILURE(InstallApp(app_id));
    }
  }
};

INSTANTIATE_TEST_SUITE_P(UseLegacyInstallApp,
                         IntegrationGetAppStatesTest,
#if BUILDFLAG(IS_WIN)
                         ::testing::Bool());
#else
                         ::testing::Values(false));
#endif

TEST_P(IntegrationGetAppStatesTest, Test) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  const base::Version v1("0.1");
  if (!UseLegacyInstallApp()) {
    ExpectInstallEvent(test_server, kAppId);
  }
  ASSERT_NO_FATAL_FAILURE(InstallAppId(kAppId));

  if (!UseLegacyInstallApp()) {
    ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));
  }

  base::DictValue expected_app_state;
  expected_app_state.Set("app_id", kAppId);
  expected_app_state.Set("version", v1.GetString());
  expected_app_state.Set("ap", "");
  expected_app_state.Set("brand_code", "");
  expected_app_state.Set("brand_path", "");
  expected_app_state.Set("ecp", "");
  expected_app_state.Set("cohort", "");
  base::DictValue expected_app_states;
  expected_app_states.Set(kAppId, std::move(expected_app_state));

  ASSERT_NO_FATAL_FAILURE(GetAppStates(expected_app_states));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, GetAppStates_AppIdsAlwaysLowercase) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  base::DictValue expected_app_states;
  for (const std::string appid :
       {"test1", "TEST2", "Test3", "TeSt4", "tEsT5"}) {
    const base::Version v1("0.1");
    ExpectInstallEvent(test_server, appid);
    ASSERT_NO_FATAL_FAILURE(InstallApp(appid));

    ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(appid, v1));

    base::DictValue expected_app_state;
    expected_app_state.Set("app_id", base::ToLowerASCII(appid));
    expected_app_state.Set("version", v1.GetString());
    expected_app_state.Set("ap", "");
    expected_app_state.Set("brand_code", "");
    expected_app_state.Set("brand_path", "");
    expected_app_state.Set("ecp", "");
    expected_app_state.Set("cohort", "");
    expected_app_states.Set(appid, std::move(expected_app_state));
  }

  ASSERT_NO_FATAL_FAILURE(GetAppStates(expected_app_states));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, InstallAppInvalidAppId) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(
      "invalid/appid", base::DictValue().Set("expect_failure", true)));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CreateCorrectAndIncorrectScopeProxies) {
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  const base::Version v1("0.1");
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      test_server, kAppId, UpdateService::Priority::kForeground, v1,
      base::Version("1")));

  // Proxy created with the correct scope.
  ASSERT_NO_FATAL_FAILURE(CheckForUpdate(kAppId));

  // Proxy created with the opposite scope.
  ASSERT_NO_FATAL_FAILURE(ExpectCheckForUpdateOppositeScopeFails(kAppId));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UnregisterUninstalledApp) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test2"));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(UninstallApp("test1"));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test2"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, UninstallIfMaxServerWakesBeforeRegistrationExceeded) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
}

TEST_F(IntegrationTest, UninstallUpdaterWhenAllAppsUninstalled) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(UninstallApp("test1"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
}

TEST_F(IntegrationTest, RotateLog) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(FillLog());
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectLogRotated());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if BUILDFLAG(CHROMIUM_BRANDING) || BUILDFLAG(GOOGLE_CHROME_BRANDING)

TEST_P(IntegrationLowerVersionTest, SelfUpdateFromOldReal) {
  ScopedServer test_server(test_commands_);

  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));

  // Trigger an old instance update check.
  ASSERT_NO_FATAL_FAILURE(ExpectSelfUpdateSequence(test_server));
  ASSERT_NO_FATAL_FAILURE(RunWakeActive(0));

  // Qualify the new instance.
  ExpectInstallEvent(test_server, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(test_server, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Activate the new instance. (It should not check itself for updates.)
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_P(IntegrationLowerVersionTest, UninstallIfUnusedSelfAndOldReal) {
  ScopedServer test_server(test_commands_);

  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));

  // Trigger an old instance update check.
  ASSERT_NO_FATAL_FAILURE(ExpectSelfUpdateSequence(test_server));
  ASSERT_NO_FATAL_FAILURE(RunWakeActive(0));

  // Qualify the new instance.
  ExpectInstallEvent(test_server, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(test_server, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Activate the new instance. (It should not check itself for updates.)
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Expect that the updater uninstalled itself and the lower version before
  // `test_server` tears down (`TearDown()` skips `ExpectClean()` on failure).
  ASSERT_NO_FATAL_FAILURE(ExpectClean());
}

// Tests that installing and uninstalling an old version of the updater from
// CIPD is possible.
TEST_P(IntegrationLowerVersionTest, InstallLowerVersion) {
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(Uninstall());

#if BUILDFLAG(IS_WIN)
  // This deletes a tree of empty subdirectories corresponding to the crash
  // handler of the lower version updater installed above. `Uninstall` runs
  // `updater --uninstall` from the out directory of the build, which attempts
  // to launch the `uninstall.cmd` script corresponding to this version of the
  // updater from the install directory. However, there is no such script
  // because this version was never installed, and the script is not found
  // there.
  ASSERT_NO_FATAL_FAILURE(DeleteUpdaterDirectory());
#endif  // IS_WIN
}

#endif  // BUILDFLAG(CHROMIUM_BRANDING) || BUILDFLAG(GOOGLE_CHROME_BRANDING)

TEST_F(IntegrationTest, MAYBE_UpdateServiceStress) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(StressUpdateService());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, IdleServerExits) {
#if BUILDFLAG(IS_WIN)
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "System server startup is complicated on Windows.";
  }
#endif
  ASSERT_NO_FATAL_FAILURE(EnterTestMode(
      GURL("http://localhost:1234"), GURL("http://localhost:1234"),
      /*app_logo_url=*/{}, /*event_logging_url=*/{}, base::Seconds(1)));
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(RunServer(kErrorIdle, true));
  ASSERT_NO_FATAL_FAILURE(RunServer(kErrorIdle, false));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SameVersionUpdate) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  const std::string app_id = "test-appid";
  ExpectInstallEvent(test_server, app_id);
  ASSERT_NO_FATAL_FAILURE(InstallApp(app_id));

  const std::string response = absl::StrFormat(
      ")]}'\n"
      R"({"response":{)"
      R"(  "protocol":"4.0",)"
      R"(  "apps":[)"
      R"(    {)"
      R"(      "appid":"%s",)"
      R"(      "status":"ok",)"
      R"(      "updatecheck":{)"
      R"(        "status":"noupdate")"
      R"(      })"
      R"(    })"
      R"(  ])"
      R"(}})",
      app_id.c_str());
  test_server.ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(json::HasApp(
           app_id, testing::AllOf(json::HasKey("updatecheck",
                                               base::DictValue().Set(
                                                   "sameversionupdate", true)),
                                  json::HasKey("version", "0.1"))))},
      response);
  ASSERT_NO_FATAL_FAILURE(CallServiceUpdate(
      app_id, "", UpdateService::PolicySameVersionUpdate::kAllowed));

  test_server.ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(json::HasApp(
           app_id,
           testing::AllOf(json::HasKey("updatecheck", base::DictValue()),
                          json::HasKey("version", "0.1"))))},
      response);
  ASSERT_NO_FATAL_FAILURE(CallServiceUpdate(
      app_id, "", UpdateService::PolicySameVersionUpdate::kNotAllowed));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, InstallDataIndex) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  const std::string app_id = "test-appid";
  const std::string install_data_index = "test-install-data-index";

  ExpectInstallEvent(test_server, app_id);
  ASSERT_NO_FATAL_FAILURE(InstallApp(app_id));

  const std::string response = absl::StrFormat(
      ")]}'\n"
      R"({"response":{)"
      R"(  "protocol":"4.0",)"
      R"(  "apps":[)"
      R"(    {)"
      R"(      "appid":"%s",)"
      R"(      "status":"ok",)"
      R"(      "updatecheck":{)"
      R"(        "status":"noupdate")"
      R"(      })"
      R"(    })"
      R"(  ])"
      R"(}})",
      app_id.c_str());

  test_server.ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(json::HasApp(
           app_id,
           json::HasKey("data", base::ListValue().Append(
                                    base::DictValue()
                                        .Set("index", install_data_index)
                                        .Set("name", "install")))))},
      response);

  ASSERT_NO_FATAL_FAILURE(
      CallServiceUpdate(app_id, install_data_index,
                        UpdateService::PolicySameVersionUpdate::kAllowed));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, MigrateLegacyUpdater) {
  ASSERT_NO_FATAL_FAILURE(SetupFakeLegacyUpdater());
#if BUILDFLAG(IS_WIN)
  ASSERT_NO_FATAL_FAILURE(RunFakeLegacyUpdater());
#endif  // BUILDFLAG(IS_WIN)
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdaterMigrated());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, RecoveryNoUpdater) {
  const std::string appid = "test1";
  const base::Version version("0.1");
  ASSERT_NO_FATAL_FAILURE(RunRecoveryComponent(appid, version));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(appid, version));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, RecoveryWithUpdater) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  const std::string appid = "test1";
  const base::Version version("0.1");
  ASSERT_NO_FATAL_FAILURE(RunRecoveryComponent(appid, version));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(appid, version));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, RecoveryNoAppId) {
  ASSERT_NO_FATAL_FAILURE(RunRecoveryComponent("", {}));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, RegisterApp) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());

  RegistrationRequest registration;
  registration.app_id = "e595682b-02d5-46d1-b7ab-90034bd6be0f";
  registration.brand_code = "TSBD";
  registration.brand_path = base::FilePath::FromUTF8Unsafe("/bp");
  registration.ap = "TestAp";
  registration.version = "11.22.33.44";
  registration.existence_checker_path = base::FilePath::FromUTF8Unsafe("/tmp");
  registration.cohort = "cohort_test";
  test_commands_->RegisterApp(registration);

  base::DictValue expected_app_state;
  expected_app_state.Set("app_id", "e595682b-02d5-46d1-b7ab-90034bd6be0f");
  expected_app_state.Set("brand_code", "TSBD");
  expected_app_state.Set("brand_path", "/bp");
  expected_app_state.Set("ap", "TestAp");
  expected_app_state.Set("version", "11.22.33.44");
  expected_app_state.Set("ecp", "/tmp");
#if BUILDFLAG(IS_POSIX)
  // Cohort is only communicated over IPC on POSIX. Refer to crbug.com/40283110.
  expected_app_state.Set("cohort", "cohort_test");
#endif
  base::DictValue expected_app_states;
  expected_app_states.Set("e595682b-02d5-46d1-b7ab-90034bd6be0f",
                          std::move(expected_app_state));
  ASSERT_NO_FATAL_FAILURE(GetAppStates(expected_app_states));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CrashUsageStatsEnabled) {
#if BUILDFLAG(IS_WIN) && defined(ADDRESS_SANITIZER)
  GTEST_SKIP() << "Crash tests disabled for Win ASAN.";
#else
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());

  ScopedServer test_server(test_commands_);
  const std::string response;
  test_server.ExpectOnce(
      {
          request::GetPathMatcher(
              absl::StrFormat(R"(%s\?product=%s&version=%s&guid=.*)",
                              test_server.crash_report_path().c_str(),
                              CRASH_PRODUCT_NAME, kUpdaterVersion)),
          request::GetHeaderMatcher({{"User-Agent", R"(Crashpad/.*)"}}),
          request::GetMultipartContentMatcher({
              {"guid", std::vector<std::string>({})},  // Crash guid.
              {"prod", std::vector<std::string>({CRASH_PRODUCT_NAME})},
              {"ver", std::vector<std::string>({kUpdaterVersion})},
              {"upload_file_minidump",  // Dump file name and its content.
               std::vector<std::string>(
                   {R"(filename=".*dmp")",
                    R"(Content-Type: application/octet-stream)", R"(MDMP)"})},
          }),
      },
      response);
  ExpectUninstallPing(test_server);
  RunCrashMe();
  ASSERT_TRUE(WaitForUpdaterExit());

  // Delete the dmp files generated by this test, so `ExpectNoCrashes` won't
  // complain at TearDown.
  std::optional<base::FilePath> database_path(
      GetCrashDatabasePath(GetUpdaterScopeForTesting()));
  if (database_path && base::PathExists(*database_path)) {
    base::FileEnumerator(*database_path, true, base::FileEnumerator::FILES,
                         FILE_PATH_LITERAL("*.dmp"),
                         base::FileEnumerator::FolderSearchPolicy::ALL)
        .ForEach([](const base::FilePath& name) {
          VLOG(0) << "Deleting file at: " << name;
          EXPECT_TRUE(base::DeleteFile(name));
        });
  }
  ASSERT_NO_FATAL_FAILURE(Uninstall());
#endif
}

TEST_F(IntegrationTest, CreatesUserReadablePrefs) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(
      ExpectUserReadable(GetInstallDirectory(GetUpdaterScopeForTesting())
                             ->AppendASCII("prefs.json")));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationTestDeviceManagement : public IntegrationTest {
 protected:
  void SetUp() override {
    if (IsSkipped()) {
      return;
    }
    IntegrationTest::SetUp();
    if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP();
    }
    test_server_ = std::make_unique<ScopedServer>(test_commands_);
    DMCleanup();
    UninstallEnterpriseCompanionApp();
    ASSERT_NO_FATAL_FAILURE(SetMachineManaged(true));
    ASSERT_TRUE(vapid_test_server_.Start());
    InstallEnterpriseCompanionAppOverrides(
        base::DictValue()
            .Set("crash_upload_url", test_server_->crash_upload_url().spec())
            .Set("dm_encrypted_reporting_url",
                 vapid_test_server_.base_url().spec())
            .Set("dm_realtime_reporting_url",
                 vapid_test_server_.base_url().spec())
            .Set("dm_server_url", test_server_->device_management_url().spec())
            .Set("event_logging_url", vapid_test_server_.base_url().spec()));
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    if (IsSystemInstall(GetUpdaterScopeForTesting())) {
      UninstallEnterpriseCompanionApp();
    }
    DMCleanup();
    IntegrationTest::TearDown();
  }

  void SetCloudPolicyOverridesPlatformPolicy() {
// Cloud policy overrides platform policy default, except on Windows.
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(ERROR_SUCCESS,
              base::win::RegKey(HKEY_LOCAL_MACHINE, UPDATER_POLICIES_KEY,
                                Wow6432(KEY_WRITE))
                  .WriteValue(L"CloudPolicyOverridesPlatformPolicy", 1));
#endif  // BUILDFLAG(IS_WIN)
  }

  std::unique_ptr<ScopedServer> test_server_;

  // A test server that is not configured with any expectations or interesting
  // responses. This is useful for providing addresses to the enterprise
  // companion app for interactions not intended to be covered by these tests.
  net::test_server::EmbeddedTestServer vapid_test_server_;
  static constexpr char kEnrollmentToken[] =
      "00001111-beef-f00d-2222-333344445555";
  static constexpr char kDMToken[] = "integration-dm-token";

#if BUILDFLAG(IS_WIN)
  static constexpr char kGlobalPolicyKey[] = "";
#else
  static constexpr char kGlobalPolicyKey[] = "global";
#endif  // BUILDFLAG(IS_WIN)
};

// Tests the setup and teardown of the fixture.
TEST_F(IntegrationTestDeviceManagement, Nothing) {}

TEST_F(IntegrationTestDeviceManagement, PolicyFetchBeforeInstall) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  DMPushEnrollmentToken(kEnrollmentToken);

  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken, [&] {
    OmahaSettingsClientProto omaha_settings;
    omaha_settings.set_install_default(
        enterprise_management::INSTALL_DEFAULT_DISABLED);
    omaha_settings.set_download_preference("not-cacheable");
    omaha_settings.set_proxy_mode("system");
    omaha_settings.set_proxy_server("test.proxy.server");
    ApplicationSettings app;
    app.set_app_guid(kApp1.appid);
    app.set_update(enterprise_management::AUTOMATIC_UPDATES_ONLY);
    app.set_target_version_prefix("0.1");
    app.set_rollback_to_target_version(
        enterprise_management::ROLLBACK_TO_TARGET_VERSION_ENABLED);
    omaha_settings.mutable_application_settings()->Add(std::move(app));
    return omaha_settings;
  }());
  ExpectUpdateCheckRequest(*test_server_);
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  scoped_refptr<device_management_storage::DMStorage> dm_storage =
      device_management_storage::GetDefaultDMStorage();
  ASSERT_NE(dm_storage, nullptr);
  std::optional<OmahaSettingsClientProto> omaha_policy =
      GetOmahaPolicySettings(dm_storage);
  ASSERT_TRUE(omaha_policy);
  EXPECT_EQ(omaha_policy->download_preference(), "not-cacheable");
  EXPECT_EQ(omaha_policy->proxy_mode(), "system");
  EXPECT_EQ(omaha_policy->proxy_server(), "test.proxy.server");
  ASSERT_GT(omaha_policy->application_settings_size(), 0);
  const ApplicationSettings& app_policy =
      omaha_policy->application_settings()[0];
  EXPECT_EQ(app_policy.app_guid(), kApp1.appid);
  EXPECT_EQ(app_policy.update(), enterprise_management::AUTOMATIC_UPDATES_ONLY);
  EXPECT_EQ(app_policy.target_version_prefix(), "0.1");
  EXPECT_EQ(app_policy.rollback_to_target_version(),
            enterprise_management::ROLLBACK_TO_TARGET_VERSION_ENABLED);
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement,
       PolicyFetchFailedButAppInstalledAnyway) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_);
  ExpectDeviceManagementRequest(*test_server_, "register_policy_agent",
                                "GoogleEnrollmentToken", kEnrollmentToken,
                                net::HTTP_INTERNAL_SERVER_ERROR,
                                [] { return "Test server error"; }());

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
              .app_id = kApp1.appid,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kApp1.v1,
              .is_install = true,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp1.v1_crx)},
      }));
  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement, PolicyFetchFailedButAppUpdatedAnyway) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));
  ExpectAppInstalled(kApp1.appid, kApp1.v1);

  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_);
  ExpectDeviceManagementRequest(*test_server_, "register_policy_agent",
                                "GoogleEnrollmentToken", kEnrollmentToken,
                                net::HTTP_INTERNAL_SERVER_ERROR,
                                [] { return "Test server error"; }());

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {AppUpdateExpectation{
          .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
          .app_id = kApp1.appid,
          .from_version = kApp1.v1,
          .to_version = kApp1.v2,
          .should_update = true,
          .crx_relative_path = GetInstallerPath(kApp1.v2_crx)}}));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kApp1.appid, kApp1.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement, AppInstall) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  OmahaSettingsClientProto omaha_settings;
  omaha_settings.set_install_default(
      enterprise_management::INSTALL_DEFAULT_DISABLED);
  ApplicationSettings app;
  app.set_app_guid(kApp1.appid);
  app.set_install(enterprise_management::INSTALL_ENABLED);
  omaha_settings.mutable_application_settings()->Add(std::move(app));

  DMPushEnrollmentToken(kEnrollmentToken);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
              .app_id = kApp1.appid,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kApp1.v1,
              .is_install = true,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp1.v1_crx)},
      }));

  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kApp1.appid));

  ExpectDeviceManagementPolicyFetchRequest(
      *test_server_, kDMToken, omaha_settings, /*first_request=*/false);
  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kApp2.appid));

  // Repeat App2 installation again.
  ExpectDeviceManagementPolicyFetchRequest(
      *test_server_, kDMToken, omaha_settings, /*first_request=*/false);
  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kApp2.appid));

  ExpectAppInstalled(kApp1.appid, kApp1.v1);
  ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kApp2.appid));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement, ForceInstall) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  DMPushEnrollmentToken(kEnrollmentToken);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken, [&] {
    // Force-install app1, enable install app2.
    OmahaSettingsClientProto omaha_settings;
    omaha_settings.set_install_default(
        enterprise_management::INSTALL_DEFAULT_DISABLED);
    ApplicationSettings app1;
    app1.set_app_guid(kApp1.appid);
    app1.set_install(enterprise_management::INSTALL_FORCED);
    omaha_settings.mutable_application_settings()->Add(std::move(app1));
    ApplicationSettings app2;
    app2.set_app_guid(kApp2.appid);
    app2.set_install(enterprise_management::INSTALL_ENABLED);
    omaha_settings.mutable_application_settings()->Add(std::move(app2));
    return omaha_settings;
  }());
  ExpectUpdateCheckRequest(*test_server_);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
              .app_id = kApp1.appid,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kApp1.v1,
              .is_install = true,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp1.v1_crx)},
      }));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ExpectAppInstalled(kApp1.appid, kApp1.v1);
  ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kApp2.appid));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement, QualifyUpdaterWhenUpdateDisabled) {
#if BUILDFLAG(IS_WIN)
  // TODO(crbug.com/579543435): Remove once `old_updater` is rolled; see
  // `GetRealUpdaterLowerVersions()`.
  if (GetRealUpdaterLowerVersions().empty()) {
    GTEST_SKIP();
  }
#endif
  // This test depends on the companion app to provide CBCM policies. On macOS
  // the companion app requires a valid ksadmin to install, which the fake
  // updater does not provide.
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(
      GetRealUpdaterLowerVersions().back().updater_setup_path));
  // Install an app to ensure that when the real updater is overinstalled, it
  // does not uninstall all updaters due to appearing unused.
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));

  OmahaSettingsClientProto omaha_settings;
  omaha_settings.set_update_default(enterprise_management::UPDATES_DISABLED);
  omaha_settings.set_cloud_policy_overrides_platform_policy(true);

  // Disable global update via CBCM.
  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectInstallEvent(*test_server_, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(*test_server_, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Verify the new instance is qualified and activated itself.
  ExpectDeviceManagementPolicyFetchRequest(
      *test_server_, kDMToken, omaha_settings, /*first_request=*/false);
  test_server_->ExpectOnce(
      {request::GetUpdaterUserAgentMatcher(),
       request::GetJSONContentMatcher(json::HasApp(kUpdaterAppId))},
      ")]}'\n");
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement,
       QualifyUpdaterWhenNextCheckDelayIsZero) {
#if BUILDFLAG(IS_WIN)
  // TODO(crbug.com/579543435): Remove once `old_updater` is rolled; see
  // `GetRealUpdaterLowerVersions()`.
  if (GetRealUpdaterLowerVersions().empty()) {
    GTEST_SKIP();
  }
#endif
  // This test depends on the companion app to provide CBCM policies. On macOS
  // the companion app requires a valid ksadmin to install, which the fake
  // updater does not provide.
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(
      GetRealUpdaterLowerVersions().back().updater_setup_path));
  // Install an app to ensure that when the real updater is overinstalled, it
  // does not uninstall all updaters due to appearing unused.
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionNotActive(kUpdaterVersion));

  OmahaSettingsClientProto omaha_settings;
  omaha_settings.set_auto_update_check_period_minutes(0);
  omaha_settings.set_cloud_policy_overrides_platform_policy(true);

  // Set update check period to zero via CBCM.
  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectInstallEvent(*test_server_, kQualificationAppId);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);
  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateSequence(*test_server_, kQualificationAppId, "",
                           UpdateService::Priority::kBackground,
                           base::Version("0.1"), base::Version("0.2")));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Verify the new instance is qualified and activated itself.
  ExpectDeviceManagementPolicyFetchRequest(
      *test_server_, kDMToken, omaha_settings, /*first_request=*/false);
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// During the updater's installation and periodic tasks, the enterprise
// companion app should not be installed if the device is not cloud managed.
TEST_F(IntegrationTestDeviceManagement, FetchPolicy_SkipCompanionAppInstall) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectEnterpriseCompanionAppNotInstalled());

  ExpectUpdateCheckRequest(*test_server_);
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectEnterpriseCompanionAppNotInstalled());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if !defined(ADDRESS_SANITIZER)
TEST_F(IntegrationTestDeviceManagement,
       UninstallCompanionAppWhenUninstallUpdater) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      *test_server_, kApp1.appid, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), kApp1.v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kApp1.appid, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kApp1.appid, "&usagestats=1"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/{},
      /*additional_switches=*/{}));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(InstallEnterpriseCompanionApp());

  // Uninstall ping for the app.
  ASSERT_NO_FATAL_FAILURE(ExpectAppUninstallPing(*test_server_, kApp1.appid));
  // Expect an update check and then the uninstall ping for the updater itself.
  ExpectUpdateCheckRequest(*test_server_);
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectEnterpriseCompanionAppNotInstalled());
}
#endif

#if BUILDFLAG(IS_WIN)
// An installer tagged with "etoken" fails to install, and neither stores the
// enrollment token nor registers with the device management server.
TEST_F(IntegrationTestDeviceManagement, EnrollmentTokenTagFailsInstall) {
  ASSERT_NO_FATAL_FAILURE(ExpectPingRequest(
      *test_server_, kUpdaterAppId,
      {
          .event_type = update_client::protocol_request::kEventInstall,
          .result = update_client::protocol_request::kEventResultError,
          .error_code = kErrorTagParsing,
      }));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kApp1.appid, /*is_silent_install=*/true,
      base::StrCat({"etoken=", kEnrollmentToken, "&appguid=", kApp1.appid,
                    "&usagestats=1"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/kErrorTagParsing,
      /*additional_switches=*/{}));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kApp1.appid));
  EXPECT_FALSE(base::win::RegKey(HKEY_LOCAL_MACHINE,
                                 GetAppClientsKey(kUpdaterAppId).c_str(),
                                 Wow6432(KEY_QUERY_VALUE))
                   .HasValue(kRegValueCloudManagementEnrollmentToken));

  // The updater is not installed, so `Uninstall()` can't clean up the files
  // that the failed install left in the versioned install directory, such as
  // the Crashpad database. Uninstalling would also recreate them.
  PrintLog();
  CopyLog();
  Clean();
}

// This test depends on platform policy overriding cloud policy, which is not
// the default on POSIX. Therefore, this test is Windows only.
TEST_F(IntegrationTestDeviceManagement, AppUpdateConflictPolicies) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ExpectInstallEvent(*test_server_, kApp2.appid);
  ExpectInstallEvent(*test_server_, kApp3.appid);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp2, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp3, /*install_v1=*/true));

  base::DictValue policies;
  policies.Set(kApp2.appid, base::DictValue().Set("Update", kPolicyEnabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  // Cloud policy sets update default to disabled, app1 to auto-update, and
  // app2 to manual-update.
  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  OmahaSettingsClientProto omaha_settings;
  omaha_settings.set_update_default(enterprise_management::UPDATES_DISABLED);
  ApplicationSettings app1;
  app1.set_app_guid(kApp1.appid);
  app1.set_update(enterprise_management::AUTOMATIC_UPDATES_ONLY);
  omaha_settings.mutable_application_settings()->Add(std::move(app1));
  ApplicationSettings app2;
  app2.set_app_guid(kApp2.appid);
  app2.set_update(enterprise_management::MANUAL_UPDATES_ONLY);
  omaha_settings.mutable_application_settings()->Add(std::move(app2));
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp1.appid,
              .from_version = kApp1.v1,
              .to_version = kApp1.v2,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp1.v2_crx)},
          AppUpdateExpectation{
              .args = kApp2.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp2.appid,
              .from_version = kApp2.v1,
              .to_version = kApp2.v2,
              .should_update = true,
              .crx_relative_path = GetInstallerPath(kApp2.v2_crx)},
          AppUpdateExpectation{
              .args = kApp3.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp3.appid,
              .from_version = kApp3.v1,
              .to_version = kApp3.v2,
              .crx_relative_path = GetInstallerPath(kApp3.v2_crx),
              .update_disabled = true},
      }));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp2.appid, kApp2.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp3.appid, kApp3.v1));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp2.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp3.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestDeviceManagement, IPolicyStatus) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));

  base::DictValue policies;
  policies.Set(kApp2.appid, base::DictValue().Set("Update", kPolicyEnabled));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));
  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  OmahaSettingsClientProto omaha_settings;
  omaha_settings.set_download_preference("cacheable");
  omaha_settings.set_update_default(enterprise_management::UPDATES_DISABLED);
  omaha_settings.set_cloud_policy_overrides_platform_policy(true);
  ApplicationSettings app1;
  app1.set_app_guid(kApp1.appid);
  app1.set_target_channel("stable");
  app1.set_update(enterprise_management::AUTOMATIC_UPDATES_ONLY);
  app1.set_rollback_to_target_version(
      enterprise_management::ROLLBACK_TO_TARGET_VERSION_ENABLED);
  app1.set_target_version_prefix("2.0.");
  omaha_settings.mutable_application_settings()->Add(std::move(app1));
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp1.appid,
              .from_version = kApp1.v1,
              .to_version = kApp1.v2,
              .should_update = true,
              .allow_rollback = true,
              .target_version_prefix = "2.0.",
              .target_channel = "stable",
              .crx_relative_path = GetInstallerPath(kApp1.v2_crx)},
      }));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v2));

  {
    const bool is_system_install = IsSystemInstall(GetUpdaterScopeForTesting());
    base::win::AssertComInitialized();
    Microsoft::WRL::ComPtr<IUnknown> unknown;
    ASSERT_HRESULT_SUCCEEDED(
        ::CoCreateInstance(is_system_install ? CLSID_PolicyStatusSystemClass
                                             : CLSID_PolicyStatusUserClass,
                           nullptr, CLSCTX_ALL, IID_PPV_ARGS(&unknown)));

    const base::win::ScopedBstr app_id(base::UTF8ToWide(kApp1.appid));
    Microsoft::WRL::ComPtr<IPolicyStatus4> policy_status;
    ASSERT_TRUE(SUCCEEDED(unknown.CopyTo(is_system_install
                                             ? __uuidof(IPolicyStatus4System)
                                             : __uuidof(IPolicyStatus4User),
                                         IID_PPV_ARGS_Helper(&policy_status))));
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(
          policy_status->get_downloadPreferenceGroupPolicy(&policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"cacheable",
                               VARIANT_FALSE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(
          policy_status->get_cloudPolicyOverridesPlatformPolicy(&policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"true",
                               VARIANT_FALSE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(policy_status->get_effectivePolicyForAppInstalls(
          app_id.Get(), &policy));
      ExpectPolicyStatusValues(policy, L"Default", L"1", VARIANT_FALSE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(policy_status->get_effectivePolicyForAppUpdates(
          app_id.Get(), &policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"3",
                               VARIANT_TRUE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(
          policy_status->get_targetChannel(app_id.Get(), &policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"stable",
                               VARIANT_FALSE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(
          policy_status->get_isRollbackToTargetVersionAllowed(app_id.Get(),
                                                              &policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"true",
                               VARIANT_TRUE);
    }
    {
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(
          policy_status->get_targetVersionPrefix(app_id.Get(), &policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"2.0.",
                               VARIANT_FALSE);
    }
    {
      const base::win::ScopedBstr app_id2(base::UTF8ToWide(kApp2.appid));
      Microsoft::WRL::ComPtr<IPolicyStatusValue> policy;
      EXPECT_HRESULT_SUCCEEDED(policy_status->get_effectivePolicyForAppUpdates(
          app_id2.Get(), &policy));
      ExpectPolicyStatusValues(policy, L"Device Management", L"0",
                               VARIANT_TRUE);
    }
  }
  ASSERT_TRUE(WaitForUpdaterExit());

  // Uninstall
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(IS_WIN)

class IntegrationTestCloudPolicyOverridesPlatformPolicy
    : public ::testing::WithParamInterface<bool>,
      public IntegrationTestDeviceManagement {};

TEST_P(IntegrationTestCloudPolicyOverridesPlatformPolicy, UseCloudPolicy) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install(/*switches=*/{}));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ExpectInstallEvent(*test_server_, kApp2.appid);
  ExpectInstallEvent(*test_server_, kApp3.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp2, /*install_v1=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp3, /*install_v1=*/true));

  base::DictValue policies;
  policies.Set(kGlobalPolicyKey, base::DictValue()
                                     .Set("UpdateDefault", kPolicyDisabled)
                                     .Set("DownloadPreference", "cacheable"));
  policies.Set(kApp1.appid, base::DictValue()
                                .Set("Update", kPolicyDisabled)
                                .Set("TargetChannel", "beta"));
  policies.Set(kApp2.appid, base::DictValue().Set("Update", kPolicyEnabled));
  policies.Set(kApp3.appid, base::DictValue()
                                .Set("Update", kPolicyEnabled)
                                .Set("TargetChannel", "canary"));
  ASSERT_NO_FATAL_FAILURE(SetPlatformPolicies(policies));

  // Overrides app1 to auto-update, app2 to manual-update with cloud policy.
  DMPushEnrollmentToken(kEnrollmentToken);
  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  OmahaSettingsClientProto omaha_settings;
  ApplicationSettings app1;
  app1.set_app_guid(kApp1.appid);
  app1.set_update(enterprise_management::AUTOMATIC_UPDATES_ONLY);
  app1.set_target_channel("beta_canary");
  omaha_settings.mutable_application_settings()->Add(std::move(app1));
  ApplicationSettings app2;
  app2.set_app_guid(kApp2.appid);
  app2.set_update(enterprise_management::MANUAL_UPDATES_ONLY);
  omaha_settings.mutable_application_settings()->Add(std::move(app2));
  if (GetParam()) {
    omaha_settings.set_cloud_policy_overrides_platform_policy(true);
  } else {
    ASSERT_NO_FATAL_FAILURE(SetCloudPolicyOverridesPlatformPolicy());
  }

  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp1.appid,
              .from_version = kApp1.v1,
              .to_version = kApp1.v2,
              .should_update = true,
              .target_channel = "beta_canary",
              .crx_relative_path = GetInstallerPath(kApp1.v2_crx)},
          AppUpdateExpectation{
              .args = kApp2.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp2.appid,
              .from_version = kApp2.v1,
              .to_version = kApp2.v1,
              .crx_relative_path = GetInstallerPath(kApp2.v2_crx),
              .update_disabled = true},
          AppUpdateExpectation{
              .args = kApp3.GetInstallCommandLineArgs(/*install_v1=*/false),
              .app_id = kApp3.appid,
              .from_version = kApp3.v1,
              .to_version = kApp3.v2,
              .should_update = true,
              .target_channel = "canary",
              .crx_relative_path = GetInstallerPath(kApp3.v2_crx)},
      },
      /*request_matcher=*/json::HasKey("dlpref", "cacheable")));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp2.appid, kApp2.v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp3.appid, kApp3.v2));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp2.appid));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp3.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

INSTANTIATE_TEST_SUITE_P(
    IntegrationTestCloudPolicyOverridesPlatformPolicyTestCases,
    IntegrationTestCloudPolicyOverridesPlatformPolicy,
    ::testing::Bool());

TEST_F(IntegrationTestDeviceManagement, RollbackToTargetVersion) {
  constexpr char kTargetVersionPrefix[] = "1.0.";
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kApp1.appid);
  ASSERT_NO_FATAL_FAILURE(InstallTestApp(kApp1, /*install_v1=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v2));

  ASSERT_NO_FATAL_FAILURE(
      ExpectEnterpriseCompanionAppOTAInstallSequence(*test_server_));

  DMPushEnrollmentToken(kEnrollmentToken);
  ExpectDeviceManagementRegistrationRequest(*test_server_, kEnrollmentToken,
                                            kDMToken);
  OmahaSettingsClientProto omaha_settings;
  ApplicationSettings app;
  app.set_app_guid(kApp1.appid);
  app.set_target_version_prefix(kTargetVersionPrefix);
  app.set_rollback_to_target_version(
      enterprise_management::ROLLBACK_TO_TARGET_VERSION_ENABLED);
  omaha_settings.mutable_application_settings()->Add(std::move(app));
  ExpectDeviceManagementPolicyFetchRequest(*test_server_, kDMToken,
                                           omaha_settings);

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {AppUpdateExpectation{
          .args = kApp1.GetInstallCommandLineArgs(/*install_v1=*/true),
          .app_id = kApp1.appid,
          .from_version = kApp1.v2,
          .to_version = kApp1.v1,
          .should_update = true,
          .allow_rollback = true,
          .target_version_prefix = kTargetVersionPrefix,
          .crx_relative_path = GetInstallerPath(kApp1.v1_crx)}}));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kApp1.appid, kApp1.v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Tests that interact with state in both system and user updater configuration
// are run as part of the system-scope tests.
class IntegrationTestUserInSystem : public IntegrationTest {
 protected:
  void SetUp() override {
    if (SkipTest()) {
      GTEST_SKIP() << "The test is skipped in this configuration";
    }

    IntegrationTest::SetUp();

    // Test mode is entered for both updaters below.
    test_server_ = std::make_unique<ScopedServer>();
    for (auto commands : {test_commands_, user_test_commands_}) {
      commands->EnterTestMode(
          test_server_->update_url(), test_server_->crash_upload_url(),
          /*app_logo_url=*/{},
          /*event_logging_url=*/{}, base::Minutes(5), base::Seconds(2),
          /*event_logging_permission_provider=*/std::nullopt);
    }
  }

  void TearDown() override {
    if (SkipTest()) {
      return;
    }
    IntegrationTest::TearDown();
  }

  void InstallUserUpdater() { user_test_commands_->Install(base::ListValue()); }

  void UninstallUserUpdater() {
    const bool exited = WaitForUpdaterExit();
    ExpectNoCrashes();
    PrintUserLog();
    CopyUserLog();
    ASSERT_TRUE(exited);
    user_test_commands_->Uninstall();
    ASSERT_TRUE(WaitForUpdaterExit());
  }

  void ExpectUserUpdaterInstalled() { user_test_commands_->ExpectInstalled(); }

  void InstallUserApp(const std::string& app_id, const base::Version& version) {
    user_test_commands_->InstallApp(app_id, version);
  }

  void ExpectUserAppVersion(const std::string& app_id,
                            const base::Version& version) {
    user_test_commands_->ExpectAppVersion(app_id, version);
  }

  void SetUserAppExistenceCheckerPath(const std::string& app_id,
                                      const base::FilePath& path) {
    user_test_commands_->SetExistenceCheckerPath(app_id, path);
  }

  void SetUserAppTag(const std::string& app_id, const std::string& tag) {
    user_test_commands_->SetAppTag(app_id, tag);
  }

  void ExpectUserAppTag(const std::string& app_id, const std::string& tag) {
    user_test_commands_->ExpectAppTag(app_id, tag);
  }

  void PrintUserLog() { user_test_commands_->PrintLog(); }

  void CopyUserLog() { user_test_commands_->CopyLog("user"); }

  // Expects the user updater's uninstall ping.
  void ExpectUserUninstallPing(ScopedServer& test_server,
                               std::optional<GURL> target_url = {}) {
    user_test_commands_->ExpectPing(
        test_server, kUpdaterAppId,
        update_client::protocol_request::kEventUninstall, target_url);
  }

#if BUILDFLAG(IS_MAC)
  void ExpectUserCRURegistrationChecksForUpdate(
      const std::string& app_id,
      const base::FilePath& xc_path,
      const std::string& expected_version) {
    user_test_commands_->ExpectCRURegistrationChecksForUpdate(app_id, xc_path,
                                                              expected_version);
  }
#endif  // BUILDFLAG(IS_MAC)

  void ExpectUserInstallSequence(ScopedServer& test_server,
                                 const std::string& app_id,
                                 const std::string& install_data_index,
                                 UpdateService::Priority priority,
                                 const base::Version& from_version,
                                 const base::Version& to_version) {
    user_test_commands_->ExpectInstallSequence(
        test_server, app_id, install_data_index, priority, from_version,
        to_version,
        /*do_fault_injection=*/false,
        /*skip_download=*/false,
        /*updater_version=*/base::Version(kUpdaterVersion),
        /*ping_app_matcher=*/std::nullopt);
  }

  void InstallUserUpdaterAndApp(
      const std::string& app_id,
      const bool is_silent_install,
      const std::string& tag,
      const std::string& child_window_text_to_find = {},
      const bool always_launch_cmd = false,
      const bool verify_app_logo_loaded = false) {
    user_test_commands_->InstallUpdaterAndApp(
        app_id, is_silent_install, tag, child_window_text_to_find,
        always_launch_cmd, verify_app_logo_loaded,
        /*wait_for_the_installer=*/true,
        /*expected_exit_code=*/{},
        /*additional_switches=*/{}, /*updater_path=*/GetSetupExecutablePath());
  }

  scoped_refptr<IntegrationTestCommands> user_test_commands_ =
      CreateIntegrationTestCommandsUser(UpdaterScope::kUser);
  std::unique_ptr<ScopedServer> test_server_;

 private:
  // Even though the updater itself supports installing per-user applications at
  // high integrity, most of the tests in the `IntegrationTestUserInSystem` test
  // suite cannot run on Windows with UAC on, because the integration test
  // driver does not fully support installing per-user applications at high
  // integrity. For instance, it functions as a COM client running at high
  // integrity to create the user updater COM server, which is not supported on
  // Windows with UAC on.
  bool SkipTest() const {
    return !IsSystemInstall(GetUpdaterScopeForTesting()) ||
           (WrongUser(UpdaterScope::kUser) &&
            (GetTestName() !=
             "IntegrationTestUserInSystem.ElevatedInstallOfUserUpdaterAndApp"));
  }
};

// Tests the updater's functionality of installing per-user applications at high
// integrity. This test uses integration test driver APIs that support
// installing per-user applications at high integrity. For instance, it runs
// `UpdaterSetup --install --app-id=test` and `UpdaterSetup --uninstall`
// elevated via the command line, so that it directly uses the updater's
// functionality of de-elevating.
TEST_F(IntegrationTestUserInSystem, ElevatedInstallOfUserUpdaterAndApp) {
  const std::string kAppId("test");
  const base::Version v1("1");
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectUserInstallSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  ASSERT_NO_FATAL_FAILURE(InstallUserUpdaterAndApp(
      kAppId, /*is_silent_install=*/true, "usagestats=1"));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectUserAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUserUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
}

TEST_F(IntegrationTestUserInSystem, TagNonInterference) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());

  ExpectInstallEvent(*test_server_, "test_app");
  base::Version v("1.0.0.0");
  ASSERT_NO_FATAL_FAILURE(InstallApp("test_app", v));
  ExpectAppVersion("test_app", v);
  ExpectAppTag("test_app", "");
  ExpectInstallEvent(*test_server_, "test_app");
  ASSERT_NO_FATAL_FAILURE(InstallUserApp("test_app", v));
  ExpectUserAppVersion("test_app", v);
  ExpectUserAppTag("test_app", "");

  ASSERT_NO_FATAL_FAILURE(SetAppTag("test_app", "system"));
  ExpectAppTag("test_app", "system");
  ExpectUserAppTag("test_app", "");
  ASSERT_NO_FATAL_FAILURE(SetUserAppTag("test_app", "user"));
  ExpectUserAppTag("test_app", "user");
  ExpectAppTag("test_app", "system");

  ExpectUninstallPing(*test_server_);
  Uninstall();
  ExpectUserUninstallPing(*test_server_);
  UninstallUserUpdater();
}

// macOS specific tests.
#if BUILDFLAG(IS_MAC)

// The CRURegistration library exists only on macOS. It runs ksadmin. It should
// not find ksadmin before the updater is installed or after it is uninstalled,
// but should find the scope-suitable ksadmin while the updater is installed.
TEST_F(IntegrationTest, CRURegistrationFindKSAdmin) {
  EXPECT_NO_FATAL_FAILURE(ExpectCRURegistrationCannotFindKSAdmin())
      << "ksadmin found before first installation.";
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  EXPECT_NO_FATAL_FAILURE(
      ExpectCRURegistrationFindsKSAdmin(GetUpdaterScopeForTesting()));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
  EXPECT_NO_FATAL_FAILURE(ExpectCRURegistrationCannotFindKSAdmin())
      << "ksadmin found after uninstall.";
}

TEST_F(IntegrationTest, CRURegistrationCannotGetTagWithoutUpdater) {
  base::ScopedTempFile xc_path;
  ASSERT_TRUE(xc_path.Create());
  EXPECT_NO_FATAL_FAILURE(
      ExpectCRURegistrationCannotFetchTag(kApp1.appid, xc_path.path()));
}

TEST_F(IntegrationTest, CRURegistrationCannotGetTagWithoutApp) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());

  base::ScopedTempFile xc_path;
  ASSERT_TRUE(xc_path.Create());
  EXPECT_NO_FATAL_FAILURE(
      ExpectCRURegistrationCannotFetchTag(kApp1.appid, xc_path.path()));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if !defined(ADDRESS_SANITIZER)
TEST_F(IntegrationTest, CRURegistrationFindsBlankTag) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());

  base::ScopedTempFile xc_path;
  ASSERT_TRUE(xc_path.Create());
  ASSERT_NO_FATAL_FAILURE(InstallApp(kApp1.appid));
  ASSERT_NO_FATAL_FAILURE(SetExistenceCheckerPath(kApp1.appid, xc_path.path()));

  EXPECT_NO_FATAL_FAILURE(
      ExpectCRURegistrationFetchesTag(kApp1.appid, xc_path.path(), ""));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CRURegistrationFindsTag) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const base::Version v1("1");
  base::ScopedTempFile xc_path;
  ASSERT_TRUE(xc_path.Create());

  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&ap=tagvalue&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(SetExistenceCheckerPath(kAppId, xc_path.path()));

  EXPECT_NO_FATAL_FAILURE(
      ExpectCRURegistrationFetchesTag(kAppId, xc_path.path(), "tagvalue"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // !defined(ADDRESS_SANITIZER)

// App ownership feature only exists on macOS.
TEST_F(IntegrationTest, UnregisterUnownedApp) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));

  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test2"));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(SetExistenceCheckerPath(
      "test1", IsSystemInstall(GetUpdaterScopeForTesting())
                   ? temp_dir.GetPath()
                   : GetDifferentUserPath()));

  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  // Since the updater may have chowned the temp dir, we may need to elevate to
  // delete it.
  ASSERT_NO_FATAL_FAILURE(DeleteFile(temp_dir.GetPath()));

  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test1"));
  } else {
    ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered("test1"));
  }

  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test2"));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// The updater shims are only repaired by the server on macOS.
TEST_F(IntegrationTest, RepairUpdater) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(DeleteLegacyUpdater());
  std::optional<base::FilePath> ksadmin_path =
      GetKSAdminPath(GetUpdaterScopeForTesting());
  ASSERT_TRUE(ksadmin_path.has_value());
  ASSERT_FALSE(base::PathExists(*ksadmin_path));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_TRUE(base::PathExists(*ksadmin_path));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Only macOS software needs to try to suppress user-visible Gatekeeper popups.
TEST_F(IntegrationTest, SmokeTestPrepareToRunBundle) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));
  ASSERT_TRUE(WaitForUpdaterExit());

  std::optional<base::FilePath> updater_path =
      GetUpdaterAppBundlePath(GetUpdaterScopeForTesting());
  ASSERT_TRUE(updater_path);
  ASSERT_NO_FATAL_FAILURE(ExpectPrepareToRunBundleSuccess(*updater_path));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// Setup leaves an unchanged wake plist alone when a broken updater is
// reinstalled at the same version: rewriting the plist can notify the user.
TEST_F(IntegrationTest, OverinstallBrokenKeepsWakePlist) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  const ino_t inode = GetWakePlistInode();
  ASSERT_NO_FATAL_FAILURE(DeleteActiveUpdaterExecutable());

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  EXPECT_EQ(GetWakePlistInode(), inode);
  ASSERT_NO_FATAL_FAILURE(ExpectWakeJobLoaded());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// launchd on macOS 27+ drops a quarantined wake plist at login. Setup must
// rewrite and reload such a plist, even if its contents are unchanged.
TEST_F(IntegrationTest, OverinstallBrokenRepairsQuarantinedWakePlist) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(QuarantineWakePlist());
  ASSERT_NO_FATAL_FAILURE(DeleteActiveUpdaterExecutable());

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectWakeJobLoaded());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// An updater launched by the browser inherits file quarantine, so the wake
// plist it writes is quarantined. Setup must still get the wake job loaded.
TEST_F(IntegrationTest, InstallWithInheritedQuarantine) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "The browser installs only the user updater.";
  }
  ASSERT_NO_FATAL_FAILURE(InstallFromQuarantineEnabledApp());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectWakeJobLoaded());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// The privileged helper only exists on macOS. This does not test installation
// of the helper itself, but is meant to cover its core functionality.
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(IntegrationTest, PrivilegedHelperInstall) {
  if (GetUpdaterScopeForTesting() != UpdaterScope::kSystem) {
    return;  // Test is only applicable to system scope.
  }
  ASSERT_NO_FATAL_FAILURE(PrivilegedHelperInstall());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectRegistered("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion("test1", base::Version("1.2.3.4")));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

TEST_F(IntegrationTest, FallbackToOutOfProcessFetcher) {
  const std::string kAppId1("test1");
  const base::Version v1("1");
  // Injects an HTTP error before each network fetch to activate the fallback
  // fetcher. The installation should still succeed.
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId1, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1, /*do_fault_injection=*/true));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId1, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId1, "&ap=foo&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId1, v1));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag(kAppId1, "foo"));

  const std::string kAppId2("test2");
  const base::Version v2("2.0");
  // Consecutive HTTP errors should fail the installation, given the fact that
  // updater has only one fallback for each network task.
  test_server.ExpectOnce({}, "", net::HTTP_INTERNAL_SERVER_ERROR);
  test_server.ExpectOnce({}, "", net::HTTP_GONE);
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId2, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId2, "&ap=foo2&usagestats=1"}),
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/5));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId2, base::Version()));
  ASSERT_NO_FATAL_FAILURE(ExpectAppTag(kAppId2, ""));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, KSAdminNoAppNoTag) {
#if defined(ADDRESS_SANITIZER)
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "User->System launcher can't load macOS ASAN dylib.";
    // Actually, since this test expects ksadmin to fail, it passes under these
    // conditions, but for the wrong reason.
  }
#else
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ExpectKSAdminFetchTag(false, "no.such.app", {}, {}, {});
  ASSERT_NO_FATAL_FAILURE(Uninstall());
#endif  // defined(ADDRESS_SANITIZER)
}

TEST_F(IntegrationTest, KSAdminUntaggedApp) {
#if defined(ADDRESS_SANITIZER)
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "User->System launcher can't load macOS ASAN dylib.";
  }
#else
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(InstallApp("org.chromium.testapp"));
  ExpectKSAdminFetchTag(false, "org.chromium.testapp", {}, {}, "");
  ASSERT_NO_FATAL_FAILURE(UninstallApp("org.chromium.testapp"));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
#endif  // defined(ADDRESS_SANITIZER)
}

TEST_F(IntegrationTest, KSAdminTaggedApp) {
#if defined(ADDRESS_SANITIZER)
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP() << "User->System launcher can't load macOS ASAN dylib.";
  }
#else
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(InstallApp("org.chromium.testapp"));
  ASSERT_NO_FATAL_FAILURE(SetAppTag("org.chromium.testapp", "some-tag"));
  ExpectKSAdminFetchTag(false, "org.chromium.testapp", {}, {}, "some-tag");
  ASSERT_NO_FATAL_FAILURE(UninstallApp("org.chromium.testapp"));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
#endif  // defined(ADDRESS_SANITIZER)
}

TEST_F(IntegrationTest, CRURegistrationInstallsUpdater) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectRegistrationTestAppUserUpdaterInstallSuccess());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectUninstallPing(test_server);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CRURegistrationIdempotentInstallSuccess) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ASSERT_NO_FATAL_FAILURE(ExpectRegistrationTestAppUserUpdaterInstallSuccess());
  ExpectInstalled();

  ExpectUninstallPing(test_server);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CRURegistrationRegister) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server,
                     "org.chromium.CRURegistration.testing.RegisterMe");
  ASSERT_NO_FATAL_FAILURE(ExpectRegistrationTestAppRegisterSuccess());
  ExpectAppVersion("org.chromium.CRURegistration.testing.RegisterMe",
                   base::Version({1, 0, 0, 0}));

  ExpectUninstallPing(test_server);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CRURegistrationInstallAndRegister) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ExpectInstallEvent(test_server,
                     "org.chromium.CRURegistration.testing.RegisterMe");
  ASSERT_NO_FATAL_FAILURE(ExpectRegistrationTestAppInstallAndRegisterSuccess());
  ExpectInstalled();
  ExpectAppVersion("org.chromium.CRURegistration.testing.RegisterMe",
                   base::Version({2, 0, 0, 0}));

  ExpectUninstallPing(test_server);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// This is a copy of ReportsActive, but it uses CRURegistration to mark the
// app active. If both this test and ReportsActive fail, suspect an issue with
// actives reporting; if only this test fails, suspect CRURegistration.
TEST_F(IntegrationTest, CRURegistrationReportsActive) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  // A longer than usual timeout is needed for this test because the macOS
  // UpdateServiceInternal server takes at least 10 seconds to shut down after
  // Install, and InstallApp cannot make progress until it shut downs and
  // releases the global prefs lock.
  ASSERT_GE(TestTimeouts::action_timeout(), base::Seconds(18));
  base::test::ScopedRunLoopTimeout timeout(FROM_HERE,
                                           TestTimeouts::action_timeout());

  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // Register apps test1 and test2. Expect pings for each.
  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test2"));

  // Set test1 to be active via CRURegistration and do a background updatecheck.
  ASSERT_NO_FATAL_FAILURE(ExpectCRURegistrationMarksActive(
      "test1", test_commands_->GetNonExistentPath()));
  ASSERT_NO_FATAL_FAILURE(ExpectActive("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test2"));
  ScopedServer test_server(test_commands_);
  ExpectReportsActiveUpdateCheck(test_server);
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  // The updater has cleared the active bits.
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test1"));
  ASSERT_NO_FATAL_FAILURE(ExpectNotActive("test2"));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, CRURegistrationChecksForUpdate) {
  if (IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallEvent(test_server, "test1", 1, "0.1"));
  ASSERT_NO_FATAL_FAILURE(InstallApp("test1"));
  base::ScopedTempFile xc_file;
  ASSERT_TRUE(xc_file.Create());
  ASSERT_NO_FATAL_FAILURE(SetExistenceCheckerPath("test1", xc_file.path()));
  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(test_server, "test1",
                                                 base::Version(kUpdaterVersion),
                                                 base::Version("0.1")));
  ASSERT_NO_FATAL_FAILURE(
      ExpectCRURegistrationChecksForUpdate("test1", xc_file.path(), ""));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#if !defined(ADDRESS_SANITIZER)

TEST_F(IntegrationTestUserInSystem, CRURegistrationRegistersApp) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());
  base::ScopedTempFile xc_file;
  ASSERT_TRUE(xc_file.Create());

  ExpectInstallEvent(*test_server_, "test");
  ExpectCRURegistrationRegisters("test", xc_file.path(), "0.0.0.1");
  ExpectUserAppVersion("test", base::Version({0, 0, 0, 1}));
  ExpectNotRegistered("test");

  ExpectUserUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
  ExpectUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestUserInSystem, CRURegistrationUpdatesVersion) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());
  base::ScopedTempFile xc_file;
  ASSERT_TRUE(xc_file.Create());

  ExpectInstallEvent(*test_server_, "test");
  InstallUserApp("test", base::Version({0, 0, 0, 1}));
  ExpectCRURegistrationRegisters("test", xc_file.path(), "0.0.0.2");
  ExpectUserAppVersion("test", base::Version({0, 0, 0, 2}));
  ExpectNotRegistered("test");

  ExpectUserUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
  ExpectUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestUserInSystem, CRURegistrationNeedsUpdater) {
  base::ScopedTempFile xc_file;
  ASSERT_TRUE(xc_file.Create());

  ExpectCRURegistrationCannotRegister("test", xc_file.path(), "0.0.0.1");
}

TEST_F(IntegrationTestUserInSystem, CRURegistrationChecksForUpdateUserApp) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());

  base::ScopedTempFile user_xc_file;
  ASSERT_TRUE(user_xc_file.Create());
  const std::string app_id = "test-user-app";

  ExpectInstallEvent(*test_server_, app_id);
  ASSERT_NO_FATAL_FAILURE(InstallUserApp(app_id, base::Version({0, 0, 0, 1})));
  ASSERT_NO_FATAL_FAILURE(user_test_commands_->SetExistenceCheckerPath(
      app_id, user_xc_file.path()));

  ExpectNoUpdateSequence(*test_server_, app_id, base::Version(kUpdaterVersion),
                         base::Version({0, 0, 0, 1}));
  ASSERT_NO_FATAL_FAILURE(ExpectUserCRURegistrationChecksForUpdate(
      app_id, user_xc_file.path(), ""));

  ExpectUserUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
  ExpectUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestUserInSystem,
       CRURegistrationChecksForUpdateScenarioSystem) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());

  base::ScopedTempFile system_xc_file;
  ASSERT_TRUE(system_xc_file.Create());
  const std::string app_id = "test-system-app";

  ExpectInstallEvent(*test_server_, app_id);
  ASSERT_NO_FATAL_FAILURE(InstallApp(app_id, base::Version({0, 0, 0, 1})));
  ASSERT_NO_FATAL_FAILURE(
      SetExistenceCheckerPath(app_id, system_xc_file.path()));

  ExpectNoUpdateSequence(*test_server_, app_id, base::Version(kUpdaterVersion),
                         base::Version({0, 0, 0, 1}));
  ASSERT_NO_FATAL_FAILURE(ExpectUserCRURegistrationChecksForUpdate(
      app_id, system_xc_file.path(), ""));

  ExpectUserUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
  ExpectUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationTestKSAdminUserInSystem : public IntegrationTestUserInSystem {
 protected:
  void ExpectUserKSAdminFetchTag(bool elevate,
                                 const std::string& product_id,
                                 const base::FilePath& xc_path,
                                 std::optional<UpdaterScope> store_flag,
                                 std::optional<std::string> want_tag) {
    user_test_commands_->ExpectKSAdminFetchTag(elevate, product_id, xc_path,
                                               store_flag, want_tag);
  }

  void ExpectBothKSAdminFetchTag(bool elevate,
                                 const std::string& product_id,
                                 const base::FilePath xc_path,
                                 std::optional<UpdaterScope> store_flag,
                                 std::optional<std::string> want_tag) {
    ExpectUserKSAdminFetchTag(elevate, product_id, xc_path, store_flag,
                              want_tag);
    ExpectKSAdminFetchTag(elevate, product_id, xc_path, store_flag, want_tag);
  }
};

TEST_F(IntegrationTestKSAdminUserInSystem, KSAdminNoAppNoTagNoMatterWhat) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());

  ExpectBothKSAdminFetchTag(false, "no.such.app", {}, {}, {});
  ExpectBothKSAdminFetchTag(true, "no.such.app", {}, {}, {});

  ExpectUserUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
  ExpectUninstallPing(*test_server_);
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

// A set of KSAdmin tests that require apps to be installed in a specific way:
//
// * product ID `system-app`, tag `system-tag`, installed at system scope,
//     version 1.0.0.0
// * product ID `user-app`, tag `user-tag`, installed at user scope,
//     version 1.1.1.1
// * product ID `repeat-app`, tag `repeat-system-tag`, installed at system scope
//     version 1.2.2.2
// * product ID `repeat-app`, tag `repeat-user-tag`, installed at user scope
//     version 1.3.3.3
//
// Each installation has a unique existence checker path referring to a temp
// file created during test setup and deleted during teardown. Test setup and
// teardown also installs and uninstalls updaters at both user and system scope.
//
// Tests may also rely on `nonexistent-app` to test product IDs not registered
// with any updater. The class also provides an extra temp file that is not
// the existence checker path of anything, for similar reasons.
class IntegrationTestKSAdminFourApps
    : public IntegrationTestKSAdminUserInSystem {
 protected:
  void SetUp() override {
    IntegrationTestKSAdminUserInSystem::SetUp();
    if (IsSkipped() || HasFailure()) {
      // If the test should not run, stop without installing the updater.
      return;
    }

    ExpectInstallEvent(*test_server_, kUpdaterAppId);
    ASSERT_NO_FATAL_FAILURE(Install());
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
    ASSERT_NO_FATAL_FAILURE(InstallUserUpdater());
    ASSERT_TRUE(WaitForUpdaterExit());
    ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
    ASSERT_NO_FATAL_FAILURE(ExpectUserUpdaterInstalled());

    ExpectInstallEvent(*test_server_, kSystemAppID);
    ASSERT_NO_FATAL_FAILURE(
        InstallApp(kSystemAppID, base::Version(kSystemAppVersionStr)));
    ASSERT_NO_FATAL_FAILURE(SetAppTag(kSystemAppID, kSystemAppTag));
    ASSERT_TRUE(system_app_xcfile_.Create());
    ASSERT_NO_FATAL_FAILURE(
        SetExistenceCheckerPath(kSystemAppID, system_app_xcfile_.path()));

    ExpectInstallEvent(*test_server_, kRepeatAppID);
    ASSERT_NO_FATAL_FAILURE(
        InstallApp(kRepeatAppID, base::Version(kRepeatAppSystemVersionStr)));
    ASSERT_NO_FATAL_FAILURE(SetAppTag(kRepeatAppID, kRepeatAppSystemTag));
    ASSERT_TRUE(repeat_app_system_xcfile_.Create());
    ASSERT_NO_FATAL_FAILURE(SetExistenceCheckerPath(
        kRepeatAppID, repeat_app_system_xcfile_.path()));

    ExpectInstallEvent(*test_server_, kUserAppID);
    ASSERT_NO_FATAL_FAILURE(
        InstallUserApp(kUserAppID, base::Version(kUserAppVersionStr)));
    ASSERT_NO_FATAL_FAILURE(SetUserAppTag(kUserAppID, kUserAppTag));
    ASSERT_TRUE(user_app_xcfile_.Create());
    ASSERT_NO_FATAL_FAILURE(
        SetUserAppExistenceCheckerPath(kUserAppID, user_app_xcfile_.path()));

    ExpectInstallEvent(*test_server_, kRepeatAppID);
    ASSERT_NO_FATAL_FAILURE(
        InstallUserApp(kRepeatAppID, base::Version(kRepeatAppUserVersionStr)));
    ASSERT_NO_FATAL_FAILURE(SetUserAppTag(kRepeatAppID, kRepeatAppUserTag));
    ASSERT_TRUE(repeat_app_user_xcfile_.Create());
    ASSERT_NO_FATAL_FAILURE(SetUserAppExistenceCheckerPath(
        kRepeatAppID, repeat_app_user_xcfile_.path()));

    ASSERT_TRUE(no_app_xcfile_.Create());
  }

  void TearDown() override {
    if (IsSkipped()) {
      // Did not set up; no setup actions to reverse.
      return;
    }
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] {
      IntegrationTestKSAdminUserInSystem::TearDown();
    };
    ExpectUserUninstallPing(*test_server_);
    ASSERT_NO_FATAL_FAILURE(UninstallUserUpdater());
    ExpectUninstallPing(*test_server_);
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  static constexpr char kSystemAppID[] = "system-app";
  static constexpr char kSystemAppTag[] = "system-tag";
  static constexpr char kSystemAppVersionStr[] = "1.0.0.0";
  base::ScopedTempFile system_app_xcfile_;

  static constexpr char kRepeatAppID[] = "repeat-app";
  static constexpr char kRepeatAppSystemTag[] = "repeat-system-tag";
  static constexpr char kRepeatAppSystemVersionStr[] = "1.2.2.2";
  base::ScopedTempFile repeat_app_system_xcfile_;
  static constexpr char kRepeatAppUserTag[] = "repeat-user-tag";
  static constexpr char kRepeatAppUserVersionStr[] = "1.3.3.3";
  base::ScopedTempFile repeat_app_user_xcfile_;

  static constexpr char kUserAppID[] = "user-app";
  static constexpr char kUserAppTag[] = "user-tag";
  static constexpr char kUserAppVersionStr[] = "1.1.1.1";
  base::ScopedTempFile user_app_xcfile_;

  static constexpr char kNonexistentAppID[] = "nonexistent-app";
  base::ScopedTempFile no_app_xcfile_;
};

TEST_F(IntegrationTestKSAdminFourApps, ServiceTagSmokeTest) {
  ExpectAppTag(kSystemAppID, kSystemAppTag);
  ExpectAppTag(kRepeatAppID, kRepeatAppSystemTag);
  ExpectUserAppTag(kUserAppID, kUserAppTag);
  ExpectUserAppTag(kRepeatAppID, kRepeatAppUserTag);
}

TEST_F(IntegrationTestKSAdminFourApps, UserLookupNoHints) {
  ExpectBothKSAdminFetchTag(false, kSystemAppID, {}, {}, kSystemAppTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, {}, {}, kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(false, kUserAppID, {}, {}, kUserAppTag);
  ExpectBothKSAdminFetchTag(false, kNonexistentAppID, {}, {}, {});
}

TEST_F(IntegrationTestKSAdminFourApps, ElevatedLookupNoHints) {
  ExpectBothKSAdminFetchTag(true, kSystemAppID, {}, {}, kSystemAppTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, {}, {}, kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kUserAppID, {}, {}, {});
  ExpectBothKSAdminFetchTag(true, kNonexistentAppID, {}, {}, {});
}

TEST_F(IntegrationTestKSAdminFourApps, UserStoreFlag) {
  // When running elevated, ksadmin refuses to use a user store.
  ExpectBothKSAdminFetchTag(true, kSystemAppID, {}, UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, {}, UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(true, kUserAppID, {}, UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(true, kNonexistentAppID, {}, UpdaterScope::kUser,
                            {});

  // In the presence of a user store flag, only search the user store.
  ExpectBothKSAdminFetchTag(false, kSystemAppID, {}, UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, {}, UpdaterScope::kUser,
                            kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(false, kUserAppID, {}, UpdaterScope::kUser,
                            kUserAppTag);
  ExpectBothKSAdminFetchTag(false, kNonexistentAppID, {}, UpdaterScope::kUser,
                            {});

  // Existence checker path hinting does not alter any part of this result.
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            UpdaterScope::kUser, kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID,
                            repeat_app_system_xcfile_.path(),
                            UpdaterScope::kUser, kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, no_app_xcfile_.path(),
                            UpdaterScope::kUser, kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID,
                            repeat_app_system_xcfile_.path(),
                            UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            UpdaterScope::kUser, {});
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, no_app_xcfile_.path(),
                            UpdaterScope::kUser, {});
}

TEST_F(IntegrationTestKSAdminFourApps,
       CRURegistrationChecksForUpdateAmbiguousShouldBeUser) {
  ExpectNoUpdateSequence(*test_server_, kRepeatAppID,
                         base::Version(kUpdaterVersion),
                         base::Version(kRepeatAppUserVersionStr));
  ASSERT_NO_FATAL_FAILURE(ExpectUserCRURegistrationChecksForUpdate(
      kRepeatAppID, repeat_app_user_xcfile_.path(), ""));
}

TEST_F(IntegrationTestKSAdminFourApps,
       CRURegistrationChecksForUpdateAmbiguousShouldBeSystem) {
  ExpectNoUpdateSequence(*test_server_, kRepeatAppID,
                         base::Version(kUpdaterVersion),
                         base::Version(kRepeatAppSystemVersionStr));
  // CRURegistration always runs as user. This test verifies that ksadmin
  // correctly deduces the system ticket and system updater anyway.
  ASSERT_NO_FATAL_FAILURE(ExpectUserCRURegistrationChecksForUpdate(
      kRepeatAppID, repeat_app_system_xcfile_.path(), ""));
}

TEST_F(IntegrationTestKSAdminFourApps, SystemStoreFlag) {
  // In the presence of a system store flag, only search the system store.
  ExpectBothKSAdminFetchTag(false, kSystemAppID, {}, UpdaterScope::kSystem,
                            kSystemAppTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, {}, UpdaterScope::kSystem,
                            kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(false, kUserAppID, {}, UpdaterScope::kSystem, {});
  ExpectBothKSAdminFetchTag(false, kNonexistentAppID, {}, UpdaterScope::kUser,
                            {});
  ExpectBothKSAdminFetchTag(true, kSystemAppID, {}, UpdaterScope::kSystem,
                            kSystemAppTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, {}, UpdaterScope::kSystem,
                            kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kUserAppID, {}, UpdaterScope::kSystem, {});
  ExpectBothKSAdminFetchTag(true, kNonexistentAppID, {}, UpdaterScope::kUser,
                            {});

  // Existence checker path hinting does not alter elevated results.
  ExpectBothKSAdminFetchTag(true, kRepeatAppID,
                            repeat_app_system_xcfile_.path(),
                            UpdaterScope::kSystem, kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            UpdaterScope::kSystem, kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, no_app_xcfile_.path(),
                            UpdaterScope::kSystem, kRepeatAppSystemTag);
}

// TODO: crbug/355246092 - Fix ksadmin's handling of this scenario and enable
//     this test. Currently, ksadmin will see the `--system-store` switch and
//     retrieve the registration from the system store, but not check further
//     to verify the existence checker path match.
TEST_F(IntegrationTestKSAdminFourApps,
       DISABLED_SystemStoreFlagXCPathMismatchAsUser) {
  // Because a non-elevated user can't "fix" a mismatched path for a system
  // app registration, a mismatching existence checker path causes lookup
  // to fail; because the store was explicitly specified, ksadmin will not
  // consider the user store.
  ExpectBothKSAdminFetchTag(false, kRepeatAppID,
                            repeat_app_system_xcfile_.path(),
                            UpdaterScope::kSystem, kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            UpdaterScope::kSystem, {});
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, no_app_xcfile_.path(),
                            UpdaterScope::kSystem, {});
}

TEST_F(IntegrationTestKSAdminFourApps, XCPathMatch) {
  ExpectBothKSAdminFetchTag(true, kSystemAppID, system_app_xcfile_.path(), {},
                            kSystemAppTag);
  ExpectBothKSAdminFetchTag(false, kSystemAppID, system_app_xcfile_.path(), {},
                            kSystemAppTag);

  // Root can't see user stores.
  ExpectBothKSAdminFetchTag(true, kUserAppID, user_app_xcfile_.path(), {}, {});
  ExpectBothKSAdminFetchTag(false, kUserAppID, user_app_xcfile_.path(), {},
                            kUserAppTag);

  // When running as user, XC path disambiguates.
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            {}, kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID,
                            repeat_app_system_xcfile_.path(), {},
                            kRepeatAppSystemTag);

  // Root can't see user stores, but it doesn't see the mismatching XC path
  // as a reason not to retrieve the entry in the system store, because -- since
  // the user is root -- the user would be able to fix this registration.
  ExpectBothKSAdminFetchTag(true, kRepeatAppID,
                            repeat_app_system_xcfile_.path(), {},
                            kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, repeat_app_user_xcfile_.path(),
                            {}, kRepeatAppSystemTag);
}

TEST_F(IntegrationTestKSAdminFourApps, XCPathMismatchElevated) {
  // When running as root, ksadmin only considers the system store, and doesn't
  // consider existence checking path mismatches to stop retrieval.
  ExpectBothKSAdminFetchTag(true, kSystemAppID, no_app_xcfile_.path(), {},
                            kSystemAppTag);
  ExpectBothKSAdminFetchTag(true, kUserAppID, no_app_xcfile_.path(), {}, {});
  ExpectBothKSAdminFetchTag(true, kRepeatAppID, no_app_xcfile_.path(), {},
                            kRepeatAppSystemTag);
  ExpectBothKSAdminFetchTag(true, kNonexistentAppID, no_app_xcfile_.path(), {},
                            {});
}

TEST_F(IntegrationTestKSAdminFourApps, XCPathMismatchUser) {
  // ksadmin knows a user can "fix" the existence checker path in a user
  // registration (and attempting to re-register the app will overwrite that
  // registration), but cannot "fix" (and therefore does not match) a system
  // registration with a different existence checking path.
  ExpectBothKSAdminFetchTag(false, kSystemAppID, no_app_xcfile_.path(), {}, {});
  ExpectBothKSAdminFetchTag(false, kUserAppID, no_app_xcfile_.path(), {},
                            kUserAppTag);
  ExpectBothKSAdminFetchTag(false, kRepeatAppID, no_app_xcfile_.path(), {},
                            kRepeatAppUserTag);
  ExpectBothKSAdminFetchTag(false, kNonexistentAppID, no_app_xcfile_.path(), {},
                            {});
}

TEST_F(IntegrationTestKSAdminFourApps, KSAdminRegisterWithTaggedPkg) {
  base::FilePath tagged_pkg_path =
      test::GetTestFilePath("tagged_pkg")
          .AppendASCII("sample_no_notarization_trailer_brand_tagged.pkg");

  // Define a temp file path for the brand file, but do not populate it, so
  // "ifneeded" mode will decide a brand file is needed.
  base::ScopedTempFile brand_file;
  ASSERT_TRUE(brand_file.Create());
  ASSERT_TRUE(base::DeleteFile(brand_file.path()));
  // `--brand-value` flag is a fallback; thus, the "WRONG" brand code should
  // be ignored in favor of the "GGLZ" brand tagged onto
  // `sample_no_notarization_trailer_brand_tagged.pkg`.
  ASSERT_NO_FATAL_FAILURE(ExpectKSAdminRegister(
      UpdaterScope::kUser, kUserAppID, tagged_pkg_path, brand_file.path(),
      "KSBrandID", "WRONG", "ifneeded"));

  base::DictValue expected_app_state;
  expected_app_state.Set("app_id", kUserAppID);
  expected_app_state.Set("brand_code", "GGLZ");

  base::DictValue expected_app_states;
  expected_app_states.Set(kUserAppID, std::move(expected_app_state));
  ASSERT_NO_FATAL_FAILURE(
      user_test_commands_->GetAppStates(expected_app_states));

  std::string content;
  ASSERT_TRUE(base::ReadFileToString(brand_file.path(), &content));
  EXPECT_THAT(content, testing::HasSubstr("GGLZ"));
}

TEST_F(IntegrationTestKSAdminFourApps, KSAdminRegisterStompNotCrossUser) {
  base::ScopedTempFile brand_file;
  ASSERT_TRUE(brand_file.Create());

  ASSERT_TRUE(base::WriteFile(brand_file.path(), "OLDCONTENT"));

  ASSERT_NO_FATAL_FAILURE(ExpectKSAdminRegister(
      UpdaterScope::kUser, kRepeatAppID, {}, brand_file.path(), "KSBrandID",
      "STOMPED", "overwrite"));

  std::string content;
  ASSERT_TRUE(base::ReadFileToString(brand_file.path(), &content));
  EXPECT_THAT(content, testing::HasSubstr("STOMPED"));
}

TEST_F(IntegrationTestKSAdminFourApps, CRURegistrationFetchTag) {
  // Direct, unambiguous matches (or nothing matching).
  ExpectCRURegistrationFetchesTag(kSystemAppID, system_app_xcfile_.path(),
                                  kSystemAppTag);
  ExpectCRURegistrationFetchesTag(kUserAppID, user_app_xcfile_.path(),
                                  kUserAppTag);
  ExpectCRURegistrationCannotFetchTag(kNonexistentAppID, no_app_xcfile_.path());

  // Ambiguous app ID, direct XCFile path matches.
  ExpectCRURegistrationFetchesTag(
      kRepeatAppID, repeat_app_system_xcfile_.path(), kRepeatAppSystemTag);
  ExpectCRURegistrationFetchesTag(kRepeatAppID, repeat_app_user_xcfile_.path(),
                                  kRepeatAppUserTag);

  // Non-matching XCFile path can still match user apps, but only user apps.
  ExpectCRURegistrationFetchesTag(kUserAppID, no_app_xcfile_.path(),
                                  kUserAppTag);
  ExpectCRURegistrationFetchesTag(kRepeatAppID, no_app_xcfile_.path(),
                                  kRepeatAppUserTag);
  ExpectCRURegistrationCannotFetchTag(kSystemAppID, no_app_xcfile_.path());
}
#endif  // !defined(ADDRESS_SANITIZER)
#endif  // BUILDFLAG(IS_MAC)

// Windows specific tests.
#if BUILDFLAG(IS_WIN)
namespace {

void SetAuditMode() {
  ASSERT_EQ(base::win::RegKey(HKEY_LOCAL_MACHINE, kSetupStateKey, KEY_SET_VALUE)
                .WriteValue(L"ImageState", L"IMAGE_STATE_UNDEPLOYABLE"),
            ERROR_SUCCESS);
}

void ResetOemMode() {
  ASSERT_TRUE(ResetOemInstallState());
  ASSERT_EQ(base::win::RegKey(HKEY_LOCAL_MACHINE, kSetupStateKey, KEY_SET_VALUE)
                .DeleteValue(L"ImageState"),
            ERROR_SUCCESS);
}

void RewindOemState72PlusHours() {
  DWORD oem_install_time_minutes = 0;
  ASSERT_EQ(
      base::win::RegKey(HKEY_LOCAL_MACHINE, CLIENTS_KEY,
                        Wow6432(KEY_QUERY_VALUE))
          .ReadValueDW(kRegValueOemInstallTimeMin, &oem_install_time_minutes),
      ERROR_SUCCESS);

  // Rewind to 72 hours and 2 minutes before now.
  ASSERT_EQ(
      base::win::RegKey(HKEY_LOCAL_MACHINE, CLIENTS_KEY, Wow6432(KEY_SET_VALUE))
          .WriteValue(
              kRegValueOemInstallTimeMin,
              (base::Minutes(oem_install_time_minutes - 2) - kMinOemModeTime)
                  .InMinutes()),
      ERROR_SUCCESS);
}

}  // namespace

TEST_F(IntegrationTest, NoSelfUpdateIfOemMode) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(SetAuditMode());
  absl::Cleanup reset_oem_mode = [] {
    ASSERT_NO_FATAL_FAILURE(ResetOemMode());
  };

  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install({kOemSwitch}));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(
      ExpectAppVersion(kUpdaterAppId, base::Version(kUpdaterVersion)));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SelfUpdateIfNoAuditModeWithOemSwitch) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install({kOemSwitch}));
  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, SelfUpdateIfOemModeMoreThan72Hours) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(SetAuditMode());
  absl::Cleanup reset_oem_mode = [] {
    ASSERT_NO_FATAL_FAILURE(ResetOemMode());
  };

  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install({kOemSwitch}));
  ASSERT_NO_FATAL_FAILURE(RewindOemState72PlusHours());
  base::Version next_version(absl::StrFormat("%s1", kUpdaterVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      test_server, kUpdaterAppId, "", UpdateService::Priority::kBackground,
      base::Version(kUpdaterVersion), next_version));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kUpdaterAppId, next_version));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest,
       NoSelfUpdateIfOemModeMoreThan72HoursButEulaNotAccepted) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(SetAuditMode());
  absl::Cleanup reset_oem_mode = [] {
    ASSERT_NO_FATAL_FAILURE(ResetOemMode());
  };

  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kOemSwitch, kEulaRequiredSwitch}));
  ASSERT_NO_FATAL_FAILURE(RewindOemState72PlusHours());
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(
      ExpectAppVersion(kUpdaterAppId, base::Version(kUpdaterVersion)));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, Handoff) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  const std::string kAppId("test");
  const base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(RunHandoff(kAppId));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, ForceInstallApp) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());

  base::DictValue dict_policies;
  dict_policies.Set("installtest1", IsSystemInstall(GetUpdaterScopeForTesting())
                                        ? kPolicyForceInstallMachine
                                        : kPolicyForceInstallUser);
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));

  ExpectUpdateCheckRequest(test_server);

  const std::string kAppId("test1");
  base::Version v0point1("0.1");
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.0.0.0"), v0point1));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));

  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v0point1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, NeedsAdminPrefers) {
  if (::IsUserAnAdmin() && !IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }

  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      {}, /*is_silent_install=*/true,
      base::StrCat({"appguid=", kAppId, "&needsadmin=Prefers&usagestats=1"})));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, MarshalInterface) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectMarshalInterfaceSucceeds());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationLegacyAppCommandWebTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTest {
 protected:
  void SetUp() override {
    IntegrationTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    test_server_ = std::make_unique<ScopedServer>(test_commands_);
    if (GetParam().version > base::Version("137.0.0.0")) {
      ExpectInstallEvent(*test_server_, kUpdaterAppId);
    }
    ASSERT_NO_FATAL_FAILURE(
        SetupRealUpdater(GetParam().updater_setup_path, /*switches=*/{}));
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

    // Cleanup by overinstalling the current version and uninstalling.
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  std::unique_ptr<ScopedServer> test_server_;
};

INSTANTIATE_TEST_SUITE_P(IntegrationLegacyAppCommandWebTestCases,
                         IntegrationLegacyAppCommandWebTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationLegacyAppCommandWebTest, NoUsageStats_NoPing) {
  static constexpr char kAppId[] = "test1";
  if (GetParam().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kAppId);
  }
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));

  base::ListValue parameters;
  parameters.Append("5432");
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyAppCommandWebSucceeds(kAppId, "command1", parameters, 5432));
}

TEST_P(IntegrationLegacyAppCommandWebTest, UsageStatsEnabled_ExpectPing) {
  const std::string kAppId("test");
  // Enable usagestats.
  if (GetParam().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kAppId);
  }
  InstallApp(kAppId, base::Version("0.1"));
  ASSERT_EQ(
      base::win::RegKey(
          UpdaterScopeToHKeyRoot(GetUpdaterScopeForTesting()),
          base::StrCat({CLIENT_STATE_KEY, base::UTF8ToWide(kAppId)}).c_str(),
          Wow6432(KEY_WRITE))
          .WriteValue(L"usagestats", 1),
      ERROR_SUCCESS);

  base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1, {}, {}, GetParam().version));

  // Run wake to pick up the usage stats.
  ASSERT_NO_FATAL_FAILURE(RunWake(0, GetParam().version));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  // The test runs the appcommand twice, so two pings of
  // `kEventAppCommandComplete`.
  for (int i = 0; i <= 1; ++i) {
    ASSERT_NO_FATAL_FAILURE(ExpectAppCommandPing(
        *test_server_, kAppId, "command1", 5432, 1,
        update_client::protocol_request::kEventAppCommandComplete, v1,
        GetParam().version));
  }

  base::ListValue parameters;
  parameters.Append("5432");
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyAppCommandWebSucceeds(kAppId, "command1", parameters, 5432));
}

TEST_P(IntegrationLegacyAppCommandWebTest,
       InstallUpdaterAndApp_UsageStatsEnabled_ExpectPings) {
  const std::string kAppId("test");
  const base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1, {}, {}, GetParam().version));

  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/true, "usagestats=1",
      /*child_window_text_to_find=*/{}, /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/{},
      /*additional_switches=*/{}, GetParam().updater_setup_path));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  // The test runs the appcommand twice, so two pings of
  // `kEventAppCommandComplete`.
  for (int i = 0; i <= 1; ++i) {
    ASSERT_NO_FATAL_FAILURE(ExpectAppCommandPing(
        *test_server_, kAppId, "command1", 5432, 1,
        update_client::protocol_request::kEventAppCommandComplete, v1,
        GetParam().version));
  }

  base::ListValue parameters;
  parameters.Append("5432");
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyAppCommandWebSucceeds(kAppId, "command1", parameters, 5432));
}

class IntegrationLegacyProcessLauncherTest
    : public IntegrationLegacyAppCommandWebTest {
 protected:
  void SetUp() override {
    // `IProcessLauncher::LaunchCmdElevated` takes a `ULONG_PTR` process handle,
    // which does not marshal correctly cross-architecture. So these tests will
    // crash if for instance the tests are compiled for `x86`, and run against a
    // lower version that is `x64`. So these tests skips the cross-arch versions
    // for now, and will be enabled at a later date if/when the cross-arch
    // marshaling is fixed for the `IProcessLauncher*` interfaces.
    if (GetParam().version != base::Version(kUpdaterVersion)) {
      GTEST_SKIP();
    }

    if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP()
          << "Process launcher is only registered for system installs.";
    }

    IntegrationLegacyAppCommandWebTest::SetUp();
  }
};

INSTANTIATE_TEST_SUITE_P(IntegrationLegacyProcessLauncherTestCases,
                         IntegrationLegacyProcessLauncherTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationLegacyProcessLauncherTest, LaunchCmdElevated) {
  // `ExpectLegacyProcessLauncherSucceeds` runs the process launcher once with
  // usagestats enabled, and twice without, so only a single ping is expected.
  ASSERT_NO_FATAL_FAILURE(ExpectAppCommandPing(
      *test_server_, "{831EF4D0-B729-4F61-AA34-91526481799D}", "cmd", 5420, 1,
      update_client::protocol_request::kEventAppCommandComplete, {},
      GetParam().version));
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyProcessLauncherSucceeds());
}

// TODO(crbug.com/465095657): re-enable this test after fixing
// `IProcessLauncher::LaunchCmdLine`.
TEST_P(IntegrationLegacyProcessLauncherTest, DISABLED_LaunchCmdLine) {
  ASSERT_NO_FATAL_FAILURE(ExpectProcessLauncherLaunchCmdLineSucceeds());
}

class IntegrationLegacyPolicyStatusTest
    : public IntegrationLegacyAppCommandWebTest {};

INSTANTIATE_TEST_SUITE_P(IntegrationLegacyPolicyStatusTestCases,
                         IntegrationLegacyPolicyStatusTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationLegacyPolicyStatusTest, Test) {
  const std::string kAppId("test");
  if (GetParam().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kAppId);
  }
  ASSERT_NO_FATAL_FAILURE(InstallApp(kAppId));
  base::Version v1("1");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kBackground,
      base::Version("0.1"), v1, {}, {}, GetParam().version));
  ASSERT_NO_FATAL_FAILURE(RunWake(0, GetParam().version));
  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectLegacyPolicyStatusSucceeds(GetParam().version));
}

TEST_F(IntegrationTest, CleanRemovesDeviceManagementState) {
  if (!::IsUserAnAdmin()) {
    GTEST_SKIP()
        << "Requires administrator privileges to write system DM state.";
  }

  scoped_refptr<device_management_storage::DMStorage> storage =
      device_management_storage::GetDefaultDMStorage();
  ASSERT_NE(storage, nullptr);

  absl::Cleanup cleanup = [&] {
    storage->DeleteEnrollmentToken();
    storage->DeleteDMToken();
    base::DeletePathRecursively(storage->policy_cache_folder());
    for (const wchar_t* key :
         {kRegKeyCompanyCloudManagement, kRegKeyCompanyEnrollment,
          UPDATER_POLICIES_KEY}) {
      base::win::RegKey(HKEY_LOCAL_MACHINE, L"", Wow6432(DELETE))
          .DeleteKey(key);
      base::win::RegKey(HKEY_LOCAL_MACHINE, L"", KEY_WOW64_64KEY | DELETE)
          .DeleteKey(key);
    }
  };

  ASSERT_TRUE(storage->StoreEnrollmentToken("test-enrollment-token"));
  ASSERT_TRUE(storage->StoreDmToken("test-dm-token"));
  ASSERT_TRUE(base::CreateDirectory(storage->policy_cache_folder()));
  ASSERT_TRUE(base::WriteFile(storage->policy_cache_folder().Append(
                                  FILE_PATH_LITERAL("CachedPolicyInfo")),
                              "stale-policy"));
  for (const wchar_t* key : {kRegKeyCompanyCloudManagement,
                             kRegKeyCompanyEnrollment, UPDATER_POLICIES_KEY}) {
    ASSERT_EQ(
        base::win::RegKey(HKEY_LOCAL_MACHINE, key, KEY_WOW64_64KEY | KEY_WRITE)
            .WriteValue(L"TestValue", 1),
        ERROR_SUCCESS);
  }
  ASSERT_FALSE(storage->GetEnrollmentToken().empty());
  ASSERT_TRUE(storage->IsValidDMToken());
  ASSERT_TRUE(base::PathExists(storage->policy_cache_folder()));

  // `Clean()` clears system DM state both in system-scope runs and in elevated
  // user-scope runs on Windows (`IntegrationTestCommandsUser::Clean()` also
  // invokes `Clean(UpdaterScope::kSystem)` when `::IsUserAnAdmin()` is true).
  ASSERT_NO_FATAL_FAILURE(Clean());
  EXPECT_EQ(storage->GetEnrollmentToken(), "");
  EXPECT_EQ(storage->GetDmToken(), "");
  EXPECT_FALSE(storage->IsValidDMToken());
  EXPECT_FALSE(base::PathExists(storage->policy_cache_folder()))
      << storage->policy_cache_folder();
  for (const wchar_t* key : {kRegKeyCompanyCloudManagement,
                             kRegKeyCompanyEnrollment, UPDATER_POLICIES_KEY}) {
    EXPECT_FALSE(
        base::win::RegKey(HKEY_LOCAL_MACHINE, key, KEY_WOW64_64KEY | KEY_READ)
            .Valid());
  }
  ASSERT_NO_FATAL_FAILURE(ExpectClean());
}

TEST_F(IntegrationTest, UninstallCmdLine) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));

  // Running the uninstall command does not uninstall this instance of the
  // updater right after installing it (not enough server starts).
  ASSERT_NO_FATAL_FAILURE(RunUninstallCmdLine());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));

  // Uninstall the idle updater.
  ASSERT_NO_FATAL_FAILURE(RunUninstallCmdLine());
  ASSERT_TRUE(WaitForUpdaterExit());
}

TEST_F(IntegrationTest, LogFileInTmpAfterUninstall) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectVersionActive(kUpdaterVersion));

  // Running the uninstall command does not uninstall this instance of the
  // updater right after installing it (not enough server starts).
  ASSERT_NO_FATAL_FAILURE(RunUninstallCmdLine());
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // Expect no updater logs in the temp dir.
  EXPECT_EQ(GetUpdaterLogFilesInTmp().size(), 0u);

  ASSERT_NO_FATAL_FAILURE(SetServerStarts(24));

  // Uninstall the idle updater.
  ASSERT_NO_FATAL_FAILURE(RunUninstallCmdLine());
  ASSERT_TRUE(WaitForUpdaterExit());

  // Expect a single updater log in the temp dir.
  int invocation_count = 0;
  for (const auto& file : GetUpdaterLogFilesInTmp()) {
    ++invocation_count;
    if (invocation_count == 1) {
      EXPECT_EQ(file.BaseName().value(), L"updater.log");
    } else {
      ADD_FAILURE() << "Unexpected, more than one updater log found: " << file;
    }
  }
  EXPECT_EQ(invocation_count, 1);
}

TEST_F(IntegrationTest, AppLogoUrl) {
  ScopedServer test_update_server(test_commands_);
  ScopedServer test_logo_server(test_commands_);
  EnterTestMode(test_update_server.update_url(),
                test_update_server.crash_upload_url(),
                test_logo_server.app_logo_url(), /*event_logging_url=*/{},
                base::Minutes(5));

  const std::string kAppId("googletest");
  const base::Version v1("1");
  ExpectInstallEvent(test_update_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_update_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  std::string app_logo_bytes;
  ASSERT_TRUE(
      base::ReadFileToString(test::GetTestFilePath("app_logos")
                                 .AppendUTF8(absl::StrFormat("%s.bmp", kAppId)),
                             &app_logo_bytes));

  // The updater initially requests a theme-specific logo (`_dark` or `_light`).
  // Returning HTTP 404 triggers the fallback mechanism to request the legacy
  // logo without a theme suffix.
  test_logo_server.ExpectOnce(
      {
          request::GetPathMatcher(absl::StrFormat(
              "%s%s(_dark|_light)\\.bmp\\?lang=%s",
              test_logo_server.app_logo_path(),
              re2::RE2::QuoteMeta(base::EscapeUrlEncodedData(kAppId, false)),
              base::WideToUTF8(GetPreferredLanguage()))),
      },
      "", net::HTTP_NOT_FOUND);

  // Expect the fallback request for the legacy `{app_id}.bmp` logo.
  test_logo_server.ExpectOnce(
      {
          request::GetPathMatcher(absl::StrFormat(
              "%s%s\\.bmp\\?lang=%s", test_logo_server.app_logo_path(),
              re2::RE2::QuoteMeta(base::EscapeUrlEncodedData(kAppId, false)),
              base::WideToUTF8(GetPreferredLanguage()))),
      },
      app_logo_bytes);
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kAppId, /*is_silent_install=*/false, "usagestats=1",
      base::WideToUTF8(
          GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE)),
      /*always_launch_cmd=*/false, /*verify_app_logo_loaded=*/true));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_update_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, BundleNameShowsUpInUI) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("test");
  const std::string kAppName("Test%20App");
  const base::Version v1("1");
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      /*app_id=*/{}, /*is_silent_install=*/false, /*tag=*/
      base::StrCat(
          {"appguid=", kAppId, "&appname=", kAppName, "&usagestats=1"}),
      base::WideToUTF8(
          GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE))));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstall) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallAndWake) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectNoUpdateSequence(
      test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}"));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineOverInstall) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallOsNotSupported) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // OS not supported is handled by the client, hence no ping.
  ASSERT_NO_FATAL_FAILURE(
      RunOfflineInstallOsNotSupported(/*is_legacy_install=*/false,
                                      /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallerError) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // The install fails, and an error ping is sent.
  ExpectAppErrorEvent(test_server,
                      /*app_id=*/"{CDABE316-39CD-43BA-8440-6D1E0547AEE6}",
                      /*error_code=*/99,
                      /*event_type=*/2);
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/true,
                                            /*installer_result=*/1,
                                            /*installer_error=*/99));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallProvidedInstallSource) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSource(
      test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}", "enterprisemsi"));
  ASSERT_NO_FATAL_FAILURE(
      RunOfflineInstall(/*is_legacy_install=*/false,
                        /*is_silent_install=*/false,
                        /*installer_result=*/0,
                        /*installer_error=*/0,
                        /*install_source=*/kInstallSourceEnterpriseMsi));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallInferredInstallSource) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(
      ExpectInstallSource(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}",
                          updater::kInstallSourceOffline));
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationOfflineInstallOsNotSupportedTest
    : public ::testing::WithParamInterface<std::string>,
      public IntegrationTest {
 protected:
  std::string lang() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(IntegrationOfflineInstallOsNotSupportedTestCases,
                         IntegrationOfflineInstallOsNotSupportedTest,
                         ::testing::Values("en", "de", "ar", "hi"));

TEST_P(IntegrationOfflineInstallOsNotSupportedTest, Lang) {
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ASSERT_NO_FATAL_FAILURE(
      RunOfflineInstallOsNotSupported(/*is_legacy_install=*/false,
                                      /*is_silent_install=*/false, lang()));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallSilent) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/true));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallOsNotSupportedSilent) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // OS not supported is handled by the client, hence no ping.
  ASSERT_NO_FATAL_FAILURE(
      RunOfflineInstallOsNotSupported(/*is_legacy_install=*/false,
                                      /*is_silent_install=*/true));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallSilentLegacy) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/true,
                                            /*is_silent_install=*/true));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallOsNotSupportedSilentLegacy) {
  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  // OS not supported is handled by the client, hence no ping.
  ASSERT_NO_FATAL_FAILURE(
      RunOfflineInstallOsNotSupported(/*is_legacy_install=*/true,
                                      /*is_silent_install=*/true));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallEulaRequired) {
  ScopedServer test_server(test_commands_);
  ASSERT_NO_FATAL_FAILURE(Install({kEulaRequiredSwitch}));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, OfflineInstallOemMode) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }
  ASSERT_NO_FATAL_FAILURE(SetAuditMode());
  absl::Cleanup reset_oem_mode = [] {
    ASSERT_NO_FATAL_FAILURE(ResetOemMode());
  };

  ScopedServer test_server(test_commands_);
  ExpectInstallEvent(test_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install({kOemSwitch}));
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  ExpectInstallEvent(test_server, "{CDABE316-39CD-43BA-8440-6D1E0547AEE6}");
  ASSERT_NO_FATAL_FAILURE(RunOfflineInstall(/*is_legacy_install=*/false,
                                            /*is_silent_install=*/false));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTest, ExpectPingAndErrorUIWhenGetSetupLockFails) {
  ScopedServer test_server(test_commands_);
  const std::string kAppId("googletest");
  const base::Version v1("1");
  // Require `event_result = 1` so this cannot match the competing installer's
  // setup-lock failure ping (`eventresult = 0`), which may arrive at any point
  // while the winning installer runs.
  ExpectInstallEvent(test_server, kUpdaterAppId, /*event_result=*/1);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_server, kAppId, "", UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), v1));

  const update_client::UpdateClient::PingParams ping_params{
      .event_type = update_client::protocol_request::kEventInstall,
      .result = 0,
      .error_code = kErrorFailedToLockSetupMutex,
  };
  test_server.ExpectAnytime(
      MakePingRequestExpectation(test_server, kUpdaterAppId, ping_params));

  // The test runs the installer twice. One installer succeeds, and the other
  // installer times out on the setup lock.
  for (int i = 0; i <= 1; ++i) {
    ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
        kAppId, /*is_silent_install=*/false, "usagestats=1",
        /*child_window_text_to_find=*/{},
        /*always_launch_cmd=*/false,
        /*verify_app_logo_loaded=*/false,
        /*wait_for_the_installer=*/false));
    base::PlatformThread::Sleep(base::Seconds(1));
  }

  // Dismiss the setup lock error dialog, and then the success dialog.
  for (const auto message_id : {IDS_UNABLE_TO_GET_SETUP_LOCK_BASE,
                                IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE}) {
    ASSERT_NO_FATAL_FAILURE(
        CloseInstallCompleteDialog({}, L"en", GetLocalizedString(message_id)));
  }

  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectAppVersion(kAppId, v1));

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

class IntegrationLegacyUpdate3WebNewInstallTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTest {
 protected:
  void SetUp() override {
    if (!::IsUserAnAdmin() && IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP();
    }

    IntegrationTest::SetUp();
    if (IsSkipped()) {
      return;
    }

    test_server_ = std::make_unique<ScopedServer>(test_commands_);
    if (GetParam().version > base::Version("137.0.0.0")) {
      ExpectInstallEvent(*test_server_, kUpdaterAppId);
    }
    ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

    // Cleanup by overinstalling the current version and uninstalling.
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  std::unique_ptr<ScopedServer> test_server_;
  static constexpr char kAppId[] = "test1";
};

INSTANTIATE_TEST_SUITE_P(IntegrationLegacyUpdate3WebNewInstallTestCases,
                         IntegrationLegacyUpdate3WebNewInstallTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationLegacyUpdate3WebNewInstallTest, CheckForInstall) {
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version(kNullVersion), base::Version("0.1"), GetParam().version));
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyUpdate3WebSucceeds(kAppId, AppBundleWebCreateMode::kCreateApp,
                                     STATE_UPDATE_AVAILABLE, S_OK));
}

TEST_P(IntegrationLegacyUpdate3WebNewInstallTest, Install) {
  const base::Version v1("0.1");
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version(kNullVersion), v1, GetParam().version));

  // "expected_install_data_index" is set in `integration_tests_win.cc`,
  // `DoUpdate`.
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      *test_server_, kAppId, "expected_install_data_index",
      UpdateService::Priority::kForeground, base::Version(kNullVersion), v1,
      /*do_fault_injection=*/false,
      /*skip_download=*/false, GetParam().version));

  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyUpdate3WebSucceeds(kAppId, AppBundleWebCreateMode::kCreateApp,
                                     STATE_INSTALL_COMPLETE, S_OK));
  base::DictValue expected_app_state;
  expected_app_state.Set("app_id", kAppId);
  expected_app_state.Set("version", v1.GetString());

  // These values are set in `integration_tests_win.cc`, `DoUpdate`, in the call
  // to `createApp`:
  expected_app_state.Set("ap", "DoUpdateAP");
  expected_app_state.Set("brand_code", "BRND");

  expected_app_state.Set("brand_path", "");
  expected_app_state.Set("ecp", "");
  base::DictValue expected_app_states;
  expected_app_states.Set(kAppId, std::move(expected_app_state));

  ASSERT_NO_FATAL_FAILURE(GetAppStates(expected_app_states));
}

class IntegrationLegacyUpdate3WebTest
    : public ::testing::WithParamInterface<
          std::tuple<TestUpdaterVersion, bool>>,
      public IntegrationTest {
 protected:
  void SetUp() override {
    // TODO(crbug.com/391634935): remove this `if` once the older versions are
    // updated to a version that supports `LegacyInstallApp`.
    if (UseLegacyInstallApp() &&
        (GetSetup().version != base::Version(kUpdaterVersion))) {
      GTEST_SKIP();
    }

    IntegrationTest::SetUp();
    if (IsSkipped()) {
      return;
    }

    test_server_ = std::make_unique<ScopedServer>(test_commands_);
    if (GetSetup().version > base::Version("137.0.0.0")) {
      ExpectInstallEvent(*test_server_, kUpdaterAppId);
      if (!UseLegacyInstallApp()) {
        ExpectInstallEvent(*test_server_, kAppId);
      }
    }
    ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetSetup().updater_setup_path));
    ASSERT_NO_FATAL_FAILURE(UseLegacyInstallApp() ? LegacyInstallApp(kAppId)
                                                  : InstallApp(kAppId));
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

    // Cleanup by overinstalling the current version and uninstalling.
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  }

  TestUpdaterVersion GetSetup() { return std::get<0>(GetParam()); }
  bool UseLegacyInstallApp() { return std::get<1>(GetParam()); }

  std::unique_ptr<ScopedServer> test_server_;
  static constexpr char kAppId[] = "test1";
};

INSTANTIATE_TEST_SUITE_P(
    IntegrationLegacyUpdate3WebTestCases,
    IntegrationLegacyUpdate3WebTest,
    ::testing::Combine(::testing::ValuesIn(GetRealUpdaterVersions()),
                       ::testing::Bool()));

TEST_P(IntegrationLegacyUpdate3WebTest, NoUpdate) {
  ASSERT_NO_FATAL_FAILURE(
      ExpectNoUpdateSequence(*test_server_, kAppId, GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kAppId, AppBundleWebCreateMode::kCreateInstalledApp, STATE_NO_UPDATE,
      S_OK));
}

TEST_P(IntegrationLegacyUpdate3WebTest, DisabledPolicyManual) {
  ASSERT_TRUE(WaitForUpdaterExit());
  base::DictValue dict_policies;
  dict_policies.Set("updatetest1", kPolicyAutomaticUpdatesOnly);
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kAppId, AppBundleWebCreateMode::kCreateInstalledApp, STATE_ERROR,
      GOOPDATE_E_APP_UPDATE_DISABLED_BY_POLICY_MANUAL));
}

TEST_P(IntegrationLegacyUpdate3WebTest, DisabledPolicy) {
  ASSERT_TRUE(WaitForUpdaterExit());
  base::DictValue dict_policies;
  dict_policies.Set("updatetest1", kPolicyDisabled);
  ASSERT_NO_FATAL_FAILURE(SetDictPolicies(dict_policies));
  ExpectLegacyUpdate3WebSucceeds(
      kAppId, AppBundleWebCreateMode::kCreateInstalledApp, STATE_ERROR,
      GOOPDATE_E_APP_UPDATE_DISABLED_BY_POLICY);
}

TEST_P(IntegrationLegacyUpdate3WebTest, CheckForUpdate) {
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.2"), GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kAppId, AppBundleWebCreateMode::kCreateInstalledApp,
      STATE_UPDATE_AVAILABLE, S_OK));
}

TEST_P(IntegrationLegacyUpdate3WebTest, Update) {
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.2"), GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.2"), /*do_fault_injection=*/false,
      /*skip_download=*/false, GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kAppId, AppBundleWebCreateMode::kCreateInstalledApp,
      STATE_INSTALL_COMPLETE, S_OK));
}

TEST_P(IntegrationLegacyUpdate3WebTest, CheckForInstall) {
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.1"), GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyUpdate3WebSucceeds(kAppId, AppBundleWebCreateMode::kCreateApp,
                                     STATE_UPDATE_AVAILABLE, S_OK));
}

TEST_P(IntegrationLegacyUpdate3WebTest, Install) {
  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kAppId, UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.1"), GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      *test_server_, kAppId, "", UpdateService::Priority::kForeground,
      base::Version("0.1"), base::Version("0.1"), /*do_fault_injection=*/false,
      /*skip_download=*/false, GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(
      ExpectLegacyUpdate3WebSucceeds(kAppId, AppBundleWebCreateMode::kCreateApp,
                                     STATE_INSTALL_COMPLETE, S_OK));
}
class IntegrationTestMsi : public IntegrationTest {
 public:
  static constexpr char kMsiAppId[] = "{c28fcf72-bcf2-45c5-8def-31a74ac02012}";

 protected:
  void SetUp() override {
    if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
      GTEST_SKIP();
    }
    IntegrationTest::SetUp();
    if (IsSkipped()) {
      return;
    }
    test_server_ = std::make_unique<ScopedServer>(test_commands_);
    ASSERT_NO_FATAL_FAILURE(RemoveMsiProductData(kMsiProductIdInitialVersion));
    ASSERT_NO_FATAL_FAILURE(RemoveMsiProductData(kMsiProductIdUpdatedVersion));
  }

  void TearDown() override {
    if (IsSkipped()) {
      return;
    }
    // Run the base `TearDown()` (and `Clean()`) even after a fatal failure.
    absl::Cleanup base_teardown = [this] { IntegrationTest::TearDown(); };
    ASSERT_NO_FATAL_FAILURE(RemoveMsiProductData(kMsiProductIdInitialVersion));
    ASSERT_NO_FATAL_FAILURE(RemoveMsiProductData(kMsiProductIdUpdatedVersion));
  }

  void GetMsiPathForVersion(const base::Version& version,
                            base::FilePath& msi_path) {
    ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &msi_path));
    msi_path = msi_path.Append(
        GetInstallerPath(base::StrCat({kMsiAppId, ".", version.GetString()}))
            .AppendUTF8(kMsiCrx)
            .RemoveExtension());
  }

  void InstallMsiWithVersion(const base::Version& version) {
    ExpectInstallEvent(*test_server_, kMsiAppId);
    InstallApp(kMsiAppId, version);
    base::FilePath msi_path;
    ASSERT_NO_FATAL_FAILURE(GetMsiPathForVersion(version, msi_path));
    const std::wstring command = BuildMsiCommandLine({}, {}, msi_path);
    base::Process process = base::LaunchProcess(command, {});
    if (!process.IsValid()) {
      LOG(ERROR) << "Invalid process launching command: " << command;
    }
    int exit_code = -1;
    EXPECT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_timeout(),
                                               &exit_code));
    EXPECT_EQ(0, exit_code);

    ExpectAppInstalled(kMsiAppId, version);
  }

  void RemoveMsiProductData(const std::wstring& msi_product_id) {
    ASSERT_FALSE(msi_product_id.empty());
    for (const auto& [root, key] :
         {std::make_pair(HKEY_LOCAL_MACHINE,
                         L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Instal"
                         L"ler\\UserData\\S-1-5-18\\Products"),
          std::make_pair(HKEY_CLASSES_ROOT, L"Installer\\Products")}) {
      for (const auto& access_mask : {KEY_WOW64_32KEY, KEY_WOW64_64KEY}) {
        base::win::RegKey(root, key, DELETE | access_mask)
            .DeleteKey(msi_product_id.c_str());
      }
    }
  }

  std::unique_ptr<ScopedServer> test_server_;
  static constexpr char kMsiCrx[] = "TestSystemMsiInstaller.msi.crx3";
  static constexpr wchar_t kMsiProductIdInitialVersion[] =
      L"40C670A26D240095081B31C3EDEF2BD2";
  static constexpr wchar_t kMsiProductIdUpdatedVersion[] =
      L"D2B2AC298EFCE2757A975961532CDE7D";
  const base::Version kMsiInitialVersion = base::Version("1.0.0.0");
  const base::Version kMsiUpdatedVersion = base::Version("2.0.0.0");
};

TEST_F(IntegrationTestMsi, Install) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());

  const base::FilePath crx_path = GetInstallerPath(kMsiCrx);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{.app_id = kMsiAppId,
                               .from_version = base::Version({0, 0, 0, 0}),
                               .to_version = kMsiUpdatedVersion,
                               .is_install = true,
                               .should_update = true,
                               .crx_relative_path = crx_path},
      }));

  ASSERT_NO_FATAL_FAILURE(InstallAppViaService(kMsiAppId));
  ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, InstallViaCommandLine) {
  const base::FilePath crx_path = GetInstallerPath(kMsiCrx);
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{.app_id = kMsiAppId,
                               .from_version = base::Version({0, 0, 0, 0}),
                               .to_version = kMsiUpdatedVersion,
                               .is_install = true,
                               .should_update = true,
                               .crx_relative_path = crx_path},
      }));

  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kMsiAppId, /*is_silent_install=*/true, "usagestats=1"));
  ASSERT_TRUE(WaitForUpdaterExit());

  ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, InstallViaCommandLineTwice) {
  const base::FilePath crx_path = GetInstallerPath(kMsiCrx);

  for (int i = 0; i < 2; ++i) {
    if (!i) {
      // The updater only sends a ping for the first install.
      ExpectInstallEvent(*test_server_, kUpdaterAppId);
    }
    ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
        UpdaterScope::kSystem, *test_server_,
        {
            AppUpdateExpectation{
                .app_id = kMsiAppId,
                .from_version =
                    i ? kMsiUpdatedVersion : base::Version(kNullVersion),
                .to_version = kMsiUpdatedVersion,
                .is_install = true,
                .should_update = true,
                .crx_relative_path = crx_path},
        }));
    ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
        kMsiAppId, /*is_silent_install=*/true, "usagestats=1"));
  }

  ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, Upgrade) {
  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  InstallMsiWithVersion(kMsiInitialVersion);

  const base::FilePath crx_path = GetInstallerPath(kMsiCrx);
  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{.app_id = kMsiAppId,
                               .from_version = kMsiInitialVersion,
                               .to_version = kMsiUpdatedVersion,
                               .should_update = true,
                               .crx_relative_path = crx_path},
      }));
  ASSERT_NO_FATAL_FAILURE(RunWake(0));
  ASSERT_TRUE(WaitForUpdaterExit());
  ASSERT_NO_FATAL_FAILURE(ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, RunMockOfflineMetaInstall) {
  base::FilePath msi_path;
  ASSERT_NO_FATAL_FAILURE(GetMsiPathForVersion(kMsiInitialVersion, msi_path));

  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ExpectInstallEvent(*test_server_, kMsiAppId);
  RunMockOfflineMetaInstall(kMsiAppId, kMsiInitialVersion, /*tag=*/{},
                            /*installer_path=*/msi_path,
                            /*arguments=*/"INSTALLER_RESULT=0",
                            /*is_silent_install=*/true,
                            /*platform=*/"win",
                            /*installer_text=*/{},
                            /*always_launch_cmd=*/{},
                            /*expected_exit_code=*/{});

  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ExpectAppInstalled(kMsiAppId, kMsiInitialVersion);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, RunOfflineMetaInstall) {
  base::FilePath exe_path;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_path));
  const base::FilePath test_metainstaller =
      exe_path.Append(L"test_installer")
          .Append(L"TestSystemMsiInstallerStandaloneSetup.exe");
  if (!base::PathExists(test_metainstaller)) {
    // The `//chrome/updater/test/test_installer:test_standalone_msi_installer`
    // target is only built if the host OS is Windows.
    GTEST_SKIP();
  }

  ExpectInstallEvent(*test_server_, kUpdaterAppId);
  ExpectInstallEvent(*test_server_, kMsiAppId);
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      kMsiAppId, /*is_silent_install=*/true,
      /*tag=*/
      base::StrCat(
          {"appguid=", kMsiAppId, "&needsadmin=",
           IsSystemInstall(GetUpdaterScopeForTesting()) ? "true" : "false"}),
      /*child_window_text_to_find=*/{},
      /*always_launch_cmd=*/false,
      /*verify_app_logo_loaded=*/false,
      /*wait_for_the_installer=*/true,
      /*expected_exit_code=*/0,
      /*additional_switches=*/{}, test_metainstaller));

  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(IntegrationTestMsi, RunOfflineMetaInstallTwice) {
  base::FilePath exe_path;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_path));
  const base::FilePath test_metainstaller =
      exe_path.Append(L"test_installer")
          .Append(L"TestSystemMsiInstallerStandaloneSetup.exe");
  if (!base::PathExists(test_metainstaller)) {
    // The `//chrome/updater/test/test_installer:test_standalone_msi_installer`
    // target is only built if the host OS is Windows.
    GTEST_SKIP();
  }

  for (int i = 0; i < 2; ++i) {
    if (!i) {
      // The updater only sends a ping for the first install.
      ExpectInstallEvent(*test_server_, kUpdaterAppId);
    }
    ExpectInstallEvent(*test_server_, kMsiAppId);
    ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
        kMsiAppId, /*is_silent_install=*/true,
        /*tag=*/
        base::StrCat(
            {"appguid=", kMsiAppId, "&needsadmin=",
             IsSystemInstall(GetUpdaterScopeForTesting()) ? "true" : "false"}),
        /*child_window_text_to_find=*/{},
        /*always_launch_cmd=*/false,
        /*verify_app_logo_loaded=*/false,
        /*wait_for_the_installer=*/true,
        /*expected_exit_code=*/0,
        /*additional_switches=*/{}, test_metainstaller));
  }

  ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

struct IntegrationInstallerResultsTestCase {
  const bool interactive_install;
  const std::string command_line_args;
  const UpdateService::ErrorCategory error_category;
  const int error_code;
  const std::string installer_text;
  const std::string installer_cmd_line;
  const std::string custom_app_response;
  const std::optional<bool> always_launch_cmd;
  const std::optional<std::string> tag;
  // The exit code of the install, if it isn't `error_code`.
  const std::optional<int> expected_exit_code;
};

class IntegrationInstallerResultsTest
    : public ::testing::WithParamInterface<
          std::tuple<TestUpdaterVersion, IntegrationInstallerResultsTestCase>>,
      public IntegrationTestMsi {
 public:
  const TestUpdaterVersion& GetSetup() const { return std::get<0>(GetParam()); }
  const IntegrationInstallerResultsTestCase& GetTestCase() const {
    return std::get<1>(GetParam());
  }
  int GetExpectedExitCode() const {
    return GetTestCase().expected_exit_code.value_or(GetTestCase().error_code);
  }

 protected:
  bool IsCurrentVersion() const {
    return GetSetup().version == base::Version(kUpdaterVersion);
  }

  void SetUp() override {
    // Evaluate per-`TEST_P` parameter skips before
    // `IntegrationTestMsi::SetUp()` so inapplicable cases do not run
    // `IntegrationTest::SetUp()`, start `ScopedServer`, or enter test mode.
    std::string_view test_name =
        ::testing::UnitTest::GetInstance()->current_test_info()->name();
    test_name = base::RemovePrefix(test_name, "DISABLED_").value_or(test_name);
    if (test_name.starts_with("TestCases/")) {
      if (!IsCurrentVersion()) {
        GTEST_SKIP();
      }
    } else if (test_name.starts_with("OnDemandTestCases/")) {
      if (GetTestCase().interactive_install) {
        GTEST_SKIP();
      }
      // TODO(crbug.com/382059245): remove this `if` once the older versions are
      // updated to a version that supports a success `kExitCode`.
      if (GetTestCase().command_line_args.starts_with("INSTALLER_RESULT=4") &&
          !IsCurrentVersion()) {
        GTEST_SKIP();
      }
    } else if (test_name.starts_with("RunMockOfflineMetaInstall/")) {
      if (!IsCurrentVersion() || !GetTestCase().custom_app_response.empty() ||
          !GetTestCase().interactive_install) {
        GTEST_SKIP();
      }
    } else {
      FAIL() << "Unhandled test name: " << test_name;
    }
    set_up_called_ = true;
    IntegrationTestMsi::SetUp();
  }

  void TearDown() override {
    if (set_up_called_) {
      IntegrationTestMsi::TearDown();
    }
  }

 private:
  bool set_up_called_ = false;
};

INSTANTIATE_TEST_SUITE_P(
    IntegrationInstallerResultsTestCases,
    IntegrationInstallerResultsTest,
    ::testing::Combine(
        ::testing::ValuesIn(GetRealUpdaterVersions()),
        ::testing::ValuesIn(std::vector<IntegrationInstallerResultsTestCase>{
            // InstallerResult::kMsiError, explicit error code.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=2 INSTALLER_ERROR=1603",
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = 1603,
                .installer_text =
                    "Installer error: Fatal error during installation. ",
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // `InstallerResult::kCustomError`, implicit error code
            // `kErrorApplicationInstallerFailed`.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=1 "
                                     "INSTALLER_RESULT_UI_STRING=TestUIString",
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = kErrorApplicationInstallerFailed,
                .installer_text = "TestUIString",
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // InstallerResult::kSystemError, explicit error code.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=3 INSTALLER_ERROR=99",
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = 99,
                .installer_text = "Installer error: 0x63",
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // InstallerResult::kSuccess.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // Silent install with a launch command, InstallerResult::kSuccess,
            // will not run `more.com` since silent install.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=0 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
            },

            // Silent install with a launch command, InstallerResult::kExitCode
            // with a zero exit code, will not run `more.com` since silent
            // install.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=4 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
            },

            // InstallerResult::kMsiError, `ERROR_SUCCESS_REBOOT_REQUIRED`.
            {
                .interactive_install = false,
                .command_line_args = base::StrCat(
                    {"INSTALLER_RESULT=2 INSTALLER_ERROR=",
                     base::NumberToString(ERROR_SUCCESS_REBOOT_REQUIRED)}),
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = ERROR_SUCCESS_REBOOT_REQUIRED,
                .installer_text =
                    "Reboot required: The requested operation is successful. "
                    "Changes "
                    "will not be effective until the system is rebooted. ",
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // InstallerResult::kMsiError, `ERROR_INSTALL_ALREADY_RUNNING`.
            {
                .interactive_install = false,
                .command_line_args = base::StrCat(
                    {"INSTALLER_RESULT=2 INSTALLER_ERROR=",
                     base::NumberToString(ERROR_INSTALL_ALREADY_RUNNING)}),
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code = GOOPDATEINSTALL_E_INSTALL_ALREADY_RUNNING,
                .installer_text =
                    "Installer error: Another installation is already in "
                    "progress. "
                    "Complete that installation before proceeding with this "
                    "install. ",
                .installer_cmd_line = {},
                .custom_app_response = {},
            },

            // Interactive install via the command line with a launch command,
            // InstallerResult::kSuccess, will run `more.com` since interactive
            // install.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
            },

            // Interactive install via the command line with a launch command,
            // InstallerResult::kExitCode with a zero exit code, will run
            // `more.com` since success exit code and interactive install.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=4 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
            },

            // Silent install with a launch command, with `always_launch_cmd`
            // set to
            // `true`, InstallerResult::kSuccess, will run `more.com` even for
            // silent install.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=0 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kNone,
                .error_code = 0,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
                .always_launch_cmd = true,
            },

            // Silent install with a launch command, with `always_launch_cmd`
            // set to `true`, InstallerResult::kMsiError, explicit error
            // code.
            {
                .interactive_install = false,
                .command_line_args = "INSTALLER_RESULT=2 INSTALLER_ERROR=1603 "
                                     "REGISTER_LAUNCH_COMMAND=more.com",
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = 1603,
                .installer_text = {},
                .installer_cmd_line = "more.com",
                .custom_app_response = {},
                .always_launch_cmd = true,
            },

            // Interactive install, InstallerResult::kMsiError,
            // `ERROR_SUCCESS_REBOOT_REQUIRED`.
            {
                .interactive_install = true,
                .command_line_args = base::StrCat(
                    {"INSTALLER_RESULT=2 INSTALLER_ERROR=",
                     base::NumberToString(ERROR_SUCCESS_REBOOT_REQUIRED)}),
                .error_category = UpdateService::ErrorCategory::kInstaller,
                .error_code = ERROR_SUCCESS_REBOOT_REQUIRED,
                .installer_text = base::WideToUTF8(
                    GetLocalizedStringF(IDS_TEXT_RESTART_COMPUTER_BASE, L"")),
                .installer_cmd_line = {},
                .custom_app_response = {},
                // `ERROR_SUCCESS_REBOOT_REQUIRED` counts as a successful
                // install.
                .expected_exit_code = kErrorOk,
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::UNKNOWN_APPLICATION` error,
            // Afrikaans language.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code = std::to_underlying(
                    update_client::ProtocolError::UNKNOWN_APPLICATION),
                .installer_text = "Kan nie installeer nie, die app is onbekend "
                                  "aan die bediener.",
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-unknownApplication\"}"}),
                .tag = "lang=af&usagestats=1",
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::OS_NOT_SUPPORTED` error, which
            // exits with `GOOPDATE_E_OS_NOT_SUPPORTED`.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kUpdateCheck,
                .error_code = std::to_underlying(
                    update_client::ProtocolError::OS_NOT_SUPPORTED),
                .installer_text = base::WideToUTF8(
                    GetLocalizedString(IDS_OS_NOT_SUPPORTED_BASE)),
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-osnotsupported\"}"}),
                .expected_exit_code = GOOPDATE_E_OS_NOT_SUPPORTED,
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::HW_NOT_SUPPORTED` error.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code = std::to_underlying(
                    update_client::ProtocolError::HW_NOT_SUPPORTED),
                .installer_text = base::WideToUTF8(
                    GetLocalizedString(IDS_HW_NOT_SUPPORTED_BASE)),
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-hwnotsupported\"}"}),
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::NO_HASH` error.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code =
                    std::to_underlying(update_client::ProtocolError::NO_HASH),
                .installer_text =
                    base::WideToUTF8(GetLocalizedString(IDS_NO_HASH_BASE)),
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-hash\"}"}),
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::UNSUPPORTED_PROTOCOL` error.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code = std::to_underlying(
                    update_client::ProtocolError::UNSUPPORTED_PROTOCOL),
                .installer_text = base::WideToUTF8(
                    GetLocalizedString(IDS_UNSUPPORTED_PROTOCOL_BASE)),
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-unsupportedprotocol\"}"}),
            },

            // Interactive install via the command line,
            // `update_client::ProtocolError::INTERNAL` error.
            {
                .interactive_install = true,
                .command_line_args = "INSTALLER_RESULT=0",
                .error_category = UpdateService::ErrorCategory::kInstall,
                .error_code =
                    std::to_underlying(update_client::ProtocolError::INTERNAL),
                .installer_text =
                    base::WideToUTF8(GetLocalizedString(IDS_INTERNAL_BASE)),
                .installer_cmd_line = {},
                .custom_app_response = base::StrCat(
                    {"{\"appid\":\"", IntegrationTestMsi::kMsiAppId,
                     "\",\"status\":\"error-internal\"}"}),
            },
        })));

TEST_P(IntegrationInstallerResultsTest, TestCases) {
  // Inapplicable parameterized cases are skipped in
  // `IntegrationInstallerResultsTest::SetUp()`.
  const base::FilePath crx_relative_path = GetInstallerPath(kMsiCrx);
  const bool should_install_successfully =
      !GetTestCase().error_code ||
      GetTestCase().error_code == ERROR_SUCCESS_REBOOT_REQUIRED;
  const bool always_launch_cmd =
      GetTestCase().always_launch_cmd.value_or(false);

  if (GetSetup().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
  }
  if (!GetTestCase().interactive_install && !always_launch_cmd) {
    ASSERT_NO_FATAL_FAILURE(Install());
    ASSERT_NO_FATAL_FAILURE(ExpectInstalled());
  }

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = GetTestCase().command_line_args,
              .app_id = kMsiAppId,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kMsiUpdatedVersion,
              .is_install = true,
              .should_update = should_install_successfully,
              .crx_relative_path = crx_relative_path,
              .always_serve_crx = GetTestCase().custom_app_response.empty(),
              .error_category = GetTestCase().error_category,
              .error_code = GetTestCase().error_code,
              .event_type = update_client::protocol_request::kEventInstall,
              .custom_app_response = GetTestCase().custom_app_response},
      }));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

  if (GetTestCase().interactive_install || always_launch_cmd) {
    ASSERT_NO_FATAL_FAILURE(
        InstallUpdaterAndApp(kMsiAppId, !GetTestCase().interactive_install,
                             GetTestCase().tag.value_or("usagestats=1"),
                             GetTestCase().installer_text, always_launch_cmd,
                             /*verify_app_logo_loaded=*/false,
                             /*wait_for_the_installer=*/true,
                             /*expected_exit_code=*/GetExpectedExitCode()));
    ASSERT_TRUE(WaitForUpdaterExit());
  } else {
    std::optional<int64_t> crx_file_size;
    {
      base::FilePath exe_path;
      ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &exe_path));
      const base::FilePath crx_path = exe_path.Append(crx_relative_path);
      crx_file_size = base::GetFileSize(crx_path);
      ASSERT_TRUE(crx_file_size.has_value());
    }
    ASSERT_NO_FATAL_FAILURE(InstallAppViaService(
        kMsiAppId,
        base::DictValue()
            .Set(
                "expected_update_state",
                base::DictValue()
                    .Set("app_id", kMsiAppId)
                    .Set("state",
                         std::to_underlying(
                             should_install_successfully
                                 ? UpdateService::UpdateState::State::kUpdated
                                 : UpdateService::UpdateState::State::
                                       kUpdateError))
                    .Set("next_version", kMsiUpdatedVersion.GetString())
                    .Set("downloaded_bytes",
                         static_cast<int>(crx_file_size.value()))
                    .Set("total_bytes", static_cast<int>(crx_file_size.value()))
                    .Set("install_progress", -1)
                    .Set("error_category",
                         should_install_successfully
                             ? 0
                             : std::to_underlying(GetTestCase().error_category))
                    .Set("error_code", GetTestCase().error_code)
                    .Set("extra_code1", 0)
                    .Set("installer_text", GetTestCase().installer_text)
                    .Set("installer_cmd_line",
                         GetTestCase().installer_cmd_line))
            .Set("expected_result", 0)));
  }

  if (should_install_successfully) {
    ExpectAppInstalled(kMsiAppId, kMsiUpdatedVersion);
    if (!GetTestCase().installer_cmd_line.empty()) {
      const std::wstring post_install_launch_command_line =
          base::UTF8ToWide(GetTestCase().installer_cmd_line);
      EXPECT_EQ(test::IsProcessRunning(post_install_launch_command_line),
                GetTestCase().interactive_install || always_launch_cmd);
      EXPECT_TRUE(test::KillProcesses(post_install_launch_command_line, 0));
    }
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  } else {
    ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kMsiAppId));

    // Wait for the updater to uninstall itself automatically since the app
    // failed to install, and there are now no apps to manage.
    ASSERT_TRUE(WaitForUpdaterExit());
  }
}

TEST_P(IntegrationInstallerResultsTest, OnDemandTestCases) {
  // Inapplicable parameterized cases are skipped in
  // `IntegrationInstallerResultsTest::SetUp()`.
  const base::FilePath crx_relative_path = GetInstallerPath(kMsiCrx);
  const bool should_install_successfully =
      !GetTestCase().error_code ||
      GetTestCase().error_code == ERROR_SUCCESS_REBOOT_REQUIRED;

  if (GetSetup().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
  }
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetSetup().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp(kMsiAppId, base::Version({0, 0, 0, 0})));

  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kMsiAppId, UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), kMsiUpdatedVersion, GetSetup().version));

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = GetTestCase().command_line_args,
              .app_id = kMsiAppId,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kMsiUpdatedVersion,
              .should_update = should_install_successfully,
              .crx_relative_path = crx_relative_path,
              .always_serve_crx = GetTestCase().custom_app_response.empty(),
              .error_category = GetTestCase().error_category,
              .error_code = GetTestCase().error_code,
              .custom_app_response = GetTestCase().custom_app_response},
      },
      /*request_matcher=*/std::nullopt, GetSetup().version));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kMsiAppId, AppBundleWebCreateMode::kCreateInstalledApp,
      should_install_successfully ? STATE_INSTALL_COMPLETE : STATE_ERROR,
      GetTestCase().error_code));

  // Cleanup by overinstalling the current version and uninstalling.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_P(IntegrationInstallerResultsTest, RunMockOfflineMetaInstall) {
  // Inapplicable parameterized cases are skipped in
  // `IntegrationInstallerResultsTest::SetUp()`.
  base::FilePath msi_path;
  ASSERT_NO_FATAL_FAILURE(GetMsiPathForVersion(kMsiInitialVersion, msi_path));

  ExpectInstallEvent(*test_server_, kUpdaterAppId);

  // This can be either a success or a failure, but is always an install event.
  ExpectInstallEvent(*test_server_, kMsiAppId);

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

  const bool always_launch_cmd =
      GetTestCase().always_launch_cmd.value_or(false);
  const bool expect_success =
      !GetTestCase().error_code ||
      GetTestCase().error_code == ERROR_SUCCESS_REBOOT_REQUIRED;

  RunMockOfflineMetaInstall(
      kMsiAppId, kMsiInitialVersion, GetTestCase().tag.value_or("usagestats=1"),
      /*installer_path=*/msi_path,
      /*arguments=*/GetTestCase().command_line_args,
      /*is_silent_install=*/!GetTestCase().interactive_install,
      /*platform=*/"win", GetTestCase().installer_text, always_launch_cmd,
      /*expected_exit_code=*/GetExpectedExitCode());

  if (expect_success) {
    ExpectAppInstalled(kMsiAppId, kMsiInitialVersion);
    if (!GetTestCase().installer_cmd_line.empty()) {
      const std::wstring post_install_launch_command_line =
          base::UTF8ToWide(GetTestCase().installer_cmd_line);
      EXPECT_EQ(test::IsProcessRunning(post_install_launch_command_line),
                GetTestCase().interactive_install || always_launch_cmd);
      EXPECT_TRUE(test::KillProcesses(post_install_launch_command_line, 0));
    }
    ASSERT_NO_FATAL_FAILURE(Uninstall());
  } else {
    ASSERT_NO_FATAL_FAILURE(ExpectNotRegistered(kMsiAppId));

    // Wait for the updater to uninstall itself automatically since the app
    // failed to install, and there are now no apps to manage.
    ASSERT_TRUE(WaitForUpdaterExit());
  }
}

class IntegrationInstallerResultsNewInstallsTest
    : public ::testing::WithParamInterface<TestUpdaterVersion>,
      public IntegrationTestMsi {};

INSTANTIATE_TEST_SUITE_P(IntegrationInstallerResultsNewInstallsTestCases,
                         IntegrationInstallerResultsNewInstallsTest,
                         ::testing::ValuesIn(GetRealUpdaterVersions()));

TEST_P(IntegrationInstallerResultsNewInstallsTest, OnDemandCancel) {
  // Delay download a bit to allow cancellation.
  test_server_->set_download_delay(base::Seconds(5));

  const base::FilePath crx_relative_path = GetInstallerPath(kMsiCrx);

  if (GetParam().version > base::Version("137.0.0.0")) {
    ExpectInstallEvent(*test_server_, kUpdaterAppId);
  }
  ASSERT_NO_FATAL_FAILURE(SetupRealUpdater(GetParam().updater_setup_path));
  ASSERT_NO_FATAL_FAILURE(InstallApp(kMsiAppId, base::Version({0, 0, 0, 0})));

  ASSERT_NO_FATAL_FAILURE(ExpectUpdateCheckSequence(
      *test_server_, kMsiAppId, UpdateService::Priority::kForeground,
      base::Version({0, 0, 0, 0}), kMsiUpdatedVersion, GetParam().version));

  ASSERT_NO_FATAL_FAILURE(ExpectAppsUpdateSequence(
      UpdaterScope::kSystem, *test_server_,
      {
          AppUpdateExpectation{
              .args = "INSTALLER_RESULT=0",
              .app_id = kMsiAppId,
              .from_version = base::Version({0, 0, 0, 0}),
              .to_version = kMsiUpdatedVersion,
              .crx_relative_path = crx_relative_path,
              .always_serve_crx = true,
              .error_code =
                  std::to_underlying(update_client::ServiceError::CANCELLED),
              .event_type = update_client::protocol_request::kEventInstall},
      },
      /*request_matcher=*/std::nullopt, GetParam().version));
  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(*test_server_));

  ASSERT_NO_FATAL_FAILURE(ExpectLegacyUpdate3WebSucceeds(
      kMsiAppId, AppBundleWebCreateMode::kCreateApp, STATE_ERROR,
      std::to_underlying(update_client::ServiceError::CANCELLED),
      /*cancel_when_downloading=*/true));

  // Cleanup by overinstalling the current version and uninstalling.
  ASSERT_NO_FATAL_FAILURE(Install());
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}
#endif  // BUILDFLAG(IS_WIN)

// Event logging is only implemented on Mac and Windows.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

class EventLoggingIntegrationTest : public IntegrationTest {
 public:
  void SetUp() override {
    IntegrationTest::SetUp();
    ClearPermissionProviderAllowsUsageStats();
  }

  void TearDown() override {
    ClearPermissionProviderAllowsUsageStats();
    IntegrationTest::TearDown();
  }

 protected:
  // Configures whether the provided event logging permission provider enables
  // usage stats.
  void SetPermissionProviderAllowsUsageStats(bool allowed) {
#if BUILDFLAG(IS_MAC)
    test_commands_->SetAppAllowsUsageStats(provider().directory_name, allowed);
#else
    test_commands_->SetAppAllowsUsageStats(provider().app_id, allowed);
#endif
  }

  void ClearPermissionProviderAllowsUsageStats() {
#if BUILDFLAG(IS_MAC)
    test_commands_->ClearAppAllowsUsageStats(provider().directory_name);
#else
    test_commands_->ClearAppAllowsUsageStats(provider().app_id);
#endif
  }

  const EventLoggingPermissionProvider& provider() {
    static base::NoDestructor<EventLoggingPermissionProvider> provider({
        .app_id = "googletest",
#if BUILDFLAG(IS_MAC)
        .directory_name = "googletest",
#endif
    });
    return *provider.get();
  }
};

TEST_F(EventLoggingIntegrationTest, SendsLogs) {
  const base::Version v1("1");

  ScopedServer test_update_server(test_commands_);
  ScopedServer test_event_logging_server(test_commands_);
  EnterTestMode(test_update_server.update_url(),
                test_update_server.crash_upload_url(),
                /*app_logo_url=*/{},
                test_event_logging_server.event_logging_url(), base::Minutes(5),
                /*server_keep_alive_time=*/base::Seconds(2), provider());

  ExpectInstallEvent(test_update_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_update_server, provider().app_id, /*install_data_index=*/"",
      UpdateService::Priority::kForeground, base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      provider().app_id, /*is_silent_install=*/true, /*tag=*/""));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(
      SetPermissionProviderAllowsUsageStats(/*allowed=*/true));

  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateCheckSequence(test_update_server, provider().app_id,
                                UpdateService::Priority::kForeground, v1, v1));
  test_event_logging_server.ExpectOnce(
      {request::GetPathMatcher(test_event_logging_server.event_logging_path()),
       base::BindRepeating([](const HttpRequest& request)
                               -> testing::AssertionResult {
         enterprise_companion::telemetry_logger::proto::LogRequest log_request;
         if (!log_request.ParseFromString(request.decoded_content)) {
           return testing::AssertionFailure() << "Failed to parse log request";
         }
         return testing::AssertionSuccess();
       })},
      enterprise_companion::telemetry_logger::proto::LogResponse()
          .SerializeAsString(),
      net::HTTP_OK);
  ASSERT_NO_FATAL_FAILURE(CheckForUpdate(provider().app_id));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_update_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

TEST_F(EventLoggingIntegrationTest, SkipsLoggingWhenDisallowed) {
  const base::Version v1("1");

  ScopedServer test_update_server(test_commands_);
  ScopedServer test_event_logging_server(test_commands_);
  EnterTestMode(test_update_server.update_url(),
                test_update_server.crash_upload_url(),
                /*app_logo_url=*/{},
                test_event_logging_server.event_logging_url(), base::Minutes(5),
                /*server_keep_alive_time=*/base::Seconds(2), provider());

  ExpectInstallEvent(test_update_server, kUpdaterAppId);
  ASSERT_NO_FATAL_FAILURE(ExpectInstallSequence(
      test_update_server, provider().app_id, /*install_data_index=*/"",
      UpdateService::Priority::kForeground, base::Version({0, 0, 0, 0}), v1));
  ASSERT_NO_FATAL_FAILURE(InstallUpdaterAndApp(
      provider().app_id, /*is_silent_install=*/true, /*tag=*/""));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(
      SetPermissionProviderAllowsUsageStats(/*allowed=*/false));

  ASSERT_NO_FATAL_FAILURE(
      ExpectUpdateCheckSequence(test_update_server, provider().app_id,
                                UpdateService::Priority::kForeground, v1, v1));
  ASSERT_NO_FATAL_FAILURE(CheckForUpdate(provider().app_id));
  ASSERT_TRUE(WaitForUpdaterExit());

  ASSERT_NO_FATAL_FAILURE(ExpectUninstallPing(test_update_server));
  ASSERT_NO_FATAL_FAILURE(Uninstall());
}

#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

}  // namespace updater::test
