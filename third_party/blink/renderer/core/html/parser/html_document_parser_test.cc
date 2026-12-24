// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/parser/html_document_parser.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/tracing/trace_event_analyzer.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/dom/document_init.h"
#include "third_party/blink/renderer/core/dom/dom_implementation.h"
#include "third_party/blink/renderer/core/dom/id_target_observer.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/processing_instruction.h"
#include "third_party/blink/renderer/core/dom/qualified_name.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/html/custom/custom_element_registry.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/html_div_element.h"
#include "third_party/blink/renderer/core/html/html_document.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html/parser/html_tree_builder.h"
#include "third_party/blink/renderer/core/html/parser/text_resource_decoder.h"
#include "third_party/blink/renderer/core/html/parser/text_resource_decoder_builder.h"
#include "third_party/blink/renderer/core/loader/no_state_prefetch_client.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

class MockNoStatePrefetchClient : public NoStatePrefetchClient {
 public:
  MockNoStatePrefetchClient(Page& page, bool is_prefetch_only)
      : NoStatePrefetchClient(page, nullptr),
        is_prefetch_only_(is_prefetch_only) {}

 private:
  bool IsPrefetchOnly() override { return is_prefetch_only_; }

  bool is_prefetch_only_;
};

class HTMLDocumentParserTest
    : public PageTestBase,
      public testing::WithParamInterface<ParserSynchronizationPolicy> {
 public:
  ParserSynchronizationPolicy Policy() const { return GetParam(); }

 protected:
  HTMLDocumentParserTest()
      : PageTestBase(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        original_force_synchronous_parsing_for_testing_(
            Document::ForceSynchronousParsingForTesting()) {
    Document::SetForceSynchronousParsingForTesting(Policy() ==
                                                   kForceSynchronousParsing);
  }
  ~HTMLDocumentParserTest() override {
    // Finish the pending tasks which may require the runtime enabled flags,
    // before restoring the flags.
    base::RunLoop().RunUntilIdle();
    Document::SetForceSynchronousParsingForTesting(
        original_force_synchronous_parsing_for_testing_);
  }

  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().SetURL(KURL("https://example.test"));
  }

  HTMLDocumentParser* CreateParser(HTMLDocument& document,
                                   const AtomicString& encoding = g_null_atom) {
    auto* parser =
        MakeGarbageCollected<HTMLDocumentParser>(document, GetParam(), nullptr);
    std::unique_ptr<TextResourceDecoder> decoder(
        BuildTextResourceDecoder(document.GetFrame(), document.Url(),
                                 AtomicString("text/html"), encoding));
    parser->SetDecoder(std::move(decoder));
    return parser;
  }

  HTMLDocumentParser* CreateTextDocumentParser() {
    Document* document =
        DocumentInit::Create()
            .WithWindow(GetFrame().DomWindow(), /*owner_document=*/nullptr)
            .WithTypeFrom(String("text/plain"))
            .CreateDocument();
    DCHECK(document->IsTextDocument());
    return static_cast<HTMLDocumentParser*>(document->OpenForNavigation(
        GetParam(), AtomicString("text/plain"), g_null_atom));
  }

  void ParseAttrCacheTestDocumentAndVerifyDOM();

 private:
  bool original_force_synchronous_parsing_for_testing_;
};

class HTMLDocumentParserFastElementInsertSimTest : public SimTest {};
class HTMLDocumentParserReleasePendingTextSimTest : public SimTest {};

// Calls DocumentParser::Detach() in the destructor. Used to ensure detach is
// called, as otherwise some assertions may be triggered.
class [[nodiscard]] ScopedParserDetacher {
  STACK_ALLOCATED();

 public:
  explicit ScopedParserDetacher(DocumentParser* parser) : parser_(parser) {}

  explicit ScopedParserDetacher(HTMLDocumentParser* parser)
      : ScopedParserDetacher(static_cast<DocumentParser*>(parser)) {}

  ~ScopedParserDetacher() { parser_->Detach(); }

 private:
  DocumentParser* parser_;
};

// Enables the kDeferTreeBuilderFlush feature with deterministic backoff
// parameters, and refreshes HTMLTreeBuilder's cached feature values.
//
// The parameters are chosen to mirror production while keeping the clock
// arithmetic in the tests simple:
//   - initial_interval (16ms) and multiplier (2.0) match the production
//     defaults (see blink::features::kDeferTreeBuilderFlush*). 16ms is also
//     small enough that a single FastForwardBy() just past it (20ms) crosses
//     exactly one interval.
//   - max_interval is deliberately shortened from the production default of 2s
//     to 160ms so the tests never have to advance the clock by seconds.
void EnableDeferTreeBuilderFlushForTest(
    base::test::ScopedFeatureList& scoped_feature_list) {
  base::FieldTrialParams params;
  params["initial_interval"] = "16ms";
  params["max_interval"] = "160ms";
  params["multiplier"] = "2.0";
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kDeferTreeBuilderFlush, params);
  HTMLTreeBuilder::ResetCachedFeaturesForTesting();
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(HTMLDocumentParserTest,
                         HTMLDocumentParserTest,
                         testing::Values(kForceSynchronousParsing,
                                         kAllowDeferredParsing));

TEST_P(HTMLDocumentParserTest, StopThenPrepareToStopShouldNotCrash) {
  auto& document = To<HTMLDocument>(GetDocument());
  DocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(base::byte_span_from_cstring("<html>"));
  // These methods are not supposed to be called one after the other, but in
  // practice it can happen (e.g. if navigation is aborted).
  parser->StopParsing();
  parser->PrepareToStopParsing();
}

