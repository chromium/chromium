// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom-blink.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"

namespace blink {

namespace {
const Vector<char>& TestImage() {
  static const base::NoDestructor<Vector<char>> test_image(
      *test::ReadFromFile(test::CoreTestDataPath("white-1x1.png")));
  return *test_image;
}

class CallbackEventListener final : public NativeEventListener {
 public:
  explicit CallbackEventListener(base::RepeatingClosure callback)
      : callback_(std::move(callback)) {}
  void Invoke(ExecutionContext*, Event*) override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

// Registers a listener on `document` that advances `task_environment`'s mock
// clock by `delta` when `event_name` is dispatched. If `expect_absent_id` is
// non-empty, posts a task before `SchedulePumpTokenizer()` runs to verify that
// element is not yet parsed (confirming the parser yielded) and sets
// `*out_ran = true`.
void AddAdvanceClockListener(Document& document,
                             base::test::TaskEnvironment& task_environment,
                             const StringView& event_name,
                             base::TimeDelta delta,
                             const StringView& expect_present_id = StringView(),
                             const StringView& expect_absent_id = StringView(),
                             bool* out_ran = nullptr) {
  document.addEventListener(
      AtomicString(event_name),
      MakeGarbageCollected<CallbackEventListener>(blink::BindRepeating(
          [](Document* doc, base::test::TaskEnvironment* env,
             base::TimeDelta step_delta, AtomicString present_id,
             AtomicString absent_id, bool* out_did_run) {
            if (!doc) {
              return;
            }
            if (!present_id.IsNull()) {
              EXPECT_TRUE(doc->getElementById(present_id));
            }
            env->AdvanceClock(step_delta);
            if (!absent_id.IsNull()) {
              doc->GetTaskRunner(TaskType::kNetworking)
                  ->PostTask(FROM_HERE,
                             blink::BindOnce(
                                 [](Document* doc_ptr, AtomicString id,
                                    bool* out_ran_flag) {
                                   if (!doc_ptr) {
                                     return;
                                   }
                                   EXPECT_FALSE(doc_ptr->getElementById(id));
                                   if (out_ran_flag) {
                                     *out_ran_flag = true;
                                   }
                                 },
                                 WrapWeakPersistent(doc), absent_id,
                                 blink::Unretained(out_did_run)));
            }
          },
          WrapWeakPersistent(&document), blink::Unretained(&task_environment),
          delta,
          expect_present_id.empty() ? g_null_atom
                                    : AtomicString(expect_present_id),
          expect_absent_id.empty() ? g_null_atom
                                   : AtomicString(expect_absent_id),
          blink::Unretained(out_ran))));
}

void AddQuitOnEventListener(Document& document,
                            const AtomicString& event_name,
                            base::RunLoop& run_loop) {
  document.addEventListener(
      event_name,
      MakeGarbageCollected<CallbackEventListener>(run_loop.QuitClosure()));
}

void CompleteAndWaitForDOMContentLoaded(Document& document,
                                        SimRequest& request) {
  base::RunLoop finish_run_loop;
  AddQuitOnEventListener(document, event_type_names::kDOMContentLoaded,
                         finish_run_loop);
  request.Complete();
  finish_run_loop.Run();
}
}  // namespace

class HTMLDocumentParserLoadingTest
    : public SimTest,
      public testing::WithParamInterface<ParserSynchronizationPolicy> {
 protected:
  HTMLDocumentParserLoadingTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    Document::SetForceSynchronousParsingForTesting(GetParam() ==
                                                   kForceSynchronousParsing);
  }
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform_;
};

INSTANTIATE_TEST_SUITE_P(HTMLDocumentParserLoadingTest,
                         HTMLDocumentParserLoadingTest,
                         testing::Values(kAllowDeferredParsing,
                                         kForceSynchronousParsing));

TEST_P(HTMLDocumentParserLoadingTest,
       PrefetchedDeferScriptDoesNotDeadlockParser) {
  // Maximum size string chunk to feed to the parser.
  constexpr unsigned kPumpSize = 2048;
  // <div>hello</div> is conveniently 16 chars in length.
  constexpr int kInitialDivCount = 1.5 * kPumpSize / 16;

  SimRequest::Params params;
  params.response_http_status = 200;

  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest deferred_js("https://example.com/deferred-script.js",
                         "application/javascript", params);
  SimRequest sync_js("https://example.com/sync-script.js",
                     "application/javascript", params);
  LoadURL("https://example.com/test.html");
  // Building a big HTML document that the parser cannot handle in one go.
  // The idea is that we do
  //       PumpTokenizer PumpTokenizer  Insert PumpTokenizer PumpTokenizer ...
  // But _without_ calling Append, to replicate the deadlock situation
  // encountered in crbug.com/1132508. First, build some problematic input in a
  // StringBuilder.
  StringBuilder sb;
  sb.Append("<html>");
  sb.Append(R"HTML(
    <head>
        <meta charset="utf-8">
        <!-- Preload deferred-script.js so that a Client ends up backing
             the deferred_js SimRequest. -->
        <link rel="preload" href="deferred-script.js" as="script">
    </head><body>
  )HTML");
  for (int i = 0; i < kInitialDivCount; i++) {
    // Add a large blob of HTML to the parser to give it something to work with.
    // Must cross the first and second Append calls.
    sb.Append("<div>hello</div>");
  }
  // Next inject a synchronous, parser-blocking script and a div
  // for the defer script to work with.
  sb.Append(R"HTML(
    <script src="sync-script.js"></script>
    <div id="internalDiv"></div>
  )HTML");
  unsigned script_end = sb.length();
  for (int i = 0; i < kInitialDivCount; i++) {
    // Stress the parser more by requiring nested tokenization pumps.
    sb.Append("<script>document.write('hello');</script>");
  }
  // At the end of the document, add the deferred script.
  // When this runs, it'll add a worldDiv into the internalDiv created above.
  sb.Append(R"HTML(
    <script src="deferred-script.js" defer></script>
  )HTML");
  // Next, chop up the StringBuilder into realistic chunks.
  StringView s(sb);
  int testing_phase = 0;
  ASSERT_GT(s.length(), 1u);
  for (unsigned i = 0; i < s.length(); i += kPumpSize) {
    unsigned extent = kPumpSize - 1;
    if (i + extent > (s.length()) - 1) {
      extent = s.length() - 1 - i;
      ASSERT_LT(extent, kPumpSize);
    }
    String chunk(s.Span8().subspan(i, extent));
    main_resource.Write(chunk);
    if (i >= script_end) {
      // Simulate the deferred script arriving before the parser-blocking one.
      if (testing_phase == 1) {
        deferred_js.Complete(R"JS(
            document.getElementById("internalDiv").innerHTML = "<div id='worldDiv'>hi</div>";
          )JS");
      }
      testing_phase++;
      task_environment().RunUntilIdle();
    }
  }
  // Everything's now Append()'d. Complete the main resource.
  ASSERT_GT(testing_phase, 2);
  main_resource.Complete();
  task_environment()
      .RunUntilIdle();  // Parse up until the parser blocking script.
  // Complete the parser blocking script.
  sync_js.Complete(R"JS(
    document.write("<div id='helloDiv'></div>");
  )JS");
  // Resume execution up until the parser-blocking script at the end.
  task_environment().RunUntilIdle();
  // Expect both the element generated by the parser blocking script
  // and the element created by the deferred script to be present.
  EXPECT_TRUE(GetElementById("helloDiv"));
  EXPECT_TRUE(GetElementById("worldDiv"));
}

TEST_P(HTMLDocumentParserLoadingTest, PreloadWaitsForAllCSPMetaTags) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Preload scanner queue timing is only exercised with "
                    "deferred parsing.";
  }

  ScopedAllowPreloadingWithCSPMetaTagForTest scoped_feature(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest script("https://example.com/block.js",
                               "application/javascript");
  SimSubresourceRequest image("https://example.com/image.png", "image/png");

  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <meta http-equiv="Content-Security-Policy"
          content="default-src 'self', object-src 'none'">
    <script src="block.js"></script>
    <meta http-equiv="Content-Security-Policy" content="script-src 'self'">
    <link rel="preload" as="image" href="image.png">
  )HTML");

  const KURL script_url("https://example.com/block.js");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetDocument().Fetcher()->AllResources().Contains(script_url);
  }));

  const KURL image_url("https://example.com/image.png");
  EXPECT_FALSE(GetDocument().Fetcher()->AllResources().Contains(image_url));
  const bool image_requested_early =
      GetDocument().Fetcher()->AllResources().Contains(image_url);

  script.Complete("");
  main_resource.Finish();

  if (!image_requested_early) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetDocument().Fetcher()->AllResources().Contains(image_url);
    }));
  }
  image.Complete(TestImage());
}

