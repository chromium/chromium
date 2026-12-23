// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/live_browser_scenario_driver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "net/base/filename_util.h"
#include "remoting/test/local_cdp_client.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#elif BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/strings/cstring_view.h"
#endif

namespace remoting::test {

namespace {

constexpr base::TimeDelta kStartupTimeout = base::Seconds(20);
constexpr base::TimeDelta kTargetDiscoveryTimeout = base::Seconds(5);
constexpr base::TimeDelta kDefaultResizeVerifyTimeout = base::Seconds(2);
constexpr base::TimeDelta kInitialFullscreenSettleTimeout =
    base::Milliseconds(500);
constexpr base::TimeDelta kResizePollInterval = base::Milliseconds(25);
constexpr base::TimeDelta kMinPollRpcTimeout = base::Seconds(2);
constexpr base::TimeDelta kBrowserCloseTimeout = base::Seconds(1);
constexpr base::TimeDelta kGracefulExitTimeout = base::Seconds(2);

void SleepWithRunLoop(base::TimeDelta delay) {
  base::RunLoop loop(base::RunLoop::Type::kNestableTasksAllowed);
  base::OneShotTimer timer;
  timer.Start(FROM_HERE, delay, loop.QuitClosure());
  loop.Run();
}

bool IsValidScenarioName(std::string_view scenario) {
  if (scenario.empty()) {
    return false;
  }
  return std::ranges::all_of(scenario, [](char c) {
    return base::IsAsciiAlpha(c) || base::IsAsciiDigit(c) || c == '_' ||
           c == '-';
  });
}

bool IsExecutableFile(const base::FilePath& path) {
  if (!base::PathExists(path) || base::DirectoryExists(path)) {
    return false;
  }
#if BUILDFLAG(IS_POSIX)
  return HANDLE_EINTR(access(path.value().c_str(), X_OK)) == 0;
#else
  return true;
#endif
}

base::FilePath FindExecutableInPath(const base::FilePath& binary_name) {
  if (binary_name.empty() || binary_name.IsAbsolute() ||
      binary_name.BaseName() != binary_name) {
    return {};
  }
  std::unique_ptr<base::Environment> env = base::Environment::Create();
  std::optional<std::string> path_var = env->GetVar("PATH");
  if (!path_var.has_value()) {
    return {};
  }
#if BUILDFLAG(IS_WIN)
  constexpr std::string_view kPathDelimiter = ";";
#else
  constexpr std::string_view kPathDelimiter = ":";
#endif
  for (std::string_view dir :
       base::SplitStringPiece(*path_var, kPathDelimiter, base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
#if BUILDFLAG(IS_WIN)
    if (dir.size() >= 2 && dir.front() == '"' && dir.back() == '"') {
      dir = dir.substr(1, dir.size() - 2);
    }
    if (dir.empty()) {
      continue;
    }
#endif
    base::FilePath candidate =
        base::FilePath::FromUTF8Unsafe(dir).Append(binary_name);
    if (IsExecutableFile(candidate)) {
      return candidate;
    }
  }
  return {};
}

base::FilePath ResolveChromeBinaryPath(const base::FilePath& requested_path) {
  static constexpr std::array<std::string_view, 5> kCandidateNames = {
#if BUILDFLAG(IS_WIN)
      "chrome.exe",           "chrome", "chromium", "google-chrome",
      "google-chrome-stable",
#else
      "google-chrome", "google-chrome-stable", "chromium", "chromium-browser",
      "chrome",
#endif
  };

  if (!requested_path.empty()) {
    if (base::DirectoryExists(requested_path)) {
      for (std::string_view name : kCandidateNames) {
        base::FilePath candidate = requested_path.AppendASCII(name);
        if (IsExecutableFile(candidate)) {
          base::FilePath abs_candidate = base::MakeAbsoluteFilePath(candidate);
          return abs_candidate.empty() ? candidate : abs_candidate;
        }
      }
    } else if (IsExecutableFile(requested_path)) {
      base::FilePath abs_path = base::MakeAbsoluteFilePath(requested_path);
      if (!abs_path.empty()) {
        return abs_path;
      }
    } else if (requested_path.BaseName() == requested_path) {
      base::FilePath in_path = FindExecutableInPath(requested_path);
      if (!in_path.empty()) {
        return in_path;
      }
    }
    return {};
  }

  base::FilePath exe_dir;
  if (base::PathService::Get(base::DIR_EXE, &exe_dir)) {
#if BUILDFLAG(IS_WIN)
    base::FilePath built_chrome = exe_dir.AppendASCII("chrome.exe");
#else
    base::FilePath built_chrome = exe_dir.AppendASCII("chrome");
#endif
    if (IsExecutableFile(built_chrome)) {
      return built_chrome;
    }
  }

  for (std::string_view name : kCandidateNames) {
    base::FilePath found =
        FindExecutableInPath(base::FilePath::FromASCII(name));
    if (!found.empty()) {
      return found;
    }
  }

#if BUILDFLAG(IS_LINUX)
  static constexpr std::array<std::string_view, 4> kSystemPaths = {
      "/usr/bin/google-chrome",
      "/usr/bin/google-chrome-stable",
      "/usr/bin/chromium",
      "/usr/bin/chromium-browser",
  };
  for (std::string_view p : kSystemPaths) {
    base::FilePath candidate = base::FilePath::FromUTF8Unsafe(p);
    if (IsExecutableFile(candidate)) {
      return candidate;
    }
  }
#elif BUILDFLAG(IS_WIN)
  std::unique_ptr<base::Environment> env = base::Environment::Create();
  static constexpr std::array<base::cstring_view, 3> kEnvKeys = {
      "PROGRAMFILES", "PROGRAMFILES(X86)", "LOCALAPPDATA"};
  for (base::cstring_view env_key : kEnvKeys) {
    if (std::optional<std::string> base_dir = env->GetVar(env_key)) {
      base::FilePath candidate = base::FilePath::FromUTF8Unsafe(*base_dir)
                                     .AppendASCII("Google")
                                     .AppendASCII("Chrome")
                                     .AppendASCII("Application")
                                     .AppendASCII("chrome.exe");
      if (IsExecutableFile(candidate)) {
        return candidate;
      }
    }
  }
#endif

  return {};
}

}  // namespace

void TerminateProcessGracefully(base::Process& process,
                                base::TimeDelta grace_period,
                                bool kill_process_group) {
  if (!process.IsValid()) {
    return;
  }
#if BUILDFLAG(IS_POSIX)
  const base::ProcessId pid = process.Pid();
  if (pid <= 0) {
    process.Close();
    return;
  }
  if (::kill(pid, SIGTERM) != 0) {
    if (errno != ESRCH) {
      PLOG(WARNING) << "Failed to send SIGTERM to pid " << pid;
    }
    process.Close();
    return;
  }
  if (!process.WaitForExitWithTimeout(grace_period, nullptr)) {
    if (kill_process_group) {
      if (::kill(-pid, SIGKILL) != 0) {
        if (errno != ESRCH) {
          PLOG(WARNING) << "Failed to send SIGKILL to process group " << pid;
        }
        // Fallback to signaling the leader directly in case the process was not
        // started in its own process group.
        if (::kill(pid, SIGKILL) != 0 && errno != ESRCH) {
          PLOG(WARNING) << "Failed to send SIGKILL to pid " << pid;
        }
      }
    } else if (::kill(pid, SIGKILL) != 0 && errno != ESRCH) {
      PLOG(WARNING) << "Failed to send SIGKILL to pid " << pid;
    }
    process.WaitForExit(nullptr);
  }
#else
  std::ignore = grace_period;
  std::ignore = kill_process_group;
  process.Terminate(/*exit_code=*/0, /*wait=*/true);
#endif
  process.Close();
}

std::optional<std::pair<uint16_t, std::string>> ParseDevToolsActivePort(
    std::string_view contents) {
  std::vector<std::string_view> lines = base::SplitStringPiece(
      contents, "\r\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (lines.size() < 2) {
    return std::nullopt;
  }
  int parsed_port = 0;
  if (!base::StringToInt(lines[0], &parsed_port) || parsed_port <= 0 ||
      parsed_port > 65535) {
    return std::nullopt;
  }
  if (!lines[1].starts_with('/')) {
    return std::nullopt;
  }
  return std::make_pair(static_cast<uint16_t>(parsed_port),
                        std::string(lines[1]));
}

LiveBrowserScenarioDriver::Options::Options() = default;
LiveBrowserScenarioDriver::Options::Options(const Options&) = default;
LiveBrowserScenarioDriver::Options&
LiveBrowserScenarioDriver::Options::operator=(const Options&) = default;
LiveBrowserScenarioDriver::Options::~Options() = default;

LiveBrowserScenarioDriver::LiveBrowserScenarioDriver() = default;

LiveBrowserScenarioDriver::~LiveBrowserScenarioDriver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
}

bool LiveBrowserScenarioDriver::Start(const Options& options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
  if (options.size.is_empty()) {
    LOG(ERROR) << "Browser viewport size must be non-empty, got "
               << options.size.width() << "x" << options.size.height() << ".";
    return false;
  }
  size_ = options.size;
  resize_verify_timeout_ = kDefaultResizeVerifyTimeout;

  if (!options.scenarios_dir.empty()) {
    scenarios_dir_ = base::MakeAbsoluteFilePath(options.scenarios_dir);
    if (scenarios_dir_.empty()) {
      LOG(ERROR) << "Failed to resolve scenarios directory: "
                 << options.scenarios_dir;
      return false;
    }
  } else {
    base::FilePath src_root;
    if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &src_root)) {
      LOG(ERROR) << "Failed to resolve DIR_SRC_TEST_DATA_ROOT.";
      return false;
    }
    scenarios_dir_ = src_root.AppendASCII("remoting")
                         .AppendASCII("test")
                         .AppendASCII("frame_generator")
                         .AppendASCII("scenarios");
  }

  base::FilePath chrome_bin = ResolveChromeBinaryPath(options.chrome_path);
  if (chrome_bin.empty()) {
    LOG(ERROR) << "Failed to locate Chrome/Chromium binary. Pass "
               << "--chrome-path=<path>.";
    return false;
  }

  if (!user_data_dir_.CreateUniqueTempDir()) {
    LOG(ERROR) << "Failed to create temporary Chrome user-data-dir.";
    return false;
  }

  base::CommandLine cmd(chrome_bin);
  cmd.AppendSwitchPath("user-data-dir", user_data_dir_.GetPath());
  cmd.AppendSwitchASCII("remote-debugging-port", "0");
  cmd.AppendSwitch("no-first-run");
  cmd.AppendSwitch("no-default-browser-check");
  cmd.AppendSwitch("mute-audio");
  cmd.AppendSwitch("disable-sync");
  cmd.AppendSwitch("disable-extensions");
  cmd.AppendSwitch("disable-background-networking");
  cmd.AppendSwitch("disable-background-timer-throttling");
  cmd.AppendSwitch("disable-backgrounding-occluded-windows");
  cmd.AppendSwitch("disable-renderer-backgrounding");
  cmd.AppendSwitch("disable-component-update");
  cmd.AppendSwitch("disable-default-apps");
  cmd.AppendSwitch("disable-infobars");
  cmd.AppendSwitch("disable-popup-blocking");
  cmd.AppendSwitchASCII("autoplay-policy", "no-user-gesture-required");
  cmd.AppendSwitchASCII("force-device-scale-factor", "1");
  cmd.AppendSwitchASCII("window-position", "0,0");
  cmd.AppendSwitchASCII(
      "window-size",
      base::StringPrintf("%d,%d", size_.width(), size_.height()));
  cmd.AppendSwitch("kiosk");
  cmd.AppendSwitch("start-fullscreen");
