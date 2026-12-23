// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/live_browser_scenario_driver.h"

#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "net/base/filename_util.h"
#include "net/test/embedded_test_server/create_websocket_handler.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/websocket_connection.h"
#include "net/test/embedded_test_server/websocket_handler.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>

#include "base/command_line.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "base/process/launch.h"
#include "base/test/multiprocess_test.h"
#include "testing/multiprocess_func_list.h"
#endif

namespace remoting::test {

namespace {

constexpr std::string_view kDevToolsWsPath = "/devtools/browser/test-guid";
constexpr std::string_view kExpectedTargetId = "page-1";
constexpr std::string_view kExpectedSessionId = "session-1";

#if BUILDFLAG(IS_POSIX)
constexpr int kChildReadyWriteFd = STDERR_FILENO + 1;

void SignalChildReadyAndWait() {
  const char ready_byte = 'R';
  std::ignore = HANDLE_EINTR(write(kChildReadyWriteFd, &ready_byte, 1));
  // Keep kChildReadyWriteFd open until process exit so the parent can detect
  // termination via pipe EOF without a PID-reuse race.
  while (true) {
    pause();
  }
}

MULTIPROCESS_TEST_MAIN(TerminateGracefullyExitOnSigtermChild) {
  SignalChildReadyAndWait();
  return 0;
}

MULTIPROCESS_TEST_MAIN(TerminateGracefullyIgnoreSigtermChild) {
  signal(SIGTERM, SIG_IGN);
  SignalChildReadyAndWait();
  return 0;
}
#endif  // BUILDFLAG(IS_POSIX)

struct RecordedEvaluateCall {
  std::string expression;
  bool await_promise = false;
  bool return_by_value = false;
};

struct RecordedSetWindowBoundsCall {
  std::optional<std::string> window_state;
  std::optional<int> left;
  std::optional<int> top;
  std::optional<int> width;
  std::optional<int> height;
};

struct FakeCdpState {
  int reported_inner_width = 800;
  int reported_inner_height = 600;
  std::optional<int> pending_inner_width;
  std::optional<int> pending_inner_height;
  int resize_apply_after_queries = 0;
  std::string window_state = "fullscreen";
  std::optional<std::string> pending_window_state;
  int fullscreen_exit_after_queries = 0;
  int initial_fullscreen_settle_after_queries = 0;
  int initial_fullscreen_settle_width = 1920;
  int initial_fullscreen_settle_height = 1080;
  bool stuck_in_fullscreen = false;
  int frame_inset_width = 0;
  int frame_inset_height = 0;
  int empty_targets_responses_before_page = 0;
  bool fail_get_targets = false;
  bool fail_attach = false;
  bool omit_session_id = false;
  bool fail_page_enable = false;
  bool fail_inner_width_eval = false;
  bool fail_navigate_with_error_text = false;
  int stale_load_events_before_commit = 0;
  std::string committed_loader_id = "loader-initial";
  std::optional<std::string> pending_loader_id;
  int next_loader_seq = 1;
  bool ignore_resize = false;
  bool throw_on_pause = false;
  bool protocol_violation_seen = false;
  std::map<std::string, int> method_calls;
  std::vector<RecordedSetWindowBoundsCall> set_window_bounds_calls;
  std::vector<std::string> navigated_urls;
  std::vector<RecordedEvaluateCall> evaluate_calls;

  base::Lock lock;
};

class FakeCdpWebSocketHandler : public net::test_server::WebSocketHandler {
 public:
  FakeCdpWebSocketHandler(
      scoped_refptr<net::test_server::WebSocketConnection> connection,
      FakeCdpState* state)
      : WebSocketHandler(std::move(connection)), state_(state) {}
  ~FakeCdpWebSocketHandler() override = default;

  void SendError(int id,
                 std::optional<std::string_view> session_id,
                 std::string_view message) {
    base::DictValue err;
    err.Set("code", -32000);
    err.Set("message", message);
    base::DictValue resp;
    resp.Set("id", id);
    resp.Set("error", std::move(err));
    if (session_id.has_value()) {
      resp.Set("sessionId", *session_id);
    }
    std::string resp_json;
    if (base::JSONWriter::Write(resp, &resp_json)) {
      connection()->SendTextMessage(resp_json);
    }
  }

