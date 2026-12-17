// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "headless/public/headless_web_contents.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/base64.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "cc/base/switches.h"
#include "cc/test/pixel_test_utils.h"
#include "components/devtools/simple_devtools_protocol_client/simple_devtools_protocol_client.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/viz/common/switches.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "headless/lib/browser/headless_browser_impl.h"
#include "headless/lib/browser/headless_web_contents_impl.h"
#include "headless/public/headless_browser.h"
#include "headless/test/headless_browser_test.h"
#include "headless/test/headless_browser_test_utils.h"
#include "headless/test/headless_devtooled_browsertest.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/inspector_protocol/crdtp/dispatch.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::ElementsAre;
using testing::ElementsAreArray;
using testing::Not;
using testing::UnorderedElementsAre;
using testing::UnorderedElementsAreArray;

using simple_devtools_protocol_client::SimpleDevToolsProtocolClient;

namespace headless {

class HeadlessWebContentsTest : public HeadlessBrowserTest {};

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest, Navigation) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/hello.html"));
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  EXPECT_THAT(browser_context->GetAllWebContents(),
              UnorderedElementsAre(web_contents));
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       FocusOfHeadlessWebContents_IsIndependent) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/hello.html"));
  ASSERT_TRUE(web_contents);
  WaitForLoadAndGainFocus(web_contents);

  EXPECT_THAT(EvaluateScript(web_contents, "document.hasFocus()"),
              DictHasValue("result.result.value", true));

  HeadlessWebContents* web_contents2 = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/hello.html"));
  ASSERT_TRUE(web_contents2);
  WaitForLoadAndGainFocus(web_contents2);

  // Focus of different WebContents is independent.
  EXPECT_THAT(EvaluateScript(web_contents, "document.hasFocus()"),
              DictHasValue("result.result.value", true));
  EXPECT_THAT(EvaluateScript(web_contents2, "document.hasFocus()"),
              DictHasValue("result.result.value", true));
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest, HandleSSLError) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  ASSERT_TRUE(https_server.Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents =
      browser_context->CreateWebContents(https_server.GetURL("/hello.html"));
  ASSERT_TRUE(web_contents);

  EXPECT_FALSE(WaitForLoad(web_contents));
}

// Parameter specifies whether --disable-gpu should be used.
class HeadlessWebContentsScreenshotTest
    : public HeadlessDevTooledBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    EnablePixelOutput();
    if (GetParam()) {
      UseSoftwareCompositing();
      SetUpWithoutGPU();
    } else {
      HeadlessDevTooledBrowserTest::SetUp();
    }
  }

  void RunDevTooledTest() override {
    devtools_client_.SendCommand(
        "Runtime.evaluate",
        Param("expression", "document.body.style.background = '#0000ff'"),
        base::BindOnce(&HeadlessWebContentsScreenshotTest::OnPageSetupCompleted,
                       base::Unretained(this)));
  }

  void OnPageSetupCompleted(base::DictValue) {
    devtools_client_.SendCommand(
        "Page.captureScreenshot",
        base::BindOnce(&HeadlessWebContentsScreenshotTest::OnScreenshotCaptured,
                       base::Unretained(this)));
  }

  void OnScreenshotCaptured(base::DictValue result) {
    std::string png_data_base64 = DictString(result, "result.data");
    ASSERT_FALSE(png_data_base64.empty());

    std::optional<std::vector<uint8_t>> png_data =
        base::Base64Decode(png_data_base64);
    EXPECT_GT(png_data.value().size(), 0U);

    SkBitmap result_bitmap = gfx::PNGCodec::Decode(png_data.value());
    EXPECT_FALSE(result_bitmap.isNull());

    EXPECT_EQ(800, result_bitmap.width());
    EXPECT_EQ(600, result_bitmap.height());
    SkColor actual_color = result_bitmap.getColor(400, 300);
    SkColor expected_color = SkColorSetRGB(0x00, 0x00, 0xff);
    EXPECT_EQ(expected_color, actual_color);

    FinishAsynchronousTest();
  }
};

HEADLESS_DEVTOOLED_TEST_P(HeadlessWebContentsScreenshotTest);

// Instantiate test case for both software and gpu compositing modes.
INSTANTIATE_TEST_SUITE_P(HeadlessWebContentsScreenshotTests,
                         HeadlessWebContentsScreenshotTest,
                         ::testing::Bool());

