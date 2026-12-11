// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/ad_tracker/ad_tracker.h"

#include <memory>

#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "components/subresource_filter/core/common/memory_mapped_ruleset.h"
#include "components/subresource_filter/core/common/test_ruleset_creator.h"
#include "components/subresource_filter/core/common/test_ruleset_utils.h"
#include "components/subresource_filter/core/mojom/subresource_filter.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/web/web_local_frame_metrics_observer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/probe/async_task_context.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wshorten-64-to-32"
// third_party/flatbuffers/ included by web_document_subresource_filter_impl.h
// is not ready for -Wshorten-64-to-32.
#include "components/subresource_filter/content/renderer/web_document_subresource_filter_impl.h"
#pragma clang diagnostic pop

namespace blink {

namespace {

using AdScriptAncestry = AdTracker::AdScriptAncestry;

const unsigned char kSmallGifData[] = {0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01,
                                       0x00, 0x01, 0x00, 0x00, 0xff, 0x00, 0x2c,
                                       0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01,
                                       0x00, 0x00, 0x02, 0x00, 0x3b};

// The pages include a div with class="test" to ensure the resources in the
// stylesheet are loaded.
const char kPageWithVanillaExternalStylesheet[] = R"HTML(
    <head><link rel="stylesheet" href="style.css"></head>
    <body><div class="test">Test</div></body>
    )HTML";
const char kPageWithAdExternalStylesheet[] = R"HTML(
    <head><link rel="stylesheet" href="style.css?ad=true"></head>
    <body><div class="test">Test</div></body>
    )HTML";
const char kPageWithVanillaScript[] = R"HTML(
    <head><script defer src="script.js"></script></head>
    <body><div class="test">Test</div></body>
    )HTML";
const char kPageWithAdScript[] = R"HTML(
    <head><script defer src="script.js?ad=true"></script></head>
    <body><div class="test">Test</div></body>
    )HTML";
const char kPageWithFrame[] = R"HTML(
    <head></head>
    <body><div class="test">Test</div><iframe src="frame.html"></iframe></body>
    )HTML";
const char kPageWithStyleTagLoadingVanillaResources[] = R"HTML(
    <head><style>
      @font-face {
        font-family: "Vanilla";
        src: url("font.woff2") format("woff2");
      }
      .test {
        font-family: "Vanilla";
        background-image: url("pixel.png");
      }
    </style></head>
    <body><div class="test">Test</div></body>
    )HTML";

const char kStylesheetWithVanillaResources[] = R"CSS(
    @font-face {
      font-family: "Vanilla";
      src: url("font.woff2") format("woff2");
    }
    .test {
      font-family: "Vanilla";
      background-image: url("pixel.png");
    }
    )CSS";
const char kStylesheetWithAdResources[] = R"CSS(
    @font-face {
      font-family: "Ad";
      src: url("font.woff2?ad=true") format("woff2");
    }
    .test {
      font-family: "Ad";
      background-image: url("pixel.png?ad=true");
    }
    )CSS";

// Returns a new instance of `WebDocumentSubresourceFilterImpl`. The caller
// assumes ownership and is responsible for its proper destruction.
subresource_filter::WebDocumentSubresourceFilterImpl* CreateSubresourceFilter(
    scoped_refptr<const subresource_filter::MemoryMappedRuleset> ruleset) {
  subresource_filter::mojom::ActivationState activation_state(
      subresource_filter::mojom::ActivationLevel::kDryRun,
      subresource_filter::mojom::SubresourceFilterDisabledReason::kUnknown,
      /*filtering_disabled_for_document=*/false,
      /*generic_blocking_rules_disabled=*/false,
      /*measure_performance=*/false,
      /*enable_logging=*/false);

  return new subresource_filter::WebDocumentSubresourceFilterImpl(
      url::Origin::Create(GURL("https://example.com")), activation_state,
      ruleset,
      /*first_disallowed_load_callback=*/base::DoNothing());
}

class FixedSubresourceFilterWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  explicit FixedSubresourceFilterWebFrameClient(
      scoped_refptr<const subresource_filter::MemoryMappedRuleset> ruleset)
      : ruleset_(ruleset) {}

  void DidCommitNavigation(
      WebHistoryCommitType commit_type,
      bool should_reset_browser_interface_broker,
      const network::ParsedPermissionsPolicy& permissions_policy_header,
      const DocumentPolicyFeatureState& document_policy_header) override {
    Frame()->GetDocumentLoader()->SetSubresourceFilter(
        CreateSubresourceFilter(ruleset_));
  }

 private:
  scoped_refptr<const subresource_filter::MemoryMappedRuleset> ruleset_;
};

class TestAdTracker : public AdTracker {
 public:
  explicit TestAdTracker(LocalFrame* frame, ScriptInitiationMonitor* monitor)
      : AdTracker(frame, monitor) {}
  ~TestAdTracker() override {}

  bool RequestWithUrlTaggedAsAd(const String& url) const {
    DCHECK(is_ad_.Contains(url));
    return is_ad_.at(url);
  }

  bool UrlHasBeenRequested(const String& url) const {
    return is_ad_.Contains(url);
  }

  void SetSimTest() { sim_test_ = true; }

  void WaitForSubresource(const String& url) {
    if (is_ad_.Contains(url)) {
      return;
    }
    url_to_wait_for_ = url;
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  // Test-only override for IsAdScriptInStack. Calls the base implementation
  // and caches its results for later verification in tests.
  bool IsAdScriptInStack(MonkeyPatchableApiSet ignore_monkey_patches,
                         AdScriptAncestry* out_ad_script_ancestry) override {
    ++is_ad_script_in_stack_call_count_;
    bool result = AdTracker::IsAdScriptInStack(ignore_monkey_patches,
                                               out_ad_script_ancestry);

    if (sim_test_) {
      last_is_ad_script_in_stack_result_ = result;

      if (out_ad_script_ancestry) {
        last_ad_script_ancestry_ = *out_ad_script_ancestry;
      }
    }

    return result;
  }

  void DidCreateFrame(LocalFrame* frame, LazyStackTrace& stack_trace) override {
    AdTracker::DidCreateFrame(frame, stack_trace);
    if (sim_test_) {
      V8ScriptId initiating_script_id = GetInitiatingScriptId(frame);
      if (initiating_script_id.value() > 0) {
        last_ad_script_ancestry_ = GetAncestry(initiating_script_id);
        last_is_ad_script_in_stack_result_ = true;
        return;
      }
      last_ad_script_ancestry_ = AdScriptAncestry();
      last_is_ad_script_in_stack_result_ = false;
    }
  }

  const AdScriptAncestry& last_ad_script_ancestry() const {
    return last_ad_script_ancestry_;
  }

  bool last_is_ad_script_in_stack_result() const {
    return last_is_ad_script_in_stack_result_;
  }

  int is_ad_script_in_stack_call_count() const {
    return is_ad_script_in_stack_call_count_;
  }

  void ResetIsAdScriptInStackCallCount() {
    is_ad_script_in_stack_call_count_ = 0;
  }

 protected:
  std::optional<AdProvenance> CalculateIfAdSubresource(
      ExecutionContext* execution_context,
      const KURL& request_url,
      ResourceType resource_type,
      const FetchInitiatorInfo& initiator_info,
      std::optional<AdProvenance> known_ad_provenance,
      bool scan_javascript_stack) override {
    std::optional<AdProvenance> observed_ad_provenance =
        AdTracker::CalculateIfAdSubresource(
            execution_context, request_url, resource_type, initiator_info,
            std::move(known_ad_provenance), scan_javascript_stack);

    String resource_url = request_url.GetString();
    auto result =
        is_ad_.insert(resource_url, observed_ad_provenance.has_value());
    // `HashMap::insert` does not overwrite existing entries, so OR the value to
    // record `true` if a subsequent response-time CNAME alias check (or earlier
    // load) tags this URL as an ad.
    result.stored_value->value |= observed_ad_provenance.has_value();

    if (quit_closure_ && url_to_wait_for_ == resource_url) {
      std::move(quit_closure_).Run();
    }
    return observed_ad_provenance;
  }

 private:
  HashMap<String, bool> is_ad_;

  bool sim_test_ = false;

  bool last_is_ad_script_in_stack_result_ = false;
  int is_ad_script_in_stack_call_count_ = 0;
  AdScriptAncestry last_ad_script_ancestry_;

  base::OnceClosure quit_closure_;
  String url_to_wait_for_;
};

void SetIsAdFrame(LocalFrame* frame, bool created_by_ad_script = true) {
  DCHECK(frame);
  blink::FrameAdEvidence ad_evidence(frame->Parent() &&
                                     frame->Parent()->IsAdFrame());

  if (created_by_ad_script) {
    ad_evidence.set_created_by_ad_script(
        mojom::FrameCreationStackEvidence::kCreatedByAdScript);
  } else {
    ad_evidence.UpdateFilterListResult(
        mojom::FilterListResult::kMatchedBlockingRule);
  }

  ad_evidence.set_is_complete();
  frame->SetAdEvidence(ad_evidence);
}

}  // namespace

class AdTrackerSimTest : public SimTest {
 protected:
  AdTrackerSimTest() {
    // Build a subresource filter ruleset that will consider *ad_script.js,
    // *ad=true, and ||ad.com/* urls as ads.
    std::vector<url_pattern_index::proto::UrlRule> rules;
    rules.push_back(
        subresource_filter::testing::CreateSuffixRule("ad_script.js"));
    rules.push_back(subresource_filter::testing::CreateSuffixRule("ad=true"));
    rules.push_back(
        subresource_filter::testing::CreateSubdomainRule("ad.com/"));

    subresource_filter::testing::TestRulesetPair test_ruleset_pair;
    subresource_filter::testing::TestRulesetCreator ruleset_creator;
    ruleset_creator.CreateRulesetWithRules(rules, &test_ruleset_pair);
    ruleset_ = subresource_filter::MemoryMappedRuleset::CreateAndInitialize(
        subresource_filter::testing::TestRuleset::Open(
            test_ruleset_pair.indexed));
  }

  void SetUp() override {
    SimTest::SetUp();
    main_resource_ = std::make_unique<SimRequest>(
        "https://example.com/test.html", "text/html");

    LoadURL("https://example.com/test.html");
    ad_tracker_ = MakeGarbageCollected<TestAdTracker>(
        GetDocument().GetFrame(),
        GetDocument().GetFrame()->GetOrCreateScriptInitiationMonitor());
    ad_tracker_->SetSimTest();
    GetDocument().GetFrame()->SetAdTrackerForTesting(ad_tracker_);
  }

  void TearDown() override {
    ad_tracker_->Shutdown();
    SimTest::TearDown();
  }

  std::unique_ptr<frame_test_helpers::TestWebFrameClient>
  CreateWebFrameClientForMainFrame() override {
    return std::make_unique<FixedSubresourceFilterWebFrameClient>(ruleset_);
  }

  bool IsKnownAdScript(ExecutionContext* execution_context, const String& url) {
    return ad_tracker_->IsKnownAdScriptForTesting(execution_context, url);
  }

  std::unique_ptr<SimRequest> main_resource_;
  Persistent<TestAdTracker> ad_tracker_;
  scoped_refptr<const subresource_filter::MemoryMappedRuleset> ruleset_;
};

// Script loaded by ad script is tagged as ad.
TEST_F(AdTrackerSimTest, ScriptLoadedWhileExecutingAdScript) {
  const char kAdUrl[] = "https://example.com/ad_script.js";
  const char kVanillaUrl[] = "https://example.com/vanilla_script.js";
  SimSubresourceRequest ad_resource(kAdUrl, "text/javascript");
  SimSubresourceRequest vanilla_script(kVanillaUrl, "text/javascript");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_resource.Complete(R"SCRIPT(
    script = document.createElement("script");
    script.src = "vanilla_script.js";
    document.body.appendChild(script);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  vanilla_script.Complete("");

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kVanillaUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kVanillaUrl));
}

TEST_F(AdTrackerSimTest, EventHandlerForPostMessageFromAdFrame_NoAdInStack) {
  const char kAdScriptUrl[] = "https://example.com/ad_script.js";
  SimSubresourceRequest ad_script(kAdScriptUrl, "text/javascript");
  const char kVanillaUrl[] = "https://example.com/vanilla_script.js";
  SimSubresourceRequest vanilla_script(kVanillaUrl, "text/javascript");

  SimSubresourceRequest image_resource("https://example.com/image.gif",
                                       "image/gif");

  // Create an iframe that's considered an ad.
  main_resource_->Complete(R"(<body>
    <script src='vanilla_script.js'></script>
    <script src='ad_script.js'></script>
    </body>)");

  // Register a postMessage handler which is not considered to be ad script,
  // which loads an image.
  vanilla_script.Complete(R"SCRIPT(
    window.addEventListener('message', e => {
      image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
    });)SCRIPT");

  // Post message from an ad iframe to the non-ad script in the parent frame.
  ad_script.Complete(R"SCRIPT(
    frame = document.createElement("iframe");
    document.body.appendChild(frame);
    iframeDocument = frame.contentWindow.document;
    iframeDocument.open();
    iframeDocument.write(
      "<html><script>window.parent.postMessage('a', '*');</script></html>");
    iframeDocument.close();
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  image_resource.Complete("data");

  // The image should not be considered an ad even if it was loaded in response
  // to an ad initiated postMessage.
  EXPECT_FALSE(
      ad_tracker_->RequestWithUrlTaggedAsAd("https://example.com/image.gif"));
}

TEST_F(AdTrackerSimTest, RedirectToAdUrl) {
  SimRequest::Params params;
  params.redirect_url = "https://example.com/ad_script.js";
  SimSubresourceRequest redirect_script(
      "https://example.com/redirect_script.js", "text/javascript", params);
  SimSubresourceRequest ad_script("https://example.com/ad_script.js",
                                  "text/javascript");

  main_resource_->Complete(
      "<body><script src='redirect_script.js'></script></body>");

  ad_script.Complete("");

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(
      "https://example.com/redirect_script.js"));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(
      "https://example.com/ad_script.js"));
}

TEST_F(AdTrackerSimTest, AdResourceDetectedByContext) {
  SimRequest ad_frame("https://example.com/ad_frame.html", "text/html");
  SimSubresourceRequest foo_css("https://example.com/foo.css", "text/style");

  // Create an iframe that's considered an ad.
  main_resource_->Complete(
      "<body><iframe src='ad_frame.html'></iframe></body>");
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  SetIsAdFrame(child_frame);

  // Load a resource from the frame. It should be detected as an ad resource due
  // to its context.
  ad_frame.Complete(R"HTML(
    <link rel="stylesheet" href="foo.css">
    )HTML");

  foo_css.Complete("");

  EXPECT_TRUE(
      ad_tracker_->RequestWithUrlTaggedAsAd("https://example.com/foo.css"));
}

// `eval()` creates a new script id, so it's important to follow the eval
// back to the script that created it, which the AdTracker should do.
TEST_F(AdTrackerSimTest, AdScriptEvalIsAlsoAdScript) {
  SimSubresourceRequest ad_script("https://example.com/ad_script.js",
                                  "text/javascript");
  SimRequest ad_iframe("https://example.com/ad_frame.html", "text/html");

  main_resource_->Complete("<body><script src='ad_script.js'></script></body>");
  ad_script.Complete(R"SCRIPT(
      eval(`
        var frame = document.createElement("iframe");
        frame.src = "ad_frame.html";
        document.body.appendChild(frame);
      `);
    )SCRIPT");

  base::RunLoop().RunUntilIdle();
  ad_iframe.Complete("");

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  // Verify that the new frame is considered created by ad script.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

// Verify that nested `eval()`s are followed to the underlying ad script.
TEST_F(AdTrackerSimTest, AdScriptNestedEvalIsAlsoAdScript) {
  SimSubresourceRequest ad_script("https://example.com/ad_script.js",
                                  "text/javascript");
  SimRequest ad_iframe("https://example.com/ad_frame.html", "text/html");

  main_resource_->Complete("<body><script src='ad_script.js'></script></body>");
  ad_script.Complete(R"SCRIPT(
    eval(`
      eval(\`
        var frame = document.createElement("iframe");
        frame.src = "ad_frame.html";
        document.body.appendChild(frame);
      \`);
    `);
    )SCRIPT");

  base::RunLoop().RunUntilIdle();
  ad_iframe.Complete("");

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  // Verify that the new frame is considered created by ad script.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

// When inline script in an ad frame inserts an iframe into a non-ad frame, the
// new frame should be considered as created by ad script (and would therefore
// be tagged as an ad).
// TODO(474081102): Reenable this test once the issue is addressed.
TEST_F(AdTrackerSimTest, DISABLED_InlineAdScriptRunningInNonAdContext) {
  SimSubresourceRequest ad_script("https://example.com/ad_script.js",
                                  "text/javascript");
  SimRequest ad_iframe("https://example.com/ad_frame.html", "text/html");

  main_resource_->Complete("<body><script src='ad_script.js'></script></body>");
  ad_script.Complete(R"SCRIPT(
    frame = document.createElement("iframe");
    frame.src = "ad_frame.html";
    document.body.appendChild(frame);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());

  // Verify that the new frame is considered created by ad script then set it
  // as an ad subframe. This emulates the embedder tagging a frame as an ad.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
  SetIsAdFrame(child_frame);

  // Create a new sibling frame to the ad frame. The ad context calls the non-ad
  // context's (top frame) appendChild.
  ad_iframe.Complete(R"HTML(
    <script>
      frame = document.createElement("iframe");
      frame.name = "ad_sibling";
      parent.document.body.appendChild(frame);
    </script>
    )HTML");

  // The new sibling frame should also be identified as created by ad script.
  EXPECT_TRUE(To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(
                                 AtomicString("ad_sibling")))
                  ->IsFrameCreatedByAdScript());
}

// Image loaded by ad script is tagged as ad.
TEST_F(AdTrackerSimTest, ImageLoadedWhileExecutingAdScriptAsyncEnabled) {
  // Reset the AdTracker so that it gets the latest base::Feature value on
  // construction.
  ad_tracker_ = MakeGarbageCollected<TestAdTracker>(
      GetDocument().GetFrame(),
      GetDocument().GetFrame()->GetOrCreateScriptInitiationMonitor());
  GetDocument().GetFrame()->SetAdTrackerForTesting(ad_tracker_);

  const char kAdUrl[] = "https://example.com/ad_script.js";
  const char kVanillaUrl[] = "https://example.com/vanilla_image.gif";
  SimSubresourceRequest ad_resource(kAdUrl, "text/javascript");
  SimSubresourceRequest vanilla_image(kVanillaUrl, "image/gif");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_resource.Complete(R"SCRIPT(
    image = document.createElement("img");
    image.src = "vanilla_image.gif";
    document.body.appendChild(image);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  vanilla_image.Complete(gif);

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdUrl));

  // Image loading is async, so we should catch this when async stacks are
  // monitored.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kVanillaUrl));

  // Walk through the DOM to get the image element.
  Element* doc_element = GetDocument().documentElement();
  Element* body_element = Traversal<Element>::LastChild(*doc_element);
  HTMLImageElement* image_element =
      Traversal<HTMLImageElement>::FirstChild(*body_element);

  // When async stacks are monitored, we should also tag the
  // HTMLImageElement as ad-related.
  ASSERT_TRUE(image_element);
  EXPECT_TRUE(image_element->IsAdRelated());
}

