// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests breakpoint in anonymous script with source map on reload.');

  const scriptsById = new Map();
  let anonymousEvalScript = null;
  dp.Debugger.onScriptParsed(({params}) => {
    scriptsById.set(params.scriptId, params);
    if (!params.url && !params.hasSourceURL &&
        params.sourceMapURL?.startsWith('data:application/json;base64,')) {
      anonymousEvalScript = params;
    }
  });

  await dp.Page.enable();
  await dp.Debugger.enable();

  let pausedPromise = dp.Debugger.oncePaused();
  const initialLoadEventPromise = dp.Page.onceLoadEventFired();
  const navPromise = dp.Page.navigate({
    url: testRunner.url(
        'resources/anonymous-script-with-source-map-breakpoint.html'),
  });

  const initialPause = await pausedPromise;
  if (initialPause.params.hitBreakpoints?.length) {
    testRunner.fail(
        `Expected initial debugger statement pause, got hitBreakpoints: ${
            JSON.stringify(initialPause.params.hitBreakpoints)}`);
    return;
  }
  if (!anonymousEvalScript || !anonymousEvalScript.hash) {
    testRunner.fail('Missing anonymous eval script with sourceMapURL');
    return;
  }
  const initialScript = anonymousEvalScript;
  testRunner.log('Script execution paused.');

  const initialResumed = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await Promise.all([initialResumed, navPromise, initialLoadEventPromise]);
  testRunner.log('Script execution resumed.');

  const bpResult = await dp.Debugger.setBreakpointByUrl({
    scriptHash: initialScript.hash,
    lineNumber: 0,
    columnNumber: 0,
    condition: '',
  });
  const breakpointId = bpResult.result.breakpointId;
  if (!breakpointId || bpResult.result.locations.length !== 1 ||
      bpResult.result.locations[0].lineNumber !== 0 ||
      bpResult.result.locations[0].columnNumber !== 8) {
    testRunner.fail(
        `Unexpected setBreakpointByUrl result: ${JSON.stringify(bpResult)}`);
    return;
  }

  anonymousEvalScript = null;
  pausedPromise = dp.Debugger.oncePaused();
  const loadEventPromise = dp.Page.onceLoadEventFired();
  const reloadPromise = dp.Page.reload();

  const reloadPause = await pausedPromise;
  if (!reloadPause.params.hitBreakpoints?.includes(breakpointId)) {
    testRunner.fail(`Expected breakpoint ${breakpointId}, got ${
        JSON.stringify(reloadPause.params.hitBreakpoints)}`);
    return;
  }
  if (!anonymousEvalScript || anonymousEvalScript.hash !== initialScript.hash ||
      anonymousEvalScript.scriptId === initialScript.scriptId ||
      reloadPause.params.callFrames[0].location.columnNumber !== 8) {
    testRunner.fail('Reloaded anonymous script pause state mismatch');
    return;
  }
  testRunner.log('Script execution paused.');

  const lines = ['Call stack:'];
  for (let i = 0; i < reloadPause.params.callFrames.length; ++i) {
    const frame = reloadPause.params.callFrames[i];
    const parsed = scriptsById.get(frame.location.scriptId);
    const frameUrl = parsed?.url || frame.url || '';
    const name = frameUrl ? frameUrl.substring(frameUrl.lastIndexOf('/') + 1) :
                            '<anonymous>';
    lines.push(`    ${i}) ${frame.functionName} (${name}:${
        frame.location.lineNumber + 1})`);
  }
  testRunner.log(lines.join('\n'));
  testRunner.log('Paused on breakpoint');

  // Resume past the line 0 breakpoint and the trailing debugger statement.
  const trailingPausePromise = dp.Debugger.oncePaused();
  const resumedAfterBp = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await resumedAfterBp;
  const trailingPause = await trailingPausePromise;
  if (trailingPause.params.callFrames[0].location.lineNumber !== 2 ||
      trailingPause.params.hitBreakpoints?.length) {
    testRunner.fail(
        `Unexpected trailing pause: ${JSON.stringify(trailingPause.params)}`);
    return;
  }

  const finalResumed = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await Promise.all([finalResumed, loadEventPromise, reloadPromise]);
  testRunner.log('Script execution resumed.');
  testRunner.log('Page reloaded.');

  testRunner.completeTest();
});
