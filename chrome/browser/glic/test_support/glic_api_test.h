// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_API_TEST_H_
#define CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_API_TEST_H_

#include <sstream>
#include <variant>

#include "base/base64.h"
#include "base/memory/raw_ptr.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_timeouts.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/context/glic_focused_browser_manager_impl.h"
#endif

namespace glic {

// Strongly-typed wrapper for the WebUI JS test bundle path.
// Required when instantiating GlicApiBrowserTest fixtures.
struct GlicTestJsPath {
  template <size_t N>
  explicit consteval GlicTestJsPath(const char (&path)[N]) : value(path) {}
  std::string_view value;
};

// This file defines Glic API test fixture GlicApiBrowserTest (and
// GlicApiBrowserTestMixin).
// These fixtures configure a Glic client that runs test code. Each .cc test
// file corresponds to a .ts file. The .cc file runs browser-side code, and the
// .ts file runs glic client code. Each gtest in the .cc file should correspond
// to a test function in the .ts file.
// Using these fixtures requires a little bit of setup. Example:
//
// class MyNewGlicTest : public GlicApiBrowserTest {
//  public:
//   MyNewGlicTest() :
//     // Make a new .ts file in chrome/test/data/webui/glic/browser_tests
//     // update build rules, and point to the generated .js file here.
//     GlicApiBrowserTest(GlicTestJsPath("./my_new_glic_test_browsertest.js"))
//     {}
// };
//
// // Add test cases...
//
// Next, here's boilerplate for the my_new_glic_test_browsertest.ts file:
//
// // cc_file_path: chrome/browser/glic/my_new_glic_test_browsertest.cc
//
// import {ApiTestFixtureBase, testMain} from './browser_test_base.js';
//
// class MyNewGlicTest extends ApiTestFixtureBase {
//   // Normally it's useful to wait until the client is shown to start the test
//   // but is not necessary.
//   override async setUpTest() {
//     await this.client.waitForFirstOpen();
//   }
//   // Add test cases...
// }
// testMain([
//   // All test fixtures need to be listed here.
//   MyNewGlicTest,
// ]);

namespace internal {

struct CloseTabCommand {
  tabs::TabHandle tab_handle;
};

struct ExecJsCommand {
  tabs::TabHandle tab_handle;
  std::string script;
};

struct NavigateTabCommand {
  tabs::TabHandle tab_handle;
  std::string url;
};

struct ParseActionsResultCommand {
  std::string actions_result_base64;
};

struct MakeWaitActionCommand {
  std::optional<base::TimeDelta> duration;
  tabs::TabHandle tab_handle;
  int task_id;
};

struct MakeNavigateActionCommand {
  tabs::TabHandle tab_handle;
  std::string url;
  int task_id;
};

struct MakeAttemptOtpFillingActionCommand {
  tabs::TabHandle tab_handle;
  int task_id;
  int node_id;
  std::string document_identifier;
  bool for_signin;
  int otp_type;
};

struct MakeScriptToolActionCommand {
  tabs::TabHandle tab_handle;
  int task_id;
  std::string tool_name;
  std::string input_arguments;
};

using Command = std::variant<CloseTabCommand,
                             ExecJsCommand,
                             NavigateTabCommand,
                             ParseActionsResultCommand,
                             MakeWaitActionCommand,
                             MakeNavigateActionCommand,
                             MakeAttemptOtpFillingActionCommand,
                             MakeScriptToolActionCommand>;

base::expected<Command, std::string> DeserializeCommand(
    const base::DictValue& dict);

}  // namespace internal

struct ExecuteTestOptions {
  // Test parameters passed to the JS test. See `ApiTestFixtureBase.testParams`.
  base::Value params;

  // Assert that the test function does not return, and instead destroys the
  // test frame.
  bool expect_guest_frame_destroyed = false;

  // Whether to wait for the guest before starting the test.
  // TODO(harringtond): This should always be true, but I'm seeing this error
  // for tests where wait_for_guest needs to be overridden:
  //   DCHECK failed: false. Non-Profile BrowserContext passed to
  //   Profile::FromBrowserContext! If you have a test linked in chrome/ you
  //   need a chrome/ based test class such as TestingProfile in
  //   chrome/test/base/testing_profile.h or you need to subclass your test
  //   class from Profile, not from BrowserContext.
  bool wait_for_guest = true;