#if BUILDFLAG(IS_LINUX)
  cmd.AppendSwitchASCII("password-store", "basic");
  cmd.AppendSwitch("disable-dev-shm-usage");
  if (!options.ozone_platform.empty()) {
    cmd.AppendSwitchASCII("ozone-platform", options.ozone_platform);
  }
#endif
  if (options.disable_gpu) {
    cmd.AppendSwitch("disable-gpu");
  }
  cmd.AppendArg("about:blank");

  base::LaunchOptions launch_options;
  for (const auto& [key, value] : options.extra_environment) {
    launch_options.environment[key] = value;
  }
#if BUILDFLAG(IS_POSIX)
  launch_options.new_process_group = true;
  base::ScopedFD devnull_fd(open("/dev/null", O_WRONLY));
  if (devnull_fd.is_valid()) {
    launch_options.fds_to_remap.emplace_back(devnull_fd.get(), STDOUT_FILENO);
    launch_options.fds_to_remap.emplace_back(devnull_fd.get(), STDERR_FILENO);
  }
#endif
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  launch_options.kill_on_parent_death = true;
#endif
#if BUILDFLAG(IS_WIN)
  chrome_job_.Set(::CreateJobObject(nullptr, nullptr));
  if (chrome_job_.is_valid()) {
    if (base::SetJobObjectLimitFlags(chrome_job_.get(),
                                     JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE)) {
      launch_options.job_handle = chrome_job_.get();
    } else {
      PLOG(WARNING) << "Failed to set JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE.";
      chrome_job_.Close();
    }
  } else {
    PLOG(WARNING) << "Failed to create Windows Job Object for Chrome.";
  }
