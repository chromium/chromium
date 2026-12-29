// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/linux/linux_process_launcher_delegate.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base_paths.h"
#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/message_loop/message_pump_type.h"
#include "base/nix/xdg_util.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/test/multiprocess_test.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread.h"
#include "base/values.h"
#include "build/build_config.h"
#include "crypto/crypto_buildflags.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "remoting/base/passwd_utils.h"
#include "remoting/host/worker_process_ipc_delegate.h"
#include "remoting/host/worker_process_launcher.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

#if BUILDFLAG(USE_NSS_CERTS) && !BUILDFLAG(IS_CHROMEOS)
#include "crypto/nss_util.h"
#endif

namespace remoting {
namespace {

using testing::ElementsAre;
using testing::Eq;
using testing::Optional;

constexpr char kOutputFileSwitch[] = "output-file";
constexpr char kCheckUnsetEnvVarSwitch[] = "check-unset-env-var";

constexpr char kHomeEnvKey[] = "home_env";
constexpr char kHomeDirKey[] = "home_dir";
constexpr char kPathServiceHomeKey[] = "path_service_home";
constexpr char kXdgDataWriteLocationKey[] = "xdg_data_write_location";
constexpr char kXdgDataHomeSetKey[] = "xdg_data_home_set";
constexpr char kCurrentDirKey[] = "current_dir";
constexpr char kUserEnvKey[] = "user_env";
constexpr char kLognameEnvKey[] = "logname_env";
constexpr char kCheckedEnvPresentKey[] = "checked_env_present";
#if BUILDFLAG(USE_NSS_CERTS) && !BUILDFLAG(IS_CHROMEOS)
constexpr char kNssConfigDirKey[] = "nss_config_dir";
#endif

// Finds an environment variable already set in the current process that is not
// passed to the child process and not re-populated by base::TestSuite, avoiding
// unsafe setenv()/unsetenv() mutations in a multi-threaded test process.
std::optional<std::string> FindExistingParentOnlyEnvVar(
    const base::EnvironmentMap& child_env) {
  std::unique_ptr<base::Environment> env = base::Environment::Create();
  if (env->HasVar("PATH") && !child_env.contains("PATH")) {
    return std::string("PATH");
  }
  for (const std::string& entry : env->GetAllVars()) {
    std::optional<std::pair<std::string_view, std::string_view>> split =
        base::SplitStringOnce(entry, '=');
    if (!split.has_value() || split->first.empty()) {
      continue;
    }
    if (split->first == base::env_vars::kHome ||
        split->first == "FONTCONFIG_SYSROOT" ||
        child_env.contains(split->first)) {
      continue;
    }
    return std::string(split->first);
  }
  return std::nullopt;
}

class TestWorkerProcessIpcDelegate : public WorkerProcessIpcDelegate {
 public:
  explicit TestWorkerProcessIpcDelegate(base::OnceClosure on_stopped)
      : on_stopped_(std::move(on_stopped)) {}
  ~TestWorkerProcessIpcDelegate() override = default;

  void OnChannelConnected(int32_t peer_pid) override {}
  void OnPermanentError(int exit_code) override {}
  void OnWorkerProcessStopped() override {
    if (on_stopped_) {
      std::move(on_stopped_).Run();
    }
  }
  void OnAssociatedInterfaceRequest(
      const std::string& interface_name,
      mojo::ScopedInterfaceEndpointHandle handle) override {}