  // Explicit instance to use. If null, uses GetOnlyGlicInstance().
  raw_ptr<GlicInstanceImpl> instance = nullptr;

  // Expect that the JS execution should return a failure. Used for internal
  // test harness testing.
  bool should_fail = false;

  // Only considered if `should_fail` is true. This value can be set to the
  // expected string output of the JS error. If this is not set, will only check
  // that the JS result is not "pass".
  std::string_view should_fail_with_error;
};

template <typename T>
class GlicApiBrowserTestMixin : public T {
 private:
  using Base = T;

 public:
  template <typename... Args>
  explicit GlicApiBrowserTestMixin(GlicTestJsPath js_source_path,
                                   Args&&... args)
      : Base(std::forward<Args>(args)...) {
    Base::AddMockGlicQueryParam(
        "test",
        ::testing::UnitTest::GetInstance()->current_test_info()->name());

    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        ::switches::kGlicHostLogging);
    Base::SetGlicPagePath("/glic/browser_tests/test.html");
    Base::AddMockGlicQueryParam("testsrc", js_source_path.value);

    Base::embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&GlicApiBrowserTestMixin::SorryHtmlRequestHandler));
    Base::embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&GlicApiBrowserTestMixin::FakeRpcRequestHandler));

    Base::embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&GlicApiBrowserTestMixin::SorryHtmlRequestHandler));
    Base::embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&GlicApiBrowserTestMixin::FakeRpcRequestHandler));

    features_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {
            {features::kGlic,
             {
                 {"glic-default-hotkey", "Ctrl+G"},
             }},
            {features::kGlicForceNonSkSLBorder, {}},
            {features::kGlicWebClientLoadTimes,
             {
                 // Shorten transition times.
                 {features::kGlicPreLoadingTimeMs.name, "20"},
                 {features::kGlicMinLoadingTimeMs.name, "40"},
    // Lengthen max loading time.
#if defined(ADDRESS_SANITIZER) || defined(THREAD_SANITIZER) || \
    defined(MEMORY_SANITIZER)
                 {features::kGlicMaxLoadingTimeMs.name, "120000"},
#else
                 {features::kGlicMaxLoadingTimeMs.name, "30000"},
#endif
             }},
        },
        /*disabled_features=*/
        {
            features::kGlicWarming,
            // Tests are sometimes slow, and fail the responsiveness check.
            features::kGlicClientResponsivenessCheck,
        });
  }
  ~GlicApiBrowserTestMixin() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    Base::SetUpCommandLine(command_line);
    // Suppress background activity.
    command_line->AppendSwitch(switches::kDisableBackgroundNetworking);
    command_line->AppendSwitch(switches::kDisableComponentUpdate);
    command_line->AppendSwitch(switches::kDisableDefaultApps);
    // Ensure our background web contents stays awake.
    // TODO(b/495451913): This shouldn't be necessary.
    command_line->AppendSwitch(switches::kDisableRendererBackgrounding);
    command_line->AppendSwitch(switches::kDisableBackgroundTimerThrottling);
    // Bypass media picker UI and auto-accept tab capture to avoid GPU crashes
    // in headless tests.
    command_line->AppendSwitch(switches::kUseFakeUIForMediaStream);
    command_line->AppendSwitch(switches::kThisTabCaptureAutoAccept);
    command_line->AppendSwitch("use-fake-device-for-media-stream");
  }

  void SetUpOnMainThread() override {
    Base::SetUpOnMainThread();
    Base::host_resolver()->AddRule("a.com", "127.0.0.1");
    Base::host_resolver()->AddRule("b.com", "127.0.0.1");
#if !BUILDFLAG(IS_ANDROID)
    // Makes active browser selection deterministic for tests.
    GlicFocusedBrowserManagerImpl::SetTestingModeForTesting(true);
#endif
  }

  content::RenderFrameHost* FindGlicGuestMainFrame(
      GlicInstanceImpl* instance = nullptr) {
    if (!instance) {
      instance = this->GetOnlyGlicInstance();
    }
    if (!instance) {
      return nullptr;
    }
    return instance->host().GetGuestMainFrame();
  }

  // Run the test typescript function. The typescript function must have the
  // same name as the current test.
  // If the test uses `advanceToNextStep()`, then ContinueJsTest() must be
  // called later.
  void ExecuteJsTest(ExecuteTestOptions options = {}) {
    if (options.wait_for_guest) {
      ASSERT_OK(WaitForGuest(options.instance));
    }
    content::RenderFrameHost* glic_guest_frame =
        FindGlicGuestMainFrame(options.instance);
    ASSERT_TRUE(glic_guest_frame);
    std::string param_json = base::WriteJson(options.params).value_or("");
    base::DictValue init_dict;
    init_dict.Set("embeddedTestServerUrl",
                  Base::embedded_test_server()->GetURL("/").spec());
    if (Base::embedded_https_test_server().Started()) {
      init_dict.Set(
          "embeddedHttpsTestServerUrl",
          Base::embedded_https_test_server().GetURL("example.com", "/").spec());
    }
    Profile* profile =
        Profile::FromBrowserContext(glic_guest_frame->GetBrowserContext());
    const bool is_geic =
        profile && GlicProviderLatch::GetProviderForTesting(*profile) ==
                       GlicProvider::kGeminiEnterprise;
    init_dict.Set(
        "pinOnBindEnabled",
        !is_geic || base::FeatureList::IsEnabled(features::kGeicPinOnBind));
    std::string test_init_data = base::WriteJson(init_dict).value_or("");
    // Store `frame_id` early to avoid evaluation-order use-after-free if
    // `EvalJs` yields and the frame is destroyed.
    content::GlobalRenderFrameHostId frame_id = glic_guest_frame->GetGlobalId();
    // Clear `options.instance` before `EvalJs` yields, to avoid it dangling if
    // the instance is destroyed.
    options.instance = nullptr;
    ProcessTestResult(
        frame_id, options,
        content::EvalJs(
            glic_guest_frame,
            base::StrCat(
                {"runApiTest(",
                 base::NumberToString((TestTimeouts::action_max_timeout() * 0.9)
                                          .InMilliseconds()),
                 ",", param_json, ",", test_init_data, ")"})));
  }

  // Continues test execution if `advanceToNextStep()` was used to return
  // control to C++.
  void ContinueJsTest(ExecuteTestOptions options = {}) {
    content::RenderFrameHost* glic_guest_frame =
        FindGlicGuestMainFrame(options.instance);
    ASSERT_TRUE(glic_guest_frame);
    ASSERT_TRUE(next_step_required_.contains(glic_guest_frame->GetGlobalId()));
    next_step_required_.erase(glic_guest_frame->GetGlobalId());
    std::string param_json = base::WriteJson(options.params).value_or("");
    // Store `frame_id` early to avoid evaluation-order use-after-free if
    // `EvalJs` yields and the frame is destroyed.
    content::GlobalRenderFrameHostId frame_id = glic_guest_frame->GetGlobalId();
    // Clear `options.instance` before `EvalJs` yields, to avoid it dangling if
    // the instance is destroyed.
    options.instance = nullptr;
    ProcessTestResult(
        frame_id, options,
        content::EvalJs(glic_guest_frame,
                        base::StrCat({"continueApiTest(", param_json, ")"})));
  }

  [[nodiscard]] TestResult<content::RenderFrameHost*> WaitForGuest(
      GlicInstanceImpl* instance = nullptr) {
    auto end_time = base::TimeTicks::Now() + base::Seconds(30);
    auto next_message_time = base::TimeTicks::Now() + base::Seconds(2);
    // Poll frequently at first: the guest typically becomes ready within ~1 s
    // of the panel opening, and any sleep that overshoots that moment is paid
    // by every Glic API test. Grow slowly (1.25x) up to 2 s so slow bots that
    // take many seconds to load are not flooded with EvalJs checks.
    auto sleep_time = base::Milliseconds(25);
    content::GlobalRenderFrameHostId last_frame_id;
    auto get_guest_frame_url = [&]() -> std::string {
      content::RenderFrameHost* current_frame =
          FindGlicGuestMainFrame(instance);
      return current_frame ? current_frame->GetLastCommittedURL().spec()
                           : "not found";
    };
    while (base::TimeTicks::Now() < end_time) {
      // Note: Sometimes the previous guest frame is still around, but it won't
      // have the runApiTest function. Loop until both conditions are met.
      content::RenderFrameHost* frame = FindGlicGuestMainFrame(instance);
      // Note, these checks look overly cautious because calling EvalJs
      // will sometimes crash if a frame is not in a good state.
      content::RenderFrameHost* rfh =
          frame ? content::RenderFrameHost::FromID(frame->GetGlobalId())
                : nullptr;
      content::WebContents* guest_contents =
          rfh ? content::WebContents::FromRenderFrameHost(rfh) : nullptr;
      if (rfh && rfh->IsRenderFrameLive() &&
          rfh->GetLifecycleState() ==
              content::RenderFrameHost::LifecycleState::kActive &&
          guest_contents && !guest_contents->IsBeingDestroyed() &&
          guest_contents->GetPrimaryMainFrame() == rfh) {
        const content::GlobalRenderFrameHostId rfh_id = rfh->GetGlobalId();
#if !BUILDFLAG(IS_ANDROID)
        if (rfh_id != last_frame_id && rfh->GetProcess()) {
          rfh->GetProcess()->SetPriorityOverride(
              base::Process::Priority::kUserVisible);
        }
#else
        (void)last_frame_id;  // Unused on Android.
#endif
        last_frame_id = rfh_id;
        auto result =
            content::EvalJs(rfh, {"typeof runApiTest !== 'undefined'"});
        if (result.is_ok() && result.ExtractBool()) {
          return base::ok(rfh);
        }
      }
      if (base::TimeTicks::Now() > next_message_time) {
        LOG(INFO) << "Waiting for guest frame. Guest frame: "
                  << get_guest_frame_url();
        next_message_time = base::TimeTicks::Now() + base::Seconds(2);
      }
      sleepWithRunLoop(sleep_time);
      sleep_time = std::min(base::Seconds(2), sleep_time * 1.25);
    }
    return base::unexpected(
        base::StrCat({"Timed out waiting for guest frame. Guest frame: ",
                      get_guest_frame_url()}));
  }

  void sleepWithRunLoop(base::TimeDelta duration) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), duration);
    run_loop.Run();
  }

  const std::optional<base::Value>& step_data() const { return step_data_; }

  // Fake handler that returns a "Sorry!" page.
  static std::unique_ptr<net::test_server::HttpResponse>
  SorryHtmlRequestHandler(const net::test_server::HttpRequest& request) {
    if (request.method != net::test_server::METHOD_GET ||
        request.relative_url != "/glic/browser_tests/sorry.html") {
      return nullptr;
    }
    auto result = std::make_unique<net::test_server::BasicHttpResponse>();
    result->set_code(net::HttpStatusCode::HTTP_OK);
    result->set_content_type("text/html");
    result->set_content("Sorry!");
    return result;
  }

  // Fake RPC endpoint that sometimes produces a CORS response.
  // It does not respond to allow preflights, though.
  static std::unique_ptr<net::test_server::HttpResponse> FakeRpcRequestHandler(
      const net::test_server::HttpRequest& request) {
    if (request.method != net::test_server::METHOD_GET ||
        !base::StartsWith(request.relative_url, "/fake-rpc")) {
      return nullptr;
    }
    auto result = std::make_unique<net::test_server::BasicHttpResponse>();
    result->set_code(net::HttpStatusCode::HTTP_OK);
    result->set_content_type("application/json");
    result->set_content("{\"status\": \"ok\"}");
    if (request.relative_url.find("/cors") != std::string::npos) {
      result->AddCustomHeader("Access-Control-Allow-Origin", "*");
    }
    return result;
  }

 private:
  void ProcessTestResult(content::GlobalRenderFrameHostId frame_id,
                         const ExecuteTestOptions& options,
                         const content::EvalJsResult& result_in) {
    auto result = result_in;
    for (;;) {
      if (options.expect_guest_frame_destroyed) {
        ASSERT_THAT(result, content::EvalJsResult::ErrorIs(
                                testing::HasSubstr("RenderFrame deleted.")));
        return;
      }

      ASSERT_TRUE(result.is_ok()) << result;
      if (result.is_dict()) {
        content::EvalJsResult result_copy = result;
        const base::DictValue& dict = result_copy.ExtractDict();
        auto* id = dict.Find("id");
        if (id && id->is_string() && id->GetString() == "next-step") {
          step_data_ = dict.Find("payload")->Clone();
          next_step_required_.insert(frame_id);
          return;
        }
        auto* command = dict.Find("command");
        if (command) {
          auto deserialized = internal::DeserializeCommand(dict);
          if (!deserialized.has_value()) {
            FAIL() << "DeserializeCommand failed: " << deserialized.error();
          }
          base::expected<base::Value, std::string> command_result =
              ProcessCommand(*deserialized);
          if (!command_result.has_value()) {
            FAIL() << "ProcessCommand failed: " << command_result.error();
          }

          content::RenderFrameHost* glic_guest_frame =
              content::RenderFrameHost::FromID(frame_id);
          ASSERT_TRUE(glic_guest_frame);
          std::string result_json =
              base::WriteJson(*command_result).value_or("null");
          result = content::EvalJs(
              glic_guest_frame,
              base::StrCat({"continueApiTest(", result_json, ")"}));
          continue;
        }
      }
      if (!options.should_fail) {
        ASSERT_EQ(result, "pass");
      } else if (options.should_fail_with_error.empty()) {
        ASSERT_NE(result, "pass")
            << "JS step should have failed, but it succeeded";
      } else {
        ASSERT_EQ(result, options.should_fail_with_error)
            << "JS step should have failed, but it succeeded";
      }
      return;
    }
  }

  base::expected<base::Value, std::string> ProcessCommand(
      const internal::Command& command) {
    return std::visit(
        absl::Overload{
            [this](const internal::CloseTabCommand& cmd) {
              return CommandCloseTab(cmd);
            },
            [this](const internal::ExecJsCommand& cmd) {
              return CommandExecJs(cmd);
            },
            [this](const internal::NavigateTabCommand& cmd) {
              return CommandNavigateTab(cmd);
            },
            [this](const internal::ParseActionsResultCommand& cmd) {
              return CommandParseActionsResult(cmd);
            },
            [this](const internal::MakeWaitActionCommand& cmd) {
              return CommandMakeWaitAction(cmd);
            },
            [this](const internal::MakeNavigateActionCommand& cmd) {
              return CommandMakeNavigateAction(cmd);
            },
            [this](const internal::MakeAttemptOtpFillingActionCommand& cmd) {
              return CommandMakeAttemptOtpFillingAction(cmd);
            },
            [this](const internal::MakeScriptToolActionCommand& cmd) {
              return CommandMakeScriptToolAction(cmd);
            }},
        command);
  }

  base::expected<base::Value, std::string> CommandCloseTab(
      const internal::CloseTabCommand& command) {
    T::GetTabListInterface()->CloseTab(command.tab_handle);
    return base::ok(base::Value(true));
  }

  base::expected<base::Value, std::string> CommandExecJs(
      const internal::ExecJsCommand& command) {
    bool ok = content::ExecJs(command.tab_handle.Get()->GetContents(),
                              command.script);
    return base::ok(base::Value(ok));
  }

  base::expected<base::Value, std::string> CommandNavigateTab(
      const internal::NavigateTabCommand& command) {
    auto handle = command.tab_handle;
    if (handle == tabs::TabHandle::Null()) {
      if (!T::GetTabListInterface()->GetActiveTab()) {
        return base::unexpected("NavigateTab(): No active tab found");
      }
      handle = T::GetTabListInterface()->GetActiveTab()->GetHandle();
    }
    bool ok =
        content::NavigateToURL(handle.Get()->GetContents(), GURL(command.url));
    return base::ok(base::Value(ok));
  }

  base::expected<base::Value, std::string> CommandParseActionsResult(
      const internal::ParseActionsResultCommand& command) {
    auto result =
        ::actor::ParseBase64Proto<optimization_guide::proto::ActionsResult>(
            command.actions_result_base64);
    if (!result.has_value()) {
      return base::unexpected(result.error());
    }
    std::ostringstream oss;
    oss << static_cast<::actor::mojom::ActionResultCode>(
        result->action_result());
    return base::ok(base::Value(oss.str()));
  }

  base::expected<base::Value, std::string> CommandMakeWaitAction(
      const internal::MakeWaitActionCommand& command) {
    auto handle = command.tab_handle;
    if (handle == tabs::TabHandle::Null()) {
      if (!T::GetTabListInterface()->GetActiveTab()) {
        return base::unexpected("MakeWaitAction(): No active tab found");
      }
      handle = T::GetTabListInterface()->GetActiveTab()->GetHandle();
    }
    optimization_guide::proto::Actions actions = ::actor::MakeWait(
        command.duration, handle, ::actor::TaskId(command.task_id));
    std::string serialized;
    CHECK(actions.SerializeToString(&serialized));
    return base::ok(base::Value(base::Base64Encode(serialized)));
  }

  base::expected<base::Value, std::string> CommandMakeNavigateAction(
      const internal::MakeNavigateActionCommand& command) {
    auto handle = command.tab_handle;
    if (handle == tabs::TabHandle::Null()) {
      if (!T::GetTabListInterface()->GetActiveTab()) {
        return base::unexpected("MakeNavigateAction(): No active tab found");
      }
      handle = T::GetTabListInterface()->GetActiveTab()->GetHandle();
    }
    optimization_guide::proto::Actions actions = ::actor::MakeNavigate(
        handle, command.url, ::actor::TaskId(command.task_id));
    std::string serialized;
    CHECK(actions.SerializeToString(&serialized));
    return base::ok(base::Value(base::Base64Encode(serialized)));
  }

  base::expected<base::Value, std::string> CommandMakeAttemptOtpFillingAction(
      const internal::MakeAttemptOtpFillingActionCommand& command) {
    auto handle = command.tab_handle;
    if (handle == tabs::TabHandle::Null()) {
      if (!T::GetTabListInterface()->GetActiveTab()) {
        return base::unexpected(
            "MakeAttemptOtpFillingAction(): No active tab found");
      }
      handle = T::GetTabListInterface()->GetActiveTab()->GetHandle();
    }
    optimization_guide::proto::Actions actions;
    actions.set_task_id(command.task_id);
    auto* action = actions.add_actions();
    auto* otp_action = action->mutable_attempt_otp_filling();
    otp_action->set_tab_id(handle.raw_value());
    auto* target = otp_action->add_target_fields();
    target->set_content_node_id(command.node_id);
    target->mutable_document_identifier()->set_serialized_token(
        command.document_identifier);
    otp_action->set_for_signin(command.for_signin);
    otp_action->set_predicted_otp_type(
        static_cast<
            optimization_guide::proto::AttemptOtpFillingAction::OtpType>(
            command.otp_type));
    std::string serialized;
    CHECK(actions.SerializeToString(&serialized));
    return base::ok(base::Value(base::Base64Encode(serialized)));
  }

  base::expected<base::Value, std::string> CommandMakeScriptToolAction(
      const internal::MakeScriptToolActionCommand& command) {
    tabs::TabHandle handle = command.tab_handle;
    if (handle == tabs::TabHandle::Null()) {
      if (!T::GetTabListInterface()->GetActiveTab()) {
        return base::unexpected("MakeScriptToolAction(): No active tab found");
      }
      handle = T::GetTabListInterface()->GetActiveTab()->GetHandle();
    }
    optimization_guide::proto::Actions actions = ::actor::MakeScriptTool(
        *handle.Get()->GetContents()->GetPrimaryMainFrame(), command.tool_name,
        command.input_arguments, ::actor::TaskId(command.task_id));
    std::string serialized;
    CHECK(actions.SerializeToString(&serialized));
    return base::ok(base::Value(base::Base64Encode(serialized)));
  }

  base::test::ScopedFeatureList features_;
  std::set<content::GlobalRenderFrameHostId> next_step_required_;
  std::optional<base::Value> step_data_;
};

using GlicApiBrowserTest = GlicApiBrowserTestMixin<GlicBrowserTest>;
}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_API_TEST_H_