#endif

  chrome_process_ = base::LaunchProcess(cmd, launch_options);
  if (!chrome_process_.IsValid()) {
    LOG(ERROR) << "Failed to launch Chrome binary: " << chrome_bin;
    Stop();
    return false;
  }

  base::FilePath active_port_file =
      user_data_dir_.GetPath().AppendASCII("DevToolsActivePort");
  std::optional<std::pair<uint16_t, std::string>> active_port;
  const base::TimeTicks deadline = base::TimeTicks::Now() + kStartupTimeout;
  while (base::TimeTicks::Now() < deadline) {
    std::string contents;
    if (base::ReadFileToString(active_port_file, &contents)) {
      active_port = ParseDevToolsActivePort(contents);
      if (active_port.has_value()) {
        break;
      }
    }
    int exit_code = 0;
    if (chrome_process_.WaitForExitWithTimeout(base::TimeDelta(), &exit_code)) {
      LOG(ERROR) << "Chrome exited prematurely with code " << exit_code;
      // WaitForExitWithTimeout already reaped the child on POSIX without
      // clearing the handle; close it before Stop() so we never signal a
      // potentially recycled PID.
      chrome_process_.Close();
      Stop();
      return false;
    }
    SleepWithRunLoop(base::Milliseconds(50));
  }

  if (!active_port.has_value()) {
    LOG(ERROR) << "Timed out waiting for Chrome DevToolsActivePort in "
               << user_data_dir_.GetPath();
    Stop();
    return false;
  }

  return ConnectAndAttachCdp(active_port->first, active_port->second,
                             kTargetDiscoveryTimeout);
}

