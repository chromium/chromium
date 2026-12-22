// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "services/screen_ai/public/cpp/utilities.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_features.mojom-features.h"

namespace text_detection {

namespace {

std::unique_ptr<net::test_server::HttpResponse> HandleWorkerScriptRequest(
    const net::test_server::HttpRequest& request) {
  static constexpr std::string_view kWorkerDetectHelperJs = R"(
  async function runTextDetection() {
    let detector;
    try {
      detector = await TextDetector.create();
    } catch (e) {
      return `CREATE_ERROR:${e.name}`;
    }
    try {
      const response = await fetch('/ocr/simple_text_only_sample.png');
      const blob = await response.blob();
      const bitmap = await createImageBitmap(blob);
      try {
        const results = await detector.detect(bitmap);
        return results.map(r => r.rawValue).join('\n');
      } finally {
        bitmap.close();
      }
    } catch (e) {
      return `DETECT_ERROR:${e.name}:${e.message}`;
    }
  }
)";
  std::string_view body_suffix;
  if (request.relative_url == "/dedicated_worker.js") {
    body_suffix = R"(
      self.onmessage = async () => {
        self.postMessage(await runTextDetection());
      };
    )";
  } else if (request.relative_url == "/shared_worker.js") {
    body_suffix = R"(
      self.onconnect = (e) => {
        const port = e.ports[0];
        port.onmessage = async () => {
          port.postMessage(await runTextDetection());
        };
      };
    )";
  } else if (request.relative_url == "/service_worker.js") {
    body_suffix = R"(
      self.addEventListener('install', (e) => self.skipWaiting());
      self.addEventListener('activate', (e) => {
        e.waitUntil(self.clients.claim());
      });
      self.addEventListener('message', (e) => {
        e.waitUntil(
            runTextDetection().then((res) => e.ports[0].postMessage(res)));
      });
    )";
  } else {
    return nullptr;
  }

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("application/javascript");
  response->set_content(base::StrCat({kWorkerDetectHelperJs, body_suffix}));
  return response;
}

class TextDetectionBrowserTest
    : public InProcessBrowserTest,
      public screen_ai::ScreenAIInstallState::Observer,
      public ::testing::WithParamInterface<bool> {
 public:
  TextDetectionBrowserTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        ax::mojom::features::kScreenAIOCREnabled,
        blink::features::kTextDetector,
    };
    if (IsOcrLibraryAvailable()) {
      enabled_features.push_back(features::kScreenAITestMode);
    }
    scoped_feature_list_.InitWithFeatures(enabled_features, {});
  }

  ~TextDetectionBrowserTest() override = default;

  bool IsOcrLibraryAvailable() const {
    return GetParam() && screen_ai::ScreenAIInstallState::IsDeviceCompatible();
  }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleWorkerScriptRequest));
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());

    if (IsOcrLibraryAvailable()) {
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)
      screen_ai::ScreenAIInstallState::GetInstance()->SetComponentFolder(
          screen_ai::GetComponentBinaryPathForTests().DirName());
#else
      NOTREACHED();
#endif
    } else {
      component_download_observer_.Observe(
          screen_ai::ScreenAIInstallState::GetInstance());
    }
  }

  void TearDownOnMainThread() override {
    component_download_observer_.Reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  // screen_ai::ScreenAIInstallState::Observer:
  void StateChanged(screen_ai::ScreenAIInstallState::State state) override {
    // `component_download_observer_` is only registered in
    // `SetUpOnMainThread()` when `!IsOcrLibraryAvailable()`. In that
    // configuration, Component Updater cannot download the real ScreenAI
    // library in browser tests and would stay in `kDownloading` indefinitely,
    // so transition to `kDownloadFailed` to allow OCR initialization
    // (`EnsureReady()`) to complete with failure.
    CHECK(!IsOcrLibraryAvailable());
    if (state == screen_ai::ScreenAIInstallState::State::kDownloading) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce([]() {
            screen_ai::ScreenAIInstallState::GetInstance()->SetState(
                screen_ai::ScreenAIInstallState::State::kDownloadFailed);
          }));
    }
  }

 private:
  base::ScopedObservation<screen_ai::ScreenAIInstallState,
                          screen_ai::ScreenAIInstallState::Observer>
      component_download_observer_{this};
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(TextDetectionBrowserTest, CreateAndDetect) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  if (IsOcrLibraryAvailable()) {
    constexpr char kDetectScript[] = R"(
      (async () => {
        const detector = await TextDetector.create();
        const img = new Image();
        img.src = '/ocr/simple_text_only_sample.png';
        await img.decode();
        const results = await detector.detect(img);
        return results.map(r => r.rawValue).join('\n');
      })()
    )";
    EXPECT_EQ("ABC\nDEF\nGHI\nJKL",
              content::EvalJs(web_contents, kDetectScript));
  } else {
    constexpr char kCreateRejectsScript[] = R"(
      (async () => {
        try {
          await TextDetector.create();
          return 'RESOLVED';
        } catch (e) {
          return e.name;
        }
      })()
    )";
    EXPECT_EQ("NotSupportedError",
              content::EvalJs(web_contents, kCreateRejectsScript));
  }
}