TEST_P(HTMLDocumentParserTest, DeferTreeBuilderFlush) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableDeferTreeBuilderFlushForTest(scoped_feature_list);
  auto& document = To<HTMLDocument>(GetDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  // Append a chunk of data with a script tag (kTextMode) and run the
  // tasks that were queued by Flush() without advancing the clock.
  parser->AppendBytes(base::byte_span_from_cstring("<script>aaa"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // The first flush in kTextMode is allowed immediately.
  Element* script = document.QuerySelector(AtomicString("script"));
  ASSERT_TRUE(script);
  ASSERT_TRUE(script->firstChild());
  EXPECT_EQ(Node::kTextNode, script->firstChild()->getNodeType());
  EXPECT_EQ("aaa", script->firstChild()->nodeValue());

  // Append a second chunk. Flushes should now be deferred.
  parser->AppendBytes(base::byte_span_from_cstring("bbb"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // Text node should still only contain "aaa".
  EXPECT_EQ("aaa", script->firstChild()->nodeValue());

  // Fast forward by more than the initial interval (16ms).
  task_environment().FastForwardBy(base::Milliseconds(20));
  parser->AppendBytes(base::byte_span_from_cstring("ccc"));
  task_environment().FastForwardBy(base::TimeDelta());

  // Now it should contain "aaabbbccc".
  EXPECT_EQ(1u, script->childNodes()->length());
  EXPECT_EQ("aaabbbccc", script->firstChild()->nodeValue());

  // Append a fourth chunk. Flushes should now be deferred again because the
  // interval doubled to 32ms.
  parser->AppendBytes(base::byte_span_from_cstring("ddd"));
  // Check that it is deferred.
  EXPECT_EQ("aaabbbccc", script->firstChild()->nodeValue());

  // Now close the script. Leaving kTextMode should cause everything to be
  // flushed.
  parser->AppendBytes(base::byte_span_from_cstring("</script>"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  ASSERT_TRUE(script->firstChild());
  EXPECT_EQ(Node::kTextNode, script->firstChild()->getNodeType());
  EXPECT_EQ("aaabbbcccddd", script->firstChild()->nodeValue());
}

TEST_P(HTMLDocumentParserTest, DeferTreeBuilderFlushEOF) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableDeferTreeBuilderFlushForTest(scoped_feature_list);
  auto& document = To<HTMLDocument>(GetDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  // Append a chunk of data with a script tag (kTextMode) and run the tasks
  // that were queued by Flush() without advancing the clock.
  parser->AppendBytes(base::byte_span_from_cstring("<script>aaa"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // The first flush in kTextMode is allowed immediately.
  Element* script = document.QuerySelector(AtomicString("script"));
  ASSERT_TRUE(script);
  ASSERT_TRUE(script->firstChild());
  EXPECT_EQ("aaa", script->firstChild()->nodeValue());

  // Append a second chunk (this should be deferred).
  parser->AppendBytes(base::byte_span_from_cstring("bbb"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // Should still be "aaa".
  EXPECT_EQ("aaa", script->firstChild()->nodeValue());

  // Close the stream without an explicit end tag to make sure the text node is
  // still created.
  static_cast<DocumentParser*>(parser)->Finish();

  // Run any queued tasks without advancing the clock.
  task_environment().FastForwardBy(base::TimeDelta());

  ASSERT_TRUE(script->firstChild());
  EXPECT_EQ(Node::kTextNode, script->firstChild()->getNodeType());
  EXPECT_EQ("aaabbb", script->firstChild()->nodeValue());
}

TEST_P(HTMLDocumentParserTest, DeferTreeBuilderFlushDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kDeferTreeBuilderFlush);
  HTMLTreeBuilder::ResetCachedFeaturesForTesting();
  auto& document = To<HTMLDocument>(GetDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  // With the flush deferring feature disabled, flushes in kTextMode should
  // happen immediately.
  parser->AppendBytes(base::byte_span_from_cstring("<script>aaa"));
  parser->Flush();
  // Run the tasks that were queued by Flush() without advancing the clock.
  task_environment().FastForwardBy(base::TimeDelta());

  Element* script = document.QuerySelector(AtomicString("script"));
  ASSERT_TRUE(script);
  ASSERT_TRUE(script->firstChild());
  EXPECT_EQ(Node::kTextNode, script->firstChild()->getNodeType());
  EXPECT_EQ("aaa", script->firstChild()->nodeValue());

  // Append a second chunk. It should also flush immediately.
  parser->AppendBytes(base::byte_span_from_cstring("bbb"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  EXPECT_EQ("aaabbb", script->firstChild()->nodeValue());
}

TEST_P(HTMLDocumentParserTest, DeferTreeBuilderFlushInTextDocument) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableDeferTreeBuilderFlushForTest(scoped_feature_list);
  // In-body flush deferral is active for text documents.
  auto* parser = CreateTextDocumentParser();
  ScopedParserDetacher detacher(parser);
  Document* document = parser->GetDocument();

  // The TextDocumentParser inserts the UA <pre> and switches the tokenizer to
  // PLAINTEXT on the first AppendBytes(), so the raw text below becomes an
  // in-body text run inside that <pre>. TextDocumentParser automatically
  // inserts the fake <pre> and flushes the initial setup immediately.
  parser->AppendBytes(base::byte_span_from_cstring("aaa"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // The first in-body flush is allowed immediately.
  Element* pre = document->QuerySelector(AtomicString("pre"));
  ASSERT_TRUE(pre);
  ASSERT_TRUE(pre->firstChild());
  EXPECT_EQ(Node::kTextNode, pre->firstChild()->getNodeType());
  EXPECT_EQ("aaa", pre->firstChild()->nodeValue());

  // Append a second chunk. Flushes should now be deferred.
  parser->AppendBytes(base::byte_span_from_cstring("bbb"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  // Text node should still only contain "aaa".
  EXPECT_EQ("aaa", pre->firstChild()->nodeValue());

  // Fast forward by more than the initial interval (16ms).
  task_environment().FastForwardBy(base::Milliseconds(20));
  parser->AppendBytes(base::byte_span_from_cstring("ccc"));
  task_environment().FastForwardBy(base::TimeDelta());

  // Now it should contain "aaabbbccc", and remain a single coalesced Text node
  // (no O(n^2) fragmentation into multiple sibling nodes).
  EXPECT_EQ(1u, pre->childNodes()->length());
  EXPECT_EQ("aaabbbccc", pre->firstChild()->nodeValue());

  // Append a fourth chunk. Flushes should be deferred again because the
  // interval doubled to 32ms.
  parser->AppendBytes(base::byte_span_from_cstring("ddd"));
  EXPECT_EQ("aaabbbccc", pre->firstChild()->nodeValue());

  // Finish the parser stream to force the final flush.
  static_cast<DocumentParser*>(parser)->Finish();
  task_environment().FastForwardBy(base::TimeDelta());

  ASSERT_TRUE(pre->firstChild());
  EXPECT_EQ(Node::kTextNode, pre->firstChild()->getNodeType());
  EXPECT_EQ(1u, pre->childNodes()->length());
  EXPECT_EQ("aaabbbcccddd", pre->firstChild()->nodeValue());
}

TEST_P(HTMLDocumentParserTest,
       DeferTreeBuilderFlushNotDeferredForHtmlDocument) {
  base::test::ScopedFeatureList scoped_feature_list;
  EnableDeferTreeBuilderFlushForTest(scoped_feature_list);
  // In-body deferral is scoped to text documents, so an ordinary HTML
  // document's in-body text run must not be deferred.
  auto& document = To<HTMLDocument>(GetDocument());
  ASSERT_FALSE(document.IsTextDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<pre>aaa"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  Element* pre = document.QuerySelector(AtomicString("pre"));
  ASSERT_TRUE(pre);
  ASSERT_TRUE(pre->firstChild());
  EXPECT_EQ("aaa", pre->firstChild()->nodeValue());

  // The second chunk flushes immediately even without advancing the clock,
  // because deferral does not apply to HTML documents.
  parser->AppendBytes(base::byte_span_from_cstring("bbb"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  EXPECT_EQ("aaabbb", pre->firstChild()->nodeValue());
}

TEST_P(HTMLDocumentParserTest, HasNoPendingWorkAfterStopParsing) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  DocumentParser* control_parser = static_cast<DocumentParser*>(parser);
  ScopedParserDetacher detacher(control_parser);
  control_parser->AppendBytes(base::byte_span_from_cstring("<html>"));
  control_parser->StopParsing();
  EXPECT_FALSE(parser->HasPendingWorkScheduledForTesting());
}

TEST_P(HTMLDocumentParserTest, HasNoPendingWorkAfterStopParsingThenAppend) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  DocumentParser* control_parser = static_cast<DocumentParser*>(parser);
  ScopedParserDetacher detacher(control_parser);
  control_parser->AppendBytes(base::byte_span_from_cstring("<html>"));
  control_parser->StopParsing();
  control_parser->AppendBytes(base::byte_span_from_cstring("<head>"));
  EXPECT_FALSE(parser->HasPendingWorkScheduledForTesting());
}

TEST_P(HTMLDocumentParserTest, HasNoPendingWorkAfterDetach) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  DocumentParser* control_parser = static_cast<DocumentParser*>(parser);
  control_parser->AppendBytes(base::byte_span_from_cstring("<html>"));
  control_parser->Detach();
  EXPECT_FALSE(parser->HasPendingWorkScheduledForTesting());
}

TEST_P(HTMLDocumentParserTest, AppendPrefetch) {
  auto& document = To<HTMLDocument>(GetDocument());
  ProvideNoStatePrefetchClientTo(
      *document.GetPage(), MakeGarbageCollected<MockNoStatePrefetchClient>(
                               *document.GetPage(), true));
  EXPECT_TRUE(document.IsPrefetchOnly());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<httttttt"));
  // The bytes are forwarded to the preload scanner, not to the tokenizer.
  HTMLParserScriptRunnerHost* script_runner_host =
      parser->AsHTMLParserScriptRunnerHostForTesting();
  EXPECT_TRUE(script_runner_host->HasPreloadScanner());
  // Finishing should not cause parsing to start (verified via an internal
  // DCHECK).
  EXPECT_FALSE(parser->DidPumpTokenizerForTesting());
  static_cast<DocumentParser*>(parser)->Finish();
  EXPECT_FALSE(parser->DidPumpTokenizerForTesting());
  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, AppendNoPrefetch) {
  auto& document = To<HTMLDocument>(GetDocument());
  EXPECT_FALSE(document.IsPrefetchOnly());
  // Use ForceSynchronousParsing to allow calling append().
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<htttttt"));
  test::RunPendingTasks();
  // The bytes are forwarded to the tokenizer.
  HTMLParserScriptRunnerHost* script_runner_host =
      parser->AsHTMLParserScriptRunnerHostForTesting();
  EXPECT_EQ(script_runner_host->HasPreloadScanner(),
            GetParam() == kAllowDeferredParsing);
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());
  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstruction) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target data?>"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("data", pi->data());

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstructionSimpleAttribute) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target name=\"n\">"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("name=\"n\"", pi->data());
  EXPECT_EQ("n", pi->getAttribute(AtomicString("name")));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstructionAttributeChange) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target name=\"n\">"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("name=\"n\"", pi->data());
  EXPECT_EQ("n", pi->getAttribute(AtomicString("name")));
  pi->setData("name=\"m\" value=\"v\"");
  EXPECT_EQ("name=\"m\" value=\"v\"", pi->data());
  EXPECT_EQ("m", pi->getAttribute(AtomicString("name")));
  EXPECT_EQ("v", pi->getAttribute(AtomicString("value")));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstructionGTSign) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target name=\"n\">"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);

  // Unquoted attributes are invalid XML and fail to parse entirely.
  pi->setData("name=n > value=v");
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("name=n > value=v", pi->data());
  EXPECT_EQ(g_null_atom, pi->getAttribute(AtomicString("name")));
  EXPECT_EQ(g_null_atom, pi->getAttribute(AtomicString("value")));

  // Quoted attribute containing '>' is valid XML.
  pi->setData("name=\"n > value=v\"");
  EXPECT_EQ("name=\"n > value=v\"", pi->data());
  EXPECT_EQ("n > value=v", pi->getAttribute(AtomicString("name")));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstructionEmptyAttribute) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target name=\"\">"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("name=\"\"", pi->data());
  EXPECT_EQ("", pi->getAttribute(AtomicString("name")));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, ProcessingInstructionAttributeNoQuotes) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring("<?target name=v>"));
  test::RunPendingTasks();

  Node* last = document.lastChild();
  ASSERT_TRUE(last);
  EXPECT_EQ(Node::kProcessingInstructionNode, last->getNodeType());
  ProcessingInstruction* pi = To<ProcessingInstruction>(last);
  EXPECT_EQ("target", pi->target());
  EXPECT_EQ("name=v", pi->data());
  EXPECT_EQ(g_null_atom, pi->getAttribute(AtomicString("name")));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

class HTMLDocumentParserThreadedPreloadYieldModeScannerTest
    : public HTMLDocumentParserTest {
 public:
  HTMLDocumentParserThreadedPreloadYieldModeScannerTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kThreadedPreloadScanner,
          {{"preload-processing-mode", "yield"}}}},
        /*disabled_features=*/
        {});
    HTMLDocumentParser::ResetCachedFeaturesForTesting();
    EXPECT_TRUE(
        base::FeatureList::IsEnabled(features::kThreadedPreloadScanner));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(HTMLDocumentParserThreadedPreloadYieldModeScannerTest,
                         HTMLDocumentParserThreadedPreloadYieldModeScannerTest,
                         testing::Values(kForceSynchronousParsing,
                                         kAllowDeferredParsing));

TEST_P(HTMLDocumentParserThreadedPreloadYieldModeScannerTest,
       BasicPendingPreloadsBehaviour) {
  auto& document = To<HTMLDocument>(GetDocument());
  document.Fetcher()->EnableIsPreloadedForTest();
  HTMLDocumentParser* parser = CreateParser(document);
  EXPECT_FALSE(parser->HasPendingPreloads());
  parser->AppendBytes(base::byte_span_from_cstring("<img src='preload.png'>"));

  const auto preload_url =
      document.CompleteURL("https://example.test/preload.png");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return document.Fetcher()->AllResources().Contains(preload_url);
  }));
  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();

  EXPECT_FALSE(parser->HasPendingPreloads());
  if (Policy() == kAllowDeferredParsing) {
    // There are no more pending preloads, but ensure we had one and it has been
    // processed OR the preload URL has been regularly loaded.
    EXPECT_TRUE(document.Fetcher()->IsPreloadedForTest(preload_url) ||
                document.Fetcher()->AllResources().Contains(preload_url));
  } else {
    EXPECT_FALSE(document.Fetcher()->IsPreloadedForTest(preload_url));
  }
}

class HTMLDocumentParserThreadedPreloadScannerTest : public PageTestBase {
 protected:
  HTMLDocumentParserThreadedPreloadScannerTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kThreadedPreloadScanner, features::kPrecompileInlineScripts},
        {});
    HTMLDocumentParser::ResetCachedFeaturesForTesting();
  }

  ~HTMLDocumentParserThreadedPreloadScannerTest() override {
    scoped_feature_list_.Reset();
    HTMLDocumentParser::ResetCachedFeaturesForTesting();
  }

  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().SetURL(KURL("https://example.test"));
  }

  HTMLDocumentParser* CreateParser(HTMLDocument& document) {
    return MakeGarbageCollected<HTMLDocumentParser>(
        document, kAllowDeferredParsing, nullptr);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(HTMLDocumentParserThreadedPreloadScannerTest,
       TakeBackgroundScanCallback) {
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  // First append "foo" script which should be passed through to the scanner.
  parser->AppendDecodedData("<script>foo</script>", DocumentEncodingData());
  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();
  EXPECT_TRUE(parser->HasInlineScriptStreamerForTesting("foo"));

  // Now take the callback.
  auto callback =
      static_cast<DocumentParser*>(parser)->TakeBackgroundScanCallback();

  // Append "bar" script which should not be passed to the scanner.
  parser->AppendDecodedData("<script>bar</script>", DocumentEncodingData());
  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();
  EXPECT_FALSE(parser->HasInlineScriptStreamerForTesting("bar"));

  // Append "baz" script to the callback which should be passed to the scanner.
  callback.Run("<script>baz</script>");
  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();
  EXPECT_TRUE(parser->HasInlineScriptStreamerForTesting("baz"));

  static_cast<DocumentParser*>(parser)->StopParsing();
}

class HTMLDocumentParserProcessImmediatelyTest : public PageTestBase {
 protected:
  void SetUp() override {
    PageTestBase::SetUp();
    GetDocument().SetURL(KURL("https://example.test"));
  }

  void TearDown() override {
    url_test_helpers::UnregisterAllURLsAndClearMemoryCache();
    HTMLDocumentParser::ResetCachedFeaturesForTesting();
    PageTestBase::TearDown();
  }

  static HTMLDocumentParser* CreateParser(HTMLDocument& document) {
    auto* parser = MakeGarbageCollected<HTMLDocumentParser>(
        document, kAllowDeferredParsing, nullptr);
    std::unique_ptr<TextResourceDecoder> decoder(
        BuildTextResourceDecoder(document.GetFrame(), document.Url(),
                                 AtomicString("text/html"), g_null_atom));
    parser->SetDecoder(std::move(decoder));
    return parser;
  }

  static HTMLDocumentParser* ConfigureWebViewHelperForChildFrameAndCreateParser(
      frame_test_helpers::WebViewHelper& web_view_helper) {
    std::string base_url = "http://internal.test/";
    url_test_helpers::RegisterMockedURLLoadFromBase(
        WebString::FromUtf8(base_url), test::CoreTestDataPath(),
        WebString("visible_iframe.html"));
    url_test_helpers::RegisterMockedURLLoadFromBase(
        WebString::FromUtf8(base_url), test::CoreTestDataPath(),
        WebString("single_iframe.html"));

    WebViewImpl* web_view_impl =
        web_view_helper.InitializeAndLoad(base_url + "single_iframe.html");

    web_view_impl->MainFrameWidget()->UpdateAllLifecyclePhases(
        DocumentUpdateReason::kTest);

    Document* top_doc =
        web_view_impl->MainFrameImpl()->GetFrame()->GetDocument();
    auto* iframe =
        To<HTMLIFrameElement>(top_doc->QuerySelector(AtomicString("iframe")));
    Document* child_document = iframe->contentDocument();
    return child_document ? CreateParser(To<HTMLDocument>(*child_document))
                          : nullptr;
  }
};

TEST_F(HTMLDocumentParserProcessImmediatelyTest, FirstChunk) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kProcessHtmlDataImmediately,
      {{features::kProcessHtmlDataImmediatelyFirstChunk.name, "true"},
       {features::kProcessHtmlDataImmediatelyMainFrame.name, "true"}});
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(base::byte_span_from_cstring("<htttttt"));
  // Because kProcessHtmlDataImmediatelyFirstChunk is set,
  // DidPumpTokenizerForTesting() should be true.
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());
  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_F(HTMLDocumentParserProcessImmediatelyTest, SecondChunk) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kProcessHtmlDataImmediately,
      {{features::kProcessHtmlDataImmediatelySubsequentChunks.name, "true"},
       {features::kProcessHtmlDataImmediatelyMainFrame.name, "true"}});
  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);
  const auto kBytes = base::byte_span_from_cstring("<div><div><div>");
  parser->AppendBytes(kBytes);
  // The first chunk should not have been processed yet (it was scheduled).
  EXPECT_FALSE(parser->DidPumpTokenizerForTesting());
  test::RunPendingTasks();
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());
  EXPECT_EQ(1u, parser->GetChunkCountForTesting());
  parser->AppendBytes(kBytes);
  // As kProcessHtmlDataImmediatelySubsequentChunks is true, the second chunk
  // should be processed immediately.
  EXPECT_EQ(2u, parser->GetChunkCountForTesting());
  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_F(HTMLDocumentParserProcessImmediatelyTest, FirstChunkChildFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kProcessHtmlDataImmediately,
      {{features::kProcessHtmlDataImmediatelyChildFrame.name, "true"},
       {features::kProcessHtmlDataImmediatelyFirstChunk.name, "true"}});
  frame_test_helpers::WebViewHelper web_view_helper;
  HTMLDocumentParser* parser =
      ConfigureWebViewHelperForChildFrameAndCreateParser(web_view_helper);
  ASSERT_TRUE(parser);
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(base::byte_span_from_cstring("<div><div><div>"));
  // The first chunk should been processed.
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());

  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_F(HTMLDocumentParserProcessImmediatelyTest, FirstChunkDelayedChildFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kProcessHtmlDataImmediately,
      {{features::kProcessHtmlDataImmediatelyChildFrame.name, "true"},
       {features::kProcessHtmlDataImmediatelyFirstChunk.name, "false"}});
  frame_test_helpers::WebViewHelper web_view_helper;
  HTMLDocumentParser* parser =
      ConfigureWebViewHelperForChildFrameAndCreateParser(web_view_helper);
  ASSERT_TRUE(parser);
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(base::byte_span_from_cstring("<div><div><div>"));
  // The first chunk should not been processed.
  EXPECT_FALSE(parser->DidPumpTokenizerForTesting());

  // Cancel any pending work to make sure that RuntimeFeatures DCHECKs do not
  // fire.
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_F(HTMLDocumentParserProcessImmediatelyTest,
       DefersWhenThreadedPreloadScannerActive) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kProcessHtmlDataImmediately,
        {{features::kProcessHtmlDataImmediatelyFirstChunk.name, "true"},
         {features::kProcessHtmlDataImmediatelySubsequentChunks.name, "true"},
         {features::kProcessHtmlDataImmediatelyMainFrame.name, "true"}}},
       {features::kThreadedPreloadScanner, {}}},
      {});
  HTMLDocumentParser::ResetCachedFeaturesForTesting();

  auto& document = To<HTMLDocument>(GetDocument());
  HTMLDocumentParser* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);
  const auto kBytes = base::byte_span_from_cstring("<div><div><div>");

  // With `background_scanner_` active on the main frame, both first and
  // subsequent chunks must defer parsing rather than pumping synchronously.
  parser->AppendBytes(kBytes);
  EXPECT_FALSE(parser->DidPumpTokenizerForTesting());
  test::RunPendingTasks();
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());
  EXPECT_EQ(1u, parser->GetChunkCountForTesting());

  parser->AppendBytes(kBytes);
  EXPECT_EQ(1u, parser->GetChunkCountForTesting());
  test::RunPendingTasks();
  EXPECT_EQ(2u, parser->GetChunkCountForTesting());

  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_F(HTMLDocumentParserProcessImmediatelyTest,
       ChildFrameProcessesImmediatelyWithMainFrameOnlyThreadedPreloadScanner) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kProcessHtmlDataImmediately,
        {{features::kProcessHtmlDataImmediatelyChildFrame.name, "true"},
         {features::kProcessHtmlDataImmediatelyFirstChunk.name, "true"}}},
       {features::kThreadedPreloadScanner, {{"scan-main-frame-only", "true"}}}},
      {});
  HTMLDocumentParser::ResetCachedFeaturesForTesting();

  frame_test_helpers::WebViewHelper web_view_helper;
  HTMLDocumentParser* parser =
      ConfigureWebViewHelperForChildFrameAndCreateParser(web_view_helper);
  ASSERT_TRUE(parser);
  ScopedParserDetacher detacher(parser);

  // Child frames do not create `background_scanner_` under the default
  // `scan-main-frame-only=true` config, so immediate parsing still applies.
  parser->AppendBytes(base::byte_span_from_cstring("<div><div><div>"));
  EXPECT_TRUE(parser->DidPumpTokenizerForTesting());

  HTMLDocumentParser::FlushPreloadScannerThreadForTesting();
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, TraceExportPrivacyGatingWhenDebugDisabled) {
  base::test::TracingEnvironment tracing_environment;
  auto& document = To<HTMLDocument>(GetDocument());
  auto* div = MakeGarbageCollected<HTMLDivElement>(document);
  div->SetIdAttribute(AtomicString("slot-1"));
  document.body()->AppendChild(div);

  trace_analyzer::Start("blink");

  document.write("<p>written</p>");
  div->SetInnerHTMLWithoutTrustedTypes("<span>fast</span>");

  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(
      base::byte_span_from_cstring("<div id='stream'>hello</div>"));
  parser->Flush();
  static_cast<DocumentParser*>(parser)->StopParsing();

  auto analyzer = trace_analyzer::Stop();
  analyzer->AssociateBeginEndEvents();
  analyzer->MergeAssociatedEventArgs();

  using trace_analyzer::Query;
  Query is_slice_start = Query::EventPhaseIs(TRACE_EVENT_PHASE_BEGIN) ||
                         Query::EventPhaseIs(TRACE_EVENT_PHASE_COMPLETE);

  trace_analyzer::TraceEventVector insert_events;
  analyzer->FindEvents(
      Query::EventNameIs("HTMLDocumentParser::insert") && is_slice_start,
      &insert_events);
  ASSERT_GE(insert_events.size(), 1u);
  EXPECT_TRUE(insert_events[0]->HasNumberArg("size"));
  EXPECT_TRUE(insert_events[0]->HasNumberArg("is_detached_doc"));
  EXPECT_FALSE(insert_events[0]->HasStringArg("html_content"));
  EXPECT_FALSE(insert_events[0]->HasStringArg("html_preview"));
  EXPECT_FALSE(insert_events[0]->HasStringArg("document_url"));

  trace_analyzer::TraceEventVector fragment_events;
  analyzer->FindEvents(
      Query::EventNameIs("ParseHTMLFragment") && is_slice_start,
      &fragment_events);
  ASSERT_GE(fragment_events.size(), 1u);
  EXPECT_TRUE(fragment_events[0]->HasNumberArg("size"));
  EXPECT_TRUE(fragment_events[0]->HasNumberArg("parsed_fast_path"));
  EXPECT_FALSE(fragment_events[0]->HasStringArg("html_content"));
  EXPECT_FALSE(fragment_events[0]->HasStringArg("context_element"));
  EXPECT_FALSE(fragment_events[0]->HasStringArg("context_element_id"));

  trace_analyzer::TraceEventVector append_events;
  analyzer->FindEvents(
      Query::EventNameIs("HTMLDocumentParser::append") && is_slice_start,
      &append_events);
  ASSERT_GE(append_events.size(), 1u);
  EXPECT_TRUE(append_events.back()->HasNumberArg("size"));
  EXPECT_TRUE(append_events.back()->HasNumberArg("is_fragment"));
  EXPECT_FALSE(append_events.back()->HasStringArg("html_content"));
}