bool LiveBrowserScenarioDriver::ConnectForTesting(
    uint16_t port,
    std::string_view ws_path,
    const base::FilePath& scenarios_dir,
    const webrtc::DesktopSize& size,
    base::TimeDelta target_discovery_timeout,
    base::TimeDelta resize_verify_timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Stop();
  if (size.is_empty()) {
    LOG(ERROR) << "Browser viewport size must be non-empty, got "
               << size.width() << "x" << size.height() << ".";
    return false;
  }
  base::FilePath abs_scenarios_dir = base::MakeAbsoluteFilePath(scenarios_dir);
  if (abs_scenarios_dir.empty()) {
    LOG(ERROR) << "Failed to resolve scenarios directory: " << scenarios_dir;
    return false;
  }
  scenarios_dir_ = std::move(abs_scenarios_dir);
  size_ = size;
  resize_verify_timeout_ = resize_verify_timeout;
  return ConnectAndAttachCdp(port, ws_path, target_discovery_timeout);
}

bool LiveBrowserScenarioDriver::ConnectAndAttachCdp(
    uint16_t port,
    std::string_view ws_path,
    base::TimeDelta target_discovery_timeout) {
  auto cdp = std::make_unique<LocalCdpClient>();
  if (!cdp->Connect(port, ws_path)) {
    LOG(ERROR) << "Failed to connect to Chrome DevTools at 127.0.0.1:" << port
               << ws_path;
    Stop();
    return false;
  }
  cdp_ = std::move(cdp);

  // Locate the initial kiosk page target, polling briefly if the browser
  // window is still finishing startup.
  const base::TimeTicks target_deadline =
      base::TimeTicks::Now() + target_discovery_timeout;
  while (target_id_.empty()) {
    const base::TimeDelta remaining = target_deadline - base::TimeTicks::Now();
    if (remaining <= base::TimeDelta()) {
      break;
    }
    const base::TimeDelta call_timeout = std::clamp(
        remaining, std::min(target_discovery_timeout, kMinPollRpcTimeout),
        LocalCdpClient::kDefaultTimeout);
    std::optional<base::DictValue> targets =
        cdp_->Call("Target.getTargets", {}, {}, call_timeout);
    if (!targets.has_value()) {
      LOG(ERROR) << "Target.getTargets failed while discovering page target.";
      Stop();
      return false;
    }
    if (const base::ListValue* infos = targets->FindList("targetInfos")) {
      for (const base::Value& item : *infos) {
        if (!item.is_dict()) {
          continue;
        }
        std::optional<std::string_view> type = item.GetDict().FindStr("type");
        std::optional<std::string_view> tid =
            item.GetDict().FindStr("targetId");
        if (type.has_value() && *type == "page" && tid.has_value() &&
            !tid->empty()) {
          target_id_ = std::string(*tid);
          break;
        }
      }
    }
    if (target_id_.empty()) {
      const base::TimeDelta sleep_for = std::min(
          base::Milliseconds(50), target_deadline - base::TimeTicks::Now());
      if (sleep_for <= base::TimeDelta()) {
        break;
      }
      SleepWithRunLoop(sleep_for);
    }
  }

  if (target_id_.empty()) {
    LOG(ERROR) << "No page target found in launched browser.";
    Stop();
    return false;
  }

  base::DictValue attach_params;
  attach_params.Set("targetId", target_id_);
  attach_params.Set("flatten", true);
  std::optional<base::DictValue> attached =
      cdp_->Call("Target.attachToTarget", std::move(attach_params));
  if (!attached.has_value()) {
    Stop();
    return false;
  }
  if (std::optional<std::string_view> sid = attached->FindStr("sessionId")) {
    session_id_ = std::string(*sid);
  }
  if (session_id_.empty()) {
    LOG(ERROR) << "Failed to attach flat CDP session to page target.";
    Stop();
    return false;
  }

  if (!cdp_->Call("Page.enable", {}, session_id_).has_value()) {
    Stop();
    return false;
  }

  if (!EnsureViewportBounds(/*wait_for_initial_layout=*/true)) {
    Stop();
    return false;
  }
  return true;
}