 private:
  base::OnceClosure on_stopped_;
};

MULTIPROCESS_TEST_MAIN(LinuxWorkerProcessLauncherDelegateChild) {
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  base::FilePath output_file =
      command_line->GetSwitchValuePath(kOutputFileSwitch);
  if (output_file.empty()) {
    return 2;
  }

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  base::DictValue result;
  if (std::optional<std::string> home = env->GetVar(base::env_vars::kHome);
      home.has_value()) {
    result.Set(kHomeEnvKey, *home);
  }
  result.Set(kHomeDirKey, base::GetHomeDir().value());

  base::FilePath path_service_home;
  if (base::PathService::Get(base::DIR_HOME, &path_service_home)) {
    result.Set(kPathServiceHomeKey, path_service_home.value());
  }

  result.Set(kXdgDataHomeSetKey, env->HasVar("XDG_DATA_HOME"));
  result.Set(kXdgDataWriteLocationKey,
             base::nix::GetXDGDataWriteLocation(env.get()).value());

  base::FilePath current_dir;
  if (base::GetCurrentDirectory(&current_dir)) {
    result.Set(kCurrentDirKey, current_dir.value());
  }

  if (std::optional<std::string> user = env->GetVar("USER"); user.has_value()) {
    result.Set(kUserEnvKey, *user);
  }
  if (std::optional<std::string> logname = env->GetVar("LOGNAME");
      logname.has_value()) {
    result.Set(kLognameEnvKey, *logname);
  }
  if (command_line->HasSwitch(kCheckUnsetEnvVarSwitch)) {
    std::string var_name =
        command_line->GetSwitchValueASCII(kCheckUnsetEnvVarSwitch);
    result.Set(kCheckedEnvPresentKey, env->HasVar(var_name));
  }

#if BUILDFLAG(USE_NSS_CERTS) && !BUILDFLAG(IS_CHROMEOS)
  result.Set(kNssConfigDirKey, crypto::GetDefaultNSSConfigDirectory().value());
#endif

  std::optional<std::string> json = base::WriteJson(result);
  if (!json.has_value() || !base::WriteFile(output_file, *json)) {
    return 3;
  }
  return 0;
}

class LinuxWorkerProcessLauncherDelegateTest : public testing::Test {
 protected:
  void SetUp() override {
#if defined(MEMORY_SANITIZER)
    // MSan builds set a relative ELF dynamic linker path, so the test binary
    // cannot be exec'd after changing the working directory away from the build
    // directory (see ProcessUtilTest.CurrentDirectory).
    GTEST_SKIP() << "MSan binaries use a relative dynamic loader path and "
                    "cannot be exec'd from a different working directory.";
#else
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(io_thread_.StartWithOptions(
        base::Thread::Options(base::MessagePumpType::IO, 0)));
#endif
  }

  void TearDown() override {
#if !defined(MEMORY_SANITIZER)
    io_thread_.Stop();
#endif
  }

  base::CommandLine MakeChildCommandLine(
      std::optional<std::string> check_unset_env_var = std::nullopt) {
    base::FilePath output_file =
        temp_dir_.GetPath().AppendASCII("child_output.json");

    base::CommandLine command_line =
        base::GetMultiProcessTestChildBaseCommandLine();
    command_line.AppendSwitchASCII(switches::kTestChildProcess,
                                   "LinuxWorkerProcessLauncherDelegateChild");
    command_line.AppendSwitchPath(kOutputFileSwitch, output_file);
    if (check_unset_env_var.has_value()) {
      command_line.AppendSwitchASCII(kCheckUnsetEnvVarSwitch,
                                     *check_unset_env_var);
    }
    return command_line;
  }

  base::DictValue LaunchOptionsAndReadResult(
      LinuxWorkerProcessLauncherDelegate::LaunchOptions options) {
    base::FilePath output_file =
        temp_dir_.GetPath().AppendASCII("child_output.json");

    base::test::TestFuture<void> stopped_future;
    TestWorkerProcessIpcDelegate ipc_delegate(stopped_future.GetCallback());

    auto launcher = std::make_unique<WorkerProcessLauncher>(
        std::make_unique<LinuxWorkerProcessLauncherDelegate>(
            std::move(options), io_thread_.task_runner()),
        &ipc_delegate, /*auto_relaunch=*/false);

    EXPECT_TRUE(stopped_future.Wait());
    launcher.reset();

    std::string contents;
    EXPECT_TRUE(base::ReadFileToString(output_file, &contents));
    std::optional<base::DictValue> parsed =
        base::JSONReader::ReadDict(contents, base::JSON_PARSE_RFC);
    EXPECT_TRUE(parsed.has_value());
    return parsed.has_value() ? std::move(*parsed) : base::DictValue();
  }