// Regression test for crbug.com/832138.
class HeadlessWebContentsScreenshotWindowPositionTest
    : public HeadlessWebContentsScreenshotTest {
 public:
  void RunDevTooledTest() override {
    base::DictValue params;
    params.Set(
        "windowId",
        HeadlessWebContentsImpl::From(web_contents_)->window_id().value());
    params.SetByDottedPath("bounds.left", 600);
    params.SetByDottedPath("bounds.top", 100);
    params.SetByDottedPath("bounds.width", 800);
    params.SetByDottedPath("bounds.height", 600);

    browser_devtools_client_.SendCommand(
        "Browser.setWindowBounds", std::move(params),
        base::BindOnce(
            &HeadlessWebContentsScreenshotWindowPositionTest::OnWindowBoundsSet,
            base::Unretained(this)));
  }

  void OnWindowBoundsSet(base::DictValue result) {
    EXPECT_NE(result.FindDict("result"), nullptr);
    HeadlessWebContentsScreenshotTest::RunDevTooledTest();
  }
};

HEADLESS_DEVTOOLED_TEST_P(HeadlessWebContentsScreenshotWindowPositionTest);

// Instantiate test case for both software and gpu compositing modes.
INSTANTIATE_TEST_SUITE_P(/* no prefix */,
                         HeadlessWebContentsScreenshotWindowPositionTest,
                         ::testing::Bool());

// Regression test for https://crbug.com/733569.
class HeadlessWebContentsRequestStorageQuotaTest
    : public HeadlessDevTooledBrowserTest {
 public:
  void RunDevTooledTest() override {
    ASSERT_TRUE(embedded_test_server()->Start());

    devtools_client_.AddEventHandler(
        "Runtime.consoleAPICalled",
        base::BindRepeating(
            &HeadlessWebContentsRequestStorageQuotaTest::OnConsoleAPICalled,
            base::Unretained(this)));
    SendCommandSync(devtools_client_, "Runtime.enable");

    // Should not crash and call console.log() if quota request succeeds.
    devtools_client_.SendCommand(
        "Page.navigate",
        Param("url", embedded_test_server()
                         ->GetURL("/request_storage_quota.html")
                         .spec()));
  }

  void OnConsoleAPICalled(const base::DictValue& params) {
    const base::ListValue* args = params.FindListByDottedPath("params.args");
    ASSERT_NE(args, nullptr);
    ASSERT_GT(args->size(), 0ul);

    EXPECT_EQ(args->front().GetDict().FindStr("value"), "success");

    FinishAsynchronousTest();
  }
};

HEADLESS_DEVTOOLED_TEST_F(HeadlessWebContentsRequestStorageQuotaTest);

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest, BrowserTabChangeContent) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents();
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  std::string script = "window.location = '" +
                       embedded_test_server()->GetURL("/hello.html").spec() +
                       "';";
  EXPECT_THAT(EvaluateScript(web_contents, script),
              Not(DictHasKey("exceptionDetails")));

  // This will time out if the previous script did not work.
  ASSERT_TRUE(WaitForLoad(web_contents));
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest, BrowserOpenInTab) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/link.html"));
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  EXPECT_EQ(1u, browser_context->GetAllWebContents().size());
  // Simulates a middle-button click on a link to ensure that the
  // link is opened in a new tab by the browser and not by the renderer.
  std::string script =
      "var event = new MouseEvent('click', {'button': 1});"
      "document.getElementsByTagName('a')[0].dispatchEvent(event);";
  EXPECT_THAT(EvaluateScript(web_contents, script),
              Not(DictHasKey("exceptionDetails")));
  // Check that we have a new tab.
  EXPECT_EQ(2u, browser_context->GetAllWebContents().size());
}

