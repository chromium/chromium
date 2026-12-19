/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_DOCUMENT_PARSER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_DOCUMENT_PARSER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/parser_content_policy.h"
#include "third_party/blink/renderer/core/dom/scriptable_document_parser.h"
#include "third_party/blink/renderer/core/html/nesting_level_incrementer.h"
#include "third_party/blink/renderer/core/html/parser/html_document_parser_state.h"
#include "third_party/blink/renderer/core/html/parser/html_input_stream.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_options.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_reentry_permit.h"
#include "third_party/blink/renderer/core/html/parser/html_preload_scanner.h"
#include "third_party/blink/renderer/core/html/parser/html_tokenizer.h"
#include "third_party/blink/renderer/core/html/parser/html_tree_builder.h"
#include "third_party/blink/renderer/core/html/parser/parser_synchronization_policy.h"
#include "third_party/blink/renderer/core/html/parser/preload_request.h"
#include "third_party/blink/renderer/core/html/parser/text_resource_decoder.h"
#include "third_party/blink/renderer/core/page/viewport_description.h"
#include "third_party/blink/renderer/core/script/html_parser_script_runner_host.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/heap/prefinalizer.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/sequence_bound.h"
#include "third_party/blink/renderer/platform/wtf/text/text_position.h"

namespace perfetto {
class EventContext;
}  // namespace perfetto