TEST_P(HTMLDocumentParserTest, TraceExportStreamingAppendWithHtmlContent) {
  base::test::TracingEnvironment tracing_environment;
  auto& document = To<HTMLDocument>(GetDocument());
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  trace_analyzer::Start(
      "blink," TRACE_DISABLED_BY_DEFAULT("blink.debug.html_content"));

  const char kChunk[] = "<div id='streamed'>chunk1</div>";
  parser->AppendBytes(base::byte_span_from_cstring(kChunk));
  parser->Flush();
  static_cast<DocumentParser*>(parser)->StopParsing();

  auto analyzer = trace_analyzer::Stop();
  analyzer->AssociateBeginEndEvents();
  analyzer->MergeAssociatedEventArgs();

  using trace_analyzer::Query;
  Query is_slice_start = Query::EventPhaseIs(TRACE_EVENT_PHASE_BEGIN) ||
                         Query::EventPhaseIs(TRACE_EVENT_PHASE_COMPLETE);

  trace_analyzer::TraceEventVector append_events;
  analyzer->FindEvents(
      Query::EventNameIs("HTMLDocumentParser::append") && is_slice_start,
      &append_events);
  ASSERT_EQ(1u, append_events.size());
  const auto* ev = append_events[0];
  EXPECT_EQ(static_cast<int>(sizeof(kChunk) - 1), ev->GetKnownArgAsInt("size"));
  EXPECT_FALSE(ev->GetKnownArgAsBool("is_fragment"));
  EXPECT_FALSE(ev->GetKnownArgAsBool("is_detached_doc"));
  EXPECT_EQ("https://example.test/", ev->GetKnownArgAsString("document_url"));
  EXPECT_FALSE(ev->GetKnownArgAsString("frame").empty());
  EXPECT_EQ(kChunk, ev->GetKnownArgAsString("html_content"));
  EXPECT_EQ(kChunk, ev->GetKnownArgAsString("html_preview"));
}