TEST_P(HTMLDocumentParserLoadingTest, PreloadDoesntCountTemplateCSPMetaTags) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Preload scanner queue timing is only exercised with "
                    "deferred parsing.";
  }

  ScopedAllowPreloadingWithCSPMetaTagForTest scoped_feature(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest script("https://example.com/block.js",
                               "application/javascript");
  SimSubresourceRequest image("https://example.com/image.png", "image/png");
  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <template>
      <meta http-equiv="Content-Security-Policy" content="default-src 'self'">
    </template>
    <script src="block.js"></script>
    <meta http-equiv="Content-Security-Policy" content="script-src 'self'">
    <link rel="preload" as="image" href="image.png">
  )HTML");

  const KURL script_url("https://example.com/block.js");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetDocument().Fetcher()->AllResources().Contains(script_url);
  }));

  const KURL image_url("https://example.com/image.png");
  EXPECT_FALSE(GetDocument().Fetcher()->AllResources().Contains(image_url));
  const bool image_requested_early =
      GetDocument().Fetcher()->AllResources().Contains(image_url);

  script.Complete("");
  main_resource.Finish();

  if (!image_requested_early) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetDocument().Fetcher()->AllResources().Contains(image_url);
    }));
  }
  image.Complete(TestImage());
}

TEST_P(HTMLDocumentParserLoadingTest, IFrameDoesNotRenterParser) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest::Params params;
  params.response_http_status = 200;
  SimSubresourceRequest js("https://example.com/non-existent.js",
                           "application/javascript", params);
  LoadURL("https://example.com/test.html");
  main_resource.Complete(R"HTML(
<script src="non-existent.js"></script>
<iframe onload="document.write('This test passes if it does not crash'); document.close();"></iframe>
  )HTML");
  task_environment().RunUntilIdle();
  js.Complete("");
  task_environment().RunUntilIdle();
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldPauseParsingForExternalStylesheetsInBody) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_head_resource("https://example.com/testHead.css",
                                          "text/css");
  SimSubresourceRequest css_body_resource("https://example.com/testBody.css",
                                          "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head>
    <link rel=stylesheet href=testHead.css>
    </head><body>
    <div id="before"></div>
    <link rel=stylesheet href=testBody.css>
    <div id="after"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the head css should progress parsing past #before.
  css_head_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the body resource and pumping the tasks should continue parsing
  // and create the "after" div.
  css_body_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldPauseParsingForExternalStylesheetsInBodyIncremental) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_head_resource("https://example.com/testHead.css",
                                          "text/css");
  SimSubresourceRequest css_body_resource1("https://example.com/testBody1.css",
                                           "text/css");
  SimSubresourceRequest css_body_resource2("https://example.com/testBody2.css",
                                           "text/css");
  SimSubresourceRequest css_body_resource3("https://example.com/testBody3.css",
                                           "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <!DOCTYPE html>
    <html><head>
    <link rel=stylesheet href=testHead.css>
    </head><body>
    <div id="before"></div>
    <link rel=stylesheet href=testBody1.css>
    <div id="after1"></div>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after1"));
  EXPECT_FALSE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  main_resource.Write(
      "<link rel=stylesheet href=testBody2.css>"
      "<div id=\"after2\"></div>");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after1"));
  EXPECT_FALSE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  main_resource.Complete(R"HTML(
    <link rel=stylesheet href=testBody3.css>
    <div id="after3"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after1"));
  EXPECT_FALSE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  // Completing the head css shouldn't change anything.
  css_head_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after1"));
  EXPECT_FALSE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  // Completing the second css shouldn't change anything
  css_body_resource2.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after1"));
  EXPECT_FALSE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  // Completing the first css should allow the parser to continue past it and
  // the second css which was already completed and then pause again before the
  // third css.
  css_body_resource1.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after1"));
  EXPECT_TRUE(GetElementById("after2"));
  EXPECT_FALSE(GetElementById("after3"));

  // Completing the third css should let it continue to the end.
  css_body_resource3.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after1"));
  EXPECT_TRUE(GetElementById("after2"));
  EXPECT_TRUE(GetElementById("after3"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldNotPauseParsingForExternalNonMatchingStylesheetsInBody) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_head_resource("https://example.com/testHead.css",
                                          "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head>
    <link rel=stylesheet href=testHead.css>
    </head><body>
    <div id="before"></div>
    <link rel=stylesheet href=testBody.css type='print'>
    <div id="after"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));

  css_head_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldPauseParsingForExternalStylesheetsImportedInBody) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_head_resource("https://example.com/testHead.css",
                                          "text/css");
  SimSubresourceRequest css_body_resource("https://example.com/testBody.css",
                                          "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head>
    <link rel=stylesheet href=testHead.css>
    </head><body>
    <div id="before"></div>
    <style>
    @import 'testBody.css'
    </style>
    <div id="after"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the head css should progress parsing past #before.
  css_head_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the body resource and pumping the tasks should continue parsing
  // and create the "after" div.
  css_body_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldPauseParsingForExternalStylesheetsWrittenInBody) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_head_resource("https://example.com/testHead.css",
                                          "text/css");
  SimSubresourceRequest css_body_resource("https://example.com/testBody.css",
                                          "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head>
    <link rel=stylesheet href=testHead.css>
    </head><body>
    <div id="before"></div>
    <script>
    document.write('<link rel=stylesheet href=testBody.css>');
    </script>
    <div id="after"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the head css should progress parsing past #before.
  css_head_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completing the body resource and pumping the tasks should continue parsing
  // and create the "after" div.
  css_body_resource.Complete("");
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       ShouldNotPauseParsingForExternalStylesheetsAttachedInBody) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimSubresourceRequest css_async_resource("https://example.com/testAsync.css",
                                           "text/css");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <!DOCTYPE html>
    <html><head>
    </head><body>
    <div id="before"></div>
    <script>
    var attach  = document.getElementsByTagName('script')[0];
    var link  = document.createElement('link');
    link.rel  = 'stylesheet';
    link.type = 'text/css';
    link.href = 'testAsync.css';
    link.media = 'all';
    attach.appendChild(link);
    </script>
    <div id="after"></div>
    </body></html>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));

  css_async_resource.Complete("");
  task_environment().RunUntilIdle();
}