// Opening a link in a new tab should navigate the initial RenderFrameHost of
// the new tab, which lives in the opener's SiteInstance, rather than go
// through a throwaway about:blank navigation that would swap in a new
// RenderFrameHost in a new process, only to replace it once again for the
// actual navigation. See crbug.com/543471700.
IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       BrowserOpenInTabReusesInitialRenderFrameHost) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/link.html"));
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  content::WebContents* opener_contents =
      HeadlessWebContentsImpl::From(web_contents)->web_contents();

  content::WebContentsAddedObserver new_contents_observer;
  std::string script =
      "var event = new MouseEvent('click', {'button': 1});"
      "document.getElementsByTagName('a')[0].dispatchEvent(event);";
  EXPECT_THAT(EvaluateScript(web_contents, script),
              Not(DictHasKey("exceptionDetails")));

  content::WebContents* new_contents = new_contents_observer.GetWebContents();
  ASSERT_TRUE(new_contents);
  content::RenderFrameHost* initial_rfh = new_contents->GetPrimaryMainFrame();
  EXPECT_EQ(opener_contents->GetPrimaryMainFrame()->GetSiteInstance(),
            initial_rfh->GetSiteInstance());
  content::GlobalRenderFrameHostId initial_rfh_id = initial_rfh->GetGlobalId();

  EXPECT_TRUE(content::WaitForLoadStop(new_contents));
  EXPECT_EQ(embedded_test_server()->GetURL("/hello.html"),
            new_contents->GetLastCommittedURL());
  EXPECT_EQ(initial_rfh_id, new_contents->GetPrimaryMainFrame()->GetGlobalId());
  EXPECT_EQ(opener_contents->GetPrimaryMainFrame()->GetProcess(),
            new_contents->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(new_contents->GetRenderWidgetHostView()->HasFocus());
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       ActivateChildWebContentsFocusesViewAndAllowsFullscreen) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/hello.html"));
  ASSERT_TRUE(web_contents);
  WaitForLoadAndGainFocus(web_contents);

  content::WebContentsAddedObserver child_contents_observer;
  EXPECT_THAT(EvaluateScript(web_contents, "window.open('/hello.html');"),
              Not(DictHasKey("exceptionDetails")));

  content::WebContents* child_contents =
      child_contents_observer.GetWebContents();
  ASSERT_TRUE(child_contents);
  ASSERT_TRUE(content::WaitForLoadStop(child_contents));
  EXPECT_FALSE(child_contents->GetRenderWidgetHostView()->HasFocus());

  SimpleDevToolsProtocolClient browser_devtools_client;
  browser_devtools_client.AttachToBrowser();
  const std::string target_id =
      content::DevToolsAgentHost::GetOrCreateFor(child_contents)->GetId();
  SendCommandSync(browser_devtools_client, "Target.activateTarget",
                  Param("targetId", target_id));
  browser_devtools_client.DetachClient();

  EXPECT_EQ(true,
            content::EvalJs(
                child_contents,
                "document.documentElement.requestFullscreen().then(() => "
                "document.fullscreenElement === document.documentElement)"));
  EXPECT_TRUE(child_contents->GetRenderWidgetHostView()->HasFocus());
}

// BeginFrameControl is not supported on MacOS.
#if !BUILDFLAG(IS_MAC)

// TODO(kvitekp): Check to see if this could be trimmed down by using
// Pre/PostRunAsynchronousTest().
class HeadlessWebContentsBeginFrameControlTest : public HeadlessBrowserTest {
 public:
  HeadlessWebContentsBeginFrameControlTest() {}

  void SetUp() override {
    EnablePixelOutput();
    HeadlessBrowserTest::SetUp();
  }

 protected:
  virtual std::string GetTestHtmlFile() = 0;
  virtual void StartFrames() {}
  virtual void OnFrameFinished(base::DictValue result) {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessBrowserTest::SetUpCommandLine(command_line);
    // See bit.ly/headless-rendering for why we use these flags.
    command_line->AppendSwitch(::switches::kRunAllCompositorStagesBeforeDraw);
    command_line->AppendSwitch(::switches::kDisableNewContentRenderingTimeout);
    command_line->AppendSwitch(switches::kDisableCheckerImaging);
    command_line->AppendSwitch(switches::kDisableThreadedAnimation);
  }

  void RunTest() {
    HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
    ASSERT_TRUE(browser_context);

    browser()->SetDefaultBrowserContext(browser_context);

    SimpleDevToolsProtocolClient browser_devtools_client;
    browser_devtools_client.AttachToBrowser();

    ASSERT_TRUE(embedded_test_server()->Start());

    base::DictValue params;
    params.Set("url", "about:blank");
    params.Set("width", 200);
    params.Set("height", 200);
    params.Set("enableBeginFrameControl", true);
    browser_devtools_client.SendCommand(
        "Target.createTarget", std::move(params),
        base::BindOnce(
            &HeadlessWebContentsBeginFrameControlTest::OnTargetCreated,
            base::Unretained(this)));

    RunAsynchronousTest();

    browser_devtools_client.DetachClient();
  }

  void OnTargetCreated(base::DictValue result) {
    const std::string targetId = DictString(result, "result.targetId");
    ASSERT_FALSE(targetId.empty());

    web_contents_ = HeadlessWebContentsImpl::From(
        content::DevToolsAgentHost::GetForId(targetId)->GetWebContents());

    devtools_client_.AttachToWebContents(web_contents_->web_contents());
    devtools_client_.SendCommand(
        "Page.enable",
        base::BindOnce(
            &HeadlessWebContentsBeginFrameControlTest::OnPageDomainEnabled,
            base::Unretained(this)));
  }