  base::DictValue LaunchChildAndReadResult(
      base::EnvironmentMap environment_variables,
      base::FilePath working_dir = base::FilePath("/"),
      std::optional<std::string> check_unset_env_var = std::nullopt) {
    LinuxWorkerProcessLauncherDelegate::LaunchOptions options(
        MakeChildCommandLine(std::move(check_unset_env_var)));
    options.working_dir = std::move(working_dir);
    options.environment_variables = std::move(environment_variables);
    return LaunchOptionsAndReadResult(std::move(options));
  }

  void ExpectDefaultHome(const base::DictValue& result) {
    // Compare against the literal contract path rather than
    // `LinuxWorkerProcessLauncherDelegate::kDefaultHomeDir` so changing the
    // production constant to `/tmp` fails the test.
    const base::FilePath expected_home("/nonexistent");
    EXPECT_THAT(result.FindStr(kHomeEnvKey),
                Optional(Eq(expected_home.value())));
    EXPECT_THAT(result.FindStr(kHomeDirKey),
                Optional(Eq(expected_home.value())));
    EXPECT_THAT(result.FindStr(kPathServiceHomeKey),
                Optional(Eq(expected_home.value())));
    EXPECT_EQ(result.FindBool(kXdgDataHomeSetKey), std::optional<bool>(false));
    EXPECT_THAT(
        result.FindStr(kXdgDataWriteLocationKey),
        Optional(Eq(expected_home.AppendASCII(".local/share").value())));
#if BUILDFLAG(USE_NSS_CERTS) && !BUILDFLAG(IS_CHROMEOS)
    EXPECT_THAT(
        result.FindStr(kNssConfigDirKey),
        Optional(
            Eq(expected_home.AppendASCII(".local/share/pki/nssdb").value())));
#endif
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  base::Thread io_thread_{"LinuxWorkerProcessLauncherDelegateTestIO"};
  base::ScopedTempDir temp_dir_;
};

TEST_F(LinuxWorkerProcessLauncherDelegateTest, DefaultsUnsetHomeToNonexistent) {
  base::ScopedTempDir fake_tmp_dir;
  ASSERT_TRUE(fake_tmp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(
      base::CreateDirectory(fake_tmp_dir.GetPath().AppendASCII(".pki/nssdb")));

  base::EnvironmentMap child_env = {
      {"LOGNAME", "sample_worker"},
      {"USER", "sample_worker"},
      {"TMPDIR", fake_tmp_dir.GetPath().value()},
  };
  std::optional<std::string> parent_only_var =
      FindExistingParentOnlyEnvVar(child_env);
  ASSERT_TRUE(parent_only_var.has_value())
      << "Expected at least one parent-only environment variable";

  base::DictValue result = LaunchChildAndReadResult(
      std::move(child_env), base::FilePath("/"), parent_only_var);

  ExpectDefaultHome(result);
  EXPECT_THAT(result.FindStr(kCurrentDirKey), Optional(Eq("/")));
  EXPECT_THAT(result.FindStr(kUserEnvKey), Optional(Eq("sample_worker")));
  EXPECT_THAT(result.FindStr(kLognameEnvKey), Optional(Eq("sample_worker")));
  EXPECT_EQ(result.FindBool(kCheckedEnvPresentKey), std::optional<bool>(false));
}

struct InvalidHomeCase {
  const char* name;
  const char* home_value;
};

class LinuxWorkerProcessLauncherDelegateInvalidHomeTest
    : public LinuxWorkerProcessLauncherDelegateTest,
      public ::testing::WithParamInterface<InvalidHomeCase> {};

TEST_P(LinuxWorkerProcessLauncherDelegateInvalidHomeTest,
       DefaultsToNonexistent) {
  base::ScopedTempDir fake_tmp_dir;
  ASSERT_TRUE(fake_tmp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(
      base::CreateDirectory(fake_tmp_dir.GetPath().AppendASCII(".pki/nssdb")));

  base::DictValue result = LaunchChildAndReadResult({
      {base::env_vars::kHome, GetParam().home_value},
      {"TMPDIR", fake_tmp_dir.GetPath().value()},
  });

  ExpectDefaultHome(result);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    LinuxWorkerProcessLauncherDelegateInvalidHomeTest,
    ::testing::Values(InvalidHomeCase{"EmptyHome", ""},
                      InvalidHomeCase{"RelativeHome", "relative/home"},
                      InvalidHomeCase{"ParentReferencingHome",
                                      "/nonexistent/../tmp"}),
    [](const testing::TestParamInfo<InvalidHomeCase>& info) {
      return info.param.name;
    });

TEST_F(LinuxWorkerProcessLauncherDelegateTest, PreservesExplicitAbsoluteHome) {
  base::ScopedTempDir custom_home;
  ASSERT_TRUE(custom_home.CreateUniqueTempDir());
  base::FilePath custom_nssdb = custom_home.GetPath().AppendASCII(".pki/nssdb");
  ASSERT_TRUE(base::CreateDirectory(custom_nssdb));

  base::DictValue result = LaunchChildAndReadResult({
      {base::env_vars::kHome, custom_home.GetPath().value()},
      {"LOGNAME", "sample_user"},
      {"USER", "sample_user"},
  });

  EXPECT_THAT(result.FindStr(kHomeEnvKey),
              Optional(Eq(custom_home.GetPath().value())));
  EXPECT_THAT(result.FindStr(kHomeDirKey),
              Optional(Eq(custom_home.GetPath().value())));
  EXPECT_THAT(result.FindStr(kPathServiceHomeKey),
              Optional(Eq(custom_home.GetPath().value())));
  EXPECT_THAT(
      result.FindStr(kXdgDataWriteLocationKey),
      Optional(Eq(custom_home.GetPath().AppendASCII(".local/share").value())));
  EXPECT_THAT(result.FindStr(kUserEnvKey), Optional(Eq("sample_user")));
  EXPECT_THAT(result.FindStr(kLognameEnvKey), Optional(Eq("sample_user")));
#if BUILDFLAG(USE_NSS_CERTS) && !BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(result.FindStr(kNssConfigDirKey),
              Optional(Eq(custom_nssdb.value())));
#endif
}

TEST_F(LinuxWorkerProcessLauncherDelegateTest,
       CreateForSystemUserUsesRootCwdAndNonexistentHome) {
  PasswdUserInfo user_info;
  user_info.username = "_crd_network";
  user_info.uid = 109;
  user_info.gid = 109;
  user_info.supplementary_gids = {109};
  user_info.home_dir = base::FilePath("/nonexistent");

  auto options =
      LinuxWorkerProcessLauncherDelegate::LaunchOptions::CreateForSystemUser(
          MakeChildCommandLine(), user_info);
  EXPECT_TRUE(options.new_session);
  EXPECT_EQ(options.uid, std::optional<uid_t>(109));
  EXPECT_EQ(options.gid, std::optional<gid_t>(109));
  EXPECT_THAT(options.supplementary_gids, ElementsAre(109));
  EXPECT_EQ(options.working_dir, base::FilePath("/"));
  EXPECT_EQ(options.environment_variables[base::env_vars::kHome],
            "/nonexistent");
  EXPECT_EQ(options.environment_variables["USER"], "_crd_network");
  EXPECT_EQ(options.environment_variables["LOGNAME"], "_crd_network");

  // Clear privilege-drop fields so the unprivileged test runner can spawn the
  // child and verify the effective cwd and environment.
  options.uid.reset();
  options.gid.reset();
  options.supplementary_gids.clear();
  base::DictValue result = LaunchOptionsAndReadResult(std::move(options));
  ExpectDefaultHome(result);
  EXPECT_THAT(result.FindStr(kCurrentDirKey), Optional(Eq("/")));
  EXPECT_THAT(result.FindStr(kUserEnvKey), Optional(Eq("_crd_network")));
  EXPECT_THAT(result.FindStr(kLognameEnvKey), Optional(Eq("_crd_network")));
}

TEST_F(LinuxWorkerProcessLauncherDelegateTest,
       CreateForRegularUserUsesUserHomeAndFallsBackWhenInvalid) {
  base::ScopedTempDir custom_home;
  ASSERT_TRUE(custom_home.CreateUniqueTempDir());

  PasswdUserInfo user_info;
  user_info.username = "sample_user";
  user_info.uid = 1000;
  user_info.gid = 1000;
  user_info.supplementary_gids = {1000};
  user_info.home_dir = custom_home.GetPath();

  auto options =
      LinuxWorkerProcessLauncherDelegate::LaunchOptions::CreateForRegularUser(
          MakeChildCommandLine(), user_info);
  EXPECT_TRUE(options.new_session);
  EXPECT_EQ(options.uid, std::optional<uid_t>(1000));
  EXPECT_EQ(options.gid, std::optional<gid_t>(1000));
  EXPECT_THAT(options.supplementary_gids, ElementsAre(1000));
  EXPECT_EQ(options.working_dir, custom_home.GetPath());
  EXPECT_EQ(options.environment_variables[base::env_vars::kHome],
            custom_home.GetPath().value());
  EXPECT_EQ(options.environment_variables["USER"], "sample_user");
  EXPECT_EQ(options.environment_variables["LOGNAME"], "sample_user");

  options.uid.reset();
  options.gid.reset();
  options.supplementary_gids.clear();
  base::DictValue result = LaunchOptionsAndReadResult(std::move(options));
  EXPECT_THAT(result.FindStr(kCurrentDirKey),
              Optional(Eq(custom_home.GetPath().value())));
  EXPECT_THAT(result.FindStr(kHomeEnvKey),
              Optional(Eq(custom_home.GetPath().value())));
  EXPECT_THAT(result.FindStr(kUserEnvKey), Optional(Eq("sample_user")));
  EXPECT_THAT(result.FindStr(kLognameEnvKey), Optional(Eq("sample_user")));
}

class LinuxWorkerProcessLauncherDelegateInvalidRegularUserHomeTest
    : public LinuxWorkerProcessLauncherDelegateTest,
      public ::testing::WithParamInterface<InvalidHomeCase> {};

TEST_P(LinuxWorkerProcessLauncherDelegateInvalidRegularUserHomeTest,
       FallsBackToRootCwdAndNonexistentHome) {
  PasswdUserInfo user_info;
  user_info.username = "sample_user";
  user_info.uid = 1000;
  user_info.gid = 1000;
  user_info.supplementary_gids = {1000};
  user_info.home_dir = base::FilePath(GetParam().home_value);

  auto options =
      LinuxWorkerProcessLauncherDelegate::LaunchOptions::CreateForRegularUser(
          MakeChildCommandLine(), user_info);
  EXPECT_EQ(options.working_dir, base::FilePath("/"));
  EXPECT_EQ(options.environment_variables[base::env_vars::kHome],
            "/nonexistent");

  options.uid.reset();
  options.gid.reset();
  options.supplementary_gids.clear();
  base::DictValue result = LaunchOptionsAndReadResult(std::move(options));
  EXPECT_THAT(result.FindStr(kCurrentDirKey), Optional(Eq("/")));
  ExpectDefaultHome(result);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    LinuxWorkerProcessLauncherDelegateInvalidRegularUserHomeTest,
    ::testing::Values(InvalidHomeCase{"EmptyHome", ""},
                      InvalidHomeCase{"RelativeHome", "relative/home"},
                      InvalidHomeCase{"ParentReferencingHome",
                                      "/nonexistent/../tmp"}),
    [](const testing::TestParamInfo<InvalidHomeCase>& info) {
      return info.param.name;
    });

}  // namespace
}  // namespace remoting
