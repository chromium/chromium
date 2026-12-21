---
name: blink/content_extraction/maintain-ios-apc-parity
description: >-
  Keep iOS AnnotatedPageContent (APC) in parity when changing extracted
  semantics in ai_page_content_agent.cc, paid_content.cc, or
  page_content_proto_util.cc.
rubric: correctness
severity: should_fix
---

**Rule.** When a CL changes extracted AnnotatedPageContent (APC) semantics,
Mojom schema, or proto conversion output, keep the parallel iOS implementation
under `components/content_extraction/core/resources/` and
`ios/chrome/browser/intelligence/proto_wrappers/` in sync:

1. **Skip non-semantic changes**: Do not flag Blink- or browser-only refactors,
   cleanups, Blink-only bugfixes that do not apply to WebKit/iOS,
   perf/metrics/logging/flag-removal edits that preserve extracted output,
   `GetImageBytes`, or read-only query helpers in `page_content_proto_util.cc`.
2. **Update iOS in the same CL for small changes**: For small behavioral, enum,
   field, or attribute changes, update the parallel file(s):
   - `ai_page_content.mojom` ->
     `components/content_extraction/core/resources/page_content_types.ts`
   - `ai_page_content_agent.cc`, `paid_content.cc` ->
     `components/content_extraction/core/resources/annotated_page_content_extraction.ts`
   - `page_content_proto_util.cc` (`Convert*` helpers in the
     `ConvertAIPageContent` `LINT.IfChange` block) ->
     `ios/chrome/browser/intelligence/proto_wrappers/annotated_page_content_extraction_utils.mm`
     (or `frame_grafter.mm`)
   - `page_content_proto_util.cc` (`ConvertAIPageContentToProto`) ->
     `ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.mm`
3. **Track deferred work with a follow-up bug**: For larger, flag-gated, or
   Blink-internal changes that need a separate WebKit implementation, file an
   `[iOS][APC]` follow-up bug (component `1974931`) and cite it in a `TODO` or
   the CL description.

Check all modified files in the CL and the commit message before flagging. Do
not flag if the CL updates `components/content_extraction/core/resources/` or
`ios/chrome/browser/intelligence/proto_wrappers/` or cites an iOS follow-up bug
(`b/<id>`, `b:<id>`, or `crbug.com/<id>`), and do not dispute whether a tracked
change could have landed in the same CL. Relying only on an unqualified Desktop
`Bug:` trailer or a bug-less `NO_IFTTT` on a semantic change is insufficient.
Flag at most once per CL.

**Why.** iOS implements APC extraction and proto conversion independently in
TypeScript and Objective-C++ on WebKit rather than sharing Blink's C++ layout
walk. Unannounced Blink behavioral changes cause iOS APC output to drift from
Desktop and Android unless small updates land together or deferred work is
tracked in a follow-up bug.