std::optional<base::DictValue> LiveBrowserScenarioDriver::EvaluateJs(
    std::string_view expression,
    bool await_promise,
    bool return_by_value,
    std::optional<base::TimeDelta> timeout) {
  base::DictValue params;
  params.Set("expression", expression);
  if (await_promise) {
    params.Set("awaitPromise", true);
  }
  if (return_by_value) {
    params.Set("returnByValue", true);
  }
  std::optional<base::DictValue> res =
      cdp_->Call("Runtime.evaluate", std::move(params), session_id_,
                 timeout.value_or(LocalCdpClient::kDefaultTimeout));
  if (!res.has_value()) {
    return std::nullopt;
  }
  if (const base::DictValue* exc = res->FindDict("exceptionDetails")) {
    LOG(ERROR) << "JS exception during Runtime.evaluate: "
               << exc->DebugString();
    return std::nullopt;
  }
  return res;
}

bool LiveBrowserScenarioDriver::EnsureViewportBounds(
    bool wait_for_initial_layout) {
  if (!cdp_ || session_id_.empty()) {
    return false;
  }

  auto query_dim = [&](std::string_view expr,
                       base::TimeDelta timeout) -> std::optional<int> {
    std::optional<base::DictValue> res = EvaluateJs(
        expr, /*await_promise=*/false, /*return_by_value=*/true, timeout);
    if (!res.has_value()) {
      return std::nullopt;
    }
    const base::DictValue* val_dict = res->FindDict("result");
    return val_dict ? val_dict->FindInt("value") : std::nullopt;
  };

  auto query_viewport = [&](int& out_w, int& out_h,
                            base::TimeDelta rpc_timeout) -> bool {
    const std::optional<int> w = query_dim("window.innerWidth", rpc_timeout);
    if (!w.has_value()) {
      return false;
    }
    const std::optional<int> h = query_dim("window.innerHeight", rpc_timeout);
    if (!h.has_value()) {
      return false;
    }
    out_w = *w;
    out_h = *h;
    return true;
  };

  auto set_outer_bounds = [&](int window_id, int width, int height) -> bool {
    base::DictValue bounds;
    bounds.Set("left", 0);
    bounds.Set("top", 0);
    bounds.Set("width", width);
    bounds.Set("height", height);
    base::DictValue set_bounds;
    set_bounds.Set("windowId", window_id);
    set_bounds.Set("bounds", std::move(bounds));
    return cdp_->Call("Browser.setWindowBounds", std::move(set_bounds))
        .has_value();
  };

  enum class WaitViewportResult { kMatched, kTimedOut, kError };

  auto wait_for_viewport = [&](base::TimeDelta max_wait, int& out_w,
                               int& out_h) -> WaitViewportResult {
    const base::TimeTicks deadline = base::TimeTicks::Now() + max_wait;
    bool queried_once = false;
    while (true) {
      const base::TimeDelta remaining = deadline - base::TimeTicks::Now();
      if (queried_once && remaining <= base::TimeDelta()) {
        return WaitViewportResult::kTimedOut;
      }
      // Keep a safe per-RPC timeout floor so an expiring poll deadline never
      // tears down the underlying CDP WebSocket on a slow loopback response.
      const base::TimeDelta call_timeout = std::clamp(
          remaining, kMinPollRpcTimeout, LocalCdpClient::kDefaultTimeout);
      if (!query_viewport(out_w, out_h, call_timeout)) {
        return WaitViewportResult::kError;
      }
      queried_once = true;
      if (out_w == size_.width() && out_h == size_.height()) {
        return WaitViewportResult::kMatched;
      }
      const base::TimeDelta left = deadline - base::TimeTicks::Now();
      if (left <= base::TimeDelta()) {
        return WaitViewportResult::kTimedOut;
      }
      SleepWithRunLoop(std::min(kResizePollInterval, left));
    }
  };

  int inner_w = 0;
  int inner_h = 0;
  if (!query_viewport(inner_w, inner_h, LocalCdpClient::kDefaultTimeout)) {
    return false;
  }
  if (inner_w == size_.width() && inner_h == size_.height()) {
    return true;
  }

  base::DictValue win_query;
  win_query.Set("targetId", target_id_);
  std::optional<base::DictValue> win_info =
      cdp_->Call("Browser.getWindowForTarget", std::move(win_query));
  if (!win_info.has_value()) {
    return false;
  }
  std::optional<int> window_id = win_info->FindInt("windowId");
  if (!window_id.has_value()) {
    return false;
  }

  std::string window_state;
  if (const base::DictValue* bounds = win_info->FindDict("bounds")) {
    if (std::optional<std::string_view> state =
            bounds->FindStr("windowState")) {
      window_state = std::string(*state);
    }
  }

  // On initial startup, allow fullscreen configure events to settle briefly
  // before dropping the kiosk window into a decorated `normal` window.
  if (wait_for_initial_layout && window_state == "fullscreen") {
    const base::TimeDelta settle_timeout =
        std::min(resize_verify_timeout_, kInitialFullscreenSettleTimeout);
    const WaitViewportResult settle_res =
        wait_for_viewport(settle_timeout, inner_w, inner_h);
    if (settle_res == WaitViewportResult::kMatched) {
      return true;
    }
    if (settle_res == WaitViewportResult::kError) {
      return false;
    }
  }

  // Transition the window out of fullscreen/kiosk/maximized/minimized into
  // `normal` state and wait until Chrome reports `windowState == "normal"`
  // before setting explicit bounds (BrowserHandler::SetWindowBounds ignores
  // bounds while still transitioning out of fullscreen).
  if (window_state != "normal") {
    base::DictValue normal_bounds;
    normal_bounds.Set("windowState", "normal");
    base::DictValue reset_state;
    reset_state.Set("windowId", *window_id);
    reset_state.Set("bounds", std::move(normal_bounds));
    if (!cdp_->Call("Browser.setWindowBounds", std::move(reset_state))
             .has_value()) {
      return false;
    }

    const base::TimeTicks state_deadline =
        base::TimeTicks::Now() + resize_verify_timeout_;
    bool reached_normal = false;
    bool polled_once = false;
    while (true) {
      const base::TimeDelta remaining = state_deadline - base::TimeTicks::Now();
      if (polled_once && remaining <= base::TimeDelta()) {
        break;
      }
      const base::TimeDelta call_timeout = std::clamp(
          remaining, kMinPollRpcTimeout, LocalCdpClient::kDefaultTimeout);
      base::DictValue get_bounds_params;
      get_bounds_params.Set("windowId", *window_id);
      std::optional<base::DictValue> bounds_res =
          cdp_->Call("Browser.getWindowBounds", std::move(get_bounds_params),
                     {}, call_timeout);
      if (!bounds_res.has_value()) {
        return false;
      }
      polled_once = true;
      const base::DictValue* bounds = bounds_res->FindDict("bounds");
      if (bounds && bounds->FindStr("windowState") == "normal") {
        reached_normal = true;
        break;
      }
      const base::TimeDelta left = state_deadline - base::TimeTicks::Now();
      if (left <= base::TimeDelta()) {
        break;
      }
      SleepWithRunLoop(std::min(kResizePollInterval, left));
    }
    if (!reached_normal) {
      LOG(WARNING) << "Timed out waiting for browser window to reach normal "
                      "state before resizing.";
      return false;
    }
  }

  if (!set_outer_bounds(*window_id, size_.width(), size_.height())) {
    return false;
  }

  int updated_w = 0;
  int updated_h = 0;
  const WaitViewportResult resize_res =
      wait_for_viewport(resize_verify_timeout_, updated_w, updated_h);
  if (resize_res == WaitViewportResult::kMatched) {
    return true;
  }
  if (resize_res == WaitViewportResult::kError) {
    return false;
  }

  // In normal window state, `Browser.setWindowBounds` sets outer window bounds;
  // compensate once for window decorations (`outer - inner`) if present.
  const std::optional<int> outer_w =
      query_dim("window.outerWidth", LocalCdpClient::kDefaultTimeout);
  const std::optional<int> outer_h =
      query_dim("window.outerHeight", LocalCdpClient::kDefaultTimeout);
  if (!outer_w.has_value() || !outer_h.has_value()) {
    return false;
  }
  const int frame_w =
      (*outer_w > updated_w && updated_w > 0) ? (*outer_w - updated_w) : 0;
  const int frame_h =
      (*outer_h > updated_h && updated_h > 0) ? (*outer_h - updated_h) : 0;
  if (frame_w > 0 || frame_h > 0) {
    if (!set_outer_bounds(*window_id, size_.width() + frame_w,
                          size_.height() + frame_h)) {
      return false;
    }
    const WaitViewportResult retry_res =
        wait_for_viewport(resize_verify_timeout_, updated_w, updated_h);
    if (retry_res == WaitViewportResult::kMatched) {
      return true;
    }
    if (retry_res == WaitViewportResult::kError) {
      return false;
    }
  }

  LOG(WARNING) << "Viewport bounds remained " << updated_w << "x" << updated_h
               << " after requesting " << size_.width() << "x" << size_.height()
               << ".";
  return false;
}

