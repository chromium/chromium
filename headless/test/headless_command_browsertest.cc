// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cmath>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "components/headless/command_handler/headless_command_handler.h"
#include "components/headless/command_handler/headless_command_switches.h"
#include "components/headless/test/bitmap_utils.h"
#include "components/headless/test/capture_std_stream.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "headless/lib/browser/headless_browser_context_impl.h"
#include "headless/lib/browser/headless_browser_impl.h"
#include "headless/lib/browser/headless_command_web_contents.h"
#include "headless/lib/browser/headless_web_contents_impl.h"
#include "headless/public/headless_browser.h"
#include "headless/public/headless_browser_context.h"
#include "headless/public/headless_web_contents.h"
#include "headless/public/switches.h"
#include "headless/test/headless_browser_test.h"
#include "headless/test/headless_browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/display/display_switches.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#include <unistd.h>
#endif

#if BUILDFLAG(IS_WIN)
#include <Windows.h>
#endif

#if BUILDFLAG(ENABLE_PRINTING) && BUILDFLAG(ENABLE_PDF)
#include "components/headless/test/pdf_utils.h"
#endif

namespace headless {

class HeadlessCommandBrowserTest : public HeadlessBrowserTest,
                                   public content::WebContentsObserver {
 public:
  HeadlessCommandBrowserTest() = default;

  void RunTest() {
    ASSERT_TRUE(embedded_test_server()->Start());

    HeadlessBrowserContext* browser_context = browser()->CreateBrowserContext();
    ASSERT_TRUE(browser_context);

    browser()->SetDefaultBrowserContext(browser_context);

    HeadlessWebContents* web_contents =
        CreateCommandHandlerWebContents(*browser_context);
    ASSERT_TRUE(web_contents);

    content::WebContents* content_web_contents =
        HeadlessWebContentsImpl::From(web_contents)->web_contents();
    ASSERT_TRUE(content_web_contents);

    content::WebContentsObserver::Observe(content_web_contents);

    HeadlessCommandHandler::ProcessCommands(
        content_web_contents, GetTargetUrl(),
        base::BindOnce(&HeadlessCommandBrowserTest::FinishTest,
                       base::Unretained(this)),
        base::SingleThreadTaskRunner::GetCurrentDefault());

    RunAsynchronousTest();

    if (aborted_) {
      return;
    }

    content::WebContentsObserver::Observe(nullptr);

    web_contents->Close();
    browser_context->Close();
    base::RunLoop().RunUntilIdle();
  }

  void set_aborted() { aborted_ = true; }

  std::optional<HeadlessCommandHandler::Result> result() const {
    return result_;
  }

 private:
  virtual GURL GetTargetUrl() = 0;

  void FinishTest(HeadlessCommandHandler::Result result) {
    result_ = result;
    FinishAsynchronousTest();
  }

  bool aborted_ = false;
  std::optional<HeadlessCommandHandler::Result> result_;
};

class HeadlessFileCommandBrowserTest : public HeadlessCommandBrowserTest {
 public:
  HeadlessFileCommandBrowserTest() = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(base::IsDirectoryEmpty(temp_dir()));

    HeadlessCommandBrowserTest::SetUp();
  }

  void TearDown() override {
    HeadlessCommandBrowserTest::TearDown();

    ASSERT_TRUE(temp_dir_.Delete());
  }

  const base::FilePath& temp_dir() const { return temp_dir_.GetPath(); }

  base::ScopedTempDir temp_dir_;
};

// DumpDom command tests ----------------------------------------------

class HeadlessDumpDomCommandBrowserTest : public HeadlessCommandBrowserTest {
 public:
  HeadlessDumpDomCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessCommandBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kDumpDom);
  }

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/hello.html");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessDumpDomCommandBrowserTest, DumpDom) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));

  std::string captured_stdout = capture_stdout.TakeCapturedData();

  static const char kDomDump[] =
      "<!DOCTYPE html>\n"
      "<html><head></head><body><h1>Hello headless world!</h1>\n"
      "</body></html>\n";
  EXPECT_THAT(captured_stdout, testing::HasSubstr(kDomDump));
}