  void OnTextMessage(std::string_view message) override {
    std::optional<base::Value> parsed =
        base::JSONReader::Read(message, base::JSON_PARSE_RFC);
    if (!parsed.has_value() || !parsed->is_dict()) {
      return;
    }
    const base::DictValue& req = parsed->GetDict();
    const std::optional<int> id = req.FindInt("id");
    const std::optional<std::string_view> method = req.FindStr("method");
    const base::DictValue* params = req.FindDict("params");
    const std::optional<std::string_view> session_id = req.FindStr("sessionId");
    if (!id.has_value() || !method.has_value()) {
      return;
    }

    // Strictly validate CDP flat-session routing:
    // - Target.* and Browser.* must NOT carry a sessionId.
    // - Page.* and Runtime.* MUST carry sessionId == kExpectedSessionId.
    const bool is_browser_domain =
        method->starts_with("Target.") || method->starts_with("Browser.");
    const bool is_session_domain =
        method->starts_with("Page.") || method->starts_with("Runtime.");
    if (is_browser_domain && session_id.has_value()) {
      base::AutoLock lock(state_->lock);
      state_->protocol_violation_seen = true;
      SendError(*id, session_id, "Browser/Target call must not set sessionId");
      return;
    }
    if (is_session_domain &&
        (!session_id.has_value() || *session_id != kExpectedSessionId)) {
      base::AutoLock lock(state_->lock);
      state_->protocol_violation_seen = true;
      SendError(*id, session_id, "Session domain call missing valid sessionId");
      return;
    }

    int call_index = 0;
    {
      base::AutoLock lock(state_->lock);
      call_index = state_->method_calls[std::string(*method)]++;
    }

    base::DictValue result;
    bool emit_load_event = false;

    if (*method == "Target.getTargets") {
      {
        base::AutoLock lock(state_->lock);
        if (state_->fail_get_targets) {
          SendError(*id, std::nullopt, "Target.getTargets failed");
          return;
        }
      }
      base::ListValue infos;
      base::DictValue worker_target;
      worker_target.Set("targetId", "worker-1");
      worker_target.Set("type", "service_worker");
      infos.Append(std::move(worker_target));

      bool include_page = false;
      {
        base::AutoLock lock(state_->lock);
        include_page =
            call_index >= state_->empty_targets_responses_before_page;
      }
      if (include_page) {
        base::DictValue page_target;
        page_target.Set("targetId", kExpectedTargetId);
        page_target.Set("type", "page");
        infos.Append(std::move(page_target));
      }
      result.Set("targetInfos", std::move(infos));
    } else if (*method == "Target.attachToTarget") {
      if (!params || !params->FindBool("flatten").value_or(false) ||
          params->FindStr("targetId") != kExpectedTargetId) {
        base::AutoLock lock(state_->lock);
        state_->protocol_violation_seen = true;
        SendError(*id, std::nullopt,
                  "Target.attachToTarget requires flatten and page targetId");
        return;
      }
      base::AutoLock lock(state_->lock);
      if (state_->fail_attach) {
        SendError(*id, std::nullopt, "attach failed");
        return;
      }
      if (!state_->omit_session_id) {
        result.Set("sessionId", kExpectedSessionId);
      }
    } else if (*method == "Page.enable") {
      base::AutoLock lock(state_->lock);
      if (state_->fail_page_enable) {
        SendError(*id, session_id, "Page.enable failed");
        return;
      }
    } else if (*method == "Browser.getWindowForTarget") {
      if (!params || params->FindStr("targetId") != kExpectedTargetId) {
        base::AutoLock lock(state_->lock);
        state_->protocol_violation_seen = true;
        SendError(*id, std::nullopt,
                  "Browser.getWindowForTarget requires page targetId");
        return;
      }
      result.Set("windowId", 7);
      base::DictValue bounds;
      {
        base::AutoLock lock(state_->lock);
        bounds.Set("windowState", state_->window_state);
      }
      result.Set("bounds", std::move(bounds));
    } else if (*method == "Browser.getWindowBounds") {
      if (!params || params->FindInt("windowId") != 7) {
        base::AutoLock lock(state_->lock);
        state_->protocol_violation_seen = true;
        SendError(*id, std::nullopt,
                  "Browser.getWindowBounds requires valid windowId");
        return;
      }
      base::DictValue bounds;
      {
        base::AutoLock lock(state_->lock);
        if (state_->pending_window_state.has_value()) {
          if (state_->fullscreen_exit_after_queries > 0) {
            --state_->fullscreen_exit_after_queries;
          }
          if (state_->fullscreen_exit_after_queries == 0) {
            state_->window_state = *state_->pending_window_state;
            state_->pending_window_state.reset();
          }
        }
        bounds.Set("windowState", state_->window_state);
      }
      result.Set("bounds", std::move(bounds));
    } else if (*method == "Browser.setWindowBounds") {
      base::AutoLock lock(state_->lock);
      RecordedSetWindowBoundsCall recorded;
      if (params) {
        if (const base::DictValue* bounds = params->FindDict("bounds")) {
          if (std::optional<std::string_view> state_str =
                  bounds->FindStr("windowState")) {
            recorded.window_state = std::string(*state_str);
          }
          recorded.left = bounds->FindInt("left");
          recorded.top = bounds->FindInt("top");
          recorded.width = bounds->FindInt("width");
          recorded.height = bounds->FindInt("height");

          // Model BrowserHandler::SetWindowBounds: when the window is not yet
          // in "normal" state, a "normal" request triggers async exit and any
          // bounds fields are silently ignored.
          if (state_->window_state != "normal") {
            const std::string_view requested_state =
                recorded.window_state.has_value()
                    ? std::string_view(*recorded.window_state)
                    : "normal";
            if (requested_state == "normal" && !state_->stuck_in_fullscreen) {
              if (state_->fullscreen_exit_after_queries > 0) {
                state_->pending_window_state = "normal";
              } else {
                state_->window_state = "normal";
              }
            }
          } else if (!state_->ignore_resize) {
            if (recorded.width.has_value() && recorded.height.has_value()) {
              const int next_w = *recorded.width - state_->frame_inset_width;
              const int next_h = *recorded.height - state_->frame_inset_height;
              if (state_->resize_apply_after_queries > 0) {
                state_->pending_inner_width = next_w;
                state_->pending_inner_height = next_h;
              } else {
                state_->reported_inner_width = next_w;
                state_->reported_inner_height = next_h;
              }
            }
          }
        }
      }
      state_->set_window_bounds_calls.push_back(std::move(recorded));
    } else if (*method == "Page.navigate") {
      bool return_error_text = false;
      std::string loader_id;
      {
        base::AutoLock lock(state_->lock);
        if (params) {
          if (std::optional<std::string_view> url = params->FindStr("url")) {
            state_->navigated_urls.emplace_back(*url);
          }
        }
        return_error_text = state_->fail_navigate_with_error_text;
        if (!return_error_text) {
          loader_id =
              "loader-" + base::NumberToString(state_->next_loader_seq++);
          if (state_->stale_load_events_before_commit > 0) {
            state_->pending_loader_id = loader_id;
          } else {
            state_->committed_loader_id = loader_id;
            state_->pending_loader_id.reset();
          }
        }
      }
      result.Set("frameId", "frame-1");
      if (return_error_text) {
        result.Set("errorText", "net::ERR_FILE_NOT_FOUND");
      } else {
        result.Set("loaderId", loader_id);
        emit_load_event = true;
      }
    } else if (*method == "Page.getFrameTree") {
      std::string loader_id;
      {
        base::AutoLock lock(state_->lock);
        loader_id = state_->committed_loader_id;
        if (state_->pending_loader_id.has_value()) {
          if (state_->stale_load_events_before_commit > 0) {
            --state_->stale_load_events_before_commit;
          }
          if (state_->stale_load_events_before_commit == 0) {
            state_->committed_loader_id = *state_->pending_loader_id;
            state_->pending_loader_id.reset();
            emit_load_event = true;
          }
        }
      }
      base::DictValue frame;
      frame.Set("id", "frame-1");
      frame.Set("loaderId", loader_id);
      base::DictValue frame_tree;
      frame_tree.Set("frame", std::move(frame));
      result.Set("frameTree", std::move(frame_tree));
    } else if (*method == "Runtime.evaluate") {
      RecordedEvaluateCall recorded;
      if (params) {
        if (std::optional<std::string_view> e = params->FindStr("expression")) {
          recorded.expression = std::string(*e);
        }
        recorded.await_promise =
            params->FindBool("awaitPromise").value_or(false);
        recorded.return_by_value =
            params->FindBool("returnByValue").value_or(false);
      }
      int dim_value = 0;
      bool emit_exception = false;
      bool send_cdp_error = false;
      {
        base::AutoLock lock(state_->lock);
        state_->evaluate_calls.push_back(recorded);
        if (recorded.expression == "window.innerWidth") {
          if (state_->fail_inner_width_eval) {
            send_cdp_error = true;
          } else {
            if (state_->initial_fullscreen_settle_after_queries > 0) {
              --state_->initial_fullscreen_settle_after_queries;
              if (state_->initial_fullscreen_settle_after_queries == 0) {
                state_->reported_inner_width =
                    state_->initial_fullscreen_settle_width;
                state_->reported_inner_height =
                    state_->initial_fullscreen_settle_height;
              }
            } else if (state_->pending_inner_width.has_value() &&
                       state_->resize_apply_after_queries > 0) {
              --state_->resize_apply_after_queries;
              if (state_->resize_apply_after_queries == 0) {
                state_->reported_inner_width = *state_->pending_inner_width;
                state_->reported_inner_height = *state_->pending_inner_height;
                state_->pending_inner_width.reset();
                state_->pending_inner_height.reset();
              }
            }
            dim_value = state_->reported_inner_width;
          }
        } else if (recorded.expression == "window.innerHeight") {
          dim_value = state_->reported_inner_height;
        } else if (recorded.expression == "window.outerWidth") {
          dim_value = state_->reported_inner_width + state_->frame_inset_width;
        } else if (recorded.expression == "window.outerHeight") {
          dim_value =
              state_->reported_inner_height + state_->frame_inset_height;
        } else if (state_->throw_on_pause &&
                   recorded.expression.find("setBenchmarkTime") !=
                       std::string::npos) {
          emit_exception = true;
        }
      }
      if (send_cdp_error) {
        SendError(*id, session_id, "Runtime.evaluate failed");
        return;
      }
      if (emit_exception) {
        base::DictValue exc;
        exc.Set("text",
                "Uncaught Error: window.setBenchmarkTime is not defined");
        result.Set("exceptionDetails", std::move(exc));
      } else {
        base::DictValue eval_res;
        eval_res.Set("type", "number");
        eval_res.Set("value", dim_value);
        result.Set("result", std::move(eval_res));
      }
    }

    base::DictValue resp;
    resp.Set("id", *id);
    resp.Set("result", std::move(result));
    if (session_id.has_value()) {
      resp.Set("sessionId", *session_id);
    }
    std::string resp_json;
    if (base::JSONWriter::Write(resp, &resp_json)) {
      connection()->SendTextMessage(resp_json);
    }

    if (emit_load_event) {
      base::DictValue ev;
      ev.Set("method", "Page.loadEventFired");
      ev.Set("sessionId", kExpectedSessionId);
      ev.Set("params", base::DictValue());
      std::string ev_json;
      if (base::JSONWriter::Write(ev, &ev_json)) {
        connection()->SendTextMessage(ev_json);
      }
    }
  }

