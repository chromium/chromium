// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_LIVE_BROWSER_SCENARIO_DRIVER_H_
#define REMOTING_TEST_LIVE_BROWSER_SCENARIO_DRIVER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/process/process.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/scoped_handle.h"
#endif

namespace remoting::test {

class LocalCdpClient;

// Terminates `process` gracefully (on POSIX: sends SIGTERM, waits up to
// `grace_period`, then sends SIGKILL — to the process group `-pid` when
// `kill_process_group` is true — and reaps; on Windows: terminates and waits)
// and closes the handle. Safe to call on an invalid `base::Process`.
void TerminateProcessGracefully(base::Process& process,
                                base::TimeDelta grace_period = base::Seconds(2),
                                bool kill_process_group = false);

// Parses Chrome's `DevToolsActivePort` file contents (`<port>\n<ws_path>`) into
// a validated `(port, ws_path)` pair where `port` is in `[1, 65535]` and
// `ws_path` starts with `'/'`. Returns `std::nullopt` on invalid/partial input.
std::optional<std::pair<uint16_t, std::string>> ParseDevToolsActivePort(
    std::string_view contents);

// Launches a fullscreen kiosk Chrome/Chromium browser and drives
// `//remoting/test/frame_generator` HTML scenarios live via `LocalCdpClient`.
//
// Must be used on a single sequence running an IO message pump
// (`base::test::TaskEnvironment::MainThreadType::IO`). Synchronous CDP calls
// pump nestable `base::RunLoop`s; callers must serialize invocations rather
// than re-entering while a call is in flight.
class LiveBrowserScenarioDriver {
 public:
  struct Options {
    Options();
    Options(const Options&);
    Options& operator=(const Options&);
    ~Options();

    webrtc::DesktopSize size{1920, 1080};
    base::FilePath chrome_path;
    // Optional override for scenario HTML directory; defaults to
    // `DIR_SRC_TEST_DATA_ROOT/remoting/test/frame_generator/scenarios`.
    base::FilePath scenarios_dir;
    // Optional `--ozone-platform=<value>` switch passed on Linux (e.g.
    // "wayland" or "x11").
    std::string ozone_platform;
    // Optional environment overrides applied to the launched browser process.
    base::EnvironmentMap extra_environment;
    // Forces software compositing (`--disable-gpu`).
    bool disable_gpu = false;
  };

  LiveBrowserScenarioDriver();
  LiveBrowserScenarioDriver(const LiveBrowserScenarioDriver&) = delete;
  LiveBrowserScenarioDriver& operator=(const LiveBrowserScenarioDriver&) =
      delete;
  ~LiveBrowserScenarioDriver();

  bool Start(const Options& options);

  // Connects to an existing CDP WebSocket endpoint at `127.0.0.1:port` +
  // `ws_path` without launching a browser process. Used by unit tests.
  bool ConnectForTesting(
      uint16_t port,
      std::string_view ws_path,
      const base::FilePath& scenarios_dir,
      const webrtc::DesktopSize& size,
      base::TimeDelta target_discovery_timeout = base::Seconds(5),
      base::TimeDelta resize_verify_timeout = base::Milliseconds(100));

  // Navigates the fullscreen kiosk window to `<scenario>.html` (running live
  // `requestAnimationFrame` animations), verifies viewport bounds, and waits
  // for load + 2 presented animation frames. `scenario` must be non-empty and
  // match `[A-Za-z0-9_-]+`.
  bool NavigateToScenario(std::string_view scenario);

  // Freezes the active scenario at finite `benchmark_time_seconds` via
  // `window.setBenchmarkTime(t)` and waits for 2 animation frames so static
  // reading/top-off phases emit zero subsequent screen damage. Fails if
  // `benchmark_time_seconds` is non-finite or `window.setBenchmarkTime` is
  // missing or throws an exception.
  bool PauseAtBenchmarkTime(double benchmark_time_seconds);

  void Stop();

 private:
  bool ConnectAndAttachCdp(uint16_t port,
                           std::string_view ws_path,
                           base::TimeDelta target_discovery_timeout);
  std::optional<base::DictValue> EvaluateJs(
      std::string_view expression,
      bool await_promise,
      bool return_by_value,
      std::optional<base::TimeDelta> timeout = std::nullopt);
  bool EnsureViewportBounds(bool wait_for_initial_layout);

  SEQUENCE_CHECKER(sequence_checker_);
  webrtc::DesktopSize size_{1920, 1080};
  base::TimeDelta resize_verify_timeout_ = base::Seconds(2);
  base::FilePath scenarios_dir_;
  base::ScopedTempDir user_data_dir_;
  base::Process chrome_process_;
#if BUILDFLAG(IS_WIN)
  base::win::ScopedHandle chrome_job_;
#endif
  std::unique_ptr<LocalCdpClient> cdp_;
  std::string target_id_;
  std::string session_id_;
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_LIVE_BROWSER_SCENARIO_DRIVER_H_