bool LiveBrowserScenarioDriver::NavigateToScenario(std::string_view scenario) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!cdp_ || session_id_.empty()) {
    return false;
  }
  if (!IsValidScenarioName(scenario)) {
    LOG(ERROR) << "Invalid scenario name '" << scenario
               << "'; expected [A-Za-z0-9_-]+.";
    return false;
  }

  base::FilePath html_path =
      scenarios_dir_.AppendASCII(std::string(scenario) + ".html");
  if (!base::PathExists(html_path)) {
    LOG(ERROR) << "Scenario HTML file not found: " << html_path;
    return false;
  }
  base::FilePath abs_html_path = base::MakeAbsoluteFilePath(html_path);
  if (abs_html_path.empty()) {
    LOG(ERROR) << "Failed to resolve absolute path for scenario HTML: "
               << html_path;
    return false;
  }

  GURL file_url = net::FilePathToFileURL(abs_html_path);
  cdp_->ClearEvents();

  base::DictValue nav_params;
  nav_params.Set("url", file_url.spec());
  std::optional<base::DictValue> nav_res =
      cdp_->Call("Page.navigate", std::move(nav_params), session_id_);
  if (!nav_res.has_value()) {
    return false;
  }
  if (std::optional<std::string_view> err = nav_res->FindStr("errorText");
      err.has_value() && !err->empty()) {
    LOG(ERROR) << "Page.navigate failed for scenario '" << scenario
               << "': " << *err;
    return false;
  }
  const std::optional<std::string_view> expected_loader_id =
      nav_res->FindStr("loaderId");
  const base::TimeTicks nav_deadline =
      base::TimeTicks::Now() + LocalCdpClient::kDefaultTimeout;
  while (true) {
    const base::TimeDelta remaining = nav_deadline - base::TimeTicks::Now();
    if (remaining <= base::TimeDelta()) {
      LOG(ERROR) << "Timed out waiting for scenario '" << scenario
                 << "' load event.";
      return false;
    }
    if (!cdp_->WaitForEvent("Page.loadEventFired", session_id_, remaining)) {
      return false;
    }
    if (!expected_loader_id.has_value() || expected_loader_id->empty()) {
      break;
    }
    const base::TimeDelta tree_timeout =
        std::clamp(nav_deadline - base::TimeTicks::Now(), kMinPollRpcTimeout,
                   LocalCdpClient::kDefaultTimeout);
    std::optional<base::DictValue> frame_tree =
        cdp_->Call("Page.getFrameTree", {}, session_id_, tree_timeout);
    if (!frame_tree.has_value()) {
      return false;
    }
    const base::DictValue* tree = frame_tree->FindDict("frameTree");
    const base::DictValue* frame = tree ? tree->FindDict("frame") : nullptr;
    const std::optional<std::string_view> committed_loader =
        frame ? frame->FindStr("loaderId") : std::nullopt;
    if (committed_loader.has_value() &&
        *committed_loader == *expected_loader_id) {
      break;
    }
    // Ignore stale Page.loadEventFired (e.g. from initial about:blank) that
    // arrived before this navigation's loaderId committed.
  }

  if (!EnsureViewportBounds(/*wait_for_initial_layout=*/false)) {
    return false;
  }

  return EvaluateJs(
             "(document.readyState === 'complete' ? Promise.resolve() : "
             "new Promise(r => window.addEventListener('load', r, "
             "{once: true}))).then(() => new Promise(r => "
             "requestAnimationFrame(() => requestAnimationFrame(r))))",
             /*await_promise=*/true, /*return_by_value=*/false)
      .has_value();
}