class HeadlessDumpDomVirtualTimeBudgetCommandBrowserTest
    : public HeadlessDumpDomCommandBrowserTest {
 public:
  HeadlessDumpDomVirtualTimeBudgetCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessDumpDomCommandBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kVirtualTimeBudget, "5500");
  }

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/stepper_page.html");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessDumpDomVirtualTimeBudgetCommandBrowserTest,
                       DumpDomVirtualTimeBudget) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));

  std::vector<std::string> captured_lines =
      base::SplitString(capture_stdout.TakeCapturedData(), "\n",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);

  EXPECT_THAT(captured_lines, testing::Contains(R"(<div id="box">5</div>)"));
}

class HeadlessDumpDomNonExistingPageCommandBrowserTest
    : public HeadlessDumpDomCommandBrowserTest {
 public:
  HeadlessDumpDomNonExistingPageCommandBrowserTest() = default;

  GURL GetTargetUrl() override {
    return GURL("http://does-not-exist.test/hello.html");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessDumpDomNonExistingPageCommandBrowserTest,
                       DumpDomNonExistingPage) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  EXPECT_THAT(result(),
              testing::Eq(HeadlessCommandHandler::Result::kPageLoadError));
  EXPECT_THAT(capture_stdout.TakeCapturedData(), testing::IsEmpty());
}

class HeadlessDumpDomTimeoutCommandBrowserTestBase
    : public HeadlessDumpDomCommandBrowserTest {
 public:
  HeadlessDumpDomTimeoutCommandBrowserTestBase() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessDumpDomCommandBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kTimeout,
                                    base::ToString(timeout().InMilliseconds()));
  }

  base::TimeDelta timeout() { return TestTimeouts::action_timeout(); }
};

class HeadlessDumpDomTimeoutCommandBrowserTest
    : public HeadlessDumpDomTimeoutCommandBrowserTestBase {
 public:
  HeadlessDumpDomTimeoutCommandBrowserTest() = default;

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/page.html");
  }

  std::unique_ptr<net::test_server::HttpResponse> RequestHandler(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/page.html") {
      auto response = std::make_unique<net::test_server::DelayedHttpResponse>(
          timeout() * 2);
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(R"(<div>Hi, I'm headless!</div>)");

      return response;
    }

    return nullptr;
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessDumpDomTimeoutCommandBrowserTest,
                       DumpDomTimeout) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &HeadlessDumpDomTimeoutCommandBrowserTest::RequestHandler,
      base::Unretained(this)));

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  // Main page timeout should be reported.
  EXPECT_THAT(result(),
              testing::Eq(HeadlessCommandHandler::Result::kPageLoadTimeout));

  std::vector<std::string> captured_lines =
      base::SplitString(capture_stdout.TakeCapturedData(), "\n",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);

  // Expect about:blank page DOM.
  EXPECT_THAT(captured_lines,
              testing::Contains(R"(<html><head></head><body></body></html>)"));
}

class HeadlessDumpDomSubResourceTimeoutCommandBrowserTest
    : public HeadlessDumpDomTimeoutCommandBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  HeadlessDumpDomSubResourceTimeoutCommandBrowserTest() = default;

  bool delay_response() { return GetParam(); }

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/page.html");
  }

  std::unique_ptr<net::test_server::HttpResponse> RequestHandler(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/page.html") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(R"(
        <html><body>
        <div id="thediv">INITIAL</div>
        <script src="./script.js"></script>
        </body></html>
      )");

      return response;
    }

    if (request.relative_url == "/script.js") {
      std::unique_ptr<net::test_server::BasicHttpResponse> response;
      if (delay_response()) {
        response = std::make_unique<net::test_server::DelayedHttpResponse>(
            timeout() * 2);
      } else {
        response = std::make_unique<net::test_server::BasicHttpResponse>();
      }

      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(R"(
        document.getElementById("thediv").innerText="REPLACED";
      )");

      return response;
    }

    return nullptr;
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         HeadlessDumpDomSubResourceTimeoutCommandBrowserTest,
                         testing::Values(false, true));