class HTMLDocumentParserYieldByUserTimingTest : public SimTest {
 public:
  HTMLDocumentParserYieldByUserTimingTest()
      : SimTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    WebRuntimeFeatures::EnableFeatureFromString("HTMLParserYieldByUserTiming",
                                                /*enable=*/true);
    std::map<std::string, std::string> params;
    params["pause_event_name"] = "pause";
    params["resume_event_name"] = "resume";
    params["timeout_ms"] = "10";
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kHTMLParserYieldByUserTiming, params);
  }

 protected:
  const base::HistogramTester& histogram_tester() const {
    return histogram_tester_;
  }

  ScopedTestingPlatformSupport<TestingPlatformSupport> platform_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::HistogramTester histogram_tester_;
};

TEST_F(HTMLDocumentParserYieldByUserTimingTest,
       ParserIsPausedAndResumedByUserTiming) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest image_resource("https://example.com/img.png", "image/png");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <div id="before"></div>
    <img src="img.png" onload="performance.mark('resume');">
    <script>performance.mark('pause');</script>
    <div id="after"></div>
  )HTML");

  // The parser is paused by the user timing script.
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Completes the image load. It invokes the resume event and contents after
  // the script will be available.
  Compositor().BeginFrame();
  test::RunPendingTasks();
  image_resource.Complete(TestImage());
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("after"));
  histogram_tester().ExpectUniqueSample("Blink.HTMLParsing.ResumedByUserTiming",
                                        true, 1);
}