TEST_F(AdTrackerSimTest, PromiseResolveDetected) {
  const char kAdScriptUrl[] = "https://example.com/ad_script.js";
  const char kImageUrl[] = "https://example.com/image.gif";
  SimSubresourceRequest image(kImageUrl, "image/gif");
  SimSubresourceRequest ad_script(kAdScriptUrl, "text/javascript");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_script.Complete(R"SCRIPT(
    Promise.resolve().then( () => {
      image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
    });
    )SCRIPT");

  ad_tracker_->WaitForSubresource(kImageUrl);

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  image.Complete(gif);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));
}

TEST_F(AdTrackerSimTest, PromiseRejectDetected) {
  const char kAdScriptUrl[] = "https://example.com/ad_script.js";
  const char kImageUrl[] = "https://example.com/image.gif";
  SimSubresourceRequest image(kImageUrl, "image/gif");
  SimSubresourceRequest ad_script(kAdScriptUrl, "text/javascript");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_script.Complete(R"SCRIPT(
    Promise.reject().catch( () => {
      image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
    });
    )SCRIPT");

  ad_tracker_->WaitForSubresource(kImageUrl);

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  image.Complete(gif);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));
}

TEST_F(AdTrackerSimTest, PromiseChain) {
  const char kAdScriptUrl[] = "https://example.com/ad_script.js";
  const char kImageUrl[] = "https://example.com/image.gif";
  SimSubresourceRequest image(kImageUrl, "image/gif");
  SimSubresourceRequest ad_script(kAdScriptUrl, "text/javascript");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_script.Complete(R"SCRIPT(
    Promise.resolve().then( () => {
      return Promise.resolve();
    }).then( () => {
      image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
    });
    )SCRIPT");

  ad_tracker_->WaitForSubresource(kImageUrl);

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  image.Complete(gif);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));
}

TEST_F(AdTrackerSimTest, BrokenPromiseScript) {
  const char kAdScriptUrl[] = "https://example.com/ad_script.js";
  const char kVanillaScriptUrl[] = "https://example.com/vanilla_script.js";

  const char kImageUrl[] = "https://example.com/image.gif";
  SimSubresourceRequest image(kImageUrl, "image/gif");
  SimSubresourceRequest ad_script(kAdScriptUrl, "text/javascript");
  SimSubresourceRequest vanilla_script(kVanillaScriptUrl, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <script src='ad_script.js'></script>
      <script src='vanilla_script.js'></script>
    </body>
  )HTML");

  // Run some ad script that fails in the midst of execution. This should
  // properly clean up in the AdTracker (e.g., the PromiseHook should send a
  // kAfter) so that the AdTracker doesn't think everything thereafter is ad
  // related.
  ad_script.Complete(R"SCRIPT(
    Promise.resolve().then( () => {
      asjhdklasjdh();  // this causes an exception
      return Promise.resolve();
    });
    )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    image = document.createElement("img");
    image.src = "image.gif";
    document.body.appendChild(image);
    )SCRIPT");

  ad_tracker_->WaitForSubresource(kImageUrl);

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  image.Complete(gif);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAdScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kVanillaScriptUrl));

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));
}

TEST_F(AdTrackerSimTest, VanillaPromiseNotDetected) {
  const char kVanillaScriptUrl[] = "https://example.com/vanilla_script.js";
  const char kImageUrl[] = "https://example.com/image.gif";
  SimSubresourceRequest image(kImageUrl, "image/gif");
  SimSubresourceRequest vanilla_script(kVanillaScriptUrl, "text/javascript");

  main_resource_->Complete(
      "<body></body><script src=vanilla_script.js></script>");

  vanilla_script.Complete(R"SCRIPT(
    Promise.resolve('Promise.resolve').then( () => {
      image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
    });
    )SCRIPT");

  ad_tracker_->WaitForSubresource(kImageUrl);

  // Put the gif bytes in a Vector to avoid difficulty with
  // non null-terminated char*.
  Vector<char> gif;
  gif.append_range(kSmallGifData);

  image.Complete(gif);

  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kVanillaScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kVanillaScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));
}

// Image loaded by ad script is tagged as ad.
TEST_F(AdTrackerSimTest, DataURLImageLoadedWhileExecutingAdScriptAsyncEnabled) {
  const char kAdUrl[] = "https://example.com/ad_script.js";
  SimSubresourceRequest ad_resource(kAdUrl, "text/javascript");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_resource.Complete(R"SCRIPT(
    image = document.createElement("img");
    image.src = "data:image/gif;base64,R0lGODlhAQABAIAAAAUEBAAAACwAAAAAAQABAAACAkQBADs=";
    document.body.appendChild(image);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdUrl));

  // Walk through the DOM to get the image element.
  Element* doc_element = GetDocument().documentElement();
  Element* body_element = Traversal<Element>::LastChild(*doc_element);
  HTMLImageElement* image_element =
      Traversal<HTMLImageElement>::FirstChild(*body_element);

  // When async stacks are monitored, we should also tag the
  // HTMLImageElement as ad-related.
  ASSERT_TRUE(image_element);
  EXPECT_TRUE(image_element->IsAdRelated());
}

// Frame loaded by ad script is considered created by ad script.
TEST_F(AdTrackerSimTest, FrameLoadedWhileExecutingAdScript) {
  const char kAdUrl[] = "https://example.com/ad_script.js";
  const char kVanillaUrl[] = "https://example.com/vanilla_page.html";
  const char kVanillaImgUrl[] = "https://example.com/vanilla_img.jpg";
  SimSubresourceRequest ad_resource(kAdUrl, "text/javascript");
  SimRequest vanilla_page(kVanillaUrl, "text/html");
  SimSubresourceRequest vanilla_image(kVanillaImgUrl, "image/jpeg");

  main_resource_->Complete("<body></body><script src=ad_script.js></script>");

  ad_resource.Complete(R"SCRIPT(
    iframe = document.createElement("iframe");
    iframe.src = "vanilla_page.html";
    document.body.appendChild(iframe);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());

  // Verify that the new frame is considered created by ad script then set it
  // as an ad subframe. This emulates the SubresourceFilterAgent's tagging.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
  SetIsAdFrame(child_frame);

  vanilla_page.Complete("<img src=vanilla_img.jpg></img>");
  vanilla_image.Complete("");

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kAdUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kVanillaImgUrl));
}

// A script tagged as an ad in one frame shouldn't cause it to be considered
// an ad when executed in another frame.
TEST_F(AdTrackerSimTest, Contexts) {
  // Load a page that loads library.js. It also creates an iframe that also
  // loads library.js (where it gets tagged as an ad). Even though library.js
  // gets tagged as an ad script in the subframe, that shouldn't cause it to
  // be treated as an ad in the main frame.
  SimRequest iframe_resource("https://example.com/iframe.html", "text/html");
  SimSubresourceRequest library_resource("https://example.com/library.js",
                                         "text/javascript");

  main_resource_->Complete(R"HTML(
    <script src=library.js></script>
    <iframe src=iframe.html></iframe>
    )HTML");

  // Complete the main frame's library.js.
  library_resource.Complete("");
  base::RunLoop().RunUntilIdle();

  Frame* subframe = GetDocument().GetFrame()->Tree().FirstChild();
  auto* local_subframe = To<LocalFrame>(subframe);

  subresource_filter::testing::TestRulesetPair test_ruleset_pair;
  subresource_filter::testing::TestRulesetCreator ruleset_creator;
  ruleset_creator.CreateRulesetToDisallowURLsWithPathSuffix("library.js",
                                                            &test_ruleset_pair);
  scoped_refptr<const subresource_filter::MemoryMappedRuleset> new_ruleset =
      subresource_filter::MemoryMappedRuleset::CreateAndInitialize(
          subresource_filter::testing::TestRuleset::Open(
              test_ruleset_pair.indexed));

  local_subframe->GetDocument()->Loader()->SetSubresourceFilter(
      CreateSubresourceFilter(new_ruleset));

  // The library script is loaded for a second time, this time in the
  // subframe that treats 'library.js' as an ad suffix.
  SimSubresourceRequest library_resource_for_subframe(
      "https://example.com/library.js", "text/javascript");

  iframe_resource.Complete(R"HTML(
    <script src="library.js"></script>
    )HTML");
  library_resource_for_subframe.Complete("");

  // Verify that library.js is an ad script in the subframe's context but not
  // in the main frame's context.
  EXPECT_TRUE(
      IsKnownAdScript(local_subframe->GetDocument()->GetExecutionContext(),
                      String("https://example.com/library.js")));

  EXPECT_FALSE(IsKnownAdScript(GetDocument().GetExecutionContext(),
                               String("https://example.com/library.js")));
}