bool LiveBrowserScenarioDriver::PauseAtBenchmarkTime(
    double benchmark_time_seconds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!cdp_ || session_id_.empty()) {
    return false;
  }
  if (!std::isfinite(benchmark_time_seconds)) {
    LOG(ERROR) << "PauseAtBenchmarkTime requires a finite timestamp.";
    return false;
  }
  const std::string time_str = base::NumberToString(benchmark_time_seconds);
  const std::string expr =
      "if (typeof window.setBenchmarkTime !== 'function') { "
      "throw new Error('window.setBenchmarkTime is not defined'); } "
      "window.setBenchmarkTime(" +
      time_str +
      "); "
      "new Promise(r => requestAnimationFrame(() => "
      "requestAnimationFrame(r)))";
  return EvaluateJs(expr, /*await_promise=*/true, /*return_by_value=*/false)
      .has_value();
}

void LiveBrowserScenarioDriver::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bool sent_browser_close = false;
  if (cdp_ && chrome_process_.IsValid()) {
    sent_browser_close =
        cdp_->Call("Browser.close", {}, {}, kBrowserCloseTimeout).has_value();
  }
  cdp_.reset();
  session_id_.clear();
  target_id_.clear();

  if (sent_browser_close && chrome_process_.IsValid() &&
      chrome_process_.WaitForExitWithTimeout(kGracefulExitTimeout, nullptr)) {
    chrome_process_.Close();
  }
  TerminateProcessGracefully(chrome_process_, kGracefulExitTimeout,
                             /*kill_process_group=*/true);
#if BUILDFLAG(IS_WIN)
  chrome_job_.Close();
#endif
  if (!user_data_dir_.Delete()) {
    if (user_data_dir_.IsValid()) {
      LOG(WARNING) << "Failed to delete temporary Chrome user-data-dir: "
                   << user_data_dir_.GetPath();
    }
    std::ignore = user_data_dir_.Take();
  }
}

}  // namespace remoting::test