  void OnPageDomainEnabled(base::DictValue) {
    devtools_client_.AddEventHandler("Page.loadEventFired",
                                     on_load_event_fired_handler_);
    devtools_client_.SendCommand(
        "Page.navigate",
        Param("url", embedded_test_server()->GetURL(GetTestHtmlFile()).spec()));
  }

  void OnLoadEventFired(const base::DictValue& params) {
    TRACE_EVENT0("headless",
                 "HeadlessWebContentsBeginFrameControlTest::OnLoadEventFired");

    devtools_client_.SendCommand("Page.disable");
    devtools_client_.RemoveEventHandler("Page.loadEventFired",
                                        on_load_event_fired_handler_);

    StartFrames();
  }

  void BeginFrame(bool screenshot) {
    num_begin_frames_++;

    base::DictValue params;
    if (screenshot)
      params.Set("screenshot", base::DictValue());

    devtools_client_.SendCommand(
        "HeadlessExperimental.beginFrame", std::move(params),
        base::BindOnce(&HeadlessWebContentsBeginFrameControlTest::FrameFinished,
                       base::Unretained(this)));
  }

  void FrameFinished(base::DictValue result) {
    TRACE_EVENT2(
        "headless", "HeadlessWebContentsBeginFrameControlTest::FrameFinished",
        "has_damage", DictBool(result, "result.hasDamage"),
        "has_screenshot_data", DictString(result, "result.screenshotData"));

    OnFrameFinished(std::move(result));
  }

  void PostFinishAsynchronousTest() {
    browser()->BrowserMainThread()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &HeadlessWebContentsBeginFrameControlTest::FinishAsynchronousTest,
            base::Unretained(this)));
  }

  raw_ptr<HeadlessWebContentsImpl, AcrossTasksDanglingUntriaged> web_contents_ =
      nullptr;  // Not owned.

  int num_begin_frames_ = 0;

  SimpleDevToolsProtocolClient devtools_client_;

  SimpleDevToolsProtocolClient::EventCallback on_load_event_fired_handler_ =
      base::BindRepeating(
          &HeadlessWebContentsBeginFrameControlTest::OnLoadEventFired,
          base::Unretained(this));
};

class HeadlessWebContentsBeginFrameControlBasicTest
    : public HeadlessWebContentsBeginFrameControlTest {
 public:
  HeadlessWebContentsBeginFrameControlBasicTest() = default;

 protected:
  std::string GetTestHtmlFile() override {
    // Blue background.
    return "/blue_page.html";
  }

  void StartFrames() override { BeginFrame(true); }

  void OnFrameFinished(base::DictValue result) override {
    // TODO(crbug.com/385523803): The screenshot capturing logic is currently
    // flaky for a first screenshot after a navigation, see bug for detaiils.
    // This works around the flake by retrying the command in case the first
    // one returns without screenshot.
    if (num_begin_frames_ == 1) {
      CHECK_EQ(num_retries_, 0);
      if (!result.FindStrByDottedPath("result.screenshotData")) {
        num_retries_ += 1;
        BeginFrame(true);
        return;
      }
    }
    int frame_number = num_begin_frames_ - num_retries_;
    if (frame_number == 1) {
      // First BeginFrame should have caused damage and have a screenshot.
      EXPECT_TRUE(DictBool(result, "result.hasDamage"));

      std::string png_data_base64 = DictString(result, "result.screenshotData");
      ASSERT_FALSE(png_data_base64.empty());

      std::optional<std::vector<uint8_t>> png_data =
          base::Base64Decode(png_data_base64);
      EXPECT_GT(png_data.value().size(), 0U);

      SkBitmap result_bitmap = gfx::PNGCodec::Decode(png_data.value());
      EXPECT_FALSE(result_bitmap.isNull());
      EXPECT_EQ(200, result_bitmap.width());
      EXPECT_EQ(200, result_bitmap.height());
      SkColor expected_color = SkColorSetRGB(0x00, 0x00, 0xff);
      SkColor actual_color = result_bitmap.getColor(100, 100);
      EXPECT_EQ(expected_color, actual_color);
    } else {
      DCHECK_EQ(2, frame_number);
      // Can't guarantee that the second BeginFrame didn't have damage, but it
      // should not have a screenshot.
      EXPECT_EQ(result.FindStrByDottedPath("result.screenshotData"),
                std::nullopt);
    }

    if (frame_number < 2) {
      // Don't capture a screenshot in the second BeginFrame.
      BeginFrame(false);
    } else {
      // Post completion to avoid deleting the WebContents on the same callstack
      // as frame finished callback.
      PostFinishAsynchronousTest();
    }
  }

  int num_retries_ = 0;
};