 private:
  raw_ptr<FakeCdpState> state_;
};

class LiveBrowserScenarioDriverTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(scenarios_dir_.CreateUniqueTempDir());
    scenario_html_path_ =
        scenarios_dir_.GetPath().AppendASCII("scroll_vertical.html");
    ASSERT_TRUE(
        base::WriteFile(scenario_html_path_, "<html><body></body></html>"));

    auto creator = base::BindRepeating(
        [](FakeCdpState* state,
           scoped_refptr<net::test_server::WebSocketConnection> connection)
            -> std::unique_ptr<net::test_server::WebSocketHandler> {
          return std::make_unique<FakeCdpWebSocketHandler>(
              std::move(connection), state);
        },
        base::Unretained(&cdp_state_));
    server_.RegisterUpgradeRequestHandler(
        net::test_server::CreateWebSocketHandler(kDevToolsWsPath, creator,
                                                 &server_));
    ASSERT_TRUE(server_.Start());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};
  base::ScopedTempDir scenarios_dir_;
  base::FilePath scenario_html_path_;
  FakeCdpState cdp_state_;
  net::EmbeddedTestServer server_{net::EmbeddedTestServer::TYPE_HTTP};
};

struct ViewportBoundsCase {
  std::string_view name;
  int initial_width;
  int initial_height;
  int frame_inset_width;
  int frame_inset_height;
  int resize_apply_after_queries;
  int fullscreen_exit_after_queries;
  int initial_fullscreen_settle_after_queries;
  size_t expected_set_bounds_calls;
};