TEST_F(AdTrackerSimTest, SameOriginSubframeFromAdScript) {
  SimSubresourceRequest ad_resource("https://example.com/ad_script.js",
                                    "text/javascript");
  SimRequest iframe_resource("https://example.com/iframe.html", "text/html");

  main_resource_->Complete(R"HTML(
    <body></body><script src=ad_script.js></script>
    )HTML");
  ad_resource.Complete(R"SCRIPT(
    var iframe = document.createElement("iframe");
    iframe.src = "iframe.html";
    document.body.appendChild(iframe);
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  iframe_resource.Complete("iframe data");

  auto* subframe =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(subframe->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, SameOriginDocWrittenSubframeFromAdScript) {
  SimSubresourceRequest ad_resource("https://example.com/ad_script.js",
                                    "text/javascript");

  main_resource_->Complete(R"HTML(
    <body></body><script src=ad_script.js></script>
    )HTML");
  ad_resource.Complete(R"SCRIPT(
    var iframe = document.createElement("iframe");
    document.body.appendChild(iframe);
    var iframeDocument = iframe.contentWindow.document;
    iframeDocument.open();
    iframeDocument.write("iframe data");
    iframeDocument.close();
    )SCRIPT");

  // Wait for script to run.
  base::RunLoop().RunUntilIdle();

  auto* subframe =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(subframe->IsFrameCreatedByAdScript());
}

// This test class allows easy running of tests that only differ by whether
// one resource (or a set of resources) is vanilla or an ad.
class AdTrackerVanillaOrAdSimTest : public AdTrackerSimTest,
                                    public ::testing::WithParamInterface<bool> {
 public:
  bool IsAdRun() { return GetParam(); }

  String FlipURLOnAdRun(String vanilla_url) {
    return IsAdRun() ? vanilla_url + "?ad=true" : vanilla_url;
  }
};

TEST_P(AdTrackerVanillaOrAdSimTest, VanillaExternalStylesheetLoadsResources) {
  String vanilla_stylesheet_url = "https://example.com/style.css";
  String font_url = FlipURLOnAdRun("https://example.com/font.woff2");
  String image_url = FlipURLOnAdRun("https://example.com/pixel.png");
  SimSubresourceRequest stylesheet(vanilla_stylesheet_url, "text/css");
  SimSubresourceRequest font(font_url, "font/woff2");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(kPageWithVanillaExternalStylesheet);
  stylesheet.Complete(IsAdRun() ? kStylesheetWithAdResources
                                : kStylesheetWithVanillaResources);

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(font_url);
  ad_tracker_->WaitForSubresource(image_url);

  font.Complete();
  image.Complete();

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_stylesheet_url));
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(image_url), IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, AdExternalStylesheetLoadsResources) {
  String ad_stylesheet_url = "https://example.com/style.css?ad=true";
  String font_url = FlipURLOnAdRun("https://example.com/font.woff2");
  String image_url = FlipURLOnAdRun("https://example.com/pixel.png");
  SimSubresourceRequest stylesheet(ad_stylesheet_url, "text/css");
  SimSubresourceRequest font(font_url, "font/woff2");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(kPageWithAdExternalStylesheet);
  stylesheet.Complete(IsAdRun() ? kStylesheetWithAdResources
                                : kStylesheetWithVanillaResources);

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(font_url);
  ad_tracker_->WaitForSubresource(image_url);

  font.Complete();
  image.Complete();

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_stylesheet_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(font_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

TEST_P(AdTrackerVanillaOrAdSimTest, LinkRelStylesheetAddedByScript) {
  String script_url = FlipURLOnAdRun("https://example.com/script.js");
  String vanilla_stylesheet_url = "https://example.com/style.css";
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest script(script_url, "text/javascript");
  SimSubresourceRequest stylesheet(vanilla_stylesheet_url, "text/css");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdScript
                                     : kPageWithVanillaScript);
  script.Complete(R"SCRIPT(
    let link = document.createElement("link");
    link.rel = "stylesheet";
    link.href = "style.css";
    document.head.appendChild(link);
    )SCRIPT");

  // Wait for script to run.
  ad_tracker_->WaitForSubresource(vanilla_stylesheet_url);

  stylesheet.Complete(kStylesheetWithVanillaResources);

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(script_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_stylesheet_url),
            IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, ExternalStylesheetInFrame) {
  String vanilla_stylesheet_url = "https://example.com/style.css";
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimRequest frame("https://example.com/frame.html", "text/html");
  SimSubresourceRequest stylesheet(vanilla_stylesheet_url, "text/css");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(kPageWithFrame);
  if (IsAdRun()) {
    auto* subframe =
        To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
    SetIsAdFrame(subframe);
  }

  frame.Complete(kPageWithVanillaExternalStylesheet);
  stylesheet.Complete(kStylesheetWithVanillaResources);
  Compositor().BeginFrame();

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_stylesheet_url),
            IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

// Note that we skip fonts as at rules aren't valid in inline CSS.
TEST_P(AdTrackerVanillaOrAdSimTest, InlineCSSSetByScript) {
  String script_url = FlipURLOnAdRun("https://example.com/script.js");
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest script(script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdScript
                                     : kPageWithVanillaScript);
  script.Complete(R"SCRIPT(
    let div = document.getElementsByClassName("test")[0];
    div.style = "background-image: url('pixel.png');";
    )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(script_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

// Regression test: inline style ad tagging is evaluated per `url()` parse
// rather than latched document-wide on `Document::ElementSheet()` or leaked
// through `ElementDataCache`.
TEST_F(AdTrackerSimTest, InlineCSS_EvaluatedPerUrlParse) {
  String parser_bg_url = "https://example.com/parser_bg.png";
  String vanilla_bg_url = "https://example.com/vanilla_bg.png";
  String ad_bg_url = "https://example.com/ad_bg.png";
  String shared_ad_url = "https://example.com/shared_ad.png";
  String shared_vanilla_url = "https://example.com/shared_vanilla.png";
  String shared_imageset_url = "https://example.com/shared_imageset.png";

  SimSubresourceRequest ad_head("https://example.com/ad_head.js?ad=true",
                                "text/javascript");
  SimSubresourceRequest ad_body("https://example.com/ad_body.js?ad=true",
                                "text/javascript");
  SimSubresourceRequest vanilla("https://example.com/vanilla.js",
                                "text/javascript");
  SimSubresourceRequest parser_bg(parser_bg_url, "image/png");
  SimSubresourceRequest vanilla_bg(vanilla_bg_url, "image/png");
  SimSubresourceRequest ad_bg(ad_bg_url, "image/png");
  SimSubresourceRequest shared_ad(shared_ad_url, "image/png");
  SimSubresourceRequest shared_vanilla(shared_vanilla_url, "image/png");
  SimSubresourceRequest shared_imageset(shared_imageset_url, "image/png");

  main_resource_->Write(R"HTML(
    <head>
      <script src="ad_head.js?ad=true"></script>
      <script defer src="ad_body.js?ad=true"></script>
      <script defer src="vanilla.js"></script>
    </head>
  )HTML");
  // 1. Ad script touches `.style` in `<head>` before any body inline style.
  ad_head.Complete("document.createElement('img').style = 'display: none;';");

  // 2. Parser parses a visible `url()` and a hidden `url()` (populating
  //    `ElementDataCache` without fetching).
  main_resource_->Complete(R"HTML(
    <body>
      <div style="background-image: url('parser_bg.png')"></div>
      <div style="display: none">
        <p style="background-image: url('shared_vanilla.png')"></p>
      </div>
      <div id="vanilla_el"></div>
      <div id="ad_el"></div>
      <div id="ad_host"></div>
      <div id="vanilla_host"></div>
    </body>
  )HTML");

  // 3. Ad script sets `.style.backgroundImage`, parses `url()` / `image-set()`
  //    in `display: none` (trying to populate `ElementDataCache` without
  //    fetching), then visibly re-injects the cached `shared_vanilla.png`.
  ad_body.Complete(R"SCRIPT(
    document.getElementById("ad_el").style.backgroundImage = "url('ad_bg.png')";
    const adHost = document.getElementById("ad_host");
    adHost.style.display = "none";
    adHost.innerHTML =
        "<span style=\"background-image: url('shared_ad.png')\"></span>" +
        "<span style=\"background-image: image-set(url('shared_imageset.png') 1x)\"></span>";
    adHost.innerHTML = "";
    adHost.style.display = "block";
    adHost.innerHTML =
        "<p style=\"background-image: url('shared_vanilla.png')\"></p>";
  )SCRIPT");

  // 4. Vanilla script sets `.style.backgroundImage` and visibly injects the
  //    same `shared_ad.png` / `shared_imageset.png` markup.
  vanilla.Complete(R"SCRIPT(
    document.getElementById("vanilla_el").style.backgroundImage =
        "url('vanilla_bg.png')";
    document.getElementById("vanilla_host").innerHTML =
        "<span style=\"background-image: url('shared_ad.png')\"></span>" +
        "<span style=\"background-image: image-set(url('shared_imageset.png') 1x)\"></span>";
  )SCRIPT");

  for (const auto& url :
       {parser_bg_url, vanilla_bg_url, ad_bg_url, shared_vanilla_url,
        shared_ad_url, shared_imageset_url}) {
    ad_tracker_->WaitForSubresource(url);
  }
  parser_bg.Complete();
  vanilla_bg.Complete();
  ad_bg.Complete();
  shared_vanilla.Complete();
  shared_ad.Complete();
  shared_imageset.Complete();

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(parser_bg_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_bg_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(shared_ad_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(shared_imageset_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_bg_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(shared_vanilla_url));
}

// Verifies that inline styles without `url()` never invoke `IsAdScriptInStack`,
// while inline styles with `url()` still query `AdTracker`.
TEST_F(AdTrackerSimTest, InlineCSS_NonUrlStylesSkipStackScan) {
  SimSubresourceRequest ad_head("https://example.com/ad_head.js?ad=true",
                                "text/javascript");
  SimSubresourceRequest ad_non_url("https://example.com/ad_non_url.js?ad=true",
                                   "text/javascript");
  SimSubresourceRequest ad_url("https://example.com/ad_url.js?ad=true",
                               "text/javascript");

  main_resource_->Write(R"HTML(
    <head><script src="ad_head.js?ad=true"></script></head>
  )HTML");
  // Register an ad script so `IsAdScriptInStack` is armed, and init
  // `ElementSheet()`.
  ad_head.Complete("document.createElement('div').style = 'display: none';");
  ad_tracker_->ResetIsAdScriptInStackCallCount();

  // Parser and ad script setting non-URL inline styles (cache miss + hit):
  // 0 stack scans.
  main_resource_->Complete(R"HTML(
    <body>
      <div style="color: red">One</div>
      <div style="color: red">Two</div>
      <div id="host" style="display: none"></div>
      <script defer src="ad_non_url.js?ad=true"></script>
      <script defer src="ad_url.js?ad=true"></script>
    </body>
  )HTML");
  ad_non_url.Complete(R"SCRIPT(
    const host = document.getElementById("host");
    host.innerHTML =
        "<p style='font-weight: bold'>A</p><p style='font-weight: bold'>B</p>";
    const clone = host.firstElementChild.cloneNode(true);
    clone.setAttribute("style", "opacity: 0.5");
    host.appendChild(clone);
  )SCRIPT");
  test::RunPendingTasks();
  EXPECT_EQ(ad_tracker_->is_ad_script_in_stack_call_count(), 0);

  // Ad script setting an inline style with `url()`: queries `AdTracker`.
  ad_url.Complete(R"SCRIPT(
    const div = document.createElement("div");
    div.id = "url_div";
    div.setAttribute("style", "background-image: url('https://example.com/1.png')");
    document.getElementById("host").appendChild(div);
  )SCRIPT");
  test::RunPendingTasks();
  ASSERT_NE(GetDocument().getElementById(AtomicString("url_div")), nullptr);
  EXPECT_GT(ad_tracker_->is_ad_script_in_stack_call_count(), 0);
}

TEST_F(AdTrackerSimTest, StyleTagInMainframe) {
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(kPageWithStyleTagLoadingVanillaResources);

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// This verifies that style tag resources in ad frames are correctly tagged
// according to the heuristic that all requests from an ad frame should also be
// tagged as ads.
TEST_P(AdTrackerVanillaOrAdSimTest, StyleTagInSubframe) {
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimRequest frame("https://example.com/frame.html", "text/html");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(kPageWithFrame);
  if (IsAdRun()) {
    auto* subframe =
        To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
    SetIsAdFrame(subframe);
  }

  frame.Complete(kPageWithStyleTagLoadingVanillaResources);

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, StyleTagAddedByScript) {
  String script_url = FlipURLOnAdRun("https://example.com/script.js");
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest script(script_url, "text/javascript");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdScript
                                     : kPageWithVanillaScript);
  script.Complete(Format(
      R"SCRIPT(
        let style = document.createElement("style");
        let text = document.createTextNode(`{}`);
        style.appendChild(text);
        document.head.appendChild(style);
      )SCRIPT",
      kStylesheetWithVanillaResources));

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(script_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, VanillaImportInStylesheet) {
  String stylesheet_url = FlipURLOnAdRun("https://example.com/style.css");
  String vanilla_imported_stylesheet_url = "https://example.com/imported.css";
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest stylesheet(stylesheet_url, "text/css");
  SimSubresourceRequest imported_stylesheet(vanilla_imported_stylesheet_url,
                                            "text/css");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdExternalStylesheet
                                     : kPageWithVanillaExternalStylesheet);
  stylesheet.Complete(R"CSS(
    @import url(imported.css);
  )CSS");
  imported_stylesheet.Complete(kStylesheetWithVanillaResources);

  // Wait for stylesheets to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(stylesheet_url), IsAdRun());
  EXPECT_EQ(
      ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_imported_stylesheet_url),
      IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, AdImportInStylesheet) {
  String stylesheet_url = FlipURLOnAdRun("https://example.com/style.css");
  String ad_imported_stylesheet_url =
      "https://example.com/imported.css?ad=true";
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest stylesheet(stylesheet_url, "text/css");
  SimSubresourceRequest imported_stylesheet(ad_imported_stylesheet_url,
                                            "text/css");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdExternalStylesheet
                                     : kPageWithVanillaExternalStylesheet);
  stylesheet.Complete(R"CSS(
    @import url(imported.css?ad=true);
  )CSS");
  imported_stylesheet.Complete(kStylesheetWithVanillaResources);

  // Wait for stylesheets to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(stylesheet_url), IsAdRun());
  EXPECT_TRUE(
      ad_tracker_->RequestWithUrlTaggedAsAd(ad_imported_stylesheet_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

TEST_P(AdTrackerVanillaOrAdSimTest, ImageSetInStylesheet) {
  String stylesheet_url = FlipURLOnAdRun("https://example.com/style.css");
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest stylesheet(stylesheet_url, "text/css");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdExternalStylesheet
                                     : kPageWithVanillaExternalStylesheet);

  // The image with the lowest scale factor that is still larger than the
  // device's scale factor is used.
  stylesheet.Complete(R"CSS(
    .test {
      background-image: -webkit-image-set( url("pixel.png") 100x,
                                           url("too_high.png") 999x);
    }
  )CSS");

  // Wait for stylesheet to fetch resource.
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(stylesheet_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

TEST_P(AdTrackerVanillaOrAdSimTest, ConstructableCSSCreatedByScript) {
  String script_url = FlipURLOnAdRun("https://example.com/script.js");
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest script(script_url, "text/javascript");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(IsAdRun() ? kPageWithAdScript
                                     : kPageWithVanillaScript);
  script.Complete(R"SCRIPT(
    const sheet = new CSSStyleSheet();
    sheet.insertRule(`
      @font-face {
        font-family: "Vanilla";
        src: url("font.woff2") format("woff2");
      }`);
    sheet.insertRule(`
      .test {
        font-family: "Vanilla";
        background-image: url("pixel.png");
      }`);
    document.adoptedStyleSheets = [sheet];
  )SCRIPT");

  // Wait for stylesheet to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(script_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url), IsAdRun());
  EXPECT_EQ(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url),
            IsAdRun());
}

// Vanilla resources loaded due to an ad's script's style recalculation
// shouldn't be tagged.
TEST_F(AdTrackerSimTest, StyleRecalcCausedByAdScript) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_stylesheet_url = "https://example.com/style.css";
  String vanilla_font_url = "https://example.com/font.woff2";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest script(ad_script_url, "text/javascript");
  SimSubresourceRequest stylesheet(vanilla_stylesheet_url, "text/css");
  SimSubresourceRequest font(vanilla_font_url, "font/woff2");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <head><link rel="stylesheet" href="style.css">
        <script async src="script.js?ad=true"></script></head>
    <body><div>Test</div></body>
  )HTML");
  stylesheet.Complete(kStylesheetWithVanillaResources);

  Compositor().BeginFrame();
  base::RunLoop().RunUntilIdle();
  // @font-face rules have fetches set up for src descriptors when the font face
  // is initialized in FontFace::InitCSSFontFace(). The fetch is not actually
  // performed, but the AdTracker is notified.
  EXPECT_TRUE(ad_tracker_->UrlHasBeenRequested(vanilla_font_url));
  EXPECT_FALSE(ad_tracker_->UrlHasBeenRequested(vanilla_image_url));

  script.Complete(R"SCRIPT(
    let div = document.getElementsByTagName("div")[0];
    div.className = "test";
  )SCRIPT");

  // Wait for stylesheets to fetch resources.
  ad_tracker_->WaitForSubresource(vanilla_font_url);
  ad_tracker_->WaitForSubresource(vanilla_image_url);

  font.Complete();
  image.Complete();

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_stylesheet_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_font_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// A dynamically added script with no src is still tagged as an ad if created
// by an ad script.
TEST_F(AdTrackerSimTest, DynamicallyAddedScriptNoSrc_StillTagged) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
        <script src="script.js"></script></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    let script = document.createElement("script");
    let text = document.createTextNode(
        "function getImage() { fetch('pixel.png'); }");
    script.appendChild(text);
    document.body.appendChild(script);
  )SCRIPT");

  // Fetch a resource using the function defined by dynamically added ad script.
  vanilla_script.Complete(R"SCRIPT(
    getImage();
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// A dynamically added script with no src isn't tagged as an ad if not created
// by an ad script, even if it's later used by an ad script.
TEST_F(AdTrackerSimTest,
       DynamicallyAddedScriptNoSrc_NotTaggedBasedOnUseByAdScript) {
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script2_url = "https://example.com/script2.js";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script2(vanilla_script2_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js"></script>
        <script src="script.js?ad=true"></script>
        <script src="script2.js"></script></body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    let script = document.createElement("script");
    let text = document.createTextNode(
        "function doNothing() {} " +
        "function getImage() { fetch('pixel.png'); }");
    script.appendChild(text);
    document.body.appendChild(script);
  )SCRIPT");

  ad_script.Complete(R"SCRIPT(
    doNothing();
  )SCRIPT");

  vanilla_script2.Complete(R"SCRIPT(
    getImage();
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script2_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

TEST_F(AdTrackerSimTest, VanillaModuleScript_ResourceNotTagged) {
  String vanilla_script_url = "https://example.com/script.js";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <head><script type="module" src="script.js"></script></head>
    <body><div>Test</div></body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    fetch('pixel.png');
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

TEST_F(AdTrackerSimTest, AdModuleScript_ResourceTagged) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <head><script type="module" src="script.js?ad=true"></script></head>
    <body><div>Test</div></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    fetch('pixel.png');
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// A resource fetched with ad script at top of stack is still tagged as an ad
// when the ad script defines a sourceURL.
TEST_F(AdTrackerSimTest, AdScriptWithSourceURLAtTopOfStack_StillTagged) {
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <head><script src="script.js?ad=true"></script>
          <script src="script.js"></script></head>
    <body><div>Test</div></body>
  )HTML");

  // We don't directly fetch in ad script as we aim to test ScriptAtTopOfStack()
  // not WillExecuteScript().
  ad_script.Complete(R"SCRIPT(
    function getImage() { fetch('pixel.png'); }
    //# sourceURL=source.js
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    getImage();
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// A dynamically added script with no src is still tagged as an ad if created
// by an ad script even if it defines a sourceURL.
TEST_F(AdTrackerSimTest, InlineAdScriptWithSourceURLAtTopOfStack_StillTagged) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  String vanilla_image_url = "https://example.com/pixel.png";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(vanilla_image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
        <script src="script.js"></script></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    let script = document.createElement("script");
    let text = document.createTextNode(
        "function getImage() { fetch('pixel.png'); } \n"
        + "//# sourceURL=source.js");
    script.appendChild(text);
    document.body.appendChild(script);
  )SCRIPT");

  // Fetch a resource using the function defined by dynamically added ad script.
  vanilla_script.Complete(R"SCRIPT(
    getImage();
  )SCRIPT");

  ad_tracker_->WaitForSubresource(vanilla_image_url);

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_image_url));
}

// Tests that ad-script calling an inline script does not re-tag the inline
// script as an ad.
TEST_F(AdTrackerSimTest, InlineAdScriptOnlyTaggedWhenFirstRun) {
  String add_inline_url = "https://example.com/add_inline.js";
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String script3_url = "https://example.com/script3.js";
  String script4_url = "https://example.com/script4.js";

  SimSubresourceRequest add_inline(add_inline_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest script3(script3_url, "text/javascript");
  SimSubresourceRequest script4(script4_url, "text/javascript");

  // Load the main frame, which loads three scripts.
  // 1. add_inline: creates some dynamically added inline script.
  // 2. ad_script: calls one of the inline functions which fetches a script.
  // 3. vanilla_script: calls the other inline function which fetches a script.
  // The result of (2) should be tagged as an ad but not (3).
  main_resource_->Complete(R"HTML(
    <body>
      <script src="add_inline.js"></script>
      // Ad script calls a function in the inline script.
      <script src="script.js?ad=true"></script>
      // Vanilla script calls a function in the inline script to fetch an image.
      <script src="script.js"></script>
      </body>
  )HTML");

  // Creates some inline script with 2 methods that can be called.
  add_inline.Complete(R"SCRIPT(
    let script = document.createElement("script");
    script.textContent = `
        function loadScript3() {
          let script = document.createElement("script");
          script.src = "script3.js";
          document.body.appendChild(script);
        }

        function loadScript4() {
          let script = document.createElement("script");
          script.src = "script4.js";
          document.body.appendChild(script);
        }`
    document.body.appendChild(script);
  )SCRIPT");

  // Ad script loads and calls one of the inline script's vanilla functions.
  // This should not retag the inline script as an ad script. The script is run
  // asynchronously to cause the inline script to be executed directly from
  // blink.
  ad_script.Complete("setTimeout(loadScript3, 0);");
  ad_tracker_->WaitForSubresource(script3_url);
  script3.Complete();

  // Vanilla code now calls the inline script's other function to fetch an
  // image, said image should not be tagged as an ad.
  vanilla_script.Complete("loadScript4();");
  base::RunLoop().RunUntilIdle();
  script4.Complete();

  ad_tracker_->WaitForSubresource(script4_url);
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(script3_url));

  // This is what we're really testing.
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(script4_url));
}

// Tests that when the script at the top of the stack is an ad script,
// `IsAdScriptInStack` correctly identifies it and returns the expected
// `AdScriptIdentifier`.
TEST_F(AdTrackerSimTest, AdScriptAncestry_AdScriptAtTopOfStack) {
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String ad_document_url = "https://example.com/ad_document.html";

  // Load an ad script and a vanilla script. The vanilla script calls a
  // function on the ad script which creates an ad iframe. The ad script is at
  // top of stack when it creates the frame and IsAdScriptInStack should return
  // the script id, verify that they look right.
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    function createIframe() {
      frame = document.createElement("iframe");
      frame.src = "ad_document.html";
      document.body.appendChild(frame);
    }
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    createIframe();
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Verify frame was tagged as an ad.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());

  // Verify that IsAdScriptInStack() returned the right script information.
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_GT(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0].id.value(),
            0);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Non-ad script at the top of the stack should not be tagged as ad related,
// even if the async stack suggests otherwise.
TEST_F(AdTrackerSimTest, AdScriptAncestry_AdScriptAtTopOfAsyncStack) {
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String ad_document_url = "https://example.com/ad_document.html";

  // Load an ad script and a vanilla script. The vanilla script calls a
  // function on the ad script which asynchronously calls a function on the
  // vanilla script to create an ad iframe. The ad script is at top of async
  // stack when it creates the frame.
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    function createIframeAsync() {
      setTimeout(() => {
        createIframe();
      });
    }
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    function createIframe() {
      frame = document.createElement("iframe");
      frame.src = "ad_document.html";
      document.body.appendChild(frame);
    }

    createIframeAsync();
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Verify frame was not tagged as an ad.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Non-ad script at the top of the stack should not be tagged as ad related,
// even if the sync stack suggests otherwise.
TEST_F(AdTrackerSimTest, AdScriptAncestry_AdScriptAtBottomOfSyncStack) {
  String vanilla_script_url = "https://example.com/script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String ad_document_url = "https://example.com/ad_document.html";

  // Load an ad script and a vanilla script. The ad script synchronously calls
  // the non-ad script. The ad script is at the bottom of the synchronous stack
  // when it creates the frame.
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js"></script>
          <script src="script.js?ad=true"></script></body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    function createIframe() {
      frame = document.createElement("iframe");
      frame.src = "ad_document.html";
      document.body.appendChild(frame);
    }

  )SCRIPT");

  ad_script.Complete(R"SCRIPT(
    createIframe();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Verify frame was not tagged as an ad.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests a scenario where a non-subresource-filter-flagged script redirects to a
// subresource-filter-flagged URL, and this script creates an iframe.
//
// This test specifically verifies the *current* behavior affected by
// crbug.com/417756984. Due to this bug, the ad-tagging decision for the
// iframe is incorrectly based on the script's *initial*
// non-subresource-filter-flagged URL. Consequently, this test expects the
// iframe to NOT be ad-tagged.
//
// Once the bug is fixed, the iframe should be ad-tagged, and its ad script
// ancestry should contain one script.
TEST_F(
    AdTrackerSimTest,
    AdScriptAncestry_ScriptRedirectedFromNonFilterlistedUrlToFilterlistedUrl) {
  String ad_script_url = "https://example.com/script.js?ad=true";

  SimRequest::Params params;
  params.redirect_url = ad_script_url;

  String redirect_from_script_url =
      "https://example.com/redirect-from-script.js";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. A script (redirect_from_script_url) is loaded directly in the main
  //    frame.
  // 2. This script gets redirected to a subresource-filter-flagged URL
  //    (ad_script_url).
  // 3. The script (ad_script_url) then creates an iframe (child_frame).
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest redirect_from_script(redirect_from_script_url,
                                             "text/javascript", params);

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="https://example.com/redirect-from-script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document.html';
    document.body.appendChild(iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Current behavior (due to crbug.com/417756984):
  // The frame is NOT ad-tagged, as the ad-tagging decision is incorrectly based
  // on the creation script's initial URL.
  //
  // Expected behavior (post-fix):
  // The frame is ad-tagged, as its creation script's final URL matches the
  // filterlist.
  //
  // TODO: Update the expectations once the bug is fixed.
  // EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
  // EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(),
  //           1u);
  // EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry().root_script_filterlist_rule.ToString())),
  //           "ad=true|");
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 0u);
  EXPECT_FALSE(ad_tracker_->last_ad_script_ancestry()
                   .root_script_filterlist_rule.IsValid());

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(redirect_from_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests a scenario where a subresource-filter-flagged script redirects to a
// non-subresource-filter-flagged URL, and then a new script with the same
// non-filterlisted URL is loaded and creates an iframe.

// This test expects the iframe to be ad-tagged AND have an associated filter
// rule inherited from the redirect chain.
TEST_F(
    AdTrackerSimTest,
    AdScriptAncestry_RedirectedNonFilterlistedUrlEncounteredAgainAsInitialUrl) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String trigger_script_url = "https://example.com/trigger-script.js";

  SimRequest::Params params;
  params.redirect_url = vanilla_script_url;

  String redirect_from_script_url =
      "https://example.com/redirect-from-script.js?ad=true";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. An ad script (redirect_from_script_url) is loaded directly in the main
  //    frame.
  // 2. This script gets redirected to a non-subresource-filter-flagged URL
  //    (vanilla_script_url).
  // 3. The non-filterlisted script (vanilla_script_url) is loaded again in the
  //    main frame, this time directly without any redirect.
  // 4. The script (vanilla_script_url) then creates an iframe (child_frame).
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest trigger_script(trigger_script_url, "text/javascript");
  SimSubresourceRequest redirect_from_script(redirect_from_script_url,
                                             "text/javascript", params);

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="https://example.com/redirect-from-script.js?ad=true"></script>
      <script src="https://example.com/trigger-script.js"></script>
    </body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    // Empty
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  SimSubresourceRequest vanilla_script_second_load(vanilla_script_url,
                                                   "text/javascript");

  trigger_script.Complete(R"SCRIPT(
    let script = document.createElement("script");
    script.src = 'vanilla-script.js';
    document.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  vanilla_script_second_load.Complete(R"SCRIPT(
    let frame = document.createElement("iframe");
    frame.src = "ad_document.html";
    document.body.appendChild(frame);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // The frame is ad-tagged. Its ad script ancestry contains one script and
  // a valid filterlist rule inherited from the redirect chain.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(redirect_from_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(trigger_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests a scenario where a subresource-filter-flagged script redirects to a
// different subresource-filter-flagged URL, and this script creates an iframe.
//
// The iframe should be ad-tagged. Its ad script ancestry should contain one
// script, with the filterlist rule attributed to the initial URL.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_ScriptRedirectedToDifferentFilterlistedUrl) {
  String ad_script_url = "https://example.com/script.js?ad=true";

  SimRequest::Params params;
  params.redirect_url = ad_script_url;

  String redirect_from_ad_script_url =
      "https://example.com/redirect_from_ad_script.js";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. A subresource-filter-flagged script (redirect_from_ad_script_url) is
  //    loaded directly in the main frame.
  // 2. This script gets redirected to a different subresource-filter-flagged
  //    URL (ad_script_url).
  // 3. The script (ad_script_url) then creates an iframe (child_frame).
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest redirect_from_ad_script(redirect_from_ad_script_url,
                                                "text/javascript", params);

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="https://example.com/redirect_from_ad_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document.html';
    document.body.appendChild(iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // The frame is ad-tagged. Its ad script ancestry contains one script, with
  // the filterlist rule attributed to the initial URL.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad_script.js|");

  EXPECT_TRUE(
      ad_tracker_->RequestWithUrlTaggedAsAd(redirect_from_ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests that `IsAdScriptInStack` returns the correct ad script ancestry when
// the final ad frame is created through script execution originating from an
// initial subresource-filter-flagged ad script. The stack ad script for this
// iframe is tagged because the initial ad script is present at the bottom of
// the creation stack.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_TransitiveScriptTaggedDueToBottomOfStackMatch) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script creates an iframe (child_frame1).
  // 3. The ad script also loads a vanilla script (vanilla_script_url).
  // 4. The vanilla script (vanilla_script_url) creates another iframe
  //    (child_frame2).
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document1.html';
    document.body.appendChild(iframe);

    const script = document.createElement('script');
    script.src = 'vanilla-script.js';
    document.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame1, there is one ad script in the ancestry (the initiating
  // subresource-filter-flagged script).
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  vanilla_script.Complete(R"SCRIPT(
    const iframe2 = document.createElement('iframe');
    iframe2.src = 'ad_document2.html';
    document.body.appendChild(iframe2);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there are two ad scripts in the ancestry. The source ad
  // script should match the one captured during the creation of child_frame1.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame1_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
}

// Tests that `IsAdScriptInStack` returns the correct ad script ancestry when
// the final ad frame is created through script execution originating from an
// initial subresource-filter-flagged ad script. The stack ad script for this
// iframe is tagged because the initial ad script is present at the top of the
// creation stack.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_TransitiveScriptTaggedDueToTopOfStackMatch) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String trigger_script_url = "https://example.com/trigger-script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script creates an iframe (child_frame1).
  // 3. The ad script also defines a function `createScript()`.
  // 4. A trigger script (trigger_script_url) is loaded directly in the main
  //    frame, which invokes `createScript()` to create a vanilla script
  //    (vanilla_script_url).
  // 5. The vanilla script (vanilla_script_url) creates another iframe
  //    (child_frame2).
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest trigger_script(trigger_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
      <script src="trigger-script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document1.html';
    document.body.appendChild(iframe);

    function createScript() {
      const script = document.createElement('script');
      script.src = 'vanilla-script.js';
      document.body.appendChild(script);
    }
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame1, there is one ad script in the ancestry (the initiating
  // subresource-filter-flagged script).
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  trigger_script.Complete(R"SCRIPT(
    createScript();
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  vanilla_script.Complete(R"SCRIPT(
    const iframe2 = document.createElement('iframe');
    iframe2.src = 'ad_document2.html';
    document.body.appendChild(iframe2);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there are two ad scripts in the ancestry. The source ad
  // script should match the one captured during the creation of child_frame1.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame1_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
}

TEST_F(AdTrackerSimTest, SelectivePermissionsInterventionOn) {
  ScopedSelectivePermissionsInterventionForTest feature(true);

  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
     navigator.geolocation.getCurrentPosition(() => {}, () => {console.log("Failed")});
  )SCRIPT");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return ConsoleMessages().size() == 2; }));
  EXPECT_TRUE(ConsoleMessages()[0].starts_with(
      "Permissions policy violation: Geolocation"));
  EXPECT_EQ("Failed", ConsoleMessages()[1]);
}

TEST_F(AdTrackerSimTest, SelectivePermissionsInterventionOff) {
  ScopedSelectivePermissionsInterventionForTest feature(false);

  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    navigator.geolocation.getCurrentPosition(() => {console.log("Success")}, () => {console.log("Failed")});
  )SCRIPT");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return ConsoleMessages().size() == 1; }));

  // It still fails in this environment, but not because of permission policy.
  EXPECT_EQ("Failed", ConsoleMessages()[0]);
}

// Tests that `IsAdScriptInStack` returns the correct ad script ancestry when
// the final ad frame is created through inline script execution originating
// from an initial subresource-filter-flagged ad script.
TEST_F(AdTrackerSimTest, AdScriptAncestry_TransitiveInlineScript) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String trigger_script_url = "https://example.com/trigger-script.js";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script creates an iframe (child_frame1).
  // 3. The ad script also loads a inline script that defines a function
  //    (createIframe()) to create an ad iframe.
  // 4. A trigger script (trigger_script_url) is loaded directly in the main
  //    frame, which invokes createIframe().
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest trigger_script(trigger_script_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
      <script src="trigger-script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document1.html';
    document.body.appendChild(iframe);

    const inlineScript = `
      function createIframe() {
        const iframe2 = document.createElement('iframe');
        iframe2.src = 'ad_document2.html';
        document.body.appendChild(iframe2);
      }
    `;

    const script = document.createElement('script');
    script.textContent = inlineScript;
    document.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame1, there is one ad script in the ancestry (the initiating
  // subresource-filter-flagged script).
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  trigger_script.Complete(R"SCRIPT(
    createIframe();
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there are two ad scripts in the ancestry. The source ad
  // script should match the one captured during the creation of child_frame1.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame1_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(trigger_script_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
}

// Tests that an inlined module script created by an ad script is correctly
// identified as ad related.
TEST_F(AdTrackerSimTest, AsyncInlineScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script creates a inline module script.
  // 3. The inline module script loads asynchronously, but should still
  //    be detected as an ad.
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const script = document.createElement('script');
    script.type = "module";
    script.innerText =  `
          const iframe = document.createElement('iframe');
          iframe.src = 'ad_document.html';
          document.body.appendChild(iframe);
    `;
    document.body.appendChild(script);
  )SCRIPT");

  // Wait for the document load.
  ad_document.Complete("<html>Hello world!</html>");

  // The frame should be ad-tagged.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

// Tests that `IsAdScriptInStack` returns the correct ad script ancestry when
// the final ad frame is created through multiple levels of asynchronous script
// execution originating from an initial subresource-filter-flagged ad script.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_TransitiveScript_MultipleLevelsAndAsync) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String vanilla_script2_url = "https://example.com/vanilla-script2.js";
  String ad_script_url = "https://example.com/ad_script.js";
  String ad_script2_url = "https://example.com/script2.js?ad=true";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";
  String ad_document3_url = "https://example.com/ad_document3.html";
  String ad_document4_url = "https://example.com/ad_document4.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script creates an iframe (child_frame1), and asynchronously
  //    loads an ad script (ad_script2_url).
  // 3. The new ad script creates an iframe (child_frame2), and asynchronously
  //    loads a vanilla script (vanilla_script_url).
  // 4. The vanilla script creates an iframe (child_frame3), and asynchronously
  //    loads another vanilla script (vanilla_script2_url).
  // 5. The new vanilla script asynchronously creates another iframe
  //    (child_frame4).
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script2(vanilla_script2_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest ad_script2(ad_script2_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");
  SimRequest ad_document3(ad_document3_url, "text/html");
  SimRequest ad_document4(ad_document4_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    setTimeout(() => {
      const script = document.createElement('script');
      script.src = 'script2.js?ad=true';
      document.body.appendChild(script);
    });

    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document1.html';
    document.body.appendChild(iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame1, there is one ad script in the ancestry (script.js).
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad_script.js|");
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  ad_script2.Complete(R"SCRIPT(
    setTimeout(() => {
      const script = document.createElement('script');
      script.src = 'vanilla-script.js';
      document.body.appendChild(script);
    });

    const iframe2 = document.createElement('iframe');
    iframe2.src = 'ad_document2.html';
    document.body.appendChild(iframe2);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there is one ad script in the ancestry (script2.js).
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");
  auto frame2_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];
  EXPECT_NE(frame1_stack_ad_script, frame2_stack_ad_script);

  vanilla_script.Complete(R"SCRIPT(
    setTimeout(() => {
      const script = document.createElement('script');
      script.src = 'vanilla-script2.js';
      document.body.appendChild(script);
    });

    const iframe3 = document.createElement('iframe');
    iframe3.src = 'ad_document3.html';
    document.body.appendChild(iframe3);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame3, there are two ad scripts in the ancestry. The source ad
  // script should match the one captured during the creation of child_frame2
  // (script2.js). This is the nearest subresource-filter-flagged script in
  // vanilla-script.js's creation ancestry.
  auto* child_frame3 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/2));
  EXPECT_TRUE(child_frame3->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame2_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");
  auto frame3_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  vanilla_script2.Complete(R"SCRIPT(
    setTimeout(() => {
      const iframe4 = document.createElement('iframe');
      iframe4.src = 'ad_document4.html';
      document.body.appendChild(iframe4);
    });
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame4, there are three ad scripts in the ancestry:
  // - The source ad script should match the one captured during the creation of
  //   child_frame2 (script2.js). This is the nearest
  //   subresource-filter-flagged script in vanilla-script.js's creation
  //   ancestry.
  // - The next script down the ancestry should match the one captured during
  //   the creation of child_frame3 (vanilla-script.js). This is the direct
  //   ancestor script of vanilla-script2.js.
  auto* child_frame4 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/3));
  EXPECT_TRUE(child_frame4->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 3u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[2]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame3_stack_ad_script);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[2],
            frame2_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script2_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script2_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
  ad_document3.Complete("<body></body>");
  ad_document4.Complete("<body></body>");
}

// Tests a scenario where a transitively added, subresource-filter-flagged
// script redirects to a non-subresource-filter-flagged URL, and this script
// creates an iframe. No further ancestor attribution is required, because the
// resource request itself made the URL ad-tagged. `IsAdScriptInStack` should
// return just one script.
TEST_F(
    AdTrackerSimTest,
    AdScriptAncestry_TransitiveScriptRedirectedFromFilterlistedUrlToNonFilterlistedUrl) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";

  SimRequest::Params params;
  params.redirect_url = vanilla_script_url;

  String redirect_from_script_url =
      "https://example.com/redirect-from-script.js?ad=true";
  String ad_script_url = "https://example.com/ad_script.js";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script loads another ad script (redirect_from_script_url), which
  //    gets redirected to a non-subresource-filter-flagged URL
  //    (vanilla_script_url).
  // 3. The vanilla script (vanilla_script_url) creates an iframe (child_frame).
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest redirect_from_script(redirect_from_script_url,
                                             "text/javascript", params);

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const script = document.createElement('script');
    script.src = 'redirect-from-script.js?ad=true';
    document.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  vanilla_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document.html';
    document.body.appendChild(iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // There is one ad script in the ancestry. The resource request's initial
  // ad-tagged status propagates to the final URL after the redirect, so the
  // script does not require further ancestor attribution.
  //
  // Note: due to crbug.com/417756984, the real reason for this 'one script'
  // outcome is because the ancestor attribution decision is erroneously
  // dictated only by the script's initial, filterlisted URL. Coincidentally,
  // this bug's outcome aligns with the intended behavior for this specific
  // scenario.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(redirect_from_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests a scenario where a transitively added, non-subresource-filter-flagged
// script redirects to a subresource-filter-flagged URL, and this script creates
// an iframe.
//
// This test specifically verifies the *current* behavior affected by
// crbug.com/417756984. Due to this bug, the ad script ancestor decision is
// incorrectly based on the script's *initial* non-subresource-filter-flagged
// URL. This results in ancestor attribution, and the frame's creation ad script
// ancestry includes two scripts.
//
// Once the bug is fixed, the frame's creation ad script ancestry should contain
// one script. Ancestor attribution should not occur for the redirecting script
// because its final URL matches the filterlist.
TEST_F(
    AdTrackerSimTest,
    AdScriptAncestry_TransitiveScriptRedirectedFromNonFilterlistedUrlToFilterlistedUrl) {
  String final_ad_script_url = "https://example.com/script.js?ad=true";

  SimRequest::Params params;
  params.redirect_url = final_ad_script_url;

  String redirect_from_script_url =
      "https://example.com/redirect-from-script.js";
  String ad_script_url = "https://example.com/ad_script.js";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded directly in the main frame.
  // 2. This ad script loads another script (redirect_from_script_url), which
  //    gets redirected to a subresource-filter-flagged URL
  //    (final_ad_script_url).
  // 3. The final script (final_ad_script_url) creates an iframe (child_frame).
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest final_ad_script(final_ad_script_url, "text/javascript");
  SimSubresourceRequest redirect_from_script(redirect_from_script_url,
                                             "text/javascript", params);

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const script = document.createElement('script');
    script.src = 'redirect-from-script.js';
    document.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  final_ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document.html';
    document.body.appendChild(iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Current behavior (due to crbug.com/417756984):
  // There are two ad scripts in the ancestry. Ancestor attribution occurs
  // because the decision is erroneously dictated by the script's initial,
  // non-filterlisted URL.
  //
  // Expected behavior (post-fix):
  // The frame's creation ad script ancestry contains one script. Ancestor
  // attribution does not occur because the transitive script's final URL
  // matches the filterlist.
  //
  // TODO: Update expectations once the bug is fixed.
  // EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(),
  //           1u);
  // EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry().root_script_filterlist_rule.ToString()),
  //           "ad=true|");
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad_script.js|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(redirect_from_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(final_ad_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests a scenario where the same vanilla script is loaded from two different
// ancestor ad scripts. The vanilla script is designed to create an ad iframe
// only on its second execution.
//
// Expectation: The ancestor ad script attributed to the final iframe is the
// *first* ad script that loaded the vanilla script. This verifies that the
// ancestor ad script is associated with the vanilla script upon its initial
// load and persists across subsequent loads from different ad scripts.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_SameTransitiveScriptLoadedFromDifferentAncestors) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String ad_script1_url = "https://example.com/ad_script.js";
  String ad_script2_url = "https://example.com/script2.js?ad=true";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";
  String ad_document3_url = "https://example.com/ad_document3.html";

  // Scenario:
  // 1. An ad script (ad_script1_url) is loaded directly in the main frame.
  // 2. This ad script creates an iframe (child_frame1).
  // 3. The ad script also loads a vanilla script (vanilla_script_url).
  // 4. A second ad script (ad_script2_url) is loaded directly in the main
  //    frame.
  // 5. This second ad script creates an iframe (child_frame2).
  // 6. This second ad script also loads the same vanilla script
  //    (vanilla_script_url).
  // 7. The vanilla script, in this second load, creates an iframe
  //    (child_frame3).
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script1(ad_script1_url, "text/javascript");
  SimSubresourceRequest ad_script2(ad_script2_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");
  SimRequest ad_document3(ad_document3_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script>
        let vanillaScriptLoadCount = 0;
      </script>
      <script src="ad_script.js"></script>
      <script src="script2.js?ad=true"></script>
    </body>
  )HTML");

  ad_script1.Complete(R"SCRIPT(
    const iframe1 = document.createElement('iframe');
    iframe1.src = 'ad_document1.html';
    document.body.appendChild(iframe1);

    const script1 = document.createElement('script');
    script1.src = 'vanilla-script.js';
    document.body.appendChild(script1);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame1, there is one ad script in the ancestry (`ad_script1`).
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad_script.js|");
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  ad_script2.Complete(R"SCRIPT(
    const iframe2 = document.createElement('iframe');
    iframe2.src = 'ad_document2.html';
    document.body.appendChild(iframe2);

    const script2 = document.createElement('script');
    script2.src = 'vanilla-script.js';
    document.body.appendChild(script2);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there is one ad script in the ancestry (`ad_script2`).
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto frame2_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  EXPECT_NE(frame1_stack_ad_script, frame2_stack_ad_script);

  vanilla_script.Complete(R"SCRIPT(
    vanillaScriptLoadCount += 1;

    if (vanillaScriptLoadCount > 1) {
      const iframe3 = document.createElement('iframe');
      iframe3.src = 'ad_document3.html';
      document.body.appendChild(iframe3);
    }
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame3, the source ad script should be the one that *first*
  // loaded this `vanilla_script` (`ad_script1`).
  auto* child_frame3 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/2));
  EXPECT_TRUE(child_frame3->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            frame1_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad_script.js|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script1_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script2_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
  ad_document3.Complete("<body></body>");
}

// Tests that `IsAdScriptInStack` returns the correct ad script ancestry when
// the originating ad script executes in a different browsing context than the
// final ad frame's creation.
TEST_F(AdTrackerSimTest, AdScriptAncestry_TrackedAcrossContexts) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String ad_script_url = "https://example.com/script.js?ad=true";

  String vanilla_document_url = "https://example.com/vanilla_document.html";
  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";

  // Scenario:
  // 1. A child frame (vanilla_document_url) is embedded in the main frame.
  // 2. An ad script (ad_script_url) is loaded within the child frame.
  // 3. The ad script creates a nested ad iframe (ad_document1_url).
  // 4. The ad script also injects a vanilla script (vanilla_script_url) into
  //    the parent (main) frame's context.
  // 5. This injected non-ad script then creates another ad iframe
  //    (ad_document2_url) in the main frame.
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  SimRequest vanilla_document(vanilla_document_url, "text/html");
  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <iframe src="vanilla_document.html"></iframe>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  // child_frame1 is not an ad frame.
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame1->IsFrameCreatedByAdScript());

  child_frame1->GetDocument()->Loader()->SetSubresourceFilter(
      CreateSubresourceFilter(ruleset_));

  vanilla_document.Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = 'ad_document1.html';
    document.body.appendChild(iframe);

    const parentWindow = window.parent;
    const parentDocument = parentWindow.document;

    const script = document.createElement('script');
    script.src = 'vanilla-script.js';
    parentDocument.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For nested_frame, there is one ad script in the ancestry (`ad_script`).
  auto* nested_frame = To<LocalFrame>(child_frame1->Tree().FirstChild());
  EXPECT_TRUE(nested_frame->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto nested_frame_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  vanilla_script.Complete(R"SCRIPT(
    const ad_iframe = document.createElement('iframe');
    ad_iframe.src = 'ad_document2.html';
    document.body.appendChild(ad_iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there are two ad scripts in the ancestry. The source ad
  // script should match the one captured during the creation of nested_frame.
  // This confirms that the ancestry tracking mechanism spans across browsing
  // context boundaries.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain[1],
            nested_frame_stack_ad_script);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "ad=true|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document1.Complete("<body></body>");
  ad_document2.Complete("<body></body>");
}

// Verifies that when a non-ad script instructs an ad context (created by ad
// script) to asynchronously create an iframe, that new iframe will be correctly
// identified as not an ad since it's 1p script running more 1p script.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_AdFrameScriptedToAsynchronouslyCreateIframe) {
  String ad_script_url = "https://example.com/ad_script.js";
  String trigger_script_url = "https://example.com/trigger-script.js";

  String ad_document1_url = "https://example.com/ad_document1.html";
  String ad_document2_url = "https://example.com/ad_document2.html";

  // Scenario:
  // 1. An ad script (ad_script_url) is loaded within the main frame and creates
  //    a child iframe (ad_document1_url).
  // 2. Another script (trigger_script_url) is loaded within the main frame. It
  //    is scripting the child ad frame to asynchronously create another ad
  //    iframe (ad_document2_url) in the main frame.
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest trigger_script(trigger_script_url, "text/javascript");

  SimRequest ad_document1(ad_document1_url, "text/html");
  SimRequest ad_document2(ad_document2_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js"></script>
      <script src="trigger-script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const ad_iframe1 = document.createElement('iframe');
    ad_iframe1.src = 'ad_document1.html';
    document.body.appendChild(ad_iframe1);
  )SCRIPT");

  ad_document1.Complete(R"HTML(
    <body>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_TRUE(child_frame1->IsFrameCreatedByAdScript());
  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 1u);
  auto frame1_stack_ad_script =
      ad_tracker_->last_ad_script_ancestry().ancestry_chain[0];

  // This emulates the SubresourceFilterAgent's tagging.
  SetIsAdFrame(child_frame1);

  trigger_script.Complete(R"SCRIPT(
    const iframe = document.querySelector('iframe');
    iframe.contentWindow.setTimeout(() => {
      const ad_iframe2 = document.createElement('iframe');
      ad_iframe2.src = 'ad_document2.html';
      document.body.appendChild(ad_iframe2);
    });
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // child_frame2 is not an ad frame. While the asynchronous setTimeout callback
  // is ad-related, it's ultimately 1p context running 1p script in the 1p
  // context.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_FALSE(child_frame2->IsFrameCreatedByAdScript());

  // Clean up for SimTest expectations.
  ad_document2.Complete("<body></body>");
}

// Test the scenario where a non-ad script instructs an ad context (flagged
// directly by subresource filter) to asynchronously create a script. Expect no
// crashing. This is a regression test for https://crbug.com/421164512.
TEST_F(AdTrackerSimTest,
       FilterlistedAdFrameScriptedToAsynchronouslyCreateScript) {
  String trigger_script_url = "https://example.com/trigger-script.js";

  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. A child ad frame (ad_document_url) is embedded in the main frame.
  // 2. Another script (trigger_script_url) is loaded within the main frame. It
  //    is scripting the child ad frame to asynchronously create another inline
  //    script in the main frame.
  SimSubresourceRequest trigger_script(trigger_script_url, "text/javascript");

  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <iframe src="ad_document.html"></iframe>
      <script src="trigger-script.js"></script>
    </body>
  )HTML");

  ad_document.Complete(R"HTML(
    <body>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  // This emulates the SubresourceFilterAgent's tagging, indicating this frame
  // is an ad frame due to direct filterlist matching.
  SetIsAdFrame(child_frame, /*created_by_ad_script=*/false);

  trigger_script.Complete(R"SCRIPT(
    const iframe = document.querySelector('iframe');
    iframe.contentWindow.setTimeout(() => {
      const script = document.createElement('script');
      script.textContent = `
        // Some random comment to make this script non-trivial
      `;
      document.body.appendChild(script);
    });
  )SCRIPT");
  base::RunLoop().RunUntilIdle();
}

// Tests that `IsAdScriptInStack` returns the correct filterlist rule even when
// the originating document's ruleset is updated.
TEST_F(AdTrackerSimTest, AdScriptAncestry_RulesetInOriginatingDocumentUpdated) {
  String vanilla_script_url = "https://example.com/vanilla-script.js";
  String ad_script_url = "https://example.com/library.js";

  String vanilla_document_url = "https://example.com/vanilla_document.html";
  String ad_document_url = "https://example.com/ad_document.html";

  // Scenario:
  // 1. A child frame (vanilla_document_url) is embedded in the main frame.
  // 2. An ad script (ad_script_url) is loaded within the child frame.
  // 3. The ad script injects a vanilla script (vanilla_script_url) into
  //    the parent (main) frame's context.
  // 4. The ruleset in the child frame is updated.
  // 5. This injected non-ad script then creates an ad iframe (ad_document_url)
  //    in the main frame.
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  SimRequest vanilla_document(vanilla_document_url, "text/html");
  SimRequest ad_document(ad_document_url, "text/html");

  main_resource_->Complete(R"HTML(
    <body>
      <iframe src="vanilla_document.html"></iframe>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  // child_frame1 is not an ad frame.
  auto* child_frame1 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  EXPECT_FALSE(child_frame1->IsFrameCreatedByAdScript());

  {
    subresource_filter::testing::TestRulesetPair test_ruleset_pair;
    subresource_filter::testing::TestRulesetCreator ruleset_creator;
    ruleset_creator.CreateRulesetToDisallowURLsWithPathSuffix(
        "library.js", &test_ruleset_pair);
    scoped_refptr<const subresource_filter::MemoryMappedRuleset>
        child1_ruleset =
            subresource_filter::MemoryMappedRuleset::CreateAndInitialize(
                subresource_filter::testing::TestRuleset::Open(
                    test_ruleset_pair.indexed));

    child_frame1->GetDocument()->Loader()->SetSubresourceFilter(
        CreateSubresourceFilter(std::move(child1_ruleset)));
  }

  vanilla_document.Complete(R"HTML(
    <body>
      <script src="library.js"></script>
    </body>
  )HTML");
  base::RunLoop().RunUntilIdle();

  ad_script.Complete(R"SCRIPT(
    const parentWindow = window.parent;
    const parentDocument = parentWindow.document;

    const script = document.createElement('script');
    script.src = 'vanilla-script.js';
    parentDocument.body.appendChild(script);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Update the ruleset in `child_frame1`.
  {
    subresource_filter::testing::TestRulesetPair test_ruleset_pair;
    subresource_filter::testing::TestRulesetCreator ruleset_creator;
    ruleset_creator.CreateRulesetToDisallowURLsWithPathSuffix(
        "library2.js", &test_ruleset_pair);
    scoped_refptr<const subresource_filter::MemoryMappedRuleset>
        updated_child1_ruleset =
            subresource_filter::MemoryMappedRuleset::CreateAndInitialize(
                subresource_filter::testing::TestRuleset::Open(
                    test_ruleset_pair.indexed));

    child_frame1->GetDocument()->Loader()->SetSubresourceFilter(
        CreateSubresourceFilter(std::move(updated_child1_ruleset)));

    // Make sure the original SubresourceFilter (that contains the original
    // ruleset reference) is destroyed.
    v8::Isolate::GetCurrent()->RequestGarbageCollectionForTesting(
        v8::Isolate::kFullGarbageCollection);
  }

  vanilla_script.Complete(R"SCRIPT(
    const ad_iframe = document.createElement('iframe');
    ad_iframe.src = 'ad_document.html';
    document.body.appendChild(ad_iframe);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // For child_frame2, there are two ad scripts in the ancestry. The filterlist
  // rule should still be valid even though the originating document's ruleset
  // is updated.
  auto* child_frame2 =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().ScopedChild(/*index=*/1));
  EXPECT_TRUE(child_frame2->IsFrameCreatedByAdScript());

  EXPECT_EQ(ad_tracker_->last_ad_script_ancestry().ancestry_chain.size(), 2u);
  EXPECT_NE(ad_tracker_->last_ad_script_ancestry().ancestry_chain[0],
            ad_tracker_->last_ad_script_ancestry().ancestry_chain[1]);
  EXPECT_EQ(String(ad_tracker_->last_ad_script_ancestry()
                       .root_script_filterlist_rule.ToString()),
            "library.js|");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // Clean up for SimTest expectations.
  ad_document.Complete("<body></body>");
}

// Tests that a call is correctly flagged as an ad when the API is not
// monkeypatched. The `ignore_monkey_patch` heuristic does not apply, and the
// ad script at the top of the stack triggers the detection.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_ApiNotMonkeypatched_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script defines a function that calls pushState directly. The API
  // itself is not monkeypatched.
  ad_script.Complete(R"SCRIPT(
    function doAdWork() {
      window.history.pushState({}, '', '/new-url');
    }
  )SCRIPT");

  // The vanilla script calls the function defined in the ad script.
  vanilla_script.Complete(R"SCRIPT(
    doAdWork();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The call is correctly identified as originating from an ad script because
  // the API is native, so the heuristic to ignore monkey patch pattern is
  // skipped.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic correctly ignores the first call to a monkeypatched
// API from a non-ad script. This prevents misattributing the call to the ad
// script, which is likely acting only as a proxy.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_FirstProxiedCall_IsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script calls the now-monkeypatched API. The call stack will
  // have the ad script's wrapper at the top.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The IsAdScriptInStack check is triggered by the pushState implementation.
  // The heuristic identifies the monkeypatch and, for this first call, assumes
  // the ad script is a proxy and returns false.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic correctly ignores the first call to a monkeypatched
// API from a non-ad script when using an ES6 Proxy. This prevents
// misattributing the call to the ad script, which is likely acting only as a
// proxy.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_Proxy_IsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState using a Proxy.
  ad_script.Complete(R"SCRIPT(
    const proxyHandler = {
      apply: function(target, thisArg, argumentsList) {
        return target.apply(thisArg, argumentsList);
      }
    };
    window.history.pushState = new Proxy(window.history.pushState, proxyHandler);
  )SCRIPT");

  // The vanilla script calls the now-monkeypatched API. The call stack will
  // have the ad script's wrapper at the top.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The IsAdScriptInStack check is triggered by the pushState implementation.
  // The heuristic identifies the monkeypatch and, for this first call, assumes
  // the ad script is a proxy and returns false.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkey-patch heuristic correctly distinguishes between the
// actual monkey-patched API function and a different function that happens
// to share the same internal name and script ID.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_DifferentFunctionSameName_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // 1. The ad script monkey-patches history.pushState using a function
  //    explicitly named "pushState".
  // 2. The ad script also defines an unrelated function internally named
  //    "pushState", exposed globally as `window.doAdWork`.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function pushState(...args) {
      originalPushState.apply(window.history, args);
    };

    window.doAdWork = function pushState() {
      // Trigger AdTracker's stack inspection by calling the native API
      // directly (bypassing the monkeypatch).
      originalPushState.apply(window.history, [{}, '', '/ad-url']);
    };
  )SCRIPT");

  // The vanilla script calls the unrelated ad function.
  vanilla_script.Complete(R"SCRIPT(
    window.doAdWork();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The heuristic inspects the stack at the ad/non-ad boundary and sees
  // `window.doAdWork` (internally named "pushState"). By comparing function
  // object identities rather than just names and script IDs, the AdTracker
  // correctly recognizes that `doAdWork` is NOT the monkeypatch wrapper.
  // Therefore, it does not ignore the ad script and correctly flags the
  // call as ad-related.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that a call is flagged as an ad when an ad script calls an API that
// has been monkey-patched by a non-ad script.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AdScriptCallsNonAdPatch_IsAd) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_caller_url = "https://example.com/caller.js?ad=true";
  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_caller(ad_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="patch.js"></script>
          <script src="caller.js?ad=true"></script></body>
  )HTML");

  // The non-ad script monkeypatches history.pushState.
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The ad script calls the monkeypatched API.
  ad_caller.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The call should be flagged as an ad because the initiator is an ad script.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that a call is flagged as an ad when an ad script calls a non-ad
// monkey-patch, and the non-ad patch adds exactly enough indirection to
// reach the buffer limit. With a stack buffer size of 5, the ad script
// falls exactly on the 5th frame (index 4).
TEST_F(
    AdTrackerSimTest,
    IgnoreMonkeyPatchHeuristic_AdScriptCallsDeepNonAdPatch_WithinLimit_IsAd) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_caller_url = "https://example.com/caller.js?ad=true";
  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_caller(ad_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="patch.js"></script>
          <script src="caller.js?ad=true"></script></body>
  )HTML");

  // The non-ad script monkey-patches history.pushState.
  // It uses a chain of internal helper functions to invoke the original API.
  // Stack structure (5 frames captured):
  // 0. helper3 (patch.js - Non-Ad)
  // 1. helper2 (patch.js - Non-Ad)
  // 2. helper1 (patch.js - Non-Ad)
  // 3. window.history.pushState wrapper (patch.js - Non-Ad)
  // 4. Global Scope (caller.js - Ad) -> Caught!
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;

    function helper3(args) { originalPushState.apply(window.history, args); }
    function helper2(args) { helper3(args); }
    function helper1(args) { helper2(args); }

    window.history.pushState = function(...args) {
      helper1(args);
    };
  )SCRIPT");

  // The ad script invokes the monkeypatched pushState.
  ad_caller.Complete(R"SCRIPT(
    window.history.pushState(null, '', '/');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The call should be flagged as an ad. The AdTracker heuristic inspects
  // the top 5 frames and sees the ad script exactly at the boundary
  // (frame index 4).
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that a call is NOT flagged as an ad when an ad script calls a non-ad
// monkey-patch, but the non-ad patch adds multiple layers of indirection
// that exceed the stack buffer size. With a buffer size of 5, the ad script
// falls beyond the 5th frame.
TEST_F(
    AdTrackerSimTest,
    IgnoreMonkeyPatchHeuristic_AdScriptCallsDeepNonAdPatch_ExceedsLimit_FalseNegative) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_caller_url = "https://example.com/caller.js?ad=true";
  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_caller(ad_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="patch.js"></script>
          <script src="caller.js?ad=true"></script></body>
  )HTML");

  // The non-ad script monkey-patches history.pushState.
  // It uses a chain of internal helper functions to invoke the original API.
  // Stack structure (5 frames captured):
  // 0. helper4 (patch.js - Non-Ad)
  // 1. helper3 (patch.js - Non-Ad)
  // 2. helper2 (patch.js - Non-Ad)
  // 3. helper1 (patch.js - Non-Ad)
  // 4. window.history.pushState wrapper (patch.js - Non-Ad)
  // --- buffer boundary (size 5) ---
  // 5. Global Scope (caller.js - Ad) -> Missed!
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;

    function helper4(args) { originalPushState.apply(window.history, args); }
    function helper3(args) { helper4(args); }
    function helper2(args) { helper3(args); }
    function helper1(args) { helper2(args); }

    window.history.pushState = function(...args) {
      helper1(args);
    };
  )SCRIPT");

  // The ad script calls the monkeypatched API.
  ad_caller.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The call should NOT be flagged as an ad. The AdTracker heuristic inspects
  // the top 5 frames and only sees the non-ad helpers and the pushState
  // wrapper. It does not look deep enough to find the ad script initiator
  // located at frame index 5.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic produces a false negative when an ad script caches
// a non-ad patch, patches the API again, and calls the cached non-ad patch.
// Because the stack inspector searches for the current global API function
// (which is missing from the stack), it fails to find it and considers the
// call to be from a non-ad script.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AdScriptCallsCachedNonAdPatch_FalseNegative) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_caller_url = "https://example.com/caller.js?ad=true";
  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_caller(ad_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="patch.js"></script>
          <script src="caller.js?ad=true"></script></body>
  )HTML");

  // The non-ad script monkey-patches history.pushState.
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The ad script caches the patched API, then a new patch is applied,
  // then the ad script calls the cached patch.
  ad_caller.Complete(R"SCRIPT(
    const cachedPushState = window.history.pushState;

    // Patch it again, taking the global API away from cachedPushState.
    const originalPushState2 = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState2.apply(window.history, args);
    };

    // The ad script calls the cached patch.
    cachedPushState.call(window.history, {}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The true caller was the ad script. However, the stack is:
  // 1. Native PushState
  // 2. originalPushState wrapper (from the vanilla patch)
  // 3. Ad script (caller.js)
  //
  // Since `window.history.pushState` now points to the `originalPushState2`
  // wrapper, the stack inspector fails to find the global API in the stack.
  // Thus, the heuristic concludes it is a non-ad call.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkey-patch heuristic correctly ignores an ad script when a
// non-ad script calls an API that has been monkey-patched by a non-ad script,
// which in turn wraps an ad monkey patch.
//
// Flow: Non-Ad Caller -> Non-Ad Patch (Global API) -> Ad Patch -> Native API
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_NonAdCallsNonAdPatchOnAdPatch) {
  String ad_patch_url = "https://example.com/patch.js?ad=true";
  String vanilla_patch_url = "https://example.com/patch.js";
  String vanilla_caller_url = "https://example.com/caller.js";

  SimSubresourceRequest ad_patch(ad_patch_url, "text/javascript");
  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest vanilla_caller(vanilla_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="patch.js?ad=true"></script>
      <script src="patch.js"></script>
      <script src="caller.js"></script>
    </body>
  )HTML");

  // 1. Ad script monkeypatches history.pushState first.
  ad_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // 2. Non-ad script monkeypatches history.pushState on top of the previous
  // patch.
  vanilla_patch.Complete(R"SCRIPT(
    const previousPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      previousPushState.apply(window.history, args);
    };
  )SCRIPT");

  // 3. Non-ad script calls the API.
  vanilla_caller.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The AdTracker heuristic inspects the stack and finds the API function.
  // It identifies the true caller as `vanilla_caller`, which is non-ad.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkey-patch heuristic correctly identifies an ad when an ad
// script calls an API that has been monkey-patched by an ad script, which in
// turn wraps a non-ad monkey patch.
//
// Flow: Ad Caller -> Ad Patch (Global API) -> Non-Ad Patch -> Native API
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AdCallsAdPatchOnNonAdPatch) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_patch_url = "https://example.com/patch.js?ad=true";
  String ad_caller_url = "https://example.com/caller.js?ad=true";

  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_patch(ad_patch_url, "text/javascript");
  SimSubresourceRequest ad_caller(ad_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="patch.js"></script>
      <script src="patch.js?ad=true"></script>
      <script src="caller.js?ad=true"></script>
    </body>
  )HTML");

  // 1. Non-ad script monkeypatches history.pushState first.
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // 2. Ad script monkeypatches history.pushState on top of the previous patch.
  ad_patch.Complete(R"SCRIPT(
    const previousPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      previousPushState.apply(window.history, args);
    };
  )SCRIPT");

  // 3. Ad script calls the API.
  ad_caller.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The AdTracker heuristic finds the API function in the stack and identifies
  // the true caller as `ad_caller`, which is an ad script.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkey-patch heuristic correctly ignores an ad script when a
// non-ad script calls an API that has been monkey-patched by an ad script via a
// Proxy with an `apply` trap, which in turn wraps a non-ad monkey patch (the
// proxy's target). The target must not be mistaken for the API in the stack, as
// the frame below it is the ad script's trap rather than the true caller.
//
// Flow: Non-Ad Caller -> Ad Proxy Patch (Global API) -> Non-Ad Patch -> Native
// API
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_NonAdCallsAdProxyPatchOnNonAdPatch) {
  String vanilla_patch_url = "https://example.com/patch.js";
  String ad_patch_url = "https://example.com/patch.js?ad=true";
  String vanilla_caller_url = "https://example.com/caller.js";

  SimSubresourceRequest vanilla_patch(vanilla_patch_url, "text/javascript");
  SimSubresourceRequest ad_patch(ad_patch_url, "text/javascript");
  SimSubresourceRequest vanilla_caller(vanilla_caller_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="patch.js"></script>
      <script src="patch.js?ad=true"></script>
      <script src="caller.js"></script>
    </body>
  )HTML");

  // 1. Non-ad script monkeypatches history.pushState first.
  vanilla_patch.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // 2. Ad script monkeypatches history.pushState on top of the previous patch,
  // using a Proxy whose `apply` trap calls the proxy's target (i.e., the
  // previous patch).
  ad_patch.Complete(R"SCRIPT(
    window.history.pushState = new Proxy(window.history.pushState, {
      apply: function(target, thisArg, argumentsList) {
        return target.apply(thisArg, argumentsList);
      }
    });
  )SCRIPT");

  // 3. Non-ad script calls the API.
  vanilla_caller.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The AdTracker heuristic finds the API function (i.e., the ad script's
  // `apply` trap) in the stack and identifies the true caller as
  // `vanilla_caller`, which is non-ad.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Test that an iframe is not tagged as an ad if non-ads script created it via
// appendChild but ad script monkeypatched it.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_AppendChild_Iframe) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches appendChild.
  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(child) {
      return originalAppendChild.call(this, child);
    };
  )SCRIPT");

  // The vanilla script creates an iframe and appends it, so that the ad
  // script's appendChild is at the top of the stack.
  vanilla_script.Complete(R"SCRIPT(
    let iframe = document.createElement("iframe");
    document.body.appendChild(iframe);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());

  // The monkeypatch exception should allow this iframe to be created without
  // being tagged as an ad frame.
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());
}

// Tests that the heuristic correctly ignores the first call to a monkeypatched
// API from a non-ad script. This prevents misattributing the call to the ad
// script, which is likely acting only as a proxy. The only difference from
// the test above is that the monkeypatch function has a name.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_FirstNamedProxiedCall_IsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function Foo(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script calls the now-monkeypatched API. The call stack will
  // have the ad script's wrapper at the top.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The IsAdScriptInStack check is triggered by the pushState implementation.
  // The heuristic identifies the monkeypatch and, for this first call, assumes
  // the ad script is a proxy and returns false.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that monkeypatched API is invoked from non-ad script, and the second
// proxy within the monkeypatch function is correctly flagged as an ad. The
// heuristic is designed to only ignore the *first* call, assuming subsequent
// calls from the same ad script are genuine ad behavior.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_SecondProxiedCall_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState and, within the patch,
  // invokes the original function twice.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script calls the monkeypatched API once.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The first call to the native pushState is ignored by the heuristic. The
  // second call is not, as the heuristic only applies once per API per task.
  // The TestAdTracker stores the result of the *last* call, which should be
  // true.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that a nested task (triggered by document.write) does not reset the
// heuristic's state for the top-level task. A second proxied call after the
// nested task completes is still correctly flagged as an ad.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_NestedTaskDoesNotResetState) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState and, within the patch,
  // invokes the original function twice, creating a nested task in between.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);

      // Trigger a nested task.
      document.write(`
        <script>
          // Non-trivial script
        <\/script>
      `);

      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script calls the monkeypatched API once.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The first call to the native pushState is ignored by the heuristic. The
  // second call is not, as the heuristic only applies once per API per task.
  // The TestAdTracker stores the result of the *last* call, which should be
  // true.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests a limitation of the heuristic. When a non-ad script makes
// two separate calls to a monkeypatched API, the first call is correctly
// ignored, but the second is flagged as an ad. This is a known false positive
// because the heuristic's state is tied to the broader AdTracker task, not the
// immediate V8 stack frame.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_TwoProxiedCallsInSameTask_SecondIsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The non-ad script calls the monkeypatched API twice.
  vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/new-url');
    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The first call is ignored, but the second is flagged as an ad because it's
  // the second time the heuristic has seen a call to this API within the same
  // synchronous task. The last recorded result will be true.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that different MonkeyPatchableApi values are tracked independently in
// the per-task EnumSet, so calling one monkeypatched API does not consume the
// allow-once budget of other monkeypatched APIs in the same synchronous task.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_DifferentApisTrackedIndependentlyInSameTask) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  String second_vanilla_script_url = "https://example.com/script2.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest second_vanilla_script(second_vanilla_script_url,
                                              "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script>
          <script src="script2.js"></script></body>
  )HTML");

  // The ad script monkeypatches pushState, replaceState, and appendChild.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
    const originalReplaceState = window.history.replaceState;
    window.history.replaceState = function(...args) {
      originalReplaceState.apply(window.history, args);
    };
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(child) {
      return originalAppendChild.call(this, child);
    };
  )SCRIPT");

  // The non-ad script calls all three monkeypatched APIs once within a single
  // synchronous task. Each distinct API should be ignored on its first call.
  vanilla_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    document.body.appendChild(iframe);
    window.history.pushState({}, '', '/pushed-url');
    window.history.replaceState({}, '', '/replaced-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
  LocalFrame* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  // Repeating one of those APIs a second time within a single synchronous task
  // still flags the duplicate call as ad-related.
  second_vanilla_script.Complete(R"SCRIPT(
    window.history.pushState({}, '', '/pushed-url-2');
    window.history.replaceState({}, '', '/replaced-url-2');
    window.history.replaceState({}, '', '/replaced-url-3');
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the bottom-of-stack check takes precedence over the monkeypatching
// heuristic. When an ad script initiates the execution (and is thus at the
// bottom of the stack), any calls it makes are flagged as ads, even if it also
// monkeypatches the API.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AdScriptAtBottomOfStack_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // The ad script first monkeypatches the API and then immediately calls it.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };

    window.history.pushState({}, '', '/new-url');
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The call is flagged as an ad because the AdTracker first identifies that an
  // ad script is at the bottom of the execution stack and returns true
  // immediately, without evaluating the top-of-stack heuristic.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic correctly identifies an ad when a non-ad script
// calls an ad function that performs a "just-in-time" monkeypatch and then
// calls the API. This is not a legitimate monkey patch pattern, and should be
// flagged.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_JustInTimePatchByAdFunction_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script defines a function that will perform the monkeypatch and
  // call.
  ad_script.Complete(R"SCRIPT(
    function performAdAction() {
      const originalPushState = window.history.pushState;
      window.history.pushState = function(...args) {
        originalPushState.apply(window.history, args);
      };

      window.history.pushState({}, '', '/new-url');
    }
  )SCRIPT");

  // The vanilla script initiates the entire chain by calling the ad function.
  vanilla_script.Complete(R"SCRIPT(
    performAdAction();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The heuristic correctly flags this as an ad. It walks the stack and finds
  // that the function at the ad/non-ad boundary is `performAdAction`, not the
  // `pushState` API itself. This indicates it's not a simple proxy call, so
  // the ad script at the top of the stack is not ignored.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic correctly ignores the first proxied call in an
// asynchronous task (e.g., a setTimeout callback).
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AsyncFirstProxiedCall_IsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script uses setTimeout to asynchronously call the monkeypatched
  // API.
  vanilla_script.Complete(R"SCRIPT(
    setTimeout(() => {
      window.history.pushState({}, '', '/new-url');
    }, 0);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The heuristic still applies within the async task. Because it's the first
  // call within this new task, it returns false.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that a second call to a monkeypatched API within the same asynchronous
// task is correctly flagged as an ad.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_AsyncSecondCallInSameTask_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState and invokes the original
  // function twice within the patch.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script uses setTimeout to asynchronously call the monkeypatched
  // API.
  vanilla_script.Complete(R"SCRIPT(
    setTimeout(() => {
      window.history.pushState({}, '', '/new-url');
    }, 0);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The first call within the async task is ignored. The second is not. The
  // TestAdTracker stores the result of the *last* call, which should be true.
  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the heuristic correctly resets across separate asynchronous tasks.
// When two separate setTimeout callbacks from a non-ad script each call the
// monkeypatched API, both calls are ignored because they are the first call
// within their respective new task scopes.
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_TwoSeparateAsyncTasks_BothAreNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script uses setTimeout twice, each asynchronously calling the
  // monkeypatched API.
  vanilla_script.Complete(R"SCRIPT(
    setTimeout(() => {
      window.history.pushState({}, '', '/new-url-1');
    }, 0);
    setTimeout(() => {
      window.history.pushState({}, '', '/new-url-2');
    }, 0);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Each setTimeout creates a new synchronous task, resetting the heuristic's
  // state. Therefore, the call in the second task is also considered a "first
  // call" and is ignored. The last recorded result is false.
  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkeypatch heuristic applies to promise callbacks (but is not
// limited in number).
TEST_F(AdTrackerSimTest,
       IgnoreMonkeyPatchHeuristic_PromiseCallbackDoesNotApply_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script monkeypatches history.pushState.
  ad_script.Complete(R"SCRIPT(
    const originalPushState = window.history.pushState;
    window.history.pushState = function(...args) {
      originalPushState.apply(window.history, args);
    };
  )SCRIPT");

  // The vanilla script uses Promise.resolve().then() to asynchronously call
  // the monkeypatched API.
  vanilla_script.Complete(R"SCRIPT(
    Promise.resolve().then(() => {
      window.history.pushState({}, '', '/new-url');
    });
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());
}

// Tests that the monkeypatch heuristic correctly identifies when a non-ad
// script calls a monkeypatched version of appendChild to load a script. The
// resulting script load should not be tagged as an ad.
TEST_F(AdTrackerSimTest, IgnoreMonkeyPatchHeuristic_MonkeypatchedAppendChild) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String target_script_url = "https://example.com/target_script.js";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest target_script(target_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  // 1. The ad script monkeypatches Node.prototype.appendChild.
  // This puts the ad script at the top of the V8 stack whenever
  // appendChild is called.
  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  // 2. The vanilla (1p) script calls the now-monkeypatched appendChild
  // to add a new script element to the DOM.
  vanilla_script.Complete(R"SCRIPT(
    const script = document.createElement("script");
    script.src = "target_script.js";
    document.body.appendChild(script);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(target_script_url);
  target_script.Complete("");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // The target script should not be tagged as an ad.
  // Even though the ad script was at the top of the stack during the call,
  // the AdTracker's heuristic should detect the monkeypatch pattern and
  // attribute the load to the 1p vanilla script caller.
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(target_script_url));
}

// Tests that an ad script monkeypatching Node.prototype.appendChild cannot
// evade ad tagging by calling fetch() directly inside its JS wrapper (outside
// native appendChild).
TEST_F(AdTrackerSimTest,
       MonkeyPatchDomInsertion_FetchInAppendChildWrapperIsTaggedAsAd) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String ad_beacon_url = "https://example.com/ad_beacon.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_beacon(ad_beacon_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      fetch("ad_beacon.png");
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    document.body.appendChild(document.createElement("div"));
  )SCRIPT");

  ad_tracker_->WaitForSubresource(ad_beacon_url);

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_beacon_url));
}

// Tests that an ad script monkeypatching Node.prototype.appendChild cannot
// evade ad tagging by scheduling a setTimeout() inside its JS wrapper (outside
// native appendChild), while the 1P caller's appended script is still exempted.
TEST_F(AdTrackerSimTest,
       MonkeyPatchDomInsertion_SetTimeoutInAppendChildWrapperIsTaggedAsAd) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String target_script_url = "https://example.com/target_script.js";
  String ad_beacon_url = "https://example.com/ad_beacon.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest target_script(target_script_url, "text/javascript");
  SimSubresourceRequest ad_beacon(ad_beacon_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      setTimeout(() => { (new Image()).src = "ad_beacon.png"; }, 0);
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    const script = document.createElement("script");
    script.src = "target_script.js";
    document.body.appendChild(script);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(target_script_url);
  target_script.Complete("");
  ad_tracker_->WaitForSubresource(ad_beacon_url);
  ad_beacon.Complete("data");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_beacon_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(target_script_url));
}

// Tests that when a 1P (non-ad) script monkeypatches Node.prototype.appendChild
// and an ad script invokes it:
// 1. The 1P wrapper's own subresource request outside native appendChild is
//    NOT tagged.
// 2. The ad script's appended child script inside native appendChild IS tagged.
TEST_F(
    AdTrackerSimTest,
    MonkeyPatchDomInsertion_UnmarkedWrapperFetchNotTaggedWhileNativeAppendIsTagged) {
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String ad_child_url = "https://example.com/ad_child.js";
  String telemetry_url = "https://example.com/1p_telemetry.png";

  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest ad_child(ad_child_url, "text/javascript");
  SimSubresourceRequest telemetry(telemetry_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="vanilla_script.js"></script>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      (new Image()).src = "1p_telemetry.png";
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  ad_script.Complete(R"SCRIPT(
    const script = document.createElement("script");
    script.src = "ad_child.js";
    document.body.appendChild(script);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(telemetry_url);
  ad_tracker_->WaitForSubresource(ad_child_url);
  telemetry.Complete("data");
  ad_child.Complete("");

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(telemetry_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_child_url));
}

// Tests that an ad script monkeypatching Node.prototype.appendChild cannot
// evade ad tagging by starting an image load directly inside its JS wrapper
// (outside native appendChild).
TEST_F(AdTrackerSimTest,
       MonkeyPatchDomInsertion_ImageInAppendChildWrapperIsTaggedAsAd) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String ad_beacon_url = "https://example.com/ad_beacon.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest ad_beacon(ad_beacon_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      (new Image()).src = "ad_beacon.png";
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    document.body.appendChild(document.createElement("div"));
  )SCRIPT");

  ad_tracker_->WaitForSubresource(ad_beacon_url);
  ad_beacon.Complete("data");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_beacon_url));
}

// Tests that the exemption also applies when a non-ad script inserts into a
// parent that is not connected yet: appending an <img> to a detached <picture>
// restarts the image load.
TEST_F(AdTrackerSimTest,
       MonkeyPatchDomInsertion_ImageInDetachedPictureIsNotTaggedAsAd) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String image_url = "https://example.com/hero.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    const picture = document.createElement("picture");
    const img = document.createElement("img");
    img.src = "hero.png";
    picture.appendChild(img);
    document.body.appendChild(picture);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete("data");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

class AdTrackerDisabledSimTest : public SimTest,
                                 private ScopedAdTaggingForTest {
 protected:
  AdTrackerDisabledSimTest() : ScopedAdTaggingForTest(false) {}
  void SetUp() override {
    SimTest::SetUp();
    main_resource_ = std::make_unique<SimRequest>(
        "https://example.com/test.html", "text/html");

    LoadURL("https://example.com/test.html");
  }

  std::unique_ptr<SimRequest> main_resource_;
};

TEST_F(AdTrackerDisabledSimTest, VerifyAdTrackingDisabled) {
  main_resource_->Complete("<body></body>");
  EXPECT_FALSE(GetDocument().GetFrame()->GetAdTracker());
  EXPECT_FALSE(GetDocument().GetFrame()->IsAdFrame());
}

TEST_F(AdTrackerSimTest, RegressionTest_AsyncStackExternalScriptMonkeyPatch) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String target_script_url = "https://example.com/target_script.js";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest target_script(target_script_url, "text/javascript");
  SimSubresourceRequest target_image("https://example.com/target_image.png",
                                     "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
      <script src="vanilla_script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalAppendChild = Node.prototype.appendChild;
    Node.prototype.appendChild = function(...args) {
      return originalAppendChild.apply(this, args);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    const script = document.createElement("script");
    script.src = "target_script.js";
    document.body.appendChild(script);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(target_script_url);
  target_script.Complete(R"SCRIPT(
    const img = document.createElement('img');
    img.src = 'target_image.png';
    document.body.appendChild(img);
  )SCRIPT");

  ad_tracker_->WaitForSubresource("https://example.com/target_image.png");
  target_image.Complete("data");

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(target_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(
      "https://example.com/target_image.png"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         AdTrackerVanillaOrAdSimTest,
                         ::testing::Values(true, false));

// Tests that a non-ad script listening for DOM mutations does not have its
// image loads tagged as ads, even when the mutation is caused by an ad script.
TEST_F(AdTrackerSimTest, ImageLoadInMutationObserverFromAdScriptIsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String image_url = "https://example.com/image.gif";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/gif");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="vanilla_script.js"></script>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  // The vanilla script sets up a mutation observer. When the ad script adds an
  // iframe, this observer will trigger and load an image.
  vanilla_script.Complete(R"SCRIPT(
    const observer = new MutationObserver((mutationsList, observer) => {
      let image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
      observer.disconnect();
    });
    observer.observe(document.body, { childList: true });
  )SCRIPT");

  // The ad script simply creates an iframe, which triggers the mutation
  // observer in the vanilla script.
  ad_script.Complete(R"SCRIPT(
    let iframe = document.createElement("iframe");
    document.body.appendChild(iframe);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // The image load was initiated by the vanilla script's mutation observer,
  // so it should not be tagged as an ad.
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that a non-ad script listening for attribute mutations does not have
// its image loads tagged as ads, even when the mutation is caused by an ad
// script.
TEST_F(AdTrackerSimTest,
       ImageLoadInAttributeMutationObserverFromAdScriptIsNotAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String image_url = "https://example.com/image.gif";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/gif");

  main_resource_->Complete(R"HTML(
    <body data-foo="bar">
      <script src="vanilla_script.js"></script>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  // The vanilla script sets up a mutation observer for attributes. When the ad
  // script changes an attribute, this observer will trigger and load an image.
  vanilla_script.Complete(R"SCRIPT(
    const observer = new MutationObserver((mutationsList, observer) => {
      let image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
      observer.disconnect();
    });
    observer.observe(document.body, { attributes: true });
  )SCRIPT");

  // The ad script changes an attribute, which triggers the mutation observer in
  // the vanilla script.
  ad_script.Complete(R"SCRIPT(
    document.body.setAttribute('data-foo', 'baz');
  )SCRIPT");

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(vanilla_script_url));

  // The image load was initiated by the vanilla script's mutation observer,
  // so it should not be tagged as an ad.
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an ad script listening for DOM mutations is properly tagged as ad
// related.
TEST_F(AdTrackerSimTest, AdImageLoadInMutationObserverFromAdScriptIsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/vanilla_script.js";
  String image_url = "https://example.com/image.gif";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/gif");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script creates an iframe, which triggers its mutation
  // observer to run.
  ad_script.Complete(R"SCRIPT(
    const observer = new MutationObserver((mutationsList, observer) => {
      let image = document.createElement("img");
      image.src = "image.gif";
      document.body.appendChild(image);
      observer.disconnect();
    });
    observer.observe(document.body, { childList: true });

    let iframe = document.createElement("iframe");
    document.body.appendChild(iframe);
  )SCRIPT");

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(ad_script_url));

  // The image load was initiated by the vanilla script's mutation observer,
  // so it should not be tagged as an ad.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an event handler added as an attribute by an ad script is
// correctly attributed to that ad script.
TEST_F(AdTrackerSimTest, AdScriptAncestry_AttributeScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String image_url = "https://example.com/pixel.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <div id='test_div'>Click me</div>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script adds an onclick attribute to the div.
  ad_script.Complete(R"SCRIPT(
    const div = document.getElementById('test_div');
    div.setAttribute('onclick', "const img = document.createElement('img'); img.src = 'pixel.png';");
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  Element* div = GetElementById("test_div");
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad because it was initiated by the
  // attribute script, which was created by the ad script.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));

  // Verify that the ad script itself is known.
  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), ad_script_url));
}

TEST_F(AdTrackerSimTest, AdEventHandlerTriggeredByNonAdScript) {
  SimRequest ad_script_resource("https://example.com/ad_script.js",
                                "application/javascript");
  SimRequest vanilla_script_resource("https://example.com/script.js",
                                     "application/javascript");
  SimRequest image_resource("https://example.com/foo.png", "image/png");

  main_resource_->Complete(R"HTML(
    <body>
    <script src="https://example.com/ad_script.js"></script>
    <script src="https://example.com/script.js"></script>
    </body>
  )HTML");

  // Ad script sets an inline event handler on a dynamically created element.
  ad_script_resource.Complete(R"JS(
    let btn = document.createElement("button");
    btn.id = "target";
    btn.setAttribute("onclick", "let img = document.createElement('img'); img.src = 'foo.png';");
    document.body.appendChild(btn);
  )JS");

  // Non-ad script triggers the event handler synchronously.
  vanilla_script_resource.Complete(R"JS(
    document.getElementById('target').click();
  )JS");

  base::RunLoop().RunUntilIdle();

  image_resource.Complete("data");

  // Verify that the subsequent image request is correctly tagged as an ad.
  EXPECT_TRUE(
      ad_tracker_->RequestWithUrlTaggedAsAd("https://example.com/foo.png"));
}

// Tests that an event handler added via document.write by an ad script is
// correctly attributed.
TEST_F(AdTrackerSimTest, AdScriptAncestry_DocumentWriteAttributeScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String image_url = "https://example.com/pixel.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script uses document.write to add a div with an onclick attribute.
  ad_script.Complete(R"SCRIPT(
    document.write("<div id='test_div' onclick='const img = document.createElement(\"img\"); img.src = \"pixel.png\";'>Click me</div>");
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  Element* div = GetElementById("test_div");
  ASSERT_TRUE(div);
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an event handler added via innerHTML by an ad script is
// correctly attributed.
TEST_F(AdTrackerSimTest, AdScriptAncestry_InnerHTMLAttributeScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String image_url = "https://example.com/pixel.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <div id='container'></div>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script uses innerHTML to add a div with an onclick attribute.
  ad_script.Complete(R"SCRIPT(
    document.getElementById('container').innerHTML =
        "<div id='test_div' onclick='const img = document.createElement(\"img\"); img.src = \"pixel.png\";'>Click me</div>";
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  Element* div = GetElementById("test_div");
  ASSERT_TRUE(div);
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an event handler added via document.write into a subframe by an ad
// script is correctly attributed.
TEST_F(AdTrackerSimTest,
       AdScriptAncestry_SubframeDocumentWriteAttributeScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String image_url = "https://example.com/pixel.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <iframe id='subframe'></iframe>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script uses document.write to add a div with an onclick attribute to
  // the subframe.
  ad_script.Complete(R"SCRIPT(
    const subframe = document.getElementById('subframe');
    const doc = subframe.contentWindow.document;
    doc.open();
    doc.write("<div id='test_div' onclick='const img = document.createElement(\"img\"); img.src = \"https://example.com/pixel.png\";'>Click me</div>");
    doc.close();
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  LocalFrame* subframe =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  Element* div =
      subframe->GetDocument()->getElementById(AtomicString("test_div"));
  ASSERT_TRUE(div);
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an event handler added via setAttributeNode by an ad script is
// correctly attributed.
TEST_F(AdTrackerSimTest, AdScriptAncestry_SetAttributeNodeAttributeScript) {
  String ad_script_url = "https://example.com/ad_script.js?ad=true";
  String image_url = "https://example.com/pixel.png";

  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest image(image_url, "image/png");

  main_resource_->Complete(R"HTML(
    <body>
      <div id='test_div'>Click me</div>
      <script src="ad_script.js?ad=true"></script>
    </body>
  )HTML");

  // The ad script adds an onclick attribute to the div using setAttributeNode.
  ad_script.Complete(R"SCRIPT(
    const div = document.getElementById('test_div');
    const attr = document.createAttribute('onclick');
    attr.value = "const img = document.createElement('img'); img.src = 'pixel.png';";
    div.setAttributeNode(attr);
  )SCRIPT");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  Element* div = GetElementById("test_div");
  ASSERT_TRUE(div);
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Tests that an event handler in the initial HTML of an ad frame is correctly
// attributed.
TEST_F(AdTrackerSimTest, AdScriptAncestry_InitialHTMLAttributeScriptInAdFrame) {
  String image_url = "https://example.com/pixel.png";
  SimRequest ad_frame("https://example.com/ad_frame.html", "text/html");
  SimSubresourceRequest image(image_url, "image/png");

  // Create an iframe that's considered an ad.
  main_resource_->Complete(
      "<body><iframe src='ad_frame.html'></iframe></body>");
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  SetIsAdFrame(child_frame);

  // The ad frame has an onclick attribute in its initial HTML.
  ad_frame.Complete(R"HTML(
    <div id='test_div' onclick='const img = document.createElement("img"); img.src = "pixel.png";'>Click me</div>
  )HTML");
  base::RunLoop().RunUntilIdle();

  // Click the div to trigger the event handler.
  Element* div =
      child_frame->GetDocument()->getElementById(AtomicString("test_div"));
  ASSERT_TRUE(div);
  div->DispatchSimulatedClick(nullptr);
  base::RunLoop().RunUntilIdle();

  ad_tracker_->WaitForSubresource(image_url);
  image.Complete();

  // The image request should be tagged as an ad because it was initiated from
  // an ad frame.
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(image_url));
}

// Test that when a script ID from one AdTracker is used in
// another AdTracker (e.g. if a node is moved between frames), the tracker
// correctly handles the case where it doesn't recognize the script ID.
TEST(AdTrackerTest, AdScriptAncestry_ScriptIdFromDifferentTracker) {
  test::TaskEnvironment task_environment;
  auto page_holder_a = std::make_unique<DummyPageHolder>();
  auto page_holder_b = std::make_unique<DummyPageHolder>();

  AdTracker* ad_tracker_a = MakeGarbageCollected<AdTracker>(
      &page_holder_a->GetFrame().LocalFrameRoot(),
      page_holder_a->GetFrame()
          .LocalFrameRoot()
          .GetOrCreateScriptInitiationMonitor());
  AdTracker* ad_tracker_b = MakeGarbageCollected<AdTracker>(
      &page_holder_b->GetFrame().LocalFrameRoot(),
      page_holder_b->GetFrame()
          .LocalFrameRoot()
          .GetOrCreateScriptInitiationMonitor());

  V8ScriptId script_id_a(1001);
  v8::Isolate* isolate = v8::Isolate::GetCurrent();
  v8::HandleScope scope(isolate);

  {
    v8::Context::Scope context_scope(
        ToScriptStateForMainWorld(&page_holder_a->GetFrame())->GetContext());
    // Register `script_id_a` in `ad_tracker_a`, which is the only tracker to
    // learn about this script id.
    ad_tracker_a->RegisterScript(script_id_a, std::nullopt);
  }
  V8ScriptId script_id_b(2001);
  V8ScriptId script_id_c(3001);
  {
    v8::Context::Scope context_scope(
        ToScriptStateForMainWorld(&page_holder_b->GetFrame())->GetContext());
    // In `ad_tracker_b`, register `script_id_b` with `script_id_a` as parent.
    // `ad_tracker_b` doesn't actually know about `script_id_a` though.
    ad_tracker_b->RegisterScript(script_id_b, script_id_a);
    // Register `script_id_c` with `script_id_b` as parent in `ad_tracker_b`.
    ad_tracker_b->RegisterScript(script_id_c, script_id_b);
  }

  // `ad_tracker_b` knows `script_id_c` and `script_id_b`, but not
  // `script_id_a`. `GetAncestry(script_id_c)` should return a chain of length 2
  // (c and b).
  AdTracker::AdScriptAncestry ancestry = ad_tracker_b->GetAncestry(script_id_c);
  EXPECT_EQ(ancestry.ancestry_chain.size(), 2u);
  EXPECT_EQ(ancestry.ancestry_chain[0].id, script_id_c);
  EXPECT_EQ(ancestry.ancestry_chain[1].id, script_id_b);

  ad_tracker_a->Shutdown();
  ad_tracker_b->Shutdown();
}

TEST_F(AdTrackerSimTest, JavascriptUrlDetected) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // The ad script creates an iframe with a javascript: URL.
  // The frame should be tagged as an ad.
  ad_script.Complete(R"SCRIPT(
    const iframe = document.createElement('iframe');
    iframe.src = `javascript:
      const iframe2 = parent.document.createElement('iframe');
      iframe2.id = 'test';
      iframe2.src = 'about:blank';
      parent.document.body.appendChild(iframe2);
    `;
    document.body.appendChild(iframe);
  )SCRIPT");

  // Run loop to allow the first iframe to be created, the javascript: URL
  // navigation to be scheduled, and the javascript: URL to execute
  // asynchronously.
  base::RunLoop().RunUntilIdle();

  // Verify that the second iframe (test) is created.
  Element* test_element = GetElementById("test");
  ASSERT_TRUE(test_element);

  auto* test_frame = To<HTMLFrameOwnerElement>(test_element)->ContentFrame();
  ASSERT_TRUE(test_frame);
  ASSERT_TRUE(test_frame->IsLocalFrame());

  // The second iframe should now be correctly flagged as created by ad script.
  EXPECT_TRUE(To<LocalFrame>(test_frame)->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, JavascriptUrlAnchorDetected) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // The ad script creates an anchor tag with a javascript: URL and clicks it.
  // This should be correctly flagged because we synchronously tag the pending
  // javascript: URL navigation initiated by an ad script, regardless of the
  // element type that triggered it.
  ad_script.Complete(R"SCRIPT(
    const a = document.createElement('a');
    a.href = `javascript:
      const iframe = document.createElement('iframe');
      iframe.id = 'test';
      iframe.src = 'about:blank';
      document.body.appendChild(iframe);
    `;
    document.body.appendChild(a);
    a.click();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Verify that the iframe (test) is created.
  Element* test_element = GetElementById("test");
  ASSERT_TRUE(test_element);

  auto* test_frame = To<HTMLFrameOwnerElement>(test_element)->ContentFrame();
  ASSERT_TRUE(test_frame);
  ASSERT_TRUE(test_frame->IsLocalFrame());

  // The iframe should be correctly flagged.
  EXPECT_TRUE(To<LocalFrame>(test_frame)->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, JavascriptUrlFormDetected) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // The ad script creates a form with a javascript: URL action and submits it.
  // This should be correctly flagged because we synchronously tag the pending
  // javascript: URL navigation initiated by an ad script, regardless of the
  // element type that triggered it.
  ad_script.Complete(R"SCRIPT(
    const form = document.createElement('form');
    form.action = `javascript:
      const iframe = document.createElement('iframe');
      iframe.id = 'test';
      iframe.src = 'about:blank';
      document.body.appendChild(iframe);
    `;
    document.body.appendChild(form);
    form.submit();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Verify that the iframe (test) is created.
  Element* test_element = GetElementById("test");
  ASSERT_TRUE(test_element);

  auto* test_frame = To<HTMLFrameOwnerElement>(test_element)->ContentFrame();
  ASSERT_TRUE(test_frame);
  ASSERT_TRUE(test_frame->IsLocalFrame());

  // The iframe should be correctly flagged.
  EXPECT_TRUE(To<LocalFrame>(test_frame)->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, SetTimeoutWithStringScript) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // The ad script uses string-based setTimeout to create an iframe. Function
  // callbacks are correctly attached to the associated script id but strings
  // are not, so make sure that we capture string-based callbacks and tag
  // them as ads when they run.
  ad_script.Complete(R"SCRIPT(
    setTimeout(`
      const iframe = document.createElement('iframe');
      iframe.src = 'about:blank';
      document.body.appendChild(iframe);
    `, 0);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Verify that the iframe is created.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  // The frame should now be correctly flagged as created by ad script.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, NewFunctionDetected) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  // Make sure that a compiled function from a string is appropriately tagged
  // as an ad.
  ad_script.Complete(R"SCRIPT(
    const f = new Function(`
      const iframe = document.createElement('iframe');
      iframe.src = 'about:blank';
      document.body.appendChild(iframe);
    `);
    f();
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // Verify that the iframe is created.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  // The frame should be correctly flagged.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

// Regression test for https://crbug.com/501591293.
//
// This test verifies that the AdTracker's monkey-patch heuristic safely aborts
// and falls back to standard stack-based ad detection if it encounters an
// author-defined JavaScript getter. This ensures that the tracker evaluates the
// actual state of the object without handing control over to the script it is
// trying to evaluate, preventing evasion, side effects, or crashes.
//
// This test overrides `window.Node` with a getter that attempts to
// synchronously mutate the DOM. It asserts that the monkey patch heuristic
// bails out (defaulting to 'not a monkeypatch') and flags the frame as an ad,
// without actually evaluating the getter and causing a DOM mutation.
TEST_F(AdTrackerSimTest, NoScriptExecutionDuringAdTrackerMonkeyPatchCheck) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body><script src="script.js?ad=true"></script>
          <script src="script.js"></script></body>
  )HTML");

  // The ad script defines a getter on `window.Node`.
  // It also monkey-patches appendChild so that the ad script is on the stack
  // when appendChild is called, triggering the monkey-patch heuristic.
  ad_script.Complete(R"SCRIPT(
    window.getterFired = false;
    let originalNode = window.Node;

    const originalAppendChild = originalNode.prototype.appendChild;
    originalNode.prototype.appendChild = function(child) {
      return originalAppendChild.call(this, child);
    };

    Object.defineProperty(window, 'Node', {
      configurable: true,
      get() {
        console.log("Getter executing!");
        window.getterFired = true;
        // Malicious payload: mutate the DOM tree synchronously.
        // If this runs during AdTracker's inspection (which happens in the
        // middle of a C++ node insertion loop), it will cause a DOM mutation
        // re-entrancy and hard-crash the renderer.
        if (window.iframeElement) {
          document.body.appendChild(window.iframeElement);
        }
        return originalNode;
      }
    });
    )SCRIPT");

  // The vanilla script calls the monkey-patched appendChild.
  vanilla_script.Complete(R"SCRIPT(
    let fragment = document.createDocumentFragment();
    let video = document.createElement("video");
    window.iframeElement = document.createElement("iframe");

    // 1. The <video> element is necessary because its 'InsertedInto' lifecycle
    //    triggers the AdTracker to inspect for monkey-patches (evaluating
    //    window.Node).
    fragment.appendChild(video);

    // 2. The <iframe> is included in the fragment so that the outer C++
    //    insertion loop intends to process it *after* the video. If the getter
    //    above secretly inserts it first, the C++ loop will try to insert it a
    //    second time, corrupting the tree and crashing the browser.
    fragment.appendChild(window.iframeElement);

    // Call the monkey-patched appendChild, putting ad script on the stack
    document.body.appendChild(fragment);

    console.log(window.getterFired ? "Getter Fired" : "Getter Not Fired");
    )SCRIPT");

  base::RunLoop().RunUntilIdle();

  // The getter should NOT have fired during the check.
  ASSERT_EQ(1u, ConsoleMessages().size());
  EXPECT_EQ("Getter Not Fired", ConsoleMessages()[0]);

  // Verify that the iframe is created.
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  // Since we bailed out of the monkey-patch check, the exception should be
  // denied, meaning it falls back to the stack. Since the ad script is on the
  // stack (via the monkey-patched appendChild), the frame should be correctly
  // flagged as an ad frame.
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

// Regression test for https://crbug.com/566156384.
//
// Verifies that AdTracker's monkey-patch check does not invoke native Blink
// built-in functions installed as Proxy traps or property getters.
TEST_F(AdTrackerSimTest,
       NoNativeBuiltinExecutionDuringAdTrackerMonkeyPatchCheck) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");

  main_resource_->Complete(R"HTML(
    <body>
      <div id="proxy_target"></div>
      <div id="getter_target"></div>
      <script src="script.js?ad=true"></script>
      <script src="script.js"></script>
    </body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const originalNode = window.Node;
    window.originalAppendChild = originalNode.prototype.appendChild;
    originalNode.prototype.appendChild = function(child) {
      return window.originalAppendChild.call(this, child);
    };
  )SCRIPT");

  vanilla_script.Complete(R"SCRIPT(
    // 1. Install a native built-in (appendChild) as a Proxy `get` trap on
    //    `window.Node`. Invoking it would move `#proxy_target` after
    //    `#getter_target`.
    const proxyTarget = document.getElementById("proxy_target");
    document.body.get = window.originalAppendChild;
    window.Node = new Proxy(proxyTarget, document.body);

    // Inserting a <video> via the patched appendChild runs the check.
    const video1 = document.createElement("video");
    document.body.appendChild(video1);

    // 2. Install a native built-in (Element.prototype.remove) as a getter on
    //    `window.Node.prototype`. Invoking it would remove `#getter_target`.
    const getterTarget = document.getElementById("getter_target");
    Object.defineProperty(getterTarget, "prototype", {
      configurable: true,
      get: Element.prototype.remove
    });
    window.Node = getterTarget;

    const fragment = document.createDocumentFragment();
    const video2 = document.createElement("video");
    const iframe = document.createElement("iframe");
    fragment.appendChild(video2);
    fragment.appendChild(iframe);
    document.body.appendChild(fragment);
  )SCRIPT");

  test::RunPendingTasks();

  Element* proxy_target = GetElementById("proxy_target");
  Element* getter_target = GetElementById("getter_target");
  ASSERT_TRUE(proxy_target);
  EXPECT_EQ(GetDocument().body()->firstElementChild(), proxy_target);
  EXPECT_TRUE(getter_target);

  // The check bails out, so attribution falls back to the stack, where the ad
  // script is on top (via the patched appendChild).
  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);
  EXPECT_TRUE(child_frame->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, NonScriptCreatedAdFrameDoesNotReportCreatedByScript) {
  main_resource_->Complete(R"HTML(
    <iframe id="child" src="about:blank"></iframe>
  )HTML");

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  EXPECT_FALSE(child_frame->IsAdFrame());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  // Tag frame as an ad via URL filter list match (not created by ad script).
  SetIsAdFrame(child_frame, /*created_by_ad_script=*/false);

  EXPECT_TRUE(child_frame->IsAdFrame());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest,
       HtmlParsedChildOfAdFrame_DoesNotReportCreatedByScript) {
  SimRequest child_resource("https://example.com/child.html", "text/html");
  main_resource_->Complete(R"HTML(
    <iframe id="child" src="https://example.com/child.html"></iframe>
  )HTML");

  auto* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  // Tag child frame as an ad via URL filter list match (not created by ad
  // script).
  SetIsAdFrame(child_frame, /*created_by_ad_script=*/false);
  EXPECT_TRUE(child_frame->IsAdFrame());
  EXPECT_FALSE(child_frame->IsFrameCreatedByAdScript());

  // Now the child frame parses its own HTML, which has a sub-iframe.
  // This sub-iframe is parsed from HTML, NOT created by script.
  child_resource.Complete(R"HTML(
    <iframe id="subchild" src="about:blank"></iframe>
  )HTML");

  auto* subchild_frame = To<LocalFrame>(child_frame->Tree().FirstChild());
  ASSERT_TRUE(subchild_frame);

  // Because the subchild frame is parsed from HTML and not created by script,
  // and the parent ad frame was also not created by ad script, it should not
  // report being created by ad script.
  EXPECT_FALSE(subchild_frame->IsFrameCreatedByAdScript());
}

TEST_F(AdTrackerSimTest, MetaRefreshInjectedByAdScript_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest dest_resource("https://example.com/dest.html", "text/html");

  main_resource_->Complete(R"HTML(
    <head></head>
    <body><script src="script.js?ad=true"></script></body>
  )HTML");

  ad_script.Complete(R"SCRIPT(
    const meta = document.createElement('meta');
    meta.httpEquiv = 'refresh';
    meta.content = '0;url=https://example.com/dest.html';
    document.head.appendChild(meta);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());

  // Clean up for SimTest expectations.
  dest_resource.Complete("<body></body>");
}

TEST_F(AdTrackerSimTest, MetaRefreshInjectedByVanillaScript_IsNotAd) {
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimRequest dest_resource("https://example.com/dest.html", "text/html");

  main_resource_->Complete(R"HTML(
    <head></head>
    <body><script src="script.js"></script></body>
  )HTML");

  vanilla_script.Complete(R"SCRIPT(
    const meta = document.createElement('meta');
    meta.httpEquiv = 'refresh';
    meta.content = '0;url=https://example.com/dest.html';
    document.head.appendChild(meta);
  )SCRIPT");

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());

  // Clean up for SimTest expectations.
  dest_resource.Complete("<body></body>");
}

TEST_F(AdTrackerSimTest, FormSubmissionTriggeredByAdScript_IsAd) {
  String ad_script_url = "https://example.com/script.js?ad=true";
  SimSubresourceRequest ad_script(ad_script_url, "text/javascript");
  SimRequest dest_resource("https://example.com/dest.html", "text/html");

  main_resource_->Complete(R"HTML(
    <head></head>
    <body>
      <form id="f" method="POST" action="https://example.com/dest.html"></form>
      <script src="https://example.com/script.js?ad=true"></script>
    </body>
  )HTML");

  ad_script.Complete("document.getElementById('f').submit();");

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(ad_tracker_->last_is_ad_script_in_stack_result());

  // Clean up for SimTest expectations.
  dest_resource.Complete("<body></body>");
}

TEST_F(AdTrackerSimTest, FormSubmissionTriggeredByVanillaScript_IsNotAd) {
  String vanilla_script_url = "https://example.com/script.js";
  SimSubresourceRequest vanilla_script(vanilla_script_url, "text/javascript");
  SimRequest dest_resource("https://example.com/dest.html", "text/html");

  main_resource_->Complete(R"HTML(
    <head></head>
    <body>
      <form id="f" method="POST" action="https://example.com/dest.html"></form>
      <script src="https://example.com/script.js"></script>
    </body>
  )HTML");

  vanilla_script.Complete("document.getElementById('f').submit();");

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(ad_tracker_->last_is_ad_script_in_stack_result());

  // Clean up for SimTest expectations.
  dest_resource.Complete("<body></body>");
}

class TestCpuTimingObserver : public WebLocalFrameMetricsObserver {
 public:
  explicit TestCpuTimingObserver(WebLocalFrame* frame)
      : WebLocalFrameMetricsObserver(frame) {}

  void DidChangeCpuTiming(base::TimeDelta time,
                          base::TimeDelta ad_time) override {
    total_cpu_time_ += time;
    total_ad_cpu_time_ += ad_time;
  }

  base::TimeDelta total_cpu_time() const { return total_cpu_time_; }
  base::TimeDelta total_ad_cpu_time() const { return total_ad_cpu_time_; }
  void reset_cpu_timing() {
    total_cpu_time_ = base::TimeDelta();
    total_ad_cpu_time_ = base::TimeDelta();
  }

 private:
  base::TimeDelta total_cpu_time_;
  base::TimeDelta total_ad_cpu_time_;
};

TEST_F(AdTrackerSimTest, AdScriptExecutionAccumulatesAdTaskTime) {
  LocalFrame* frame = GetDocument().GetFrame();
  TestCpuTimingObserver cpu_observer(WebLocalFrameImpl::FromFrame(frame));
  EXPECT_EQ(cpu_observer.total_ad_cpu_time(), base::TimeDelta());

  const char kAdUrl[] = "https://example.com/ad_script.js";
  SimSubresourceRequest ad_script(kAdUrl, "text/javascript");
  main_resource_->Complete(
      "<body><script src=\"ad_script.js\"></script></body>");
  test::RunPendingTasks();

  ad_script.Complete("console.log('ad');");
  test::RunPendingTasks();

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));

  // Trigger UpdateTaskTime by adding task time to the frame scheduler.
  frame->GetFrameScheduler()->AddTaskTime(base::Milliseconds(100));
  base::TimeDelta ad_time = cpu_observer.total_ad_cpu_time();
  EXPECT_GT(ad_time, base::TimeDelta());

  // Verify that UpdateTaskTime cleared `unreported_ad_task_time_` so a
  // subsequent flush with no new ad script execution reports zero ad time.
  cpu_observer.reset_cpu_timing();
  frame->GetFrameScheduler()->AddTaskTime(base::Milliseconds(100));
  EXPECT_EQ(cpu_observer.total_ad_cpu_time(), base::TimeDelta());
}

TEST_F(AdTrackerSimTest, VanillaScriptDoesNotAccumulateAdTaskTime) {
  LocalFrame* frame = GetDocument().GetFrame();
  TestCpuTimingObserver cpu_observer(WebLocalFrameImpl::FromFrame(frame));

  const char kVanillaUrl[] = "https://example.com/vanilla_script.js";
  SimSubresourceRequest vanilla_script(kVanillaUrl, "text/javascript");
  main_resource_->Complete(
      "<body><script src=\"vanilla_script.js\"></script></body>");
  test::RunPendingTasks();

  vanilla_script.Complete("console.log('vanilla');");
  test::RunPendingTasks();

  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kVanillaUrl));

  frame->GetFrameScheduler()->AddTaskTime(base::Milliseconds(100));
  EXPECT_EQ(cpu_observer.total_ad_cpu_time(), base::TimeDelta());
}

TEST_F(AdTrackerSimTest, AdFrameReportsFullTaskTimeAsAdTaskTime) {
  main_resource_->Complete("<body><iframe></iframe></body>");
  test::RunPendingTasks();

  LocalFrame* child_frame =
      To<LocalFrame>(GetDocument().GetFrame()->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  SetIsAdFrame(child_frame);
  ASSERT_TRUE(child_frame->IsAdFrame());

  TestCpuTimingObserver child_observer(
      WebLocalFrameImpl::FromFrame(child_frame));

  child_frame->GetFrameScheduler()->AddTaskTime(base::Milliseconds(100));
  EXPECT_EQ(child_observer.total_ad_cpu_time(),
            child_observer.total_cpu_time());
  EXPECT_GE(child_observer.total_ad_cpu_time(), base::Milliseconds(100));
}

TEST_F(AdTrackerSimTest, GetAncestryEmptyScriptId) {
  main_resource_->Complete("<body></body>");
  EXPECT_TRUE(ad_tracker_->GetAncestry(V8ScriptId()).ancestry_chain.empty());
  EXPECT_TRUE(ad_tracker_->GetAncestry(V8ScriptId(-1)).ancestry_chain.empty());
}

TEST_F(AdTrackerSimTest, ShutdownClearsAdScripts) {
  const char kAdUrl[] = "https://example.com/ad_script.js";
  SimSubresourceRequest ad_script(kAdUrl, "text/javascript");
  main_resource_->Complete(
      "<body><script src=\"ad_script.js\"></script></body>");
  test::RunPendingTasks();

  ad_script.Complete("console.log('ad');");
  test::RunPendingTasks();

  EXPECT_TRUE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_FALSE(ad_tracker_->GetAdScripts().empty());

  ad_tracker_->Shutdown();

  EXPECT_FALSE(IsKnownAdScript(GetDocument().GetExecutionContext(), kAdUrl));
  EXPECT_TRUE(ad_tracker_->GetAdScripts().empty());
}

TEST_F(AdTrackerSimTest,
       CnameAliasedClassicScript_TracksAncestryAndSubresource) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSendCnameAliasesToSubresourceFilterFromRenderer);

  const String kCnameScriptUrl = "https://foo.example.com/cname_script.js";
  const String kAliasScriptUrl = "https://ad.com/cname_script.js";
  const String kImageUrl = "https://example.com/pixel.gif";

  SimRequest::Params cname_params;
  cname_params.dns_aliases = {"ad.com", "foo.example.com"};

  SimSubresourceRequest cname_script(kCnameScriptUrl, "text/javascript",
                                     cname_params);
  SimSubresourceRequest image(kImageUrl, "image/gif");

  main_resource_->Complete(
      "<body><script "
      "src=\"https://foo.example.com/cname_script.js\"></script></body>");

  cname_script.Complete("(new Image()).src = 'pixel.gif';");
  ad_tracker_->WaitForSubresource(kImageUrl);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kCnameScriptUrl));
  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAliasScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kCnameScriptUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));

  ASSERT_EQ(ad_tracker_->GetAdScripts().size(), 1u);
  V8ScriptId script_id = ad_tracker_->GetAdScripts().begin()->key;
  EXPECT_EQ(String(ad_tracker_->GetAncestry(script_id)
                       .root_script_filterlist_rule.ToString()),
            "||ad.com/");

  image.Complete();
}

TEST_F(AdTrackerSimTest,
       CnameAliasedModuleScript_TracksAncestryAndSubresource) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSendCnameAliasesToSubresourceFilterFromRenderer);

  const String kCnameModuleUrl = "https://foo.example.com/cname_module.js";
  const String kAliasModuleUrl = "https://sub.ad.com/cname_module.js";
  const String kImageUrl = "https://example.com/pixel.gif";

  SimRequest::Params cname_params;
  cname_params.dns_aliases = {"sub.ad.com", "foo.example.com"};
  cname_params.response_http_headers.insert("Access-Control-Allow-Origin", "*");

  SimSubresourceRequest cname_module(kCnameModuleUrl, "text/javascript",
                                     cname_params);
  SimSubresourceRequest image(kImageUrl, "image/gif");

  main_resource_->Complete(
      "<head><script type=\"module\" "
      "src=\"https://foo.example.com/cname_module.js\"></script></head>");

  cname_module.Complete("(new Image()).src = 'pixel.gif';");
  ad_tracker_->WaitForSubresource(kImageUrl);

  EXPECT_TRUE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kCnameModuleUrl));
  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kAliasModuleUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kCnameModuleUrl));
  EXPECT_TRUE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));

  ASSERT_EQ(ad_tracker_->GetAdScripts().size(), 1u);
  V8ScriptId script_id = ad_tracker_->GetAdScripts().begin()->key;
  EXPECT_EQ(String(ad_tracker_->GetAncestry(script_id)
                       .root_script_filterlist_rule.ToString()),
            "||ad.com/");

  image.Complete();
}

TEST_F(AdTrackerSimTest, CnameAliasedScript_FeatureDisabled_NotTracked) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kSendCnameAliasesToSubresourceFilterFromRenderer);

  const String kCnameScriptUrl = "https://foo.example.com/cname_script.js";
  const String kImageUrl = "https://example.com/pixel.gif";

  SimRequest::Params cname_params;
  cname_params.dns_aliases = {"ad.com", "foo.example.com"};

  SimSubresourceRequest cname_script(kCnameScriptUrl, "text/javascript",
                                     cname_params);
  SimSubresourceRequest image(kImageUrl, "image/gif");

  main_resource_->Complete(
      "<body><script "
      "src=\"https://foo.example.com/cname_script.js\"></script></body>");

  cname_script.Complete("(new Image()).src = 'pixel.gif';");
  ad_tracker_->WaitForSubresource(kImageUrl);

  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kCnameScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kCnameScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));

  image.Complete();
}

TEST_F(AdTrackerSimTest, CnameAliasedScript_NonMatchingAlias_NotTracked) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kSendCnameAliasesToSubresourceFilterFromRenderer);

  const String kCnameScriptUrl = "https://foo.example.com/cname_script.js";
  const String kImageUrl = "https://example.com/pixel.gif";

  SimRequest::Params cname_params;
  cname_params.dns_aliases = {"benign-cdn.com", "foo.example.com"};

  SimSubresourceRequest cname_script(kCnameScriptUrl, "text/javascript",
                                     cname_params);
  SimSubresourceRequest image(kImageUrl, "image/gif");

  main_resource_->Complete(
      "<body><script "
      "src=\"https://foo.example.com/cname_script.js\"></script></body>");

  cname_script.Complete("(new Image()).src = 'pixel.gif';");
  ad_tracker_->WaitForSubresource(kImageUrl);

  EXPECT_FALSE(
      IsKnownAdScript(GetDocument().GetExecutionContext(), kCnameScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kCnameScriptUrl));
  EXPECT_FALSE(ad_tracker_->RequestWithUrlTaggedAsAd(kImageUrl));

  image.Complete();
}

}  // namespace blink
