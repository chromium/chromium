// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests that skip-all-pauses set while paused survives a reload.');

  await Promise.all([
    dp.Runtime.enable(),
    dp.Debugger.enable(),
    dp.Page.enable(),
    dp.DOM.enable(),
  ]);

  const initialPause = dp.Debugger.oncePaused();
  dp.Runtime.evaluate({expression: 'debugger;'});
  await initialPause;
  testRunner.log('Paused before reload');

  await dp.Debugger.setSkipAllPauses({skip: true});
  const loadEvent = dp.Page.onceLoadEventFired();
  await dp.Page.reload();
  await loadEvent;
  testRunner.log('Reloaded while paused');

  let pausedCount = 0;
  const onInitialPaused = () => {
    ++pausedCount;
    dp.Debugger.resume();
  };
  dp.Debugger.onPaused(onInitialPaused);

  const result = await dp.Runtime.evaluate({expression: 'debugger; 42'});
  testRunner.log(`Evaluation result: ${result.result.result.value}`);
  testRunner.log(`Paused on new page: ${pausedCount !== 0}`);

  const pausesBeforeDisablingSkip = pausedCount;
  await dp.Debugger.setSkipAllPauses({skip: false});
  await dp.Runtime.evaluate({expression: 'debugger;'});
  testRunner.log(
      `Paused after disabling skip: ${pausedCount === pausesBeforeDisablingSkip + 1}`);
  dp.Debugger.offPaused(onInitialPaused);

  // Verify skip-all-pauses with line, exception, DOM, and event listener
  // breakpoints across reload and subsequent execution.
  const pageHtml = `<!DOCTYPE html>
<div id="element" onclick="return 0;"></div>
<script>
function testFunction() {
  console.log('Begin');
  debugger; // Reload follows, nothing below should break.
  console.log('Middle: Breakpoint 1'); // Breakpoint
  console.log('Middle: Breakpoint 2'); // Breakpoint
  console.assert(false, 'Assertion failed!');
  console.error('Some console.error message');
  debugger; // Should skip this also.
  var element = document.getElementById('element');
  var parent = element.parentElement;
  var child = document.createElement('span');
  element.setAttribute('foo', 'bar'); // DOM breakpoint: attribute-modified
  element.appendChild(child);         // DOM breakpoint: subtree-modified
  parent.removeChild(element);        // DOM breakpoint: node-removed
  parent.appendChild(element);
  element.click(); // Event breakpoint
  console.log('End');
  // Should be last.
  eval('throwException()');
}
function throwException() {
  function inner() {
    try {
      if (window.foo === 1)
        throw new Error('error message');
    } finally {
      ++window.foo;
    }
  }
  try {
    window.foo = 1;
    inner();
  } finally {
    ++window.foo;
  }
}
function scheduleTestFunction() {
  setTimeout(testFunction, 0);
}
//# sourceURL=skip-pauses-until-reload.js
</script>`;
  const pageUrl = `data:text/html,${encodeURIComponent(pageHtml)}`;

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  const scriptParsed = dp.Debugger.onceScriptParsed(
      event => event.params.url === 'skip-pauses-until-reload.js');
  const pageLoaded = dp.Page.onceLoadEventFired();
  await dp.Page.navigate({url: pageUrl});
  await Promise.all([pageLoaded, scriptParsed]);

  async function armDomBreakpoints() {
    const doc = await dp.DOM.getDocument({depth: -1});
    const {result: {nodeId}} = await dp.DOM.querySelector(
        {nodeId: doc.result.root.nodeId, selector: '#element'});
    await Promise.all([
      dp.DOMDebugger.setDOMBreakpoint({nodeId, type: 'subtree-modified'}),
      dp.DOMDebugger.setDOMBreakpoint({nodeId, type: 'attribute-modified'}),
      dp.DOMDebugger.setDOMBreakpoint({nodeId, type: 'node-removed'}),
    ]);
  }

  // Arm line, exception, and event listener breakpoints before reload; DOM
  // breakpoints are armed on the reloaded #element afterwards because
  // Page.reload() terminates testFunction() at `debugger;` before any DOM
  // mutations run and clears DOM breakpoints.
  await Promise.all([
    dp.Debugger.setBreakpointByUrl(
        {url: 'skip-pauses-until-reload.js', lineNumber: 4}),
    dp.Debugger.setBreakpointByUrl(
        {url: 'skip-pauses-until-reload.js', lineNumber: 5}),
    dp.Debugger.setPauseOnExceptions({state: 'all'}),
    dp.DOMDebugger.setEventListenerBreakpoint({eventName: 'click'}),
  ]);

  const testPaused = dp.Debugger.oncePaused();
  await dp.Runtime.evaluate({expression: 'scheduleTestFunction()'});
  const {params: {callFrames}} = await testPaused;
  const pausedUrl =
      scripts.get(callFrames[0].location.scriptId) || callFrames[0].url;
  testRunner.log(`Paused before reload at: ${callFrames[0].functionName} (${
      pausedUrl}:${callFrames[0].location.lineNumber + 1})`);

  await dp.Debugger.setSkipAllPauses({skip: true});
  const recordedPauses = [];
  const onReloadPaused = ({params}) => {
    let detail = '';
    if (params.reason === 'DOM') {
      detail = params.data.type;
    } else if (params.reason === 'EventListener') {
      detail = params.data.eventName;
    }
    const location = params.callFrames[0].location.lineNumber + 1;
    recordedPauses.push(detail ? `${params.reason}:${detail}` :
                                 `${params.reason}:${location}`);
    dp.Debugger.resume();
  };
  dp.Debugger.onPaused(onReloadPaused);

  const reloadedScript = dp.Debugger.onceScriptParsed(
      event => event.params.url === 'skip-pauses-until-reload.js');
  const reloadedPage = dp.Page.onceLoadEventFired();
  await dp.Page.reload();
  await Promise.all([reloadedPage, reloadedScript]);
  testRunner.log(
      `Paused during reload with breakpoints: ${recordedPauses.length !== 0}`);

  // Arm DOM breakpoints on the reloaded #element so skip-all-pauses
  // suppresses them too.
  await armDomBreakpoints();
  await dp.Runtime.evaluate({expression: 'testFunction()'});
  const skippedFoo = await dp.Runtime.evaluate({expression: 'window.foo'});
  testRunner.log(
      `Result while skipping breakpoints: ${skippedFoo.result.result.value}`);
  testRunner.log(
      `Paused while skipping breakpoints: ${recordedPauses.length !== 0}`);

  await dp.Debugger.setSkipAllPauses({skip: false});
  // Removing #element during the skipped testFunction() pass clears its DOM
  // breakpoints, so re-arm them before checking that pauses resume.
  await armDomBreakpoints();
  await dp.Runtime.evaluate({expression: 'testFunction()'});
  const resumedFoo = await dp.Runtime.evaluate({expression: 'window.foo'});
  testRunner.log(
      `Result after disabling skip: ${resumedFoo.result.result.value}`);
  testRunner.log(`Pauses after disabling skip: ${recordedPauses.join(', ')}`);
  dp.Debugger.offPaused(onReloadPaused);

  testRunner.completeTest();
})