TEST_F(HTMLDocumentParserYieldByUserTimingTest,
       ParserIsPausedAndResumedByUserTiming_ResumedWhileExecutingScript) {
  SimRequest main_resource("https://example.com/test.html", "text/html");

  LoadURL("https://example.com/test.html");

  // The parser is paused and resumed by the user timing script in the same
  // block. This resumes the parser while executing the script. This should not
  // DCHECK.
  main_resource.Complete(R"HTML(
    <div id="before"></div>
    <script>
      performance.mark('pause');
      performance.mark('resume');
    </script>
    <div id="after"></div>
  )HTML");

  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("after"));
  histogram_tester().ExpectUniqueSample("Blink.HTMLParsing.ResumedByUserTiming",
                                        true, 1);
}

TEST_F(HTMLDocumentParserYieldByUserTimingTest,
       ParserIsPausedByUserTimingAndResumedByTimeout) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest image_resource("https://example.com/img.png", "image/png");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <div id="before"></div>
    <script>performance.mark('pause');</script>
    <div id="after"></div>
  )HTML");

  // The parser is paused by the user timing script.
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_FALSE(GetElementById("after"));

  // Flush tasks on the task queue. The resume event is scheduled with the
  // timeout and contents after the script will be available after the resume
  // event.
  task_environment().FastForwardBy(base::Milliseconds(30));
  EXPECT_TRUE(GetElementById("after"));
  histogram_tester().ExpectUniqueSample("Blink.HTMLParsing.ResumedByUserTiming",
                                        false, 1);
}