HEADLESS_DEVTOOLED_TEST_F(HeadlessWebContentsBeginFrameControlBasicTest);

class HeadlessWebContentsBeginFrameControlViewportTest
    : public HeadlessWebContentsBeginFrameControlTest {
 public:
  HeadlessWebContentsBeginFrameControlViewportTest() = default;

 protected:
  std::string GetTestHtmlFile() override {
    // Draws a 100x100px blue box at 200x200px.
    return "/blue_box.html";
  }

  void StartFrames() override {
    // Send a first BeginFrame to initialize the surface.
    BeginFrame(false);
  }

  void SetUpViewport() {
    base::DictValue params;
    params.Set("width", 0);
    params.Set("height", 0);
    params.Set("deviceScaleFactor", 0);
    params.Set("mobile", false);
    params.SetByDottedPath("viewport.x", 200);
    params.SetByDottedPath("viewport.y", 200);
    params.SetByDottedPath("viewport.width", 100);
    params.SetByDottedPath("viewport.height", 100);
    params.SetByDottedPath("viewport.scale", 3);

    devtools_client_.SendCommand(
        "Emulation.setDeviceMetricsOverride", std::move(params),
        base::BindOnce(&HeadlessWebContentsBeginFrameControlViewportTest::
                           OnSetDeviceMetricsOverrideDone,
                       base::Unretained(this)));
  }

  void OnSetDeviceMetricsOverrideDone(base::DictValue result) {
    EXPECT_THAT(result, DictHasKey("result"));
    // Take a screenshot in the second BeginFrame.
    BeginFrame(true);
  }

  void OnFrameFinished(base::DictValue result) override {
    if (num_begin_frames_ == 1) {
      SetUpViewport();
      return;
    }

    DCHECK_EQ(2, num_begin_frames_);
    // Second BeginFrame should have a screenshot of the configured viewport and
    // of the correct size.
    EXPECT_TRUE(*result.FindBoolByDottedPath("result.hasDamage"));

    std::string png_data_base64 = DictString(result, "result.screenshotData");
    ASSERT_FALSE(png_data_base64.empty());

    std::optional<std::vector<uint8_t>> png_data =
        base::Base64Decode(png_data_base64);
    ASSERT_GT(png_data.value().size(), 0ul);

    SkBitmap result_bitmap = gfx::PNGCodec::Decode(png_data.value());
    EXPECT_FALSE(result_bitmap.isNull());

    // Expect a 300x300 bitmap that is all blue.
    SkBitmap expected_bitmap;
    SkImageInfo info;
    expected_bitmap.allocPixels(
        SkImageInfo::MakeN32(300, 300, kOpaque_SkAlphaType), /*rowBytes=*/0);
    expected_bitmap.eraseColor(SkColorSetRGB(0x00, 0x00, 0xff));

    EXPECT_TRUE(cc::MatchesBitmap(result_bitmap, expected_bitmap,
                                  cc::ExactPixelComparator()));

    // Post completion to avoid deleting the WebContents on the same callstack
    // as frame finished callback.
    PostFinishAsynchronousTest();
  }
};

// TODO(crbug.com/40274291): Turning this off since it's flaking regularly.
DISABLED_HEADLESS_DEVTOOLED_TEST_F(
    HeadlessWebContentsBeginFrameControlViewportTest);

#endif  // !BUILDFLAG(IS_MAC)

class CookiesEnabled : public HeadlessDevTooledBrowserTest {
 public:
  void RunDevTooledTest() override {
    ASSERT_TRUE(embedded_test_server()->Start());

    devtools_client_.AddEventHandler(
        "Page.loadEventFired",
        base::BindRepeating(&CookiesEnabled::OnLoadEventFired,
                            base::Unretained(this)));
    devtools_client_.SendCommand(
        "Page.enable", base::BindOnce(&CookiesEnabled::OnPageDomainEnabled,
                                      base::Unretained(this)));
  }

  void OnPageDomainEnabled(base::DictValue) {
    devtools_client_.SendCommand(
        "Page.navigate",
        Param("url", embedded_test_server()->GetURL("/cookie.html").spec()));
  }