namespace blink {

class AtomicHTMLToken;
class BackgroundHTMLScanner;
class ContainerNode;
class Document;
class DocumentFragment;
class Element;
class HTMLDocument;
class HTMLParserAttrCache;
class HTMLParserMetrics;
class HTMLParserScriptRunner;
class HTMLPreloadScanner;
class HTMLResourcePreloader;
class HTMLTreeBuilder;
class HTMLDocumentParserState;
class StreamingSanitizer;

enum ParserPrefetchPolicy {
  // Indicates that prefetches/preloads should happen for this document type.
  kAllowPrefetching,
  // Indicates that prefetches are forbidden for this document type.
  kDisallowPrefetching
};

class CORE_EXPORT ParserRootInsertionPoint
    : public GarbageCollected<ParserRootInsertionPoint> {
 public:
  ParserRootInsertionPoint(ContainerNode& target, Node* ref_node);

  void SetInvalidRefNodeCallback(base::OnceClosure callback) {
    invalid_ref_node_callback_ = std::move(callback);
  }

  // https://html.spec.whatwg.org/C/#appropriate-place-for-inserting-a-node
  // Checks that `ref_node` is still a child of `target`. If not, runs the
  // invalid reference child steps (`invalid_ref_node_callback_`) and returns
  // false.
  bool CheckValid() {
    if (invalid_ref_node_ || aborted_) {
      return false;
    }
    if (ref_node && ref_node->parentNode() != target) {
      invalid_ref_node_ = true;
      aborted_ = true;
      if (invalid_ref_node_callback_) {
        std::move(invalid_ref_node_callback_).Run();
      }
      return false;
    }
    return true;
  }

  bool HasInvalidRefNode() const { return invalid_ref_node_; }
  void Abort() { aborted_ = true; }
  bool IsAborted() const { return aborted_; }

  void Trace(Visitor* visitor) const {
    visitor->Trace(target);
    visitor->Trace(ref_node);
  }

  Member<ContainerNode> target;
  Member<Node> ref_node;

 private:
  bool invalid_ref_node_ = false;
  bool aborted_ = false;
  base::OnceClosure invalid_ref_node_callback_;
};

class CORE_EXPORT HTMLDocumentParser : public ScriptableDocumentParser,
                                       private HTMLParserScriptRunnerHost {
 public:
  HTMLDocumentParser(HTMLDocument&,
                     ParserSynchronizationPolicy,
                     CustomElementRegistry* registry,
                     StreamingSanitizer* sanitizer = nullptr,
                     ParserPrefetchPolicy prefetch_policy = kAllowPrefetching);
  HTMLDocumentParser(DocumentFragment* fragment_target,
                     Element* context_element,
                     ParserContentPolicy,
                     ParserPrefetchPolicy prefetch_policy,
                     CustomElementRegistry* registry,
                     StreamingSanitizer* sanitizer,
                     ParserRootInsertionPoint* root_insertion_point = nullptr);
  ~HTMLDocumentParser() override;
  void Trace(Visitor*) const override;

  void DidProcessCSPMetaTagForPreload();

  static void ParseDocumentFragment(
      const String&,
      DocumentFragment*,
      Element* context_element,
      CustomElementRegistry*,
      ParserContentPolicy = kAllowScriptingContent,
      StreamingSanitizer* sanitizer = nullptr);

  // Appends HTML content and document/context metadata debug annotations to
  // `ctx` when `disabled-by-default-blink.debug.html_content` tracing is
  // enabled. If `context_element` is non-null (fragment parsing), also records
  // the target container element's debug name, id, and node id; omit
  // `context_element` (defaults to `nullptr`) for document-level parsing.
  static void AddHtmlContentTraceAnnotations(
      perfetto::EventContext& ctx,
      Document*,
      const String& html,
      Element* context_element = nullptr);

  // Exposed for testing.
  HTMLParserScriptRunnerHost* AsHTMLParserScriptRunnerHostForTesting() {
    return this;
  }
  // Returns true if any tokenizer pumps / end if delayed work is scheduled.
  // Exposed so that tests can check that the parser's exited in a good state.
  bool HasPendingWorkScheduledForTesting() const;

  HTMLTokenizer& tokenizer() { return tokenizer_; }

  bool DidPumpTokenizerForTesting() const { return did_pump_tokenizer_; }

  unsigned GetChunkCountForTesting() const;

  TextPosition GetTextPosition() const final;
  OrdinalNumber LineNumber() const final;

  HTMLParserReentryPermit* ReentryPermit() { return reentry_permit_.Get(); }

  void AppendBytes(base::span<const uint8_t> bytes) override;
  void Flush() final;
  void SetDecoder(std::unique_ptr<TextResourceDecoder>) final;

  static void ResetCachedFeaturesForTesting();
  static void FlushPreloadScannerThreadForTesting();

  bool HasPendingPreloads();

  // Start pausing the parser while waiting for the performance.mark() call.
  void NotifyParserPauseByUserTiming() override;
  void NotifyParserResumeByUserTiming() override;

  // The execution context, i.e., the document, no longer blocks script
  // execution.
  void ExecuteScriptsWaitingForPrerenderActivation() override;

  // https://html.spec.whatwg.org/C/#abort-a-fragment-parser
  // Stops and detaches a fragment parser that is fed by an HTMLStream. If the
  // parser is currently running (e.g. the abort comes from a streamed inline
  // script or a custom element reaction while the parser resumes after a
  // parser-blocking script, or from invalid reference child steps), the abort
  // is deferred until the current run returns, so that the stack of open
  // elements is not popped in the middle of processing a token.
  void AbortFragmentParser();
  bool IsFragmentParserAbortRequested() const final {
    return fragment_parser_abort_requested_;
  }

  void SetCloseCallback(base::OnceClosure callback);

 protected:
  void insert(const String&) final;
  void Append(const String&) override;
  void Finish() final;

  HTMLTreeBuilder* TreeBuilder() const { return tree_builder_.Get(); }

  void ForcePlaintextForTextDocument();

 private:
  enum NextTokenStatus { kNoTokens, kHaveTokens, kHaveTokensAfterScript };
  class PendingPreloads;

  HTMLDocumentParser(Document&,
                     ParserContentPolicy,
                     ParserSynchronizationPolicy,
                     ParserPrefetchPolicy);

  // DocumentParser
  void Detach() final;
  bool HasInsertionPoint() final;
  void PrepareToStopParsing() final;
  void StopParsing() final;
  ALWAYS_INLINE bool IsPaused() const {
    return IsWaitingForScripts() ||
           task_runner_state_->WaitingForStylesheets() ||
           is_waiting_for_user_timing_;
  }
  bool IsWaitingForScripts() const final;
  bool IsExecutingScript() const final;
  void ExecuteScriptsWaitingForResources() final;
  void DidAddPendingParserBlockingStylesheet() final;
  void DidLoadAllPendingParserBlockingStylesheets() final;
  void CheckIfBlockingStylesheetAdded();
  void DocumentElementAvailable() override;
  void CommitPreloadedData() override;
  void FlushPendingPreloads() override;
  BackgroundScanCallback TakeBackgroundScanCallback() override;

  // HTMLParserScriptRunnerHost
  void NotifyScriptLoaded() final;
  HTMLInputStream& InputStream() final { return input_; }
  bool HasPreloadScanner() const final {
    return preload_scanner_.get() || background_scanner_;
  }
  void AppendCurrentInputStreamToPreloadScannerAndScan() final;

  // This function may end up running script. If it does,
  // `time_executing_script` is incremented by the amount of time it takes to
  // execute script.
  ALWAYS_INLINE NextTokenStatus
  CanTakeNextToken(base::TimeDelta& time_executing_script) {
    if (IsStopped() || fragment_parser_abort_requested_) {
      return kNoTokens;
    }

    if (!tree_builder_->HasParserBlockingScript()) {
      return IsPaused() ? kNoTokens : kHaveTokens;
    }

    // If we're paused waiting for a script, we try to execute scripts before
    // continuing.
    {
      base::ElapsedTimer timer;
      RunScriptsForPausedTreeBuilder();
      time_executing_script += timer.Elapsed();
    }
    return (IsStopped() || IsPaused() || fragment_parser_abort_requested_)
               ? kNoTokens
               : kHaveTokensAfterScript;
  }
  bool PumpTokenizer();
  void PumpTokenizerIfPossible();
  void DeferredPumpTokenizerIfPossible(bool from_finish_append,
                                       base::TimeTicks schedule_time);
  void SchedulePumpTokenizer(bool from_finish_append);
  void ScheduleEndIfDelayed();
  void ConstructTreeFromToken(AtomicHTMLToken& atomic_token);

  void RunScriptsForPausedTreeBuilder();
  void ResumeParsingAfterPause();

  // AttemptToEnd stops document parsing if nothing's currently delaying the end
  // of parsing.
  void AttemptToEnd();
  // EndIfDelayed stops document parsing if AttemptToEnd was previously delayed,
  // or if there are no scripts/resources/nested pumps delaying the end of
  // parsing.
  void EndIfDelayed();
  void AttemptToRunDeferredScriptsAndEnd();
  void end();

  bool IsParsingFragment() const;
  // ShouldDelayEnd assesses whether any resources, scripts or nested pumps are
  // delaying the end of parsing.
  bool ShouldDelayEnd() const;

  std::unique_ptr<HTMLPreloadScanner> CreatePreloadScanner(
      TokenPreloadScanner::ScannerType);

  // Let the given HTMLPreloadScanner scan the input it has, and then preload
  // resources using the resulting PreloadRequests and |preloader_|.
  void ScanAndPreload(HTMLPreloadScanner*);
  void ProcessPreloadData(std::unique_ptr<PendingPreloadData> preload_data);
  void MaybeFetchQueuedPreloads();
  std::string GetPreloadHistogramSuffix();
  void FinishAppend();
  void ScanInBackground(const String& source);

  // Called on the background thread by |background_scanner_|.
  static void AddPreloadDataOnBackgroundThread(
      CrossThreadWeakHandle<HTMLDocumentParser> parser_handle,
      scoped_refptr<PendingPreloads> pending_preloads,
      scoped_refptr<base::SequencedTaskRunner> task_runner,
      std::unique_ptr<PendingPreloadData> preload_data);

  // Returns true if the data should be processed (tokenizer pumped) now. If
  // this returns false, SchedulePumpTokenizer() should be called. This is
  // called when data is available.
  //
  // Contract: always returns true when deferred parsing is disallowed
  // (`GetMode() != ParserSynchronizationPolicy::kAllowDeferredParsing`) or
  // completion is required (`ShouldComplete()`). Otherwise, returns false while
  // `background_scanner_` is active (`kThreadedPreloadScanner`) so synchronous
  // pumping does not overtake the off-thread preload scanner.
  bool ShouldPumpTokenizerNowForFinishAppend() const;

  bool ShouldSkipPreloadScan();

  // Check if preloads are allowed considering the presence of a preloader,
  // the presence of queued preloads and the presence of meta CSP tags in the
  // HTML document.
  bool AllowPreloading();

  HTMLInputStream input_;
  const HTMLParserOptions options_;
  Member<HTMLParserReentryPermit> reentry_permit_ =
      MakeGarbageCollected<HTMLParserReentryPermit>();
  // Direct-mapped cache for repeated attribute values and unknown names.
  std::unique_ptr<HTMLParserAttrCache> attr_cache_;
  HTMLTokenizer tokenizer_;

  Member<HTMLParserScriptRunner> script_runner_;
  Member<HTMLTreeBuilder> tree_builder_;

  std::unique_ptr<HTMLPreloadScanner> preload_scanner_;
  // A scanner used only for input provided to the insert() method.
  std::unique_ptr<HTMLPreloadScanner> insertion_preload_scanner_;
  SequenceBound<BackgroundHTMLScanner> background_script_scanner_;
  // Off-thread preload scanner created when `kThreadedPreloadScanner` applies
  // to this document.
  HTMLPreloadScanner::BackgroundPtr background_scanner_;
  using BackgroundScanFn =
      CrossThreadRepeatingFunction<void(const KURL&, const String&)>;
  BackgroundScanFn background_scan_fn_;

  scoped_refptr<base::SingleThreadTaskRunner> loading_task_runner_;

  Member<HTMLResourcePreloader> preloader_;
  Member<HTMLDocumentParserState> task_runner_state_;
  PreloadRequestStream queued_preloads_;

  // Metrics gathering and reporting
  std::unique_ptr<HTMLParserMetrics> metrics_reporter_;
  // A timer for how long we are inactive after yielding
  std::unique_ptr<base::ElapsedTimer> yield_timer_;

  // If ThreadedPreloadScanner is enabled, preload data will be added to
  // `pending_preloads_` from a background thread. The main thread will
  // take this preload data and send out the requests.
  scoped_refptr<PendingPreloads> pending_preloads_;

  raw_ptr<ThreadScheduler, UnprotectedInRelease | DanglingUntriaged> scheduler_;

  // Set to true if PumpTokenizer() was called at least once.
  bool did_pump_tokenizer_ = false;

  // Counts CSP meta tags seen by the preload scanner but not necessarily
  // processed by the main parser yet.
  int seen_csp_meta_tags_ = 0;

  // Counts CSP meta tags processed by the main parser. This is compared against
  // `seen_csp_meta_tags_` before releasing preloads delayed by CSP meta tags.
  int processed_csp_meta_tags_ = 0;

  // TODO(crbug.com/416543903): If true, it pauses the parser until the
  // performance.mark() as a resuming signal is called.
  bool is_waiting_for_user_timing_ = false;
  base::TimeTicks time_waiting_for_user_timing_;

  // https://html.spec.whatwg.org/C/#fragment-parser-abort-requested
  // Set by AbortFragmentParser() while the parser is running; acted upon when
  // the outermost PumpTokenizerIfPossible() returns.
  bool fragment_parser_abort_requested_ = false;

  // Invoked when the parser is done.
  // This is used by stream*HTML methods, to resolve
  // the stream's close promise.
  base::OnceClosure close_callback_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_HTML_PARSER_HTML_DOCUMENT_PARSER_H_