IN_PROC_BROWSER_TEST_P(HeadlessDumpDomSubResourceTimeoutCommandBrowserTest,
                       DumpDomSubResourceTimeout) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &HeadlessDumpDomSubResourceTimeoutCommandBrowserTest::RequestHandler,
      base::Unretained(this)));

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  std::string captured_stdout_data = capture_stdout.TakeCapturedData();
  std::erase_if(captured_stdout_data, isspace);

  if (delay_response()) {
    EXPECT_THAT(result(),
                testing::Eq(HeadlessCommandHandler::Result::kPageLoadTimeout));
    EXPECT_THAT(captured_stdout_data,
                testing::HasSubstr(
                    "<html><head></head><body><divid=\"thediv\">INITIAL</"
                    "div><scriptsrc=\"./script.js\"></script></body></html>"));
  } else {
    EXPECT_THAT(result(),
                testing::Eq(HeadlessCommandHandler::Result::kSuccess));
    EXPECT_THAT(captured_stdout_data,
                testing::HasSubstr(
                    "<html><head></head><body><divid=\"thediv\">REPLACED</"
                    "div><scriptsrc=\"./script.js\"></script></body></html>"));
  }
}

// Screenshot command tests -------------------------------------------

class HeadlessScreenshotCommandBrowserTest
    : public HeadlessFileCommandBrowserTest {
 public:
  HeadlessScreenshotCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessFileCommandBrowserTest::SetUpCommandLine(command_line);

    screenshot_filename_ =
        temp_dir().Append(FILE_PATH_LITERAL("screenshot.png"));
    command_line->AppendSwitchPath(switches::kScreenshot, screenshot_filename_);

    command_line->AppendSwitchASCII(::switches::kForceDeviceScaleFactor, "1");
  }

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/centered_blue_box.html");
  }

  base::FilePath screenshot_filename_;
};

IN_PROC_BROWSER_TEST_F(HeadlessScreenshotCommandBrowserTest, Screenshot) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  RunTest();

  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));

  ASSERT_TRUE(base::PathExists(screenshot_filename_)) << screenshot_filename_;

  std::string png_data;
  ASSERT_TRUE(base::ReadFileToString(screenshot_filename_, &png_data))
      << screenshot_filename_;

  SkBitmap bitmap = gfx::PNGCodec::Decode(base::as_byte_span(png_data));
  ASSERT_FALSE(bitmap.isNull());

  ASSERT_EQ(800, bitmap.width());
  ASSERT_EQ(600, bitmap.height());

  // Expect a centered blue rectangle on white background.
  EXPECT_TRUE(CheckColoredRect(bitmap, SkColorSetRGB(0x00, 0x00, 0xff),
                               SkColorSetRGB(0xff, 0xff, 0xff)));
}

class HeadlessScreenshotWithBackgroundCommandBrowserTest
    : public HeadlessScreenshotCommandBrowserTest {
 public:
  HeadlessScreenshotWithBackgroundCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessScreenshotCommandBrowserTest::SetUpCommandLine(command_line);

    command_line->AppendSwitchASCII(switches::kDefaultBackgroundColor,
                                    "ff0000");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessScreenshotWithBackgroundCommandBrowserTest,
                       ScreenshotBackground) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  RunTest();

  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));

  ASSERT_TRUE(base::PathExists(screenshot_filename_)) << screenshot_filename_;

  std::string png_data;
  ASSERT_TRUE(base::ReadFileToString(screenshot_filename_, &png_data))
      << screenshot_filename_;

  SkBitmap bitmap = gfx::PNGCodec::Decode(base::as_byte_span(png_data));
  ASSERT_FALSE(bitmap.isNull());

  ASSERT_EQ(800, bitmap.width());
  ASSERT_EQ(600, bitmap.height());

  // Expect a centered blue rectangle on red background.
  EXPECT_TRUE(CheckColoredRect(bitmap, SkColorSetRGB(0x00, 0x00, 0xff),
                               SkColorSetRGB(0xff, 0x00, 0x00)));
}