TEST_F(HTMLDocumentParserYieldByUserTimingTest,
       ParserIsNotPausedAfterResumingAttemptByUserTiming) {
  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest image_resource("https://example.com/img.png", "image/png");

  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <div id="before"></div>
    <script>performance.mark('resume');</script>
    <script>performance.mark('pause');</script>
    <div id="after"></div>
  )HTML");

  // The parser is not paused if the resuming signal is sent before the pausing
  // signal.
  task_environment().RunUntilIdle();
  EXPECT_TRUE(GetElementById("before"));
  EXPECT_TRUE(GetElementById("after"));

  histogram_tester().ExpectUniqueSample(
      "Blink.HTMLParsing.IsParserPausingCalledAfterResuming", true, 1);
}

TEST_P(HTMLDocumentParserLoadingTest,
       DoesNotYieldWhenRenderBlockedOnlyOnParsing) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <div id="before1"></div>
      <div id="before2"></div>
      <div id="before3"></div>
      <div id="before4"></div>
      <div id="target"></div>
      <div id="after1"></div>
      <div id="after2"></div>
    </body>
  )HTML");

  // With `HTMLParserYieldAndDelayOftenForTesting` enabled, the initial
  // `SchedulePumpTokenizer()` is delayed by 10ms. Advance 10ms to run the first
  // pump. Because the document is render-blocked only on parsing #target, the
  // parser should not yield until #target is parsed, and then should explicitly
  // yield right after #target is parsed.
  task_environment().FastForwardBy(base::Milliseconds(10));
  EXPECT_TRUE(GetElementById("before1"));
  EXPECT_TRUE(GetElementById("before4"));
  EXPECT_TRUE(GetElementById("target"));
  EXPECT_FALSE(GetElementById("after1"));

  // Advancing by 50ms allows the rest of the body (yielding every 2 tokens)
  // to parse.
  task_environment().FastForwardBy(base::Milliseconds(50));
  EXPECT_TRUE(GetElementById("after1"));
  EXPECT_TRUE(GetElementById("after2"));

  CompleteAndWaitForDOMContentLoaded(GetDocument(), main_resource);
}