  void OnLoadEventFired(const base::DictValue& params) {
    devtools_client_.SendCommand(
        "Runtime.evaluate", Param("expression", "window.test_result"),
        base::BindOnce(&CookiesEnabled::OnEvaluateResult,
                       base::Unretained(this)));
  }

  void OnEvaluateResult(base::DictValue result) {
    EXPECT_EQ(DictString(result, "result.result.value"), "0");

    FinishAsynchronousTest();
  }
};

HEADLESS_DEVTOOLED_TEST_F(CookiesEnabled);

// Regression test for crbug.com/1385982.
class BlockDevToolsEmbedding : public HeadlessDevTooledBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessDevTooledBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kRemoteDebuggingPort,
                                    base::NumberToString(port_));
  }

  void RunDevTooledTest() override {
    std::stringstream url;
    url << "data:text/html,<iframe src='http://localhost:" << port_
        << "/json/version'></iframe>";

    devtools_client_.AddEventHandler(
        "Page.loadEventFired",
        base::BindRepeating(&BlockDevToolsEmbedding::OnLoadEventFired,
                            base::Unretained(this)));
    devtools_client_.SendCommand("Page.enable");
    devtools_client_.SendCommand("Page.navigate", Param("url", url.str()));
  }

  void OnLoadEventFired(const base::DictValue& params) {
    devtools_client_.SendCommand(
        "Page.getFrameTree",
        base::BindOnce(&BlockDevToolsEmbedding::OnFrameTreeResult,
                       base::Unretained(this)));
  }

  void OnFrameTreeResult(base::DictValue result) {
    // Make sure the iframe did not load successfully.
    const auto& child_frames = CHECK_DEREF(
        result.FindListByDottedPath("result.frameTree.childFrames"));
    EXPECT_EQ(DictString(child_frames[0].GetDict(), "frame.url"),
              "chrome-error://chromewebdata/");
    FinishAsynchronousTest();
  }

  bool ShouldEnableSitePerProcess() override {
    // Headless browser tests by default run with OOPIF enabled. This results in
    // the child frame to appear in a separate target. For simplicity we disable
    // OOPIF for this test and expect child frame in the same target.
    return false;
  }

 private:
  int port_ = 10000 + base::RandIntInclusive(0, 59999);
};

HEADLESS_DEVTOOLED_TEST_F(BlockDevToolsEmbedding);

class HeadlessWebContentsAIPageContentTest : public HeadlessWebContentsTest {
 public:
  HeadlessWebContentsAIPageContentTest() {
    feature_list_.InitAndEnableFeature(
        optimization_guide::features::
            kAnnotatedPageContentWithActionableElements);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsAIPageContentTest, GetAIPageContent) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = browser_context->CreateWebContents(
      embedded_test_server()->GetURL("/hello.html"));
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  SimpleDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(
      HeadlessWebContentsImpl::From(web_contents)->web_contents());

  base::DictValue params;
  params.Set("includeActionableInformation", true);
  base::DictValue result = SendCommandSync(
      devtools_client, "Page.getAnnotatedPageContent", std::move(params));
  devtools_client.DetachClient();

  // Stop before reading the value when extraction returned an error.
  ASSERT_FALSE(DictHas(result, "error"))
      << "Page.getAnnotatedPageContent failed: "
      << DictString(result, "error.message");

  std::string content;
  ASSERT_TRUE(
      base::Base64Decode(DictString(result, "result.content"), &content));

  optimization_guide::proto::AnnotatedPageContent proto;
  ASSERT_TRUE(proto.ParseFromString(content))
      << "Failed to parse AnnotatedPageContent";

  bool has_text = false;
  std::vector<const optimization_guide::proto::ContentNode*> nodes;
  nodes.push_back(&proto.root_node());
  while (!nodes.empty()) {
    const auto* node = nodes.back();
    nodes.pop_back();
    if (!node->content_attributes().text_data().text_content().empty()) {
      has_text = true;
      break;
    }
    for (const auto& child : node->children_nodes()) {
      nodes.push_back(&child);
    }
  }
  EXPECT_TRUE(has_text);
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       NeverCompositedPrintToPdfReturnsError) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = nullptr;
  {
    HeadlessWebContents::CreateParams create_params(
        browser_context, embedded_test_server()->GetURL("/hello.html"));
    create_params.is_never_composited = true;
    web_contents = browser_context->CreateWebContents(create_params);
  }
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  SimpleDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(
      HeadlessWebContentsImpl::From(web_contents)->web_contents());

  base::DictValue result = SendCommandSync(devtools_client, "Page.printToPDF");
  devtools_client.DetachClient();