class HeadlessScreenshotCommandBrowserTestWithWindowSize
    : public HeadlessScreenshotCommandBrowserTest {
 public:
  static constexpr gfx::Size kWindowSize = {4096, 2160};

  HeadlessScreenshotCommandBrowserTestWithWindowSize() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessScreenshotCommandBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        switches::kWindowSize,
        base::StringPrintf("%u,%u", kWindowSize.width(), kWindowSize.height()));
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessScreenshotCommandBrowserTestWithWindowSize,
                       ScreenshotWindowSize) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  RunTest();

  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));

  ASSERT_TRUE(base::PathExists(screenshot_filename_)) << screenshot_filename_;

  std::string png_data;
  ASSERT_TRUE(base::ReadFileToString(screenshot_filename_, &png_data))
      << screenshot_filename_;

  SkBitmap bitmap = gfx::PNGCodec::Decode(base::as_byte_span(png_data));
  ASSERT_FALSE(bitmap.isNull());

  EXPECT_EQ(bitmap.width(), kWindowSize.width());
  EXPECT_EQ(bitmap.height(), kWindowSize.height());
}

// PrintToPDF command tests -------------------------------------------

#if BUILDFLAG(ENABLE_PRINTING) && BUILDFLAG(ENABLE_PDF)

class HeadlessPrintToPdfCommandBrowserTest
    : public HeadlessFileCommandBrowserTest {
 public:
  HeadlessPrintToPdfCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessFileCommandBrowserTest::SetUpCommandLine(command_line);
    print_to_pdf_filename_ =
        temp_dir().Append(FILE_PATH_LITERAL("print_to.pdf"));
    command_line->AppendSwitchPath(switches::kPrintToPDF,
                                   print_to_pdf_filename_);
    command_line->AppendSwitch(switches::kNoPDFHeaderFooter);
  }

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/centered_blue_box.html");
  }

  void RenderPageBitmap(int page_index) {
    base::ScopedAllowBlockingForTesting allow_blocking;

    RunTest();

    ASSERT_THAT(result(),
                testing::Eq(HeadlessCommandHandler::Result::kSuccess));

    ASSERT_TRUE(base::PathExists(print_to_pdf_filename_))
        << print_to_pdf_filename_;

    std::optional<std::vector<uint8_t>> pdf_data =
        base::ReadFileToBytes(print_to_pdf_filename_);
    ASSERT_TRUE(pdf_data.has_value()) << print_to_pdf_filename_;

    ASSERT_TRUE(page_bitmap_.Render(pdf_data.value(), page_index));
  }

  base::FilePath print_to_pdf_filename_;
  PDFPageBitmap page_bitmap_;
};

IN_PROC_BROWSER_TEST_F(HeadlessPrintToPdfCommandBrowserTest, PrintToPdf) {
  RenderPageBitmap(/*page_index=*/0);

  // Expect blue rectangle on white background.
  EXPECT_TRUE(page_bitmap_.CheckColoredRect(0xff0000ff, 0xffffffff));
}

class HeadlessPrintToPdfWithBackgroundCommandBrowserTest
    : public HeadlessPrintToPdfCommandBrowserTest {
 public:
  HeadlessPrintToPdfWithBackgroundCommandBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessPrintToPdfCommandBrowserTest::SetUpCommandLine(command_line);

    command_line->AppendSwitchASCII(switches::kDefaultBackgroundColor,
                                    "ff0000");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessPrintToPdfWithBackgroundCommandBrowserTest,
                       PrintToPdfBackground) {
  RenderPageBitmap(/*page_index=*/0);

  // Expect blue rectangle on red background sans margin.
  EXPECT_TRUE(page_bitmap_.CheckColoredRect(0xff0000ff, 0xffff0000, 120));
}