TEST_P(HTMLDocumentParserLoadingTest,
       StillYieldsWhenRenderBlockedOnStylesheet) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest style_resource("https://example.com/style.css", "text/css");
  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <head>
      <link rel="stylesheet" href="style.css">
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <div id="before1"></div>
      <div id="before2"></div>
      <div id="before3"></div>
      <div id="before4"></div>
      <div id="target"></div>
      <div id="after1"></div>
    </body>
  )HTML");

  // Because a stylesheet is also blocking rendering, the parser should still
  // yield on its token budget (2 tokens) before reaching #target.
  task_environment().FastForwardBy(base::Milliseconds(10));
  EXPECT_FALSE(GetElementById("target"));

  // Fast-forward enough for all yielded pumps to complete.
  task_environment().FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(GetElementById("target"));
  EXPECT_TRUE(GetElementById("after1"));

  style_resource.Complete();
  CompleteAndWaitForDOMContentLoaded(GetDocument(), main_resource);
}

TEST_P(HTMLDocumentParserLoadingTest,
       YieldsNormallyWhenOptimizeRenderBlockingParsingDisabled) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserOptimizeRenderBlockingParsingForTest
      optimize_render_blocking_parsing(false);
  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <div id="before1"></div>
      <div id="before2"></div>
      <div id="before3"></div>
      <div id="before4"></div>
      <div id="target"></div>
    </body>
  )HTML");

  // With the optimization disabled, the parser yields every 2 tokens even
  // though the document is render-blocked only on parsing.
  task_environment().FastForwardBy(base::Milliseconds(10));
  EXPECT_FALSE(GetElementById("target"));

  task_environment().FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(GetElementById("target"));

  CompleteAndWaitForDOMContentLoaded(GetDocument(), main_resource);
}

TEST_P(HTMLDocumentParserLoadingTest,
       YieldsWhenUnblockedOnSameTokenThatInsertsBody) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  main_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <hr id="target">
    <div id="after"></div>
  )HTML");

  // <hr id="target"> implicitly inserts <body> and unblocks rendering in the
  // same token, before `HaveExitedHeader()` is updated. The parser should still
  // explicitly yield right after #target.
  task_environment().FastForwardBy(base::Milliseconds(10));
  EXPECT_TRUE(GetElementById("target"));
  EXPECT_FALSE(GetElementById("after"));

  task_environment().FastForwardBy(base::Milliseconds(50));
  EXPECT_TRUE(GetElementById("after"));

  CompleteAndWaitForDOMContentLoaded(GetDocument(), main_resource);
}

TEST_P(HTMLDocumentParserLoadingTest,
       CapsBudgetWhenRenderBlockedOnlyOnParsing) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kHTMLParserOptimizeRenderBlockingParsing,
      {{features::kHTMLParserOptimizeRenderBlockingParsingBudget.name,
        "50ms"}});

  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");

  bool did_check_yield_at_60ms = false;
  AddAdvanceClockListener(GetDocument(), task_environment(), "advance20",
                          base::Milliseconds(20));
  // #after20ms should be parsed in the same pump because the parsing-blocked
  // budget is set to 50ms (> 10ms default FCP budget), while advancing 60ms
  // should hit the 50ms cap and yield before #after60ms.
  AddAdvanceClockListener(
      GetDocument(), task_environment(), "advance60", base::Milliseconds(60),
      /*expect_present_id=*/"after20ms",
      /*expect_absent_id=*/"after60ms", &did_check_yield_at_60ms);
  AddAdvanceClockListener(GetDocument(), task_environment(), "advance60_extra",
                          base::Milliseconds(60));

  bool did_check_post_unblock_yield = false;
  AddAdvanceClockListener(GetDocument(), task_environment(),
                          "advance20_after_unblock", base::Milliseconds(20),
                          /*expect_present_id=*/"target",
                          /*expect_absent_id=*/"after_unblock",
                          &did_check_post_unblock_yield);

  base::RunLoop finish_run_loop;
  AddQuitOnEventListener(GetDocument(), event_type_names::kDOMContentLoaded,
                         finish_run_loop);

  // Trigger 7 capped yields (> `kNumYieldsWithDefaultBudget`) while blocked on
  // #target, then unblock on #target and verify the post-unblock short 10ms
  // budget is still intact.
  main_resource.Complete(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <script>document.dispatchEvent(new Event('advance20'));</script>
      <div id="after20ms"></div>
      <script>document.dispatchEvent(new Event('advance60'));</script>
      <div id="after60ms"></div>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <script>document.dispatchEvent(new Event('advance60_extra'));</script>
      <div id="target"></div>
      <script>document.dispatchEvent(new Event('advance20_after_unblock'));</script>
      <div id="after_unblock"></div>
    </body>
  )HTML");

  finish_run_loop.Run();
  EXPECT_TRUE(did_check_yield_at_60ms);
  EXPECT_TRUE(did_check_post_unblock_yield);
  EXPECT_TRUE(GetElementById("after60ms"));
  EXPECT_TRUE(GetElementById("after_unblock"));
}