class LiveBrowserViewportBoundsTest
    : public LiveBrowserScenarioDriverTest,
      public testing::WithParamInterface<ViewportBoundsCase> {};

TEST_P(LiveBrowserViewportBoundsTest, EnforcesOrPreservesTargetViewportBounds) {
  {
    base::AutoLock lock(cdp_state_.lock);
    cdp_state_.reported_inner_width = GetParam().initial_width;
    cdp_state_.reported_inner_height = GetParam().initial_height;
    cdp_state_.frame_inset_width = GetParam().frame_inset_width;
    cdp_state_.frame_inset_height = GetParam().frame_inset_height;
    cdp_state_.resize_apply_after_queries =
        GetParam().resize_apply_after_queries;
    cdp_state_.fullscreen_exit_after_queries =
        GetParam().fullscreen_exit_after_queries;
    cdp_state_.initial_fullscreen_settle_after_queries =
        GetParam().initial_fullscreen_settle_after_queries;
  }

  LiveBrowserScenarioDriver driver;
  const bool has_async_wait =
      GetParam().resize_apply_after_queries > 0 ||
      GetParam().fullscreen_exit_after_queries > 0 ||
      GetParam().initial_fullscreen_settle_after_queries > 0;
  const base::TimeDelta resize_timeout =
      has_async_wait ? base::Seconds(2) : base::Milliseconds(100);
  ASSERT_TRUE(driver.ConnectForTesting(
      server_.port(), kDevToolsWsPath, scenarios_dir_.GetPath(),
      webrtc::DesktopSize(1920, 1080), base::Seconds(5), resize_timeout));
  EXPECT_TRUE(driver.NavigateToScenario("scroll_vertical"));

  base::AutoLock lock(cdp_state_.lock);
  EXPECT_FALSE(cdp_state_.protocol_violation_seen);
  EXPECT_EQ(cdp_state_.method_calls["Page.enable"], 1);
  EXPECT_EQ(cdp_state_.reported_inner_width, 1920);
  EXPECT_EQ(cdp_state_.reported_inner_height, 1080);
  ASSERT_EQ(cdp_state_.navigated_urls.size(), 1u);
  EXPECT_EQ(
      cdp_state_.navigated_urls[0],
      net::FilePathToFileURL(base::MakeAbsoluteFilePath(scenario_html_path_))
          .spec());
  ASSERT_FALSE(cdp_state_.evaluate_calls.empty());
  const RecordedEvaluateCall& last_eval = cdp_state_.evaluate_calls.back();
  EXPECT_TRUE(last_eval.await_promise);
  EXPECT_FALSE(last_eval.return_by_value);
  EXPECT_NE(last_eval.expression.find("document.readyState"),
            std::string::npos);
  EXPECT_NE(last_eval.expression.find("requestAnimationFrame"),
            std::string::npos);

  if (GetParam().resize_apply_after_queries > 0) {
    int inner_width_queries = 0;
    for (const RecordedEvaluateCall& call : cdp_state_.evaluate_calls) {
      if (call.expression == "window.innerWidth") {
        ++inner_width_queries;
      }
    }
    // Initial check + deferred polling reads + post-navigation check.
    EXPECT_GE(inner_width_queries,
              1 + GetParam().resize_apply_after_queries + 1);
  }

  if (GetParam().fullscreen_exit_after_queries > 0) {
    EXPECT_GE(cdp_state_.method_calls["Browser.getWindowBounds"],
              GetParam().fullscreen_exit_after_queries);
  }
  if (GetParam().initial_fullscreen_settle_after_queries > 0) {
    EXPECT_EQ(cdp_state_.window_state, "fullscreen");
  }

  ASSERT_EQ(cdp_state_.set_window_bounds_calls.size(),
            GetParam().expected_set_bounds_calls);
  if (GetParam().expected_set_bounds_calls > 0) {
    const RecordedSetWindowBoundsCall& first =
        cdp_state_.set_window_bounds_calls[0];
    EXPECT_EQ(first.window_state, "normal");
    EXPECT_FALSE(first.width.has_value());
    EXPECT_FALSE(first.height.has_value());

    const RecordedSetWindowBoundsCall& last =
        cdp_state_.set_window_bounds_calls.back();
    EXPECT_EQ(last.left, 0);
    EXPECT_EQ(last.top, 0);
    EXPECT_EQ(last.width, 1920 + GetParam().frame_inset_width);
    EXPECT_EQ(last.height, 1080 + GetParam().frame_inset_height);
  }
}

