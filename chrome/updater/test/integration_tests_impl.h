// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_TEST_INTEGRATION_TESTS_IMPL_H_
#define CHROME_UPDATER_TEST_INTEGRATION_TESTS_IMPL_H_

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/time/time.h"
#include "base/version.h"
#include "build/build_config.h"
#include "chrome/updater/external_constants.h"
#include "chrome/updater/registration_data.h"
#include "chrome/updater/test/json_matchers.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/updater_version.h"
#include "components/update_client/protocol_definition.h"
#include "components/update_client/update_client_errors.h"
#include "net/http/http_status_code.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <wrl/client.h>

#include "base/process/process_iterator.h"
#include "chrome/updater/app/server/win/updater_legacy_idl.h"
#elif BUILDFLAG(IS_LINUX)
#include <string_view>

#include "base/process/process_iterator.h"
#endif

namespace base {
class CommandLine;
class DictValue;
class ListValue;
}  // namespace base

namespace updater {
enum class UpdaterScope;
}  // namespace updater

namespace wireless_android_enterprise_devicemanagement {
class OmahaSettingsClientProto;
}  // namespace wireless_android_enterprise_devicemanagement

namespace updater::test {

class ScopedServer;

#if !BUILDFLAG(IS_WIN)
// File name of the test app installer script, in the `test_installer` build
// directory and in each test app CRX.
inline constexpr char kTestAppSetupScript[] = "test_app_setup.sh";
#endif  // !BUILDFLAG(IS_WIN)

enum class AppBundleWebCreateMode {
  kCreateApp = 0,
  kCreateInstalledApp = 1,
};

// Per-app expectation for `ExpectAppsUpdateSequence()`. Requires non-empty
// `app_id` and `response_status` and a valid `from_version`. Requires a valid
// `to_version` when `custom_app_response` is empty, `should_update` is true, or
// `always_serve_crx` is true; and a non-empty `crx_relative_path` when
// `custom_app_response` is empty or a CRX download is expected
// (`(should_update || always_serve_crx) && from_version != to_version`). See
// `ExpectAppsUpdateSequence()` for request and ping matching.
struct AppUpdateExpectation {
  const std::string args;
  const std::string app_id;
  const base::Version from_version;
  const base::Version to_version;
  const bool is_install = false;
  const bool should_update = false;
  const bool allow_rollback = false;
  const std::string target_version_prefix;
  const std::string target_channel;
  const base::FilePath crx_relative_path;
  const bool always_serve_crx = false;
  const UpdateService::ErrorCategory error_category =
      UpdateService::ErrorCategory::kService;
  const int error_code =
      std::to_underlying(update_client::ServiceError::UPDATE_DISABLED);
  const int event_type = update_client::protocol_request::kEventUpdate;
  const std::string custom_app_response;
  const std::string response_status = "ok";

  // Whether the update check must set `updatecheck.updatedisabled` for the
  // app. Requires `!should_update`.
  const bool update_disabled = false;
};

struct TestUpdaterVersion {
  base::FilePath updater_setup_path;
  base::Version version;
};

// Returns the path to the updater installer program (in the build output
// directory). This is typically the updater setup, or the updater itself for
// the platforms where a setup program is not provided.
base::FilePath GetSetupExecutablePath();

// Returns the process executable names matched during tests. On Linux, also
// includes " (deleted)"-suffixed names for unlinked executables.
std::set<base::FilePath::StringType> GetTestProcessNames();

#if BUILDFLAG(IS_WIN)
// Filters to processes that match the current and older updater versions.
class VersionProcessFilter : public base::ProcessFilter {
 public:
  VersionProcessFilter();
  ~VersionProcessFilter() override;

  bool Includes(const base::ProcessEntry& entry) const override;

