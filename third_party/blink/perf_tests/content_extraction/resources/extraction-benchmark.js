// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Shared async runner for comparing annotated page content (APC) extraction
// (`internals.extractPageContent`) against in-renderer accessibility (AX) tree
// snapshot extraction (`internals.snapshotFullAXTree`).
//
// APC tests rebuild the fixture DOM and wait for rendering to update style and
// layout before every iteration because `AIPageContentAgent` has no cross-call
// cache. For cold AX snapshots (`{warm: false}`), each iteration also rebuilds
// the DOM, runs `internals.retainAXContext(document)` right before
// `internals.snapshotFullAXTree(document)` inside the timed window, and runs
// `internals.releaseAXContext(document)` after timing stops, matching CDP
// `Accessibility.getFullAXTree` (which builds and retains the AXObjectCache
// without tearing it down during the call) while still resetting the cache
// between iterations. For warm AX snapshots (`{warm: true}`), the DOM and
// retained AXContext are initialized once and reused across iterations, with
// GC forced outside the timed window before each warm repeat.
//
// Requires `content_shell` with `--expose-internals-for-testing` (e.g. via
// `tools/perf/run_benchmark run UNSCHEDULED_blink_perf.content_extraction`).
// Do NOT run AX stories under `--run-web-tests`, which installs
// `AccessibilityController` with a persistent `kScreenReader` `AXContext` that
// both prevents display-lock pruning and blocks `releaseAXContext` cache
// teardown between cold iterations.

(function() {

// Resolves after rendering has run style and layout for the current DOM, with
// no further lifecycle update pending. Waits two frames since the first frame
// after a `content-visibility: auto` element is inserted determines which
// elements are on screen, and the next one renders those.
function waitForRenderingUpdate() {
  return new Promise(resolve => {
    requestAnimationFrame(() => {
      requestAnimationFrame(() => {
        setTimeout(resolve, 0);
      });
    });
  });
}

// Reports a fatal error before `PerfTestRunner.startMeasureValuesAsync()` has
// initialized `currentTest`. Calling `PerfTestRunner.logFatalError()` before
// start throws in `runner.js`'s `finish()` when dereferencing `currentTest`,
// preventing `testRunner.notifyDone()`. Under Telemetry, also register via
// `waitForTelemetry()` so `blink_perf.py` does not time out waiting for
// `testRunner.isWaitingForTelemetry`.
function failBeforeStart(message) {
  const report = () => {
    PerfTestRunner.log('FATAL: ' + message);
    if (window.testRunner)
      testRunner.notifyDone();
  };
  if (window.testRunner && testRunner.telemetryIsRunning) {
    testRunner.waitForTelemetry(undefined, report);
  } else {
    report();
  }
}

function runExtractionBenchmark({
  rootId,
  buildHtml,
  description,
  warm,
  extractFn,
  afterExtract,
  onStart,
  onResult,
  onDone,
}) {
  const root = document.getElementById(rootId);
  if (!root) {
    failBeforeStart('Missing benchmark root element: #' + rootId);
    return;
  }
  const html = buildHtml();
  let isDone = false;
  let initialized = false;
  let iterationIndex = 0;

  async function runIteration() {
    try {
      if (!warm || !initialized) {
        root.innerHTML = '';
        PerfTestRunner.gc();
        root.innerHTML = html;
        await waitForRenderingUpdate();
        if (onStart)
          onStart();
        initialized = true;
      } else {
        // Collect garbage from prior extractions outside the timed window so
        // heap growth does not trigger GC mid-measurement.
        PerfTestRunner.gc();
      }

      PerfTestRunner.addRunTestStartMarker();
      const startTime = PerfTestRunner.now();
      let result;
      let elapsed;
      try {
        result = extractFn();
        elapsed = PerfTestRunner.now() - startTime;
      } finally {
        PerfTestRunner.addRunTestEndMarker();
        if (afterExtract)
          afterExtract();
      }
      if (onResult)
        onResult(result, iterationIndex);
      ++iterationIndex;
      PerfTestRunner.measureValueAsync(elapsed);

      if (!isDone)
        setTimeout(runIteration, 0);
    } catch (exception) {
      PerfTestRunner.logException('running extraction benchmark', exception);
    }
  }

  PerfTestRunner.startMeasureValuesAsync({
    description,
    unit: 'ms',
    warmUpCount: 1,
    iterationCount: 5,
    doNotMeasureMemoryUsage: true,
    done: () => {
      isDone = true;
      if (onDone)
        onDone();
    },
    run: runIteration,
  });
}

function runAPCTest({rootId, buildHtml, description}) {
  if (!window.internals || !internals.extractPageContent) {
    failBeforeStart(
        'internals.extractPageContent is unavailable. ' +
        'Run content_shell with --expose-internals-for-testing.');
    return;
  }
  runExtractionBenchmark({
    rootId,
    buildHtml,
    description,
    warm: false,
    extractFn: () => internals.extractPageContent(document),
  });
}

function runAXSnapshotTest({rootId, buildHtml, description, warm = false}) {
  if (!window.internals || !internals.snapshotFullAXTree ||
      !internals.retainAXContext || !internals.releaseAXContext) {
    failBeforeStart(
        'internals.snapshotFullAXTree is unavailable. ' +
        'Run content_shell with --expose-internals-for-testing.');
    return;
  }
  if (window.accessibilityController) {
    failBeforeStart(
        'AX snapshot perf tests cannot run under --run-web-tests ' +
        'because AccessibilityController retains a persistent kScreenReader ' +
        'AXContext. Run via tools/perf/run_benchmark run ' +
        'UNSCHEDULED_blink_perf.content_extraction instead.');
    return;
  }
  const isWarm = Boolean(warm);
  runExtractionBenchmark({
    rootId,
    buildHtml,
    description,
    warm: isWarm,
    onStart: isWarm ? () => internals.retainAXContext(document) : null,
    extractFn: () => {
      if (!isWarm)
        internals.retainAXContext(document);
      return internals.snapshotFullAXTree(document);
    },
    afterExtract: isWarm ? null : () => internals.releaseAXContext(document),
    onResult: (nodeCount, iterationIndex) => {
      // Log after the first timed iteration (`warmUpCount` is 1) outside the
      // timed window so runs self-verify the serialized AX tree size.
      if (iterationIndex === 1)
        PerfTestRunner.log('AX node count: ' + nodeCount);
    },
    onDone: () => {
      internals.releaseAXContext(document);
    },
  });
}

window.ExtractionBenchmark = {
  runAPCTest,
  runAXSnapshotTest,
};
})();