TEST_P(HTMLDocumentParserTest, TraceExportDocumentWriteAndDetachedDocWrite) {
  base::test::TracingEnvironment tracing_environment;
  auto& document = To<HTMLDocument>(GetDocument());
  Document* detached_doc =
      document.implementation().createHTMLDocument(g_empty_string);
  ASSERT_TRUE(detached_doc);
  ASSERT_EQ(nullptr, detached_doc->GetFrame());

  trace_analyzer::Start(
      "blink," TRACE_DISABLED_BY_DEFAULT("blink.debug.html_content"));

  const char kLiveHtml[] = "<div id='live'>live</div>";
  const char kDetachedHtml[] =
      "<script>window.jsl.dh('slot-1','<b>aio</b>');</script>";
  document.write(kLiveHtml);
  detached_doc->write(kDetachedHtml);

  auto analyzer = trace_analyzer::Stop();
  analyzer->AssociateBeginEndEvents();
  analyzer->MergeAssociatedEventArgs();

  using trace_analyzer::Query;
  Query is_slice_start = Query::EventPhaseIs(TRACE_EVENT_PHASE_BEGIN) ||
                         Query::EventPhaseIs(TRACE_EVENT_PHASE_COMPLETE);

  trace_analyzer::TraceEventVector insert_events;
  analyzer->FindEvents(
      Query::EventNameIs("HTMLDocumentParser::insert") && is_slice_start,
      &insert_events);
  ASSERT_EQ(2u, insert_events.size());

  EXPECT_FALSE(insert_events[0]->GetKnownArgAsBool("is_detached_doc"));
  EXPECT_EQ("https://example.test/",
            insert_events[0]->GetKnownArgAsString("document_url"));
  EXPECT_EQ(kLiveHtml, insert_events[0]->GetKnownArgAsString("html_content"));

  EXPECT_TRUE(insert_events[1]->GetKnownArgAsBool("is_detached_doc"));
  EXPECT_EQ("https://example.test/",
            insert_events[1]->GetKnownArgAsString("document_url"));
  EXPECT_FALSE(insert_events[1]->GetKnownArgAsString("frame").empty());
  EXPECT_EQ(kDetachedHtml,
            insert_events[1]->GetKnownArgAsString("html_content"));
}