INSTANTIATE_TEST_SUITE_P(
    InitialViewports,
    LiveBrowserViewportBoundsTest,
    testing::Values(
        ViewportBoundsCase{"ResizesWhenSmaller", 800, 600, 0, 0, 0, 0, 0, 2u},
        ViewportBoundsCase{"PollsUntilAsyncResizeApplies", 800, 600, 0, 0, 2, 0,
                           0, 2u},
        ViewportBoundsCase{"PollsUntilAsyncFullscreenExitCompletes", 800, 600,
                           0, 0, 0, 2, 0, 2u},
        ViewportBoundsCase{"InitialFullscreenSettlesWithoutExitingFullscreen",
                           800, 600, 0, 0, 0, 0, 2, 0u},
        ViewportBoundsCase{"CompensatesWindowDecorations", 800, 600, 16, 40, 0,
                           0, 0, 3u},
        ViewportBoundsCase{"SkipsResizeWhenAlreadyMatched", 1920, 1080, 0, 0, 0,
                           0, 0, 0u}),
    [](const testing::TestParamInfo<ViewportBoundsCase>& info) {
      return std::string(info.param.name);
    });

enum class ConnectScenario {
  kHttp404Handshake,
  kRetryEmptyTargetsThenPage,
  kTargetGetTargetsFailsFast,
  kAttachError,
  kMissingSessionId,
  kPageEnableError,
  kViewportEvalErrorFailsFast,
  kFullscreenExitTimesOut,
  kResizeIgnoredFailsBoundsCheck,
};

class LiveBrowserConnectFaultTest
    : public LiveBrowserScenarioDriverTest,
      public testing::WithParamInterface<ConnectScenario> {};

TEST_P(LiveBrowserConnectFaultTest, HandlesAttachRetriesAndFaultPaths) {
  std::string_view ws_path = kDevToolsWsPath;
  bool expect_connect_ok = false;
  {
    base::AutoLock lock(cdp_state_.lock);
    switch (GetParam()) {
      case ConnectScenario::kHttp404Handshake:
        ws_path = "/invalid/path";
        break;
      case ConnectScenario::kRetryEmptyTargetsThenPage:
        cdp_state_.empty_targets_responses_before_page = 1;
        expect_connect_ok = true;
        break;
      case ConnectScenario::kTargetGetTargetsFailsFast:
        cdp_state_.fail_get_targets = true;
        break;
      case ConnectScenario::kAttachError:
        cdp_state_.fail_attach = true;
        break;
      case ConnectScenario::kMissingSessionId:
        cdp_state_.omit_session_id = true;
        break;
      case ConnectScenario::kPageEnableError:
        cdp_state_.fail_page_enable = true;
        break;
      case ConnectScenario::kViewportEvalErrorFailsFast:
        cdp_state_.fail_inner_width_eval = true;
        break;
      case ConnectScenario::kFullscreenExitTimesOut:
        cdp_state_.stuck_in_fullscreen = true;
        break;
      case ConnectScenario::kResizeIgnoredFailsBoundsCheck:
        cdp_state_.ignore_resize = true;
        break;
    }
  }

  LiveBrowserScenarioDriver driver;
  EXPECT_EQ(driver.ConnectForTesting(server_.port(), ws_path,
                                     scenarios_dir_.GetPath(),
                                     webrtc::DesktopSize(1920, 1080)),
            expect_connect_ok);

  if (expect_connect_ok) {
    EXPECT_TRUE(driver.NavigateToScenario("scroll_vertical"));
    base::AutoLock lock(cdp_state_.lock);
    EXPECT_FALSE(cdp_state_.protocol_violation_seen);
    EXPECT_EQ(cdp_state_.method_calls["Target.getTargets"], 2);
  } else {
    // Failed ConnectForTesting leaves the driver cleanly disconnected.
    EXPECT_FALSE(driver.NavigateToScenario("scroll_vertical"));
    EXPECT_FALSE(driver.PauseAtBenchmarkTime(1.0));

    base::AutoLock lock(cdp_state_.lock);
    EXPECT_FALSE(cdp_state_.protocol_violation_seen);
    switch (GetParam()) {
      case ConnectScenario::kHttp404Handshake:
        EXPECT_EQ(cdp_state_.method_calls["Target.getTargets"], 0);
        break;
      case ConnectScenario::kTargetGetTargetsFailsFast:
        EXPECT_EQ(cdp_state_.method_calls["Target.getTargets"], 1);
        EXPECT_EQ(cdp_state_.method_calls["Target.attachToTarget"], 0);
        break;
      case ConnectScenario::kAttachError:
      case ConnectScenario::kMissingSessionId:
        EXPECT_EQ(cdp_state_.method_calls["Target.attachToTarget"], 1);
        EXPECT_EQ(cdp_state_.method_calls["Page.enable"], 0);
        break;
      case ConnectScenario::kPageEnableError:
        EXPECT_EQ(cdp_state_.method_calls["Page.enable"], 1);
        EXPECT_EQ(cdp_state_.method_calls["Browser.setWindowBounds"], 0);
        break;
      case ConnectScenario::kViewportEvalErrorFailsFast:
        EXPECT_EQ(cdp_state_.method_calls["Browser.getWindowForTarget"], 0);
        EXPECT_EQ(cdp_state_.method_calls["Browser.setWindowBounds"], 0);
        break;
      case ConnectScenario::kFullscreenExitTimesOut:
        EXPECT_EQ(cdp_state_.method_calls["Browser.setWindowBounds"], 1);
        EXPECT_GE(cdp_state_.method_calls["Browser.getWindowBounds"], 1);
        break;
      case ConnectScenario::kResizeIgnoredFailsBoundsCheck:
        EXPECT_EQ(cdp_state_.method_calls["Browser.setWindowBounds"], 2);
        break;
      case ConnectScenario::kRetryEmptyTargetsThenPage:
        FAIL();
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    ConnectFaults,
    LiveBrowserConnectFaultTest,
    testing::Values(ConnectScenario::kHttp404Handshake,
                    ConnectScenario::kRetryEmptyTargetsThenPage,
                    ConnectScenario::kTargetGetTargetsFailsFast,
                    ConnectScenario::kAttachError,
                    ConnectScenario::kMissingSessionId,
                    ConnectScenario::kPageEnableError,
                    ConnectScenario::kViewportEvalErrorFailsFast,
                    ConnectScenario::kFullscreenExitTimesOut,
                    ConnectScenario::kResizeIgnoredFailsBoundsCheck),
    [](const testing::TestParamInfo<ConnectScenario>& info) {
      switch (info.param) {
        case ConnectScenario::kHttp404Handshake:
          return "Http404Handshake";
        case ConnectScenario::kRetryEmptyTargetsThenPage:
          return "RetryEmptyTargetsThenPage";
        case ConnectScenario::kTargetGetTargetsFailsFast:
          return "TargetGetTargetsFailsFast";
        case ConnectScenario::kAttachError:
          return "AttachError";
        case ConnectScenario::kMissingSessionId:
          return "MissingSessionId";
        case ConnectScenario::kPageEnableError:
          return "PageEnableError";
        case ConnectScenario::kViewportEvalErrorFailsFast:
          return "ViewportEvalErrorFailsFast";
        case ConnectScenario::kFullscreenExitTimesOut:
          return "FullscreenExitTimesOut";
        case ConnectScenario::kResizeIgnoredFailsBoundsCheck:
          return "ResizeIgnoredFailsBoundsCheck";
      }
    });

TEST_F(LiveBrowserScenarioDriverTest,
       NavigateRejectsMissingInvalidAndErrorTextScenarios) {
  LiveBrowserScenarioDriver driver;
  ASSERT_TRUE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                       scenarios_dir_.GetPath(),
                                       webrtc::DesktopSize(1920, 1080)));
  EXPECT_FALSE(driver.NavigateToScenario("missing_scenario"));
  EXPECT_FALSE(driver.NavigateToScenario(""));
  EXPECT_FALSE(driver.NavigateToScenario("../etc/passwd"));
  EXPECT_FALSE(driver.NavigateToScenario("/abs/path"));
  EXPECT_FALSE(driver.NavigateToScenario("bad\xffname"));

  {
    base::AutoLock lock(cdp_state_.lock);
    EXPECT_TRUE(cdp_state_.navigated_urls.empty());
    cdp_state_.fail_navigate_with_error_text = true;
  }

  EXPECT_FALSE(driver.NavigateToScenario("scroll_vertical"));
  {
    base::AutoLock lock(cdp_state_.lock);
    EXPECT_EQ(cdp_state_.navigated_urls.size(), 1u);
    EXPECT_FALSE(cdp_state_.protocol_violation_seen);
  }
}