TEST_P(HTMLDocumentParserLoadingTest,
       DoesNotOptimizeRenderBlockingParsingInSubframe) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  SimRequest subframe_resource("https://example.com/subframe.html",
                               "text/html");
  LoadURL("https://example.com/test.html");

  main_resource.Complete(R"HTML(
    <body>
      <iframe id="frame" src="https://example.com/subframe.html"></iframe>
    </body>
  )HTML");
  task_environment().FastForwardBy(base::Milliseconds(50));

  subframe_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <div id="before1"></div>
      <div id="before2"></div>
      <div id="before3"></div>
      <div id="before4"></div>
      <div id="target"></div>
    </body>
  )HTML");

  // The optimization is gated on `IsInOutermostMainFrame()`, so the subframe
  // should still yield on its 2-token budget before reaching #target.
  task_environment().FastForwardBy(base::Milliseconds(10));
  Document* subframe_doc =
      To<HTMLIFrameElement>(GetElementById("frame"))->contentDocument();
  ASSERT_TRUE(subframe_doc);
  EXPECT_FALSE(subframe_doc->getElementById(AtomicString("target")));

  CompleteAndWaitForDOMContentLoaded(*subframe_doc, subframe_resource);
  EXPECT_TRUE(subframe_doc->getElementById(AtomicString("target")));
}

TEST_P(HTMLDocumentParserLoadingTest,
       DoesNotOptimizeRenderBlockingParsingWhenHidden) {
  if (GetParam() == kForceSynchronousParsing) {
    GTEST_SKIP() << "Parser yielding is only exercised with deferred parsing.";
  }

  ScopedHTMLParserYieldAndDelayOftenForTestingForTest yield_often(true);

  WebView().SetVisibilityState(mojom::blink::PageVisibilityState::kHidden,
                               /*is_initial_state=*/true);

  SimRequest main_resource("https://example.com/test.html", "text/html");
  LoadURL("https://example.com/test.html");
  EXPECT_FALSE(GetDocument().IsPageVisible());

  main_resource.Write(R"HTML(
    <head>
      <link rel="expect" href="#target" blocking="render">
    </head>
    <body>
      <div id="before1"></div>
      <div id="before2"></div>
      <div id="before3"></div>
      <div id="before4"></div>
      <div id="target"></div>
    </body>
  )HTML");

  // The optimization is gated on `IsPageVisible()` (which excludes background
  // tabs and prerendering pages), so the parser should still yield on its
  // 2-token budget before reaching #target.
  task_environment().FastForwardBy(base::Milliseconds(10));
  EXPECT_FALSE(GetElementById("target"));

  CompleteAndWaitForDOMContentLoaded(GetDocument(), main_resource);
  EXPECT_TRUE(GetElementById("target"));
}
}  // namespace blink