namespace {

class ParsingStateIdObserver final : public IdTargetObserver {
 public:
  ParsingStateIdObserver(Document& document, const AtomicString& id)
      : IdTargetObserver(document.EnsureIdTargetObserverRegistry(), id),
        document_(document),
        id_(id) {}

  void IdTargetChanged() override {
    if (Element* target = document_->getElementById(id_)) {
      observed_finished_on_insert_ = target->IsFinishedParsingChildren();
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(document_);
    IdTargetObserver::Trace(visitor);
  }

  std::optional<bool> observed_finished_on_insert() const {
    return observed_finished_on_insert_;
  }

 private:
  Member<Document> document_;
  AtomicString id_;
  std::optional<bool> observed_finished_on_insert_;
};

}  // namespace

TEST_P(HTMLDocumentParserTest, ElementMarkedParsingChildrenBeforeInsertion) {
  auto& document = To<HTMLDocument>(GetDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  auto* target_observer = MakeGarbageCollected<ParsingStateIdObserver>(
      document, AtomicString("target"));
  auto* fostered_observer = MakeGarbageCollected<ParsingStateIdObserver>(
      document, AtomicString("fostered"));

  parser->AppendBytes(base::byte_span_from_cstring(
      "<!doctype html><body><br id='void-el'><div id='target'><span>text"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  Element* void_el = document.getElementById(AtomicString("void-el"));
  ASSERT_TRUE(void_el);
  EXPECT_TRUE(void_el->IsFinishedParsingChildren());

  Element* target = document.getElementById(AtomicString("target"));
  ASSERT_TRUE(target);
  EXPECT_EQ(false, target_observer->observed_finished_on_insert());
  EXPECT_FALSE(target->IsFinishedParsingChildren());

  parser->AppendBytes(base::byte_span_from_cstring(
      "</span></div><table><div id='fostered'>inside"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  EXPECT_TRUE(target->IsFinishedParsingChildren());
  Element* fostered = document.getElementById(AtomicString("fostered"));
  ASSERT_TRUE(fostered);
  EXPECT_EQ(false, fostered_observer->observed_finished_on_insert());
  EXPECT_FALSE(fostered->IsFinishedParsingChildren());

  parser->AppendBytes(base::byte_span_from_cstring("</div></table>"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(fostered->IsFinishedParsingChildren());

  target_observer->Unregister();
  fostered_observer->Unregister();
  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest, AdoptionAgencyUpdatesParsingChildrenState) {
  auto& document = To<HTMLDocument>(GetDocument());
  if (document.documentElement()) {
    document.removeChild(document.documentElement());
  }
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  parser->AppendBytes(base::byte_span_from_cstring(
      "<!doctype html><body><b><i id='orig'><p>text"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  Element* orig = document.getElementById(AtomicString("orig"));
  ASSERT_TRUE(orig);
  EXPECT_FALSE(orig->IsFinishedParsingChildren());

  // The misnested </b> end tag runs the adoption agency algorithm, replacing
  // the original <i> on the stack of open elements with a clone wrapping <p>.
  parser->AppendBytes(base::byte_span_from_cstring("</b>after"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());

  EXPECT_TRUE(orig->IsFinishedParsingChildren());
  Element* clone = document.QuerySelector(AtomicString("body > i"));
  ASSERT_TRUE(clone);
  EXPECT_NE(orig, clone);
  EXPECT_FALSE(clone->IsFinishedParsingChildren());

  parser->AppendBytes(base::byte_span_from_cstring("</p></i>"));
  parser->Flush();
  task_environment().FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(clone->IsFinishedParsingChildren());

  static_cast<DocumentParser*>(parser)->StopParsing();
}

TEST_P(HTMLDocumentParserTest,
       MetaCharsetCheckNotEmittedWhenHttpHeaderSetsCharset) {
  base::test::TracingEnvironment tracing_environment;
  auto& document = To<HTMLDocument>(GetDocument());
  auto* parser = CreateParser(document, AtomicString("utf-8"));
  ScopedParserDetacher detacher(parser);

  trace_analyzer::Start("devtools.timeline");

  parser->AppendBytes(
      base::byte_span_from_cstring("<!doctype html><html><head>"));
  parser->AppendBytes(base::byte_span_from_cstring(
      "<meta charset=\"utf-8\"></head><body>hello</body></html>"));
  parser->Flush();
  static_cast<DocumentParser*>(parser)->StopParsing();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs("MetaCharsetCheck"),
                       &events);
  EXPECT_TRUE(events.empty());
}

TEST_P(HTMLDocumentParserTest,
       MetaCharsetCheckEmittedOnceAfterDispositionKnown) {
  base::test::TracingEnvironment tracing_environment;
  auto& document = To<HTMLDocument>(GetDocument());
  auto* parser = CreateParser(document);
  ScopedParserDetacher detacher(parser);

  trace_analyzer::Start("devtools.timeline");

  // First chunk leaves meta charset disposition unknown; should not emit an
  // empty MetaCharsetCheck event.
  parser->AppendBytes(
      base::byte_span_from_cstring("<!doctype html><html><head>"));
  parser->AppendBytes(base::byte_span_from_cstring(
      "<meta charset=\"utf-8\"></head><body>hello"));
  parser->AppendBytes(base::byte_span_from_cstring("</body></html>"));
  parser->Flush();
  static_cast<DocumentParser*>(parser)->StopParsing();

  auto analyzer = trace_analyzer::Stop();
  trace_analyzer::TraceEventVector events;
  analyzer->FindEvents(trace_analyzer::Query::EventNameIs("MetaCharsetCheck"),
                       &events);
  ASSERT_EQ(1u, events.size());
  base::DictValue data = events[0]->GetKnownArgAsDict("data");
  EXPECT_EQ("found-in-first-1024-bytes", data.FindStr("disposition"));
}

TEST_P(HTMLDocumentParserTest, FastElementInsertPreservesFormattingAndMathML) {
  static constexpr char kHtml[] =
      R"HTML(<!doctype html><html><head><meta charset="utf-8"><title>t</title></head><body><b class='fmt' data-k='v'><p id='p1'>first</b>second</p><math><annotation-xml encoding='text/html'><div id='in_math'>hi</div></annotation-xml></math></body></html>)HTML";

  enum class FeatureMode { kBaseline, kEnabled };
  auto ParseInnerHTML = [&](FeatureMode mode) -> String {
    ScopedHTMLParserFastElementInsertForTest scoped_feature(
        mode == FeatureMode::kEnabled);
    auto& document = To<HTMLDocument>(GetDocument());
    if (document.documentElement()) {
      document.removeChild(document.documentElement());
    }
    HTMLDocumentParser* parser = CreateParser(document);
    ScopedParserDetacher detacher(parser);
    parser->AppendBytes(base::byte_span_from_cstring(kHtml));
    static_cast<DocumentParser*>(parser)->Finish();
    task_environment().FastForwardBy(base::TimeDelta());
    return document.body()->GetInnerHTMLString();
  };

  const String baseline = ParseInnerHTML(FeatureMode::kBaseline);
  const String fast_path = ParseInnerHTML(FeatureMode::kEnabled);

  EXPECT_EQ(fast_path, baseline);
  EXPECT_NE(fast_path.find("class=\"fmt\""), kNotFound);
  EXPECT_NE(fast_path.find("id=\"in_math\""), kNotFound);
}

TEST_F(HTMLDocumentParserFastElementInsertSimTest,
       PreservesSynchronousCustomElementReactionsOnFormAndFieldSet) {
  const String html = R"HTML(
    <!doctype html>
    <script>
      window.events = [];
      class FormCE extends HTMLElement {
        static formAssociated = true;
        formAssociatedCallback(form) {
          window.events.push('assoc:' + (form ? form.id : 'null'));
        }
      }
      customElements.define('form-ce', FormCE);
      class FieldSetCE extends HTMLElement {
        static formAssociated = true;
        formDisabledCallback(disabled) {
          window.events.push('disabled:' + disabled);
        }
      }
      customElements.define('fs-ce', FieldSetCE);
      class SelectedContentCE extends HTMLElement {
        connectedCallback() {
          window.events.push('sel-connected');
        }
      }
      customElements.define('sel-ce', SelectedContentCE);

      document.write(
          '<form-ce form="f"></form-ce><form id="f"></form>' +
          '<script>window.events.push("after-form");<\/script>' +
          '<fieldset disabled id="fs"><table id="t">' +
          '<script>' +
          'const legend = document.createElement("legend");' +
          'legend.appendChild(document.createElement("fs-ce"));' +
          'document.getElementById("fs").appendChild(legend);' +
          'window.events.push("before-foster-legend");' +
          '<\/script><legend></legend></table></fieldset>' +
          '<script>window.events.push("after-foster-legend");<\/script>' +
          '<rangegroup disabled id="rg"><table id="rt"><script>' +
          'const rgLegend = document.createElement("legend");' +
          'rgLegend.appendChild(document.createElement("fs-ce"));' +
          'document.getElementById("rg").appendChild(rgLegend);' +
          'window.events.push("before-rg-legend");' +
          '<\/script><legend></legend></table></rangegroup>' +
          '<script>window.events.push("after-rg-legend");<\/script>' +
          '<select><option selected><sel-ce></sel-ce></option>' +
          '<script>window.events.push("before-selectedcontent");<\/script>' +
          '<button><selectedcontent></selectedcontent></button>' +
          '<script>window.events.push("after-selectedcontent");<\/script>' +
          '</select>');
      window.events.push('after-write');
      document.title = window.events.join(',');
    </script>
  )HTML";

  enum class FeatureMode { kBaseline, kEnabled };
  auto RunAndGetTitle = [&](FeatureMode mode, const char* url) -> String {
    ScopedHTMLParserFastElementInsertForTest scoped_feature(
        mode == FeatureMode::kEnabled);
    SimRequest request(url, "text/html");
    LoadURL(url);
    request.Complete(html);
    Compositor().BeginFrame();
    return GetDocument().title();
  };

  const String baseline =
      RunAndGetTitle(FeatureMode::kBaseline, "https://example.test/base.html");
  const String fast_path =
      RunAndGetTitle(FeatureMode::kEnabled, "https://example.test/fast.html");

  EXPECT_EQ(fast_path, baseline);
  EXPECT_NE(fast_path.find("assoc:f,after-form"), kNotFound);
  EXPECT_NE(
      fast_path.find("before-foster-legend,disabled:true,after-foster-legend"),
      kNotFound);
  EXPECT_NE(fast_path.find("before-rg-legend,disabled:true,after-rg-legend"),
            kNotFound);
  EXPECT_NE(fast_path.find(
                "before-selectedcontent,sel-connected,after-selectedcontent"),
            kNotFound);
}

void HTMLDocumentParserTest::ParseAttrCacheTestDocumentAndVerifyDOM() {
  // Include 18-char value (`a0...z` vs `a1...z`) and unknown attribute name
  // (`data-a...z` vs `data-c...z`) pairs that match at FingerprintHash sampled
  // indices (0, 6, 12, 17) to exercise collision eviction.
  static constexpr char kHtml[] = R"HTML(<!doctype html>
<html>
  <head>
    <meta charset="utf-8">
  </head>
  <body>
    <div id='a'
         class='repeated-long-class-name-0123456789'
         data-tracking-id='payload-repeated-value-0123456789'
         data-tracking-id='duplicate-ignored'
         data-axxxxxbxxxxxz='a0xxxxbxxxxxcxxxxz'
         aria-label='short'></div>
    <div id='b'
         is='my-div'
         customelementregistry=''
         class='repeated-long-class-name-0123456789'
         data-tracking-id='distinct-long-value-0123456789'
         data-cxxxxxbxxxxxz='a1xxxxbxxxxxcxxxxz'></div>
    <span id='c' data-empty></span>
    <body customelementregistry=''>
  </body>
</html>)HTML";
  auto& document = To<HTMLDocument>(GetDocument());
  if (Element* root = document.documentElement()) {
    document.removeChild(root);
  }
  CustomElementRegistry* registry = document.customElementRegistry();
  ASSERT_TRUE(registry);
  auto* parser =
      MakeGarbageCollected<HTMLDocumentParser>(document, GetParam(), registry);
  std::unique_ptr<TextResourceDecoder> decoder(
      BuildTextResourceDecoder(document.GetFrame(), document.Url(),
                               AtomicString("text/html"), g_null_atom));
  parser->SetDecoder(std::move(decoder));
  ScopedParserDetacher detacher(parser);
  parser->AppendBytes(base::byte_span_from_cstring(kHtml));
  static_cast<DocumentParser*>(parser)->Finish();
  task_environment().FastForwardBy(base::TimeDelta());

  Element* div_a = GetElementById("a");
  Element* div_b = GetElementById("b");
  Element* span_c = GetElementById("c");
  ASSERT_TRUE(div_a);
  ASSERT_TRUE(div_b);
  ASSERT_TRUE(span_c);
  EXPECT_EQ(div_a->getAttribute(AtomicString("class")),
            "repeated-long-class-name-0123456789");
  EXPECT_EQ(div_a->getAttribute(AtomicString("data-tracking-id")),
            "payload-repeated-value-0123456789");
  EXPECT_EQ(div_a->getAttribute(AtomicString("data-axxxxxbxxxxxz")),
            "a0xxxxbxxxxxcxxxxz");
  EXPECT_EQ(div_a->getAttribute(AtomicString("aria-label")), "short");
  EXPECT_EQ(div_a->customElementRegistry(), registry);
  EXPECT_EQ(div_b->getAttribute(AtomicString("class")),
            "repeated-long-class-name-0123456789");
  EXPECT_EQ(div_b->getAttribute(AtomicString("data-tracking-id")),
            "distinct-long-value-0123456789");
  EXPECT_EQ(div_b->getAttribute(AtomicString("data-cxxxxxbxxxxxz")),
            "a1xxxxbxxxxxcxxxxz");
  EXPECT_EQ(div_b->getAttribute(AtomicString("is")), "my-div");
  EXPECT_EQ(div_b->IsValue(), "my-div");
  EXPECT_EQ(div_b->getAttribute(AtomicString("customelementregistry")),
            g_empty_atom);
  EXPECT_EQ(div_b->customElementRegistry(), nullptr);
  EXPECT_EQ(span_c->getAttribute(AtomicString("data-empty")), g_empty_atom);
  ASSERT_TRUE(document.body());
  EXPECT_EQ(document.body()->customElementRegistry(), nullptr);
}

TEST_P(HTMLDocumentParserTest,
       ParserAttrCachePreservesRepeatedAndSpecialAttrs) {
  ASSERT_TRUE(RuntimeEnabledFeatures::HTMLParserAttrCacheEnabled());
  ASSERT_NO_FATAL_FAILURE(ParseAttrCacheTestDocumentAndVerifyDOM());

  ScopedHTMLParserAttrCacheForTest scoped_disabled(false);
  ASSERT_NO_FATAL_FAILURE(ParseAttrCacheTestDocumentAndVerifyDOM());
}

TEST_P(HTMLDocumentParserTest, BuiltinElementFastPathMatchesBaseline) {
  auto ParseAndVerify = [&](bool enable_fast_path, String& inner_html_out) {
    static constexpr char kHtml[] = R"HTML(<!doctype html>
<html>
  <head>
    <meta charset="utf-8">
    <title>t</title>
  </head>
  <body>
    <form id='f'>
      <input id='i1' name='n'>
    </form>
    <div id='d' is='my-div'>customized</div>
    <div id='d2' is=''>empty is</div>
    <my-widget id='w' data-x='1'>text</my-widget>
  </body>
</html>)HTML";
    ScopedHTMLParserBuiltinElementFastPathForTest scoped_feature(
        enable_fast_path);
    auto& document = To<HTMLDocument>(GetDocument());
    if (Element* root = document.documentElement()) {
      document.removeChild(root);
    }
    HTMLDocumentParser* parser = CreateParser(document);
    ScopedParserDetacher detacher(parser);
    parser->AppendBytes(base::byte_span_from_cstring(kHtml));
    static_cast<DocumentParser*>(parser)->Finish();
    task_environment().FastForwardBy(base::TimeDelta());

    Element* form = GetElementById("f");
    Element* input = GetElementById("i1");
    Element* customized_div = GetElementById("d");
    Element* empty_is_div = GetElementById("d2");
    Element* widget = GetElementById("w");
    ASSERT_TRUE(form);
    ASSERT_TRUE(input);
    ASSERT_TRUE(customized_div);
    ASSERT_TRUE(empty_is_div);
    ASSERT_TRUE(widget);
    EXPECT_EQ(To<HTMLInputElement>(input)->Form(), form);
    EXPECT_EQ(form->GetCustomElementState(), CustomElementState::kUncustomized);
    EXPECT_EQ(input->GetCustomElementState(),
              CustomElementState::kUncustomized);
    EXPECT_EQ(customized_div->GetCustomElementState(),
              CustomElementState::kUndefined);
    EXPECT_EQ(empty_is_div->GetCustomElementState(),
              CustomElementState::kUndefined);
    EXPECT_EQ(widget->GetCustomElementState(), CustomElementState::kUndefined);
    inner_html_out = document.body()->GetInnerHTMLString();
  };

  String baseline;
  String fast_path;
  ASSERT_NO_FATAL_FAILURE(ParseAndVerify(false, baseline));
  ASSERT_NO_FATAL_FAILURE(ParseAndVerify(true, fast_path));

  EXPECT_EQ(fast_path, baseline);
}

// Verifies DOM parity, 8-bit vs. 16-bit string representation across element
// types, and canonical NewlineThenWhitespaceStringsTable identity across both
// unchunked and 17-byte chunked streaming (table identity is guaranteed in the
// unchunked case where "\n    " arrives as a single token).
TEST_F(HTMLDocumentParserReleasePendingTextSimTest,
       ParityAndStringRepresentation) {
  const std::string long_script(320, 'a');
  const std::string html =
      "<!doctype html><html><head><meta charset='utf-8'>\n  \t  </head><body>"
      "\n    <p id='ws'>   \t  </p>"
      "<p id='nl'>\n    </p>"
      "<p id='ascii'>plain ascii text</p>"
      "<p id='wide'>caf\xc3\xa9 \xe2\x98\x83</p>"
      "<pre id='pre'>\nhello</pre>"
      "<svg><text id='svgtext'>svg body</text></svg>"
      "<table id='tbl'>foster<tr><td>cell</td></tr></table>after"
      "<script id='scr'>var s = '" +
      long_script + "';</script>" + "<style id='sty'>.c { content: '" +
      long_script + "'; }</style>" + "</body></html>";

  struct ParseResult {
    String inner_html;
    bool nl_canonical = false;
    bool script_8bit = false;
    bool style_8bit = false;
    bool ascii_8bit = false;
    bool wide_8bit = false;
  };

  auto parse = [&](bool enable_flag, bool chunked,
                   const char* url) -> ParseResult {
    ScopedHTMLParserReleasePendingTextForTest scoped_feature(enable_flag);
    SimRequest request(url, "text/html");
    LoadURL(url);
    if (chunked) {
      for (size_t offset = 0; offset < html.size(); offset += 17) {
        Vector<char> chunk;
        chunk.append_range(base::span(html).subspan(
            offset, std::min<size_t>(17, html.size() - offset)));
        request.Write(chunk);
      }
      request.Finish();
    } else {
      Vector<char> full;
      full.append_range(base::span(html));
      request.Write(full);
      request.Finish();
    }
    Compositor().BeginFrame();

    Document& doc = GetDocument();
    ParseResult result;
    result.inner_html = doc.body()->GetInnerHTMLString();
    auto* nl_text =
        To<Text>(doc.getElementById(AtomicString("nl"))->firstChild());
    result.nl_canonical =
        nl_text->data().Impl() ==
        NewlineThenWhitespaceStringsTable::GetStringForLength(5).Impl();
    auto* ascii_text =
        To<Text>(doc.getElementById(AtomicString("ascii"))->firstChild());
    result.ascii_8bit = ascii_text->data().Is8Bit();
    auto* wide_text =
        To<Text>(doc.getElementById(AtomicString("wide"))->firstChild());
    EXPECT_EQ(wide_text->data(), String(u"caf\u00e9 \u2603"));
    result.wide_8bit = wide_text->data().Is8Bit();
    auto* scr_text =
        To<Text>(doc.getElementById(AtomicString("scr"))->firstChild());
    result.script_8bit = scr_text->data().Is8Bit();
    auto* sty_text =
        To<Text>(doc.getElementById(AtomicString("sty"))->firstChild());
    result.style_8bit = sty_text->data().Is8Bit();
    return result;
  };

  for (bool chunked : {false, true}) {
    const ParseResult base =
        parse(false, chunked,
              chunked ? "https://example.test/zc-base-c.html"
                      : "https://example.test/zc-base.html");
    const ParseResult opt = parse(true, chunked,
                                  chunked ? "https://example.test/zc-opt-c.html"
                                          : "https://example.test/zc-opt.html");

    EXPECT_EQ(opt.inner_html, base.inner_html);
    EXPECT_TRUE(chunked || opt.nl_canonical);
    EXPECT_EQ(opt.nl_canonical, base.nl_canonical);
    EXPECT_TRUE(opt.ascii_8bit);
    EXPECT_EQ(opt.ascii_8bit, base.ascii_8bit);
    EXPECT_FALSE(opt.wide_8bit);
    EXPECT_EQ(opt.wide_8bit, base.wide_8bit);
    EXPECT_TRUE(opt.script_8bit);
    EXPECT_EQ(opt.script_8bit, base.script_8bit);
    EXPECT_TRUE(opt.style_8bit);
    EXPECT_EQ(opt.style_8bit, base.style_8bit);
  }
}

// Exercises the non-empty PendingText::AppendFast() path by emitting
// consecutive kCharacter tokens within a single PumpTokenizer() pass without
// flushing (via `<1` in kTagOpenState and `</>` in kEndTagOpenState).
TEST_F(HTMLDocumentParserReleasePendingTextSimTest,
       ConsecutiveCharacterTokensInPendingText) {
  const std::string html =
      "<!doctype html><html><head><meta charset='utf-8'></head><body>"
      "<p id='c1'>\n  <1</p>"
      "<p id='c2'>a<1b</p>"
      "<p id='c3'>\n  <\xe2\x98\x83</p>"
      "<p id='c4'>\xe2\x98\x83<1</p>"
      "</body></html>";

  struct ParityResult {
    String body_html;
    bool c1_8bit = false;
    bool c2_8bit = false;
    bool c3_8bit = false;
    bool c4_8bit = false;
  };

  auto run_parity = [&](bool enable_flag, const char* url) -> ParityResult {
    ScopedHTMLParserReleasePendingTextForTest scoped_feature(enable_flag);
    SimRequest request(url, "text/html");
    LoadURL(url);
    Vector<char> bytes;
    bytes.append_range(base::span(html));
    request.Complete(bytes);
    Compositor().BeginFrame();
    Document& doc = GetDocument();
    ParityResult r;
    r.body_html = doc.body()->GetInnerHTMLString();
    r.c1_8bit = To<Text>(doc.getElementById(AtomicString("c1"))->firstChild())
                    ->data()
                    .Is8Bit();
    r.c2_8bit = To<Text>(doc.getElementById(AtomicString("c2"))->firstChild())
                    ->data()
                    .Is8Bit();
    r.c3_8bit = To<Text>(doc.getElementById(AtomicString("c3"))->firstChild())
                    ->data()
                    .Is8Bit();
    r.c4_8bit = To<Text>(doc.getElementById(AtomicString("c4"))->firstChild())
                    ->data()
                    .Is8Bit();
    return r;
  };

  const ParityResult base =
      run_parity(false, "https://example.test/concat-base.html");
  const ParityResult opt =
      run_parity(true, "https://example.test/concat-opt.html");
  EXPECT_EQ(opt.body_html, base.body_html);
  EXPECT_TRUE(opt.c1_8bit);
  EXPECT_EQ(opt.c1_8bit, base.c1_8bit);
  EXPECT_TRUE(opt.c2_8bit);
  EXPECT_EQ(opt.c2_8bit, base.c2_8bit);
  EXPECT_FALSE(opt.c3_8bit);
  EXPECT_EQ(opt.c3_8bit, base.c3_8bit);
  EXPECT_FALSE(opt.c4_8bit);
  EXPECT_EQ(opt.c4_8bit, base.c4_8bit);

  // Two consecutive kNewlineThenWhitespace appends in PendingText without
  // flushing (`</>` is dropped in kEndTagOpenState). Joining them must yield
  // kAllWhitespace rather than keeping kNewlineThenWhitespace (which would
  // corrupt the second newline into a space via GetStringForLength(6)).
  for (bool enable_flag : {false, true}) {
    ScopedHTMLParserReleasePendingTextForTest scoped_feature(enable_flag);
    const char* url = enable_flag ? "https://example.test/ws-opt.html"
                                  : "https://example.test/ws-base.html";
    SimRequest request(url, "text/html");
    LoadURL(url);
    request.Complete(
        "<!doctype html><html><head id='h'>\n  </>\n  </head>"
        "<body></body></html>");
    Compositor().BeginFrame();
    Element* head = GetDocument().getElementById(AtomicString("h"));
    ASSERT_NE(head, nullptr);
    Node* head_text = head->firstChild();
    ASSERT_TRUE(head_text && head_text->IsTextNode());
    EXPECT_EQ(To<Text>(head_text)->data(), "\n  \n  ");
    EXPECT_TRUE(To<Text>(head_text)->data().Is8Bit());
  }
}

// Covers kTableSize (31 vs 32) and kInlineBufferSize (256 vs 257) boundaries,
// multi-chunk kInTableTextMode coalescing across 8-bit/16-bit combinations,
// and <pre> leading newline skipping.
TEST_F(HTMLDocumentParserReleasePendingTextSimTest,
       BoundariesTableCoalescingAndPreLeadingNewline) {
  const std::string nl_31 = "\n" + std::string(30, ' ');
  const std::string nl_32 = "\n" + std::string(31, ' ');
  const std::string ws_256(256, ' ');
  const std::string ws_257(257, ' ');
  const std::string lead_256 = "\n " + std::string(254, 'x');
  const std::string lead_257 = "\n " + std::string(255, 'x');
  const std::string pre_300 = "\n" + std::string(300, 'p');

  struct Result {
    String body_html;
    bool nl31_canonical = false;
    bool nl32_canonical = false;
    bool pre_8bit = false;
    bool t1_8bit = false;
    bool t2_8bit = false;
    bool t3_8bit = false;
  };

  auto run = [&](bool enable_flag, const char* url) -> Result {
    ScopedHTMLParserReleasePendingTextForTest scoped_feature(enable_flag);
    SimRequest request(url, "text/html");
    LoadURL(url);
    auto write_str = [&](const std::string& s) {
      Vector<char> chunk;
      chunk.append_range(base::span(s));
      request.Write(chunk);
    };
    write_str("<!doctype html><html><head><meta charset='utf-8'></head><body>");
    write_str("<p id='nl31'>" + nl_31 + "</p><p id='nl32'>" + nl_32 + "</p>");
    write_str("<p id='ws256'>" + ws_256 + "</p><p id='ws257'>" + ws_257 +
              "</p>");
    write_str("<p id='l256'>" + lead_256 + "</p><p id='l257'>" + lead_257 +
              "</p>");
    write_str("<pre id='pre300'>" + pre_300 + "</pre>");
    // Multi-chunk coalescing in kInTableTextMode (8+8, 8+16, 16+8).
    write_str("<div id='t1'><table>ab");
    write_str("cd<tr><td>1</td></tr></table></div>");
    write_str("<div id='t2'><table>ab");
    write_str("\xe2\x98\x83<tr><td>2</td></tr></table></div>");
    write_str("<div id='t3'><table>\xe2\x98\x83");
    write_str("cd<tr><td>3</td></tr></table></div></body></html>");
    request.Finish();
    Compositor().BeginFrame();

    Document& doc = GetDocument();
    Result r;
    r.body_html = doc.body()->GetInnerHTMLString();
    auto* nl31_text =
        To<Text>(doc.getElementById(AtomicString("nl31"))->firstChild());
    auto* nl32_text =
        To<Text>(doc.getElementById(AtomicString("nl32"))->firstChild());
    r.nl31_canonical =
        nl31_text->data().Impl() ==
        NewlineThenWhitespaceStringsTable::GetStringForLength(31).Impl();
    r.nl32_canonical = nl32_text->data().Impl()->IsAtomic();
    auto* pre_text =
        To<Text>(doc.getElementById(AtomicString("pre300"))->firstChild());
    EXPECT_EQ(pre_text->data().length(), 300u);
    r.pre_8bit = pre_text->data().Is8Bit();
    r.t1_8bit = To<Text>(doc.getElementById(AtomicString("t1"))->firstChild())
                    ->data()
                    .Is8Bit();
    r.t2_8bit = To<Text>(doc.getElementById(AtomicString("t2"))->firstChild())
                    ->data()
                    .Is8Bit();
    r.t3_8bit = To<Text>(doc.getElementById(AtomicString("t3"))->firstChild())
                    ->data()
                    .Is8Bit();
    return r;
  };

  const Result base = run(false, "https://example.test/bounds-base.html");
  const Result opt = run(true, "https://example.test/bounds-opt.html");
  EXPECT_EQ(opt.body_html, base.body_html);
  EXPECT_TRUE(opt.nl31_canonical);
  EXPECT_EQ(opt.nl31_canonical, base.nl31_canonical);
  EXPECT_TRUE(opt.nl32_canonical);
  EXPECT_EQ(opt.nl32_canonical, base.nl32_canonical);
  EXPECT_TRUE(opt.pre_8bit);
  EXPECT_EQ(opt.pre_8bit, base.pre_8bit);
  EXPECT_TRUE(opt.t1_8bit);
  EXPECT_EQ(opt.t1_8bit, base.t1_8bit);
  EXPECT_FALSE(opt.t2_8bit);
  EXPECT_EQ(opt.t2_8bit, base.t2_8bit);
  EXPECT_FALSE(opt.t3_8bit);
  EXPECT_EQ(opt.t3_8bit, base.t3_8bit);
}

}  // namespace blink