TEST_F(LiveBrowserScenarioDriverTest,
       RejectsEmptyViewportSizeAndNonExecutableChromePath) {
  LiveBrowserScenarioDriver driver;
  EXPECT_FALSE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                        scenarios_dir_.GetPath(),
                                        webrtc::DesktopSize(0, 0)));
  EXPECT_FALSE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                        scenarios_dir_.GetPath(),
                                        webrtc::DesktopSize(-1, 1080)));
  EXPECT_FALSE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                        scenarios_dir_.GetPath(),
                                        webrtc::DesktopSize(1920, 0)));

  LiveBrowserScenarioDriver::Options opts;
  opts.scenarios_dir = scenarios_dir_.GetPath();
  opts.size = webrtc::DesktopSize(0, 0);
  EXPECT_FALSE(driver.Start(opts));

  opts.size = webrtc::DesktopSize(1920, 1080);
  opts.chrome_path =
      scenarios_dir_.GetPath().AppendASCII("does_not_exist_chrome");
  EXPECT_FALSE(driver.Start(opts));

  opts.chrome_path = base::FilePath::FromASCII("definitely-not-a-chrome-bin");
  EXPECT_FALSE(driver.Start(opts));

#if BUILDFLAG(IS_POSIX)
  base::FilePath non_exec =
      scenarios_dir_.GetPath().AppendASCII("not_executable_chrome");
  ASSERT_TRUE(base::WriteFile(non_exec, "#!/bin/sh\n"));
  ASSERT_EQ(::chmod(non_exec.value().c_str(), 0644), 0);
  opts.chrome_path = non_exec;
  EXPECT_FALSE(driver.Start(opts));

  // Premature browser exit cleans up and allows subsequent Start() calls on
  // the same driver instance without leaking user_data_dir_ state.
  base::FilePath exiting_chrome =
      scenarios_dir_.GetPath().AppendASCII("exiting_chrome");
  ASSERT_TRUE(base::WriteFile(exiting_chrome, "#!/bin/sh\nexit 1\n"));
  ASSERT_EQ(::chmod(exiting_chrome.value().c_str(), 0755), 0);
  opts.chrome_path = exiting_chrome;
  EXPECT_FALSE(driver.Start(opts));
  EXPECT_FALSE(driver.Start(opts));
#endif
}