class HeadlessPrintToPdfSvgEllipseCommandBrowserTest
    : public HeadlessPrintToPdfCommandBrowserTest {
 public:
  HeadlessPrintToPdfSvgEllipseCommandBrowserTest() = default;

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/ellipse.svg");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessPrintToPdfSvgEllipseCommandBrowserTest,
                       PrintToPdfSvgEllipse) {
  RenderPageBitmap(/*page_index=*/0);

  // Default page size, see Page.printToPDF.
  static constexpr int kPointsPerInch = 72;
  static constexpr float kPageWidthPoints = 8.5 * kPointsPerInch;
  static constexpr float kPageHeightPoints = 11 * kPointsPerInch;
  static constexpr float kMaxAbsError = 0.1;

  // Expect default page size for SVG with no style.
  EXPECT_THAT(page_bitmap_.page_size_in_points().width(),
              testing::FloatNear(kPageWidthPoints, kMaxAbsError));
  EXPECT_THAT(page_bitmap_.page_size_in_points().height(),
              testing::FloatNear(kPageHeightPoints, kMaxAbsError));
}

class HeadlessPrintToPdfSvgEllipseWithStyleCommandBrowserTest
    : public HeadlessPrintToPdfCommandBrowserTest {
 public:
  HeadlessPrintToPdfSvgEllipseWithStyleCommandBrowserTest() = default;

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/ellipse-with-style.svg");
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessPrintToPdfSvgEllipseWithStyleCommandBrowserTest,
                       PrintToPdfSvgEllipseWithStyle) {
  RenderPageBitmap(/*page_index=*/0);

  // Styled SVG size, see //headless/test/data/ellipse-with-style.svg.
  static constexpr float kPageWidthPoints = 90;
  static constexpr float kPageHeightPoints = 100;
  static constexpr float kMaxAbsError = 0.1;

  // Expect styled page size for SVG with style specification.
  EXPECT_THAT(page_bitmap_.page_size_in_points().width(),
              testing::FloatNear(kPageWidthPoints, kMaxAbsError));
  EXPECT_THAT(page_bitmap_.page_size_in_points().height(),
              testing::FloatNear(kPageHeightPoints, kMaxAbsError));

  // Verify the center pixel on the page to be inside the red ellipse.
  const gfx::Rect bounds(page_bitmap_.size());
  EXPECT_EQ(page_bitmap_.GetPixelRGB(bounds.CenterPoint()), 0xff0000u);
}

class HeadlessPrintToPdfPdfCommandBrowserTest
    : public HeadlessPrintToPdfCommandBrowserTest {
 public:
  HeadlessPrintToPdfPdfCommandBrowserTest() = default;

  GURL GetTargetUrl() override {
    return embedded_test_server()->GetURL("/test.pdf");
  }

  std::unique_ptr<net::test_server::HttpResponse> RequestHandler(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/test.pdf") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/pdf");
      response->set_content("%PDF-1.4");
      return response;
    }

    return nullptr;
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessPrintToPdfPdfCommandBrowserTest, PrintToPdfPdf) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      &HeadlessPrintToPdfPdfCommandBrowserTest::RequestHandler,
      base::Unretained(this)));

  RunTest();

  // Navigation to a PDF file is aborted and converted to a download in
  // headless shell.
  EXPECT_THAT(result(),
              testing::Eq(HeadlessCommandHandler::Result::kPageLoadError));
  EXPECT_FALSE(base::PathExists(print_to_pdf_filename_));
}

#endif  // BUILDFLAG(ENABLE_PRINTING) && BUILDFLAG(ENABLE_PDF)

// Graceful signal handling is currently available only on Linux, Mac and
// Windows.
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

class HeadlessCommandSignalBrowserTest
    : public HeadlessDumpDomCommandBrowserTest {
 public:
  HeadlessCommandSignalBrowserTest() = default;

  // content::WebContentsObserver implementation:
  void DocumentOnLoadCompletedInPrimaryMainFrame() override {
    set_aborted();

#if BUILDFLAG(IS_POSIX)
    set_expected_exit_code(128 + SIGINT);
    raise(SIGINT);
#elif BUILDFLAG(IS_WIN)
    ::GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
#endif
  }
};

IN_PROC_BROWSER_TEST_F(HeadlessCommandSignalBrowserTest, SendCtrlCSignal) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  RunTest();

  // Command execution is expected to be Ctrl+C'ed gracefully.
}

#endif  // #if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