#if BUILDFLAG(ENABLE_PRINTING)
  EXPECT_EQ(result.FindStrByDottedPath("error.message"),
            "Printing is not available");
#else
  EXPECT_EQ(result.FindStrByDottedPath("error.message"),
            "Printing is not enabled");
#endif
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       NeverCompositedBrowserWindowErrors) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = nullptr;
  {
    HeadlessWebContents::CreateParams create_params(
        browser_context, embedded_test_server()->GetURL("/hello.html"));
    create_params.is_never_composited = true;
    web_contents = browser_context->CreateWebContents(create_params);
  }
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  auto* browser_impl = static_cast<HeadlessBrowserImpl*>(browser());
  EXPECT_EQ(browser_impl->GetWebContentsForWindowId(0), nullptr);
  EXPECT_EQ(browser_impl->GetWebContentsForWindowId(-1), nullptr);
  EXPECT_EQ(
      browser_impl->GetCompositor(HeadlessWebContentsImpl::From(web_contents)),
      nullptr);

  SimpleDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(
      HeadlessWebContentsImpl::From(web_contents)->web_contents());

  {
    base::DictValue result =
        SendCommandSync(devtools_client, "Browser.getWindowForTarget");
    EXPECT_EQ(result.FindIntByDottedPath("error.code"),
              static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS));
    EXPECT_EQ(result.FindStrByDottedPath("error.message"),
              "Browser window not found");
  }
  {
    base::DictValue result =
        SendCommandSync(devtools_client, "Browser.getWindowForTarget",
                        Param("targetId", "non-existent-target-id"));
    EXPECT_EQ(result.FindIntByDottedPath("error.code"),
              static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS));
    EXPECT_EQ(result.FindStrByDottedPath("error.message"),
              "No target with given id");
  }
  EXPECT_EQ(SendCommandSync(devtools_client, "Browser.getWindowBounds",
                            Param("windowId", 0))
                .FindStrByDottedPath("error.message"),
            "Browser window not found");
  {
    base::DictValue set_bounds_params;
    set_bounds_params.Set("windowId", 0);
    set_bounds_params.SetByDottedPath("bounds.width", 400);
    EXPECT_EQ(SendCommandSync(devtools_client, "Browser.setWindowBounds",
                              std::move(set_bounds_params))
                  .FindStrByDottedPath("error.message"),
              "Browser window not found");
  }
  {
    base::DictValue set_size_params;
    set_size_params.Set("windowId", 0);
    set_size_params.Set("width", 400);
    EXPECT_EQ(SendCommandSync(devtools_client, "Browser.setContentsSize",
                              std::move(set_size_params))
                  .FindStrByDottedPath("error.message"),
              "Browser window not found");
  }

  devtools_client.DetachClient();
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       NeverCompositedIgnoresGlobalBeginFrameControl) {
  ASSERT_TRUE(embedded_test_server()->Start());

  options()->enable_begin_frame_control = true;

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = nullptr;
  {
    HeadlessWebContents::CreateParams create_params(
        browser_context, embedded_test_server()->GetURL("/hello.html"));
    create_params.is_never_composited = true;
    web_contents = browser_context->CreateWebContents(create_params);
  }
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  HeadlessWebContentsImpl* headless_web_contents =
      HeadlessWebContentsImpl::From(web_contents);
  EXPECT_FALSE(headless_web_contents->begin_frame_control_enabled());
  EXPECT_EQ(static_cast<HeadlessBrowserImpl*>(browser())->GetCompositor(
                headless_web_contents),
            nullptr);

  SimpleDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(headless_web_contents->web_contents());

  EXPECT_EQ(SendCommandSync(devtools_client, "HeadlessExperimental.beginFrame")
                .FindStrByDottedPath("error.message"),
            "Command is only supported if BeginFrameControl is enabled.");

  devtools_client.DetachClient();
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest,
                       HiddenTargetRunsNeverComposited) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);
  browser()->SetDefaultBrowserContext(browser_context);

  SimpleDevToolsProtocolClient browser_devtools_client;
  browser_devtools_client.AttachToBrowser();

  {
    base::DictValue result =
        SendCommandSync(browser_devtools_client, "Browser.getWindowForTarget");
    EXPECT_EQ(result.FindIntByDottedPath("error.code"),
              static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS));
    EXPECT_EQ(result.FindStrByDottedPath("error.message"),
              "No web contents for the given target id");
  }

  {
    base::DictValue invalid_params;
    invalid_params.Set("url",
                       embedded_test_server()->GetURL("/hello.html").spec());
    invalid_params.Set("hidden", true);
    invalid_params.Set("enableBeginFrameControl", true);
    base::DictValue invalid_result =
        SendCommandSync(browser_devtools_client, "Target.createTarget",
                        std::move(invalid_params));
    EXPECT_EQ(invalid_result.FindIntByDottedPath("error.code"),
              static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS));
    EXPECT_EQ(invalid_result.FindStrByDottedPath("error.message"),
              "Hidden target cannot be created with BeginFrameControl");
  }

  {
    base::DictValue params;
    params.Set("url", embedded_test_server()->GetURL("/hello.html").spec());
    params.Set("hidden", true);
    params.Set("enableBeginFrameControl", false);
    base::DictValue result = SendCommandSync(
        browser_devtools_client, "Target.createTarget", std::move(params));
    EXPECT_TRUE(result.FindStrByDottedPath("result.targetId").has_value());
  }

  base::DictValue create_params;
  create_params.Set("url",
                    embedded_test_server()->GetURL("/hello.html").spec());
  create_params.Set("hidden", true);
  base::DictValue create_result = SendCommandSync(
      browser_devtools_client, "Target.createTarget", std::move(create_params));
  std::optional<std::string_view> target_id =
      create_result.FindStrByDottedPath("result.targetId");
  ASSERT_TRUE(target_id.has_value());

  scoped_refptr<content::DevToolsAgentHost> agent_host =
      content::DevToolsAgentHost::GetForId(std::string(*target_id));
  ASSERT_TRUE(agent_host);
  content::WebContents* content_web_contents = agent_host->GetWebContents();
  ASSERT_TRUE(content_web_contents);

  EXPECT_TRUE(content_web_contents->IsNeverComposited());
  EXPECT_EQ(content_web_contents->GetVisibility(),
            content::Visibility::VISIBLE);

  HeadlessWebContentsImpl* headless_web_contents =
      HeadlessWebContentsImpl::From(content_web_contents);
  ASSERT_NE(headless_web_contents, nullptr);
  EXPECT_EQ(headless_web_contents->window_tree_host(), nullptr);
  EXPECT_EQ(headless_web_contents->window_id(), std::nullopt);

  {
    base::DictValue result =
        SendCommandSync(browser_devtools_client, "Browser.getWindowForTarget",
                        Param("targetId", std::string(*target_id)));
    EXPECT_EQ(result.FindIntByDottedPath("error.code"),
              static_cast<int>(crdtp::DispatchCode::INVALID_PARAMS));
    EXPECT_EQ(result.FindStrByDottedPath("error.message"),
              "Browser window not found");
  }

  browser_devtools_client.DetachClient();
}