TEST_F(LiveBrowserScenarioDriverTest,
       ResolvesRelativeScenariosDirToAbsoluteFileUrl) {
  base::FilePath cwd;
  ASSERT_TRUE(base::GetCurrentDirectory(&cwd));
  base::FilePath abs_scenarios =
      base::MakeAbsoluteFilePath(scenarios_dir_.GetPath());
  ASSERT_FALSE(abs_scenarios.empty());
  base::FilePath abs_cwd = base::MakeAbsoluteFilePath(cwd);
  ASSERT_FALSE(abs_cwd.empty());

  // Build a relative path from `abs_cwd` to `abs_scenarios` without mutating
  // process-global CWD.
  std::vector<base::FilePath::StringType> cwd_parts = abs_cwd.GetComponents();
  std::vector<base::FilePath::StringType> dst_parts =
      abs_scenarios.GetComponents();
  size_t common = 0;
  while (common < cwd_parts.size() && common < dst_parts.size() &&
         cwd_parts[common] == dst_parts[common]) {
    ++common;
  }
  if (common == 0) {
    GTEST_SKIP() << "CWD (" << abs_cwd << ") and temp dir (" << abs_scenarios
                 << ") do not share a common path prefix.";
  }

  base::FilePath rel_dir;
  for (size_t i = common; i < cwd_parts.size(); ++i) {
    rel_dir = rel_dir.Append(base::FilePath::kParentDirectory);
  }
  for (size_t i = common; i < dst_parts.size(); ++i) {
    rel_dir = rel_dir.Append(dst_parts[i]);
  }
  ASSERT_FALSE(rel_dir.IsAbsolute());

  LiveBrowserScenarioDriver driver;
  ASSERT_TRUE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath, rel_dir,
                                       webrtc::DesktopSize(1920, 1080)));
  ASSERT_TRUE(driver.NavigateToScenario("scroll_vertical"));

  base::AutoLock lock(cdp_state_.lock);
  ASSERT_EQ(cdp_state_.navigated_urls.size(), 1u);
  EXPECT_EQ(
      cdp_state_.navigated_urls[0],
      net::FilePathToFileURL(base::MakeAbsoluteFilePath(scenario_html_path_))
          .spec());
}

TEST_F(LiveBrowserScenarioDriverTest,
       NavigateIgnoresStaleLoadEventBeforeNewLoaderCommits) {
  {
    base::AutoLock lock(cdp_state_.lock);
    cdp_state_.reported_inner_width = 1920;
    cdp_state_.reported_inner_height = 1080;
    cdp_state_.stale_load_events_before_commit = 1;
  }

  LiveBrowserScenarioDriver driver;
  ASSERT_TRUE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                       scenarios_dir_.GetPath(),
                                       webrtc::DesktopSize(1920, 1080)));
  EXPECT_TRUE(driver.NavigateToScenario("scroll_vertical"));

  base::AutoLock lock(cdp_state_.lock);
  EXPECT_FALSE(cdp_state_.protocol_violation_seen);
  EXPECT_EQ(cdp_state_.method_calls["Page.getFrameTree"], 2);
  EXPECT_EQ(cdp_state_.committed_loader_id, "loader-1");
}

TEST_F(LiveBrowserScenarioDriverTest,
       ShortPollTimeoutPreservesSessionAcrossDecorationCompensation) {
  {
    base::AutoLock lock(cdp_state_.lock);
    cdp_state_.reported_inner_width = 800;
    cdp_state_.reported_inner_height = 600;
    cdp_state_.frame_inset_width = 16;
    cdp_state_.frame_inset_height = 40;
  }

  // Use a very short resize_verify_timeout so expected poll expirations occur
  // on both initial fullscreen settle and initial outer-bounds resize; the
  // underlying CDP WebSocket must remain open for decoration compensation.
  LiveBrowserScenarioDriver driver;
  ASSERT_TRUE(driver.ConnectForTesting(
      server_.port(), kDevToolsWsPath, scenarios_dir_.GetPath(),
      webrtc::DesktopSize(1920, 1080), base::Seconds(5),
      base::Milliseconds(5)));
  EXPECT_TRUE(driver.NavigateToScenario("scroll_vertical"));

  base::AutoLock lock(cdp_state_.lock);
  EXPECT_FALSE(cdp_state_.protocol_violation_seen);
  EXPECT_EQ(cdp_state_.reported_inner_width, 1920);
  EXPECT_EQ(cdp_state_.reported_inner_height, 1080);
  EXPECT_EQ(cdp_state_.set_window_bounds_calls.size(), 3u);
}

TEST_F(LiveBrowserScenarioDriverTest,
       PauseAtBenchmarkTimeVerifiesParamsRejectsNonFiniteAndPropagatesErrors) {
  LiveBrowserScenarioDriver driver;
  ASSERT_TRUE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                       scenarios_dir_.GetPath(),
                                       webrtc::DesktopSize(1920, 1080)));
  EXPECT_FALSE(
      driver.PauseAtBenchmarkTime(std::numeric_limits<double>::quiet_NaN()));
  EXPECT_FALSE(
      driver.PauseAtBenchmarkTime(std::numeric_limits<double>::infinity()));

  EXPECT_TRUE(driver.PauseAtBenchmarkTime(1.25));

  size_t eval_count_before_throw = 0;
  {
    base::AutoLock lock(cdp_state_.lock);
    ASSERT_FALSE(cdp_state_.evaluate_calls.empty());
    eval_count_before_throw = cdp_state_.evaluate_calls.size();
    const RecordedEvaluateCall& last = cdp_state_.evaluate_calls.back();
    EXPECT_TRUE(last.await_promise);
    EXPECT_FALSE(last.return_by_value);
    EXPECT_NE(last.expression.find("window.setBenchmarkTime(1.25)"),
              std::string::npos);
    EXPECT_NE(last.expression.find("requestAnimationFrame"), std::string::npos);
    EXPECT_NE(last.expression.find("throw new Error"), std::string::npos);
    cdp_state_.throw_on_pause = true;
  }

  // JS exceptionDetails (e.g., missing window.setBenchmarkTime) must reach the
  // server and fail.
  EXPECT_FALSE(driver.PauseAtBenchmarkTime(2.5));
  {
    base::AutoLock lock(cdp_state_.lock);
    EXPECT_EQ(cdp_state_.evaluate_calls.size(), eval_count_before_throw + 1);
  }

  // Reconnecting the same driver instance after Stop() succeeds cleanly.
  driver.Stop();
  ASSERT_TRUE(driver.ConnectForTesting(server_.port(), kDevToolsWsPath,
                                       scenarios_dir_.GetPath(),
                                       webrtc::DesktopSize(1920, 1080)));
  EXPECT_TRUE(driver.NavigateToScenario("scroll_vertical"));
}