class HeadlessCommandHandlerInjectionBrowserTest
    : public HeadlessCommandBrowserTest {
 public:
  HeadlessCommandHandlerInjectionBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    HeadlessCommandBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kDumpDom);
  }

  void SetDelimeter(char c) { delimeter_ = c; }

  GURL GetTargetUrl() override {
    // This URL contains a payload that attempts to hijack window.dumpDOM.
    // If the injection is successful, dumpDOM will return "INJECTED".
    // If the fix works, the payload will be safely escaped and dumpDOM
    // will return the actual page content.
    std::string payload =
        "(window.dumpDOM=function(dp){return(String.fromCharCode(73,78,74,69,"
        "67,"
        "84,69,68))},'')";

    std::string url_spec =
        base::StrCat({embedded_test_server()->GetURL("/hello.html").spec(), "#",
                      delimeter_, "+", payload, "+", delimeter_});
    return GURL(url_spec);
  }

  void RunInjectionTest() {
    base::ScopedAllowBlockingForTesting allow_blocking;

    CaptureStdOut capture_stdout;
    capture_stdout.StartCapture();
    RunTest();
    capture_stdout.StopCapture();

    ASSERT_THAT(result(),
                testing::Eq(HeadlessCommandHandler::Result::kSuccess));

    std::string captured_stdout = capture_stdout.TakeCapturedData();

    // The captured output contains the content from the page, and does not
    // contain the injection.
    EXPECT_THAT(captured_stdout, testing::HasSubstr("Hello headless world!"));
    EXPECT_THAT(captured_stdout, testing::Not(testing::HasSubstr("INJECTED")));
  }

 private:
  std::string delimeter_ = "\'";
};

IN_PROC_BROWSER_TEST_F(HeadlessCommandHandlerInjectionBrowserTest,
                       SingleQuote) {
  SetDelimeter('\'');
  RunInjectionTest();
}

IN_PROC_BROWSER_TEST_F(HeadlessCommandHandlerInjectionBrowserTest,
                       DoubleQuote) {
  SetDelimeter('"');
  RunInjectionTest();
}

IN_PROC_BROWSER_TEST_F(HeadlessCommandHandlerInjectionBrowserTest, Backtic) {
  SetDelimeter('`');
  RunInjectionTest();
}

// Command handler `WebContents` tests ----------------------------------------

class HeadlessCommandHandlerWebContentsBrowserTest
    : public HeadlessDumpDomCommandBrowserTest {
 public:
  HeadlessCommandHandlerWebContentsBrowserTest() = default;

  // `content::WebContentsObserver` implementation:
  void DocumentOnLoadCompletedInPrimaryMainFrame() override {
    handler_loaded_ = true;
    EXPECT_TRUE(web_contents()->IsNeverComposited());
    EXPECT_TRUE(web_contents()->GetAccessibilityMode().is_mode_off());
    EXPECT_EQ(web_contents()->GetVisibility(), content::Visibility::VISIBLE);
    EXPECT_EQ(
        web_contents()->GetPrimaryMainFrame()->GetProcess()->GetPriority(),
        base::Process::Priority::kUserBlocking);

    HeadlessWebContentsImpl* headless_web_contents =
        HeadlessWebContentsImpl::From(web_contents());
    ASSERT_NE(headless_web_contents, nullptr);
    EXPECT_EQ(headless_web_contents->window_tree_host(), nullptr);
    EXPECT_EQ(headless_web_contents->window_id(), std::nullopt);
  }

  bool handler_loaded() const { return handler_loaded_; }

 private:
  bool handler_loaded_ = false;
};

IN_PROC_BROWSER_TEST_F(HeadlessCommandHandlerWebContentsBrowserTest,
                       RunsNeverCompositedAtForegroundPriority) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  CaptureStdOut capture_stdout;
  capture_stdout.StartCapture();
  RunTest();
  capture_stdout.StopCapture();

  EXPECT_TRUE(handler_loaded());
  ASSERT_THAT(result(), testing::Eq(HeadlessCommandHandler::Result::kSuccess));
}

}  // namespace headless