IN_PROC_BROWSER_TEST_F(HeadlessWebContentsTest, NeverCompositedOpenURLFromTab) {
  ASSERT_TRUE(embedded_test_server()->Start());

  HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
  ASSERT_TRUE(browser_context);

  HeadlessWebContents* web_contents = nullptr;
  {
    HeadlessWebContents::CreateParams create_params(
        browser_context, embedded_test_server()->GetURL("/hello.html"));
    create_params.is_never_composited = true;
    web_contents = browser_context->CreateWebContents(create_params);
  }
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(WaitForLoad(web_contents));

  content::WebContents* content_web_contents =
      HeadlessWebContentsImpl::From(web_contents)->web_contents();

  // Navigating in the current tab should keep the never-composited
  // `WebContents` unfocused.
  content::OpenURLParams same_tab_params(
      embedded_test_server()->GetURL("/link.html"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  ASSERT_EQ(content_web_contents->OpenURL(same_tab_params,
                                          /*navigation_handle_callback=*/{}),
            content_web_contents);
  EXPECT_TRUE(content::WaitForLoadStop(content_web_contents));
  EXPECT_THAT(EvaluateScript(web_contents, "document.hasFocus()"),
              DictHasValue("result.result.value", false));

  // Opening a new tab from a never-composited `WebContents` should inherit the
  // default window size rather than an empty `0x0` container rect.
  content::OpenURLParams new_tab_params(
      embedded_test_server()->GetURL("/hello.html"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  content::WebContents* new_contents = content_web_contents->OpenURL(
      new_tab_params, /*navigation_handle_callback=*/{});
  ASSERT_TRUE(new_contents);
  EXPECT_TRUE(content::WaitForLoadStop(new_contents));
  EXPECT_FALSE(new_contents->IsNeverComposited());
  EXPECT_EQ(new_contents->GetContainerBounds().size(), options()->window_size);
}

}  // namespace headless