 private:
  const std::vector<base::Version> versions_;
};
#elif BUILDFLAG(IS_LINUX)
inline constexpr std::string_view kDeletedExeSuffix = " (deleted)";

// Filters Linux processes to test updater and launcher executables across both
// scopes, ignoring one trailing " (deleted)" suffix. Snapshots allowed paths at
// construction time. `Includes()` reads live `/proc/<pid>/exe` and returns
// false if unreadable (e.g., system-scope processes without root) or exited.
class UpdaterProcessFilter : public base::ProcessFilter {
 public:
  UpdaterProcessFilter();
  UpdaterProcessFilter(const UpdaterProcessFilter&) = delete;
  UpdaterProcessFilter& operator=(const UpdaterProcessFilter&) = delete;
  ~UpdaterProcessFilter() override;

  // base::ProcessFilter:
  bool Includes(const base::ProcessEntry& entry) const override;

  // Returns true if `exe_path` (optionally suffixed with " (deleted)") matches
  // a snapshotted updater or launcher path verbatim (without canonicalizing
  // `exe_path`).
  bool IncludesExecutablePath(const base::FilePath& exe_path) const;

 private:
  const base::FilePath::StringType updater_name_;
  const std::set<base::FilePath> launcher_paths_;
  const std::set<base::FilePath> updater_dirs_;
  const std::set<base::FilePath> temp_dirs_;
};
#endif

// Ensures test processes are not running after the function is called.
void CleanProcesses();

// Verifies that test processes are not running.
void ExpectCleanProcesses();

// Prints the provided file to stdout.
void PrintFile(const base::FilePath& file);

// Returns all the `updater*.log` files found in the temp directory for the
// current test scope.
std::vector<base::FilePath> GetUpdaterLogFilesInTmp();

// Prints the updater.log file to stdout.
void PrintLog(UpdaterScope scope);

// Removes traces of the updater from the system. It is best to run this at the
// start of each test in case a previous crash or timeout on the machine running
// the test left the updater in an installed or partially installed state.
void Clean(UpdaterScope scope);

#if BUILDFLAG(IS_WIN)
// Expects that the no temporary directories created by `update_client` remain.
void ExpectCleanUpdateClientTempDirectories(UpdaterScope scope);
#endif  // BUILDFLAG(IS_WIN)

// Expects that the system is in a clean state, i.e. no updater is installed and
// no traces of an updater exist. Should be run at the start and end of each
// test.
void ExpectClean(UpdaterScope scope);

// The overinstall timeout for `EnterTestMode`. Different for windows/mac/linux.
base::TimeDelta GetOverinstallTimeoutForEnterTestMode();

// Places the updater into test mode (redirect server URLs and disable CUP).
void EnterTestMode(const GURL& update_url,
                   const GURL& crash_upload_url,
                   const GURL& app_logo_url,
                   const GURL& event_logging_url,
                   base::TimeDelta idle_timeout,
                   base::TimeDelta server_keep_alive_time,
                   std::optional<EventLoggingPermissionProvider>
                       event_logging_permission_provider);

// Takes the updater our of the test mode by deleting the external constants
// JSON file.
void ExitTestMode(UpdaterScope scope);

// Sets the dict policies that are surfaced via external constants.
void SetDictPolicies(const base::DictValue& values);

// Sets platform policies. Platform policy is group policy on Windows, and
// Managed Preferences on macOS.
void SetPlatformPolicies(const base::DictValue& values);

// Sets whether the machine is in managed state.
void SetMachineManaged(bool is_managed_device);

// Expects to find no crashes. If there are any crashes, causes the test to
// fail. Copies any crashes found to the isolate directory. In system scope,
// this checks for crashes from both the system and the user updaters.
void ExpectNoCrashes(UpdaterScope scope);

// Copies the logs to a location where they can be retrieved by ResultDB.
void CopyLog(const base::FilePath& src_dir, const std::string& infix);

// Expects that the updater is installed on the system.
void ExpectInstalled(UpdaterScope scope);

// Installs the updater.
void Install(UpdaterScope scope, const base::ListValue& switches);

// Installs the updater and an app via the command line. If
// `wait_for_the_installer` is true, waits for the install to exit and expects
// `expected_exit_code`. If `child_window_text_to_find` isn't empty, closes the
// dialog that shows that text before waiting. That requires Windows,
// `is_silent_install` false, and `wait_for_the_installer` true.
void InstallUpdaterAndApp(UpdaterScope scope,
                          const std::string& app_id,
                          bool is_silent_install,
                          const std::string& tag,
                          const std::string& child_window_text_to_find,
                          bool always_launch_cmd,
                          bool verify_app_logo_loaded,
                          bool wait_for_the_installer,
                          int expected_exit_code,
                          const base::ListValue& additional_switches,
                          const base::FilePath& updater_path);

// Expects that the updater is installed on the system and the specified
// version is active.
void ExpectVersionActive(UpdaterScope scope, const std::string& version);
void ExpectVersionNotActive(UpdaterScope scope, const std::string& version);

// Uninstalls the updater. If the updater was installed during the test, it
// should be uninstalled before the end of the test to avoid having an actual
// live updater on the machine that ran the test.
void Uninstall(UpdaterScope scope);

// Runs the wake client and wait for it to exit. Assert that it exits with
// `exit_code`. The server should exit a few seconds after.
void RunWake(UpdaterScope scope, int exit_code, const base::Version& version);

// Runs the wake-all client and wait for it to exit. Assert that it exits with
// kErrorOk. The server should exit a few seconds after.
void RunWakeAll(UpdaterScope scope);

// As RunWake, but runs the wake client for whatever version of the server is
// active, rather than kUpdaterVersion.
void RunWakeActive(UpdaterScope scope, int exit_code);

// Starts an updater process with switch `--crash-me`.
void RunCrashMe(UpdaterScope scope);

// Runs the server and waits for it to exit. Assert that it exits with
// `exit_code`.
void RunServer(UpdaterScope scope, int exit_code, bool internal);

// Runs the UpdateApps client and wait for it to exit. Assert that it exits with
// `exit_code`. The server should exit a few seconds after.
void RunUpdateApps(UpdaterScope scope,
                   int exit_code,
                   const base::Version& version);

// Invokes the active instance's UpdateService::Update (via RPC) for an app.
void Update(UpdaterScope scope,
            const std::string& app_id,
            const std::string& install_data_index);

// Invokes the active instance's UpdateService::CheckForUpdate (via RPC) for an
// app.
void CheckForUpdate(UpdaterScope scope, const std::string& app_id);

// Invokes UpdateService::CheckForUpdate (via RPC) for the opposite scope of the
// given `scope` and `app_id`.
void ExpectCheckForUpdateOppositeScopeFails(UpdaterScope scope,
                                            const std::string& app_id);

// Invokes the active instance's UpdateService::UpdateAll (via RPC).
void UpdateAll(UpdaterScope scope);

// Invokes the active instance's UpdateService::Install (via RPC) for an
// app.
void InstallAppViaService(UpdaterScope scope,
                          const std::string& app_id,
                          const base::DictValue& expected_final_values);

void GetAppStates(UpdaterScope updater_scope,
                  const base::DictValue& expected_app_states);

// Deletes `path` (a file, empty directory, or link itself) in the current
// process, ignoring `scope`. Succeeds if absent; fails the test fatally on
// error or timeout. On Windows, sleeps between retries of transient errors on
// the calling thread up to `TestTimeouts::action_timeout()` until `path` is
// absent, including while delete-pending; other platforms try once.
void DeleteFile(UpdaterScope scope, const base::FilePath& path);

#if BUILDFLAG(IS_WIN)
// Retries `delete_fn(path)` on transient Win32 errors (reading the thread last
// error when `delete_fn` returns false), sleeping on the calling thread up to
// `timeout` (defaulting to `TestTimeouts::action_timeout()`), until `path` is
// absent (`ERROR_FILE_NOT_FOUND` or `ERROR_PATH_NOT_FOUND`). Returns
// `std::nullopt` on success, or the last failing Win32 error code.
[[nodiscard]] std::optional<DWORD> RetryDeleteFile(
    const base::FilePath& path,
    base::FunctionRef<bool(const base::FilePath&)> delete_fn,
    std::optional<base::TimeDelta> timeout = std::nullopt);
#endif  // BUILDFLAG(IS_WIN)

// Deletes the updater executable directory. Does not do any kind of cleanup
// related to service registration. The intent of this command is to replicate
// a common mode of breaking the updater, so we can test how it recovers.
void DeleteUpdaterDirectory(UpdaterScope scope);

// DeleteActiveUpdaterExecutable is a more narrowly-targeted tool for simulating
// a broken updater. Finds the executable for the active updater (including
// any copy owned by systemd), according to the active version on the global
// prefs file, and deletes it. Does not clean up service registrations, updater
// configuration, app registration, etc.
void DeleteActiveUpdaterExecutable(UpdaterScope scope);

// Terminates a timed-out child process with bounded waits so a hung helper
// does not stall past the outer test-launcher timeout before assertions and
// `TearDown()` run. Returns true if the process exited (and was reaped).
bool TerminateTimedOutProcess(
    UpdaterScope scope,
    const base::Process& process,
    base::TimeDelta sigterm_wait_timeout = base::Seconds(2));

// Runs `command_line`, adding `--system` (and `sudo` on macOS and Linux) for
// system scope, and fails the test if it cannot be launched. Returns without
// waiting if `exit_code` is null. Otherwise waits up to
// 2 * `TestTimeouts::action_max_timeout()` and stores the exit code in
// `*exit_code`; on timeout, terminates the process, fails the test, and leaves
// `*exit_code` unchanged.
void Run(
    UpdaterScope scope,
    base::CommandLine command_line,
    int* exit_code = nullptr,
    base::FunctionRef<base::Process(const base::CommandLine&)> launch_process =
        [](const base::CommandLine& command_line) {
          return base::LaunchProcess(command_line,
                                     base::LaunchOptionsForTest());
        });

// Similar to `Run`, but runs the command de-elevated on Windows.
void RunDeElevated(UpdaterScope scope,
                   base::CommandLine command_line,
                   int* exit_code);

// Runs the command (via sudo if `elevate` is true) and waits for it to exit,
// then asserts that it returned the expected exit code (if provided) and
// its stdout was exactly the expected string (if provided).
void ExpectCliResult(base::CommandLine command_line,
                     bool elevate,
                     std::optional<std::string> want_stdout,
                     std::optional<int> want_exit_code);

// Returns the path of the Updater executable.
std::optional<base::FilePath> GetInstalledExecutablePath(UpdaterScope scope);

// Sets up a fake updater on the system at a version lower than the test.
void SetupFakeUpdaterLowerVersion(UpdaterScope scope);

// Gets the real updater lower version paths/versions.
std::vector<TestUpdaterVersion> GetRealUpdaterLowerVersions(
    const std::string& arch_suffix = {});

// Gets the real updater current and lower version paths/versions.
std::vector<TestUpdaterVersion> GetRealUpdaterVersions();

// Sets up a real updater on the system given any (higher or lower) version of
// `UpdaterSetup.exe` in `updater_path`.
void SetupRealUpdater(UpdaterScope scope,
                      const base::FilePath& updater_path,
                      const base::ListValue& switches);

// Sets up a fake updater on the system at a version higher than the test.
void SetupFakeUpdaterHigherVersion(UpdaterScope scope);

// Expects that this version of updater is uninstalled from the system.
void ExpectCandidateUninstalled(UpdaterScope scope);

// Sets the active bit for `app_id`.
void SetActive(UpdaterScope scope, const std::string& app_id);

// Expects that the active bit for `app_id` is set.
void ExpectActive(UpdaterScope scope, const std::string& app_id);

// Expects that the active bit for `app_id` is unset.
void ExpectNotActive(UpdaterScope scope, const std::string& app_id);

void SetExistenceCheckerPath(UpdaterScope scope,
                             const std::string& app_id,
                             const base::FilePath& path);

void SetServerStarts(UpdaterScope scope, int value);

// Writes lots of data into the log file.
void FillLog(UpdaterScope scope);

// Confirms that an old log file exists and that the current log file is small.
void ExpectLogRotated(UpdaterScope scope);

void ExpectRegistered(UpdaterScope scope, const std::string& app_id);

void ExpectNotRegistered(UpdaterScope scope, const std::string& app_id);

void ExpectAppTag(UpdaterScope scope,
                  const std::string& app_id,
                  const std::string& tag);

void SetAppTag(UpdaterScope scope,
               const std::string& app_id,
               const std::string& tag);

void ExpectAppVersion(UpdaterScope scope,
                      const std::string& app_id,
                      const base::Version& version);

void RegisterApp(UpdaterScope scope, const RegistrationRequest& registration);
void RegisterAppByValue(UpdaterScope scope,
                        const base::DictValue& registration_data);

// Waits up to `TestTimeouts::action_timeout()` for test updater processes
// (including unlinked executables on Linux) to exit. Returns false on timeout.
[[nodiscard]] bool WaitForUpdaterExit();

#if BUILDFLAG(IS_LINUX)
// Same as `WaitForUpdaterExit()`, calling `matches` synchronously on the
// calling thread for each `/proc` process entry across polls and periodic
// diagnostic snapshots instead of using a default `UpdaterProcessFilter`.
[[nodiscard]] bool WaitForUpdaterExitWithMatcher(
    base::FunctionRef<bool(const base::ProcessEntry&)> matches);
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
void ExpectInterfacesRegistered(UpdaterScope scope);
void ExpectMarshalInterfaceSucceeds(UpdaterScope scope);
void ExpectLegacyUpdate3WebSucceeds(
    UpdaterScope scope,
    const std::string& app_id,
    AppBundleWebCreateMode app_bundle_web_create_mode,
    int expected_final_state,
    int expected_error_code,
    bool cancel_when_downloading);
void ExpectLegacyProcessLauncherSucceeds(UpdaterScope scope);
void ExpectProcessLauncherLaunchCmdLineSucceeds(UpdaterScope scope);
void ExpectLegacyAppCommandWebSucceeds(UpdaterScope scope,
                                       const std::string& app_id,
                                       const std::string& command_id,
                                       const base::ListValue& parameters,
                                       int expected_exit_code);
void ExpectPolicyStatusValues(
    Microsoft::WRL::ComPtr<IPolicyStatusValue> policy_status_value,
    const std::wstring& expected_source,
    const std::wstring& expected_value,
    VARIANT_BOOL expected_has_conflict);
void ExpectLegacyPolicyStatusSucceeds(UpdaterScope scope,
                                      const base::Version& updater_version);

void LegacyInstallApp(UpdaterScope scope,
                      const std::string& app_id,
                      const base::Version& version);

// Calls a function defined in test/service/win/rpc_client.py.
// Entries of the `arguments` dictionary should be the function's parameter
// name/value pairs.
void InvokeTestServiceFunction(const std::string& function_name,
                               const base::DictValue& arguments);

void RunUninstallCmdLine(UpdaterScope scope);
void RunHandoff(UpdaterScope scope, const std::string& app_id);

void InstallScheduledTask(const std::string& task_name,
                          bool use_task_subfolders);
void IsScheduledTaskRegistered(const std::string& task_name,
                               bool use_task_subfolders);
void DeleteScheduledTask(const std::string& task_name,
                         bool use_task_subfolders);
#endif  // BUILDFLAG(IS_WIN)

// Returns the number of files in the directory, not including directories,
// links, or dot dot.
int CountDirectoryFiles(const base::FilePath& dir);

void ExpectSelfUpdateSequence(UpdaterScope scope, ScopedServer& test_server);

// Expects a ping with an event of type `event_type` for `app_id`, proxied to
// `target_url` if set.
void ExpectPing(UpdaterScope scope,
                ScopedServer& test_server,
                const std::string& app_id,
                int event_type,
                std::optional<GURL> target_url);
// Expects an install ping for `app_id` with `installsource` set to
// `install_source`.
void ExpectInstallSource(UpdaterScope scope,
                         ScopedServer& test_server,
                         const std::string& app_id,
                         const std::string& install_source);
void ExpectAppCommandPing(UpdaterScope scope,
                          ScopedServer& test_server,
                          const std::string& appid,
                          const std::string& appcommandid,
                          int errorcode,
                          int eventresult,
                          int event_type,
                          const base::Version& version,
                          const base::Version& updater_version);

// Expects an update check in which at least one app has an empty
// `updatecheck`, and responds with no apps.
void ExpectUpdateCheckRequest(UpdaterScope scope, ScopedServer& test_server);

void ExpectUpdateCheckSequence(UpdaterScope scope,
                               ScopedServer& test_server,
                               const std::string& app_id,
                               UpdateService::Priority priority,
                               const base::Version& from_version,
                               const base::Version& to_version,
                               const base::Version& updater_version);

// Expects an update check for `app_id`, the CRX download unless
// `skip_download`, and an event ping for a successful update from
// `from_version` to `to_version`. The ping's entry for `app_id` in
// `request.apps` must also match `ping_app_matcher`, if set. With
// `do_fault_injection`, the server answers the first attempt at each request
// with an HTTP 500 error. With `use_xz`, the server serves the `.xz` CRX.
void ExpectUpdateSequence(
    UpdaterScope scope,
    ScopedServer& test_server,
    const std::string& app_id,
    const std::string& install_data_index,
    UpdateService::Priority priority,
    const base::Version& from_version,
    const base::Version& to_version,
    bool do_fault_injection,
    bool skip_download,
    const base::Version& updater_version = base::Version(kUpdaterVersion),
    std::optional<json::ValueMatcher> ping_app_matcher = std::nullopt,
    bool use_xz = false);

void ExpectUpdateSequenceBadHash(UpdaterScope scope,
                                 ScopedServer& test_server,
                                 const std::string& app_id,
                                 const std::string& install_data_index,
                                 UpdateService::Priority priority,
                                 const base::Version& from_version,
                                 const base::Version& to_version);

// Like `ExpectUpdateSequence()`, but for an install, and never with the `.xz`
// CRX. In event pings, the updater sends the app's `iid` only with install
// events, so `ping_app_matcher` can check it here but not in
// `ExpectUpdateSequence()`.
void ExpectInstallSequence(UpdaterScope scope,
                           ScopedServer& test_server,
                           const std::string& app_id,
                           const std::string& install_data_index,
                           UpdateService::Priority priority,
                           const base::Version& from_version,
                           const base::Version& to_version,
                           bool do_fault_injection,
                           bool skip_download,
                           const base::Version& updater_version,
                           std::optional<json::ValueMatcher> ping_app_matcher);

void ExpectEnterpriseCompanionAppOTAInstallSequence(ScopedServer& test_server);

// Expects one update check for `apps`, then each app's CRX download (once per
// CRX file name) and event ping in any order. The check's `request` must match
// `request_matcher`, if set, and list every app, in any order, with `version`
// set to `from_version` and `release_channel`, `updatecheck.rollback_allowed`,
// `updatecheck.targetversionprefix`, and `updatecheck.updatedisabled` set from
// `target_channel`, `allow_rollback`, `target_version_prefix`, and
// `update_disabled`. An empty or false field forbids its key.
//
// Expects a success ping if `should_update`; otherwise, if
// `custom_app_response` is empty and `response_status` is "ok", an error ping
// that omits `errorcat` for `kNone` and `errorcode` for 0.
void ExpectAppsUpdateSequence(
    UpdaterScope scope,
    ScopedServer& test_server,
    const std::vector<AppUpdateExpectation>& apps,
    std::optional<json::ValueMatcher> request_matcher = std::nullopt,
    const base::Version& updater_version = base::Version(kUpdaterVersion));

void StressUpdateService(UpdaterScope scope);

void CallServiceUpdate(UpdaterScope updater_scope,
                       const std::string& app_id,
                       const std::string& install_data_index,
                       bool same_version_update_allowed);

void SetupFakeLegacyUpdater(UpdaterScope scope);

#if BUILDFLAG(IS_WIN)
void RunFakeLegacyUpdater(UpdaterScope scope);

// Dismiss the installation completion dialog, then wait for the process
// exit.
void CloseInstallCompleteDialog(const std::u16string& bundle_name,
                                const std::wstring& lang,
                                const std::wstring& child_window_text_to_find,
                                bool verify_app_logo_loaded = false);
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
void PrivilegedHelperInstall(UpdaterScope scope);
void DeleteLegacyUpdater(UpdaterScope scope);
void ExpectPrepareToRunBundleSuccess(const base::FilePath& bundle_path);

// Unloads the wake job and quarantines its plist. This is the state launchd on
// macOS 27+ leaves at login if a quarantined process wrote the plist.
void QuarantineWakePlist(UpdaterScope scope);

// Expects that launchd has loaded the wake job, and that its plist is not
// quarantined.
void ExpectWakeJobLoaded(UpdaterScope scope);
#endif  // BUILDFLAG(IS_MAC)

void ExpectLegacyUpdaterMigrated(UpdaterScope scope);

void RunRecoveryComponent(UpdaterScope scope,
                          const std::string& app_id,
                          const base::Version& version);

void SetLastChecked(UpdaterScope scope, base::Time time);

void ExpectLastChecked(UpdaterScope scope);

void ExpectLastStarted(UpdaterScope scope);

void InstallApp(UpdaterScope scope,
                const std::string& app_id,
                const base::Version& version);

void UninstallApp(UpdaterScope scope, const std::string& app_id);

// Windows only. Runs an offline install of a test app whose installer reports
// `installer_result` and `installer_error`. Expects the install to exit with
// `kErrorOk` if `installer_result` is `InstallerApiResult::kSuccess`, else with
// `installer_error` if it isn't 0, else with
// `kErrorApplicationInstallerFailed`. `installer_result` must be an
// `InstallerApiResult` other than `kExitCode`, and must be `kSuccess` unless
// `is_silent_install`. `installer_error` must not be a reboot code.
void RunOfflineInstall(UpdaterScope scope,
                       bool is_legacy_install,
                       bool is_silent_install,
                       int installer_result,
                       int installer_error,
                       const std::string& install_source);

void RunOfflineInstallOsNotSupported(UpdaterScope scope,
                                     bool is_legacy_install,
                                     bool is_silent_install,
                                     const std::string& language);

void RunMockOfflineMetaInstall(UpdaterScope scope,
                               const std::string& app_id,
                               const base::Version& version,
                               const std::string& tag,
                               const base::FilePath& installer_path,
                               const std::string& arguments,
                               bool is_silent_install,
                               const std::string& platform,
                               const std::string& installer_text,
                               bool always_launch_cmd,
                               int expected_exit_code);

base::CommandLine MakeElevated(base::CommandLine command_line);

// Stores a device management enrollment token and deletes any existing
// stored device management token (for the already-enrolled state).
// Requires root permissions.
void DMPushEnrollmentToken(const std::string& enrollment_token);

void DMDeregisterDevice(UpdaterScope scope);

void DMCleanup(UpdaterScope scope);

// Expects device management state (enrollment token, DM token, and policy
// cache) to be clean when `scope` is a system install.
void ExpectDMClean(UpdaterScope scope);

// Installs the enterprise companion app from the test's data deps, always at
// the system scope.
void InstallEnterpriseCompanionApp();

// Installs the constants overrides for the enterprise companion app, always at
// the system scope.
void InstallEnterpriseCompanionAppOverrides(
    const base::DictValue& external_overrides);

// Expects that the enterprise companion app is not installed, always at system
// scope.
void ExpectEnterpriseCompanionAppNotInstalled();

// Uninstalls the enterprise companion app, always at the system scope.
void UninstallEnterpriseCompanionApp();

// Configures whether an app allows the transmission of usage statistics. The
// app is indicated by a platform-specific `identifier` following the semantics
// of the event logging permission provider. That is, on macOS the basename of
// an application's directory within Application Support and an AppId on
// Windows.
void SetAppAllowsUsageStats(UpdaterScope scope,
                            const std::string& identifier,
                            bool allowed);
void ClearAppAllowsUsageStats(UpdaterScope scope,
                              const std::string& identifier);

void ExpectDeviceManagementRequest(ScopedServer& test_server,
                                   const std::string& request_type,
                                   const std::string& authorization_type,
                                   const std::string& authorization_token,
                                   net::HttpStatusCode response_status,
                                   const std::string& response,
                                   std::optional<GURL> target_url = {});
void ExpectDeviceManagementRegistrationRequest(
    ScopedServer& test_server,
    const std::string& enrollment_token,
    const std::string& dm_token);
void ExpectDeviceManagementPolicyFetchRequest(
    ScopedServer& test_server,
    const std::string& dm_token,
    const ::wireless_android_enterprise_devicemanagement::
        OmahaSettingsClientProto& omaha_settings,
    bool first_request = true,
    bool rotate_public_key = false,
    std::optional<GURL> target_url = std::nullopt);

#if BUILDFLAG(IS_MAC)

void ExpectKSAdminResult(UpdaterScope scope,
                         bool elevate,
                         const std::map<std::string, std::string>& switches,
                         std::optional<std::string> want_stdout,
                         std::optional<int> want_exit_code);

// Expects ksadmin to fetch the specified tag for the specified product
// ID, including fetching the empty tag if no tag is specified, or to
// fail to retrieve a tag.
//
// Params:
//      scope -- Picks which ksadmin binary to use.
//    elevate -- Whether to run as root instead of the current user.
// product_id -- Product ID to fetch the tag for.
//    xc_path -- Optional: Existence checker path to include in the tag
//               lookup operation. If empty, the `--xc_path` switch is not
//               provided to ksadmin at all.
// store_flag -- Adds the `--system_store` or `--user_store` switch to the
//               ksadmin command line. Switch is omitted if nullopt.
//   want_tag -- if valid, the tag that ksadmin is expected to successfully
//               retrieve, which may be the empty string. If nullopt,
//               specifies that `ksadmin` should return EXIT_FAILURE.
void ExpectKSAdminFetchTag(UpdaterScope scope,
                           bool elevate,
                           const std::string& product_id,
                           const base::FilePath& xc_path,
                           std::optional<UpdaterScope> store_flag,
                           std::optional<std::string> want_tag);

// Expects ksadmin to fetch the specified brand code from a tag stored in the
// `com.apple.application-instance` extended attribute of the item at the
// specified path, or to fail to retrieve a brand code.
//
// Params:
//      scope -- Picks which ksadmin binary to use.
//    elevate -- Whether to run as root instead of the current user.
//       path -- Path to send to ksadmin via `--print-xattr-tag-brand`.
// want_brand -- if valid, the brand code that ksadmin is expected to
//               successfully retrieve, which may be the empty string. If
//               nullopt, specifies that ksadmin should return EXIT_FAILURE.
void ExpectKSAdminXattrBrand(UpdaterScope scope,
                             bool elevate,
                             const base::FilePath& path,
                             std::optional<std::string> want_brand);

// Expects ksadmin to register the application specified by `app_id` using
// the optional `tagged_pkg_path`. The `--register` switch is always provided.
//
// Params:
//             scope -- Picks which ksadmin binary to use.
//            app_id -- The product ID to register.
//   tagged_pkg_path -- Optional path to a PKG file to use for registration.
//        brand_path -- Optional path to a file containing a brand code.
//         brand_key -- Optional key to use for the brand.
//       brand_value -- Optional value for the brand.
//  write_brand_file -- Optional switch to write brand to disk/xattr.
void ExpectKSAdminRegister(UpdaterScope scope,
                           const std::string& app_id,
                           const base::FilePath& tagged_pkg_path,
                           const base::FilePath& brand_path,
                           const std::string& brand_key,
                           const std::string& brand_value,
                           const std::string& write_brand_file);

void ExpectCRURegistrationChecksForUpdate(const std::string& app_id,
                                          const base::FilePath& xc_path,
                                          const std::string& expected_version);
void ExpectCRURegistrationMarksActive(const std::string& app_id,
                                      const base::FilePath& xc_path);
#endif  // BUILDFLAG(IS_MAC)

// Returns a path to a file that does not exist.
base::FilePath GetNonExistentPath();

}  // namespace updater::test

#endif  // CHROME_UPDATER_TEST_INTEGRATION_TESTS_IMPL_H_