IN_PROC_BROWSER_TEST_P(TextDetectionBrowserTest,
                       CreateAndDetectInDedicatedWorker) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  constexpr char kScript[] = R"(
    new Promise((resolve, reject) => {
      const worker = new Worker('/dedicated_worker.js');
      worker.onmessage = (e) => {
        worker.terminate();
        resolve(e.data);
      };
      worker.onerror = (e) => reject(e.message || 'worker error');
      worker.postMessage('run');
    })
  )";
  EXPECT_EQ(IsOcrLibraryAvailable() ? "ABC\nDEF\nGHI\nJKL"
                                    : "CREATE_ERROR:NotSupportedError",
            content::EvalJs(web_contents, kScript));
}

IN_PROC_BROWSER_TEST_P(TextDetectionBrowserTest,
                       CreateAndDetectInSharedWorker) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  constexpr char kScript[] = R"(
    new Promise((resolve, reject) => {
      const worker = new SharedWorker('/shared_worker.js');
      worker.port.onmessage = (e) => {
        worker.port.close();
        resolve(e.data);
      };
      worker.onerror = (e) => {
        worker.port.close();
        reject(e.message || 'shared worker error');
      };
      worker.port.postMessage('run');
    })
  )";
  EXPECT_EQ(IsOcrLibraryAvailable() ? "ABC\nDEF\nGHI\nJKL"
                                    : "CREATE_ERROR:NotSupportedError",
            content::EvalJs(web_contents, kScript));
}

IN_PROC_BROWSER_TEST_P(TextDetectionBrowserTest,
                       CreateAndDetectInServiceWorker) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);

  constexpr char kScript[] = R"(
    (async () => {
      await navigator.serviceWorker.register('/service_worker.js');
      const readyRegistration = await navigator.serviceWorker.ready;
      const result = await new Promise((resolve) => {
        const channel = new MessageChannel();
        channel.port1.onmessage = (e) => {
          channel.port1.close();
          resolve(e.data);
        };
        readyRegistration.active.postMessage('run', [channel.port2]);
      });
      await readyRegistration.unregister();
      return result;
    })()
  )";
  EXPECT_EQ(IsOcrLibraryAvailable() ? "ABC\nDEF\nGHI\nJKL"
                                    : "CREATE_ERROR:NotSupportedError",
            content::EvalJs(web_contents, kScript));
}

// Parameterizes tests by whether the real ScreenAI OCR library is available
// (`true` = `OcrAvailable`, `false` = `OcrUnavailable`).
// `ENABLE_SCREEN_AI_BROWSERTESTS` indicates that the prebuilt ScreenAI binary
// is downloaded via CIPD on this platform, and `!USE_FAKE_SCREEN_AI` excludes
// sanitizer builds (MSan/UBSan) that link a no-op fake library returning empty
// OCR results. When the real library cannot be used, only `OcrUnavailable` is
// instantiated to test the `NotSupportedError` rejection path.
INSTANTIATE_TEST_SUITE_P(All,
                         TextDetectionBrowserTest,
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS) && !BUILDFLAG(USE_FAKE_SCREEN_AI)
                         ::testing::Bool(),
#else
    ::testing::Values(false),
#endif
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "OcrAvailable"
                                             : "OcrUnavailable";
                         });

}  // namespace

}  // namespace text_detection