TEST(ParseDevToolsActivePortTest, ParsesValidAndRejectsInvalidInputs) {
  auto valid = ParseDevToolsActivePort("9222\n/devtools/browser/abc-123\n");
  ASSERT_TRUE(valid.has_value());
  EXPECT_EQ(valid->first, 9222u);
  EXPECT_EQ(valid->second, "/devtools/browser/abc-123");

  auto crlf = ParseDevToolsActivePort("65535\r\n/devtools/browser/win\r\n");
  ASSERT_TRUE(crlf.has_value());
  EXPECT_EQ(crlf->first, 65535u);
  EXPECT_EQ(crlf->second, "/devtools/browser/win");

  EXPECT_FALSE(ParseDevToolsActivePort("").has_value());
  EXPECT_FALSE(ParseDevToolsActivePort("9222\n").has_value());
  EXPECT_FALSE(ParseDevToolsActivePort("0\n/devtools/browser/x").has_value());
  EXPECT_FALSE(
      ParseDevToolsActivePort("65536\n/devtools/browser/x").has_value());
  EXPECT_FALSE(
      ParseDevToolsActivePort("notaport\n/devtools/browser/x").has_value());
  EXPECT_FALSE(ParseDevToolsActivePort("9222\nno-leading-slash").has_value());
}

TEST(TerminateProcessGracefullyTest, InvalidHandleNoOps) {
  base::Process invalid_process;
  TerminateProcessGracefully(invalid_process);
  EXPECT_FALSE(invalid_process.IsValid());
}

#if BUILDFLAG(IS_POSIX)
struct SpawnedChild {
  base::Process process;
  base::ScopedFD ready_read_fd;
};

SpawnedChild SpawnChildAndWaitUntilReady(const std::string& procname,
                                         bool new_process_group = false) {
  SpawnedChild spawned;
  std::array<int, 2> pipe_fds{-1, -1};
  if (pipe(pipe_fds.data()) != 0) {
    return spawned;
  }
  base::ScopedFD read_fd(pipe_fds[0]);
  base::ScopedFD write_fd(pipe_fds[1]);

  base::LaunchOptions launch_options;
  launch_options.new_process_group = new_process_group;
  launch_options.fds_to_remap.emplace_back(write_fd.get(), kChildReadyWriteFd);

  base::Process child = base::SpawnMultiProcessTestChild(
      procname, base::GetMultiProcessTestChildBaseCommandLine(),
      launch_options);
  write_fd.reset();
  if (!child.IsValid()) {
    return spawned;
  }
  char ready_byte = 0;
  const ssize_t n = HANDLE_EINTR(read(read_fd.get(), &ready_byte, 1));
  EXPECT_EQ(n, 1);
  EXPECT_EQ(ready_byte, 'R');
  spawned.process = std::move(child);
  spawned.ready_read_fd = std::move(read_fd);
  return spawned;
}

TEST(TerminateProcessGracefullyTest, NonPositivePidNoOpsSafely) {
  base::Process negative_pid(-1);
  TerminateProcessGracefully(negative_pid);
  EXPECT_FALSE(negative_pid.IsValid());
}

TEST(TerminateProcessGracefullyTest, TerminatesChildRespondingToSigterm) {
  SpawnedChild child =
      SpawnChildAndWaitUntilReady("TerminateGracefullyExitOnSigtermChild");
  ASSERT_TRUE(child.process.IsValid());
  const base::ProcessId pid = child.process.Pid();

  TerminateProcessGracefully(child.process, base::Seconds(5));
  EXPECT_FALSE(child.process.IsValid());
  char eof_byte = 0;
  EXPECT_EQ(HANDLE_EINTR(read(child.ready_read_fd.get(), &eof_byte, 1)), 0);
  int status = 0;
  const pid_t wait_rc = HANDLE_EINTR(waitpid(pid, &status, WNOHANG));
  const int wait_err = errno;
  EXPECT_EQ(wait_rc, -1);
  EXPECT_EQ(wait_err, ECHILD);
}

TEST(TerminateProcessGracefullyTest,
     FallsBackToSigkillWhenChildIgnoresSigterm) {
  SpawnedChild child = SpawnChildAndWaitUntilReady(
      "TerminateGracefullyIgnoreSigtermChild", /*new_process_group=*/true);
  ASSERT_TRUE(child.process.IsValid());
  const base::ProcessId pid = child.process.Pid();

  TerminateProcessGracefully(child.process, base::Milliseconds(100),
                             /*kill_process_group=*/true);
  EXPECT_FALSE(child.process.IsValid());
  char eof_byte = 0;
  EXPECT_EQ(HANDLE_EINTR(read(child.ready_read_fd.get(), &eof_byte, 1)), 0);
  int status = 0;
  const pid_t wait_rc = HANDLE_EINTR(waitpid(pid, &status, WNOHANG));
  const int wait_err = errno;
  EXPECT_EQ(wait_rc, -1);
  EXPECT_EQ(wait_err, ECHILD);
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace

}  // namespace remoting::test
