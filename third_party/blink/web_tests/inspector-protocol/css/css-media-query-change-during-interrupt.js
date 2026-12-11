// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Regression test for crbug.com/581395122.
(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
      <style>input:invalid { color: red; }</style>
      <style>@media (scripting: none) { #target { color: rgb(0, 128, 0); } }</style>
      <input id="i" pattern="(a|a?)+$">
      <div id="target"></div>
    `,
      'Crash regression and ordering test: Emulation.setScriptExecutionDisabled does not re-enter style recalc via ScriptRegexp::Match, and subsequent CSS queries observe the updated @media (scripting) state.');

  await dp.Runtime.enable();
  await dp.DOM.enable();
  await dp.CSS.enable();

  const {result: {root}} = await dp.DOM.getDocument();
  const {result: {nodeId: targetNodeId}} = await dp.DOM.querySelector({
    nodeId: root.nodeId,
    selector: '#target',
  });

  async function getTargetColor() {
    const {result: {computedStyle}} = await dp.CSS.getComputedStyleForNode({
      nodeId: targetNodeId,
    });
    return computedStyle.find(p => p.name === 'color')?.value;
  }

  const mediaQueryChangedPromise = dp.CSS.onceMediaQueryResultChanged();

  // Append a stylesheet so InspectorCSSAgent::invalidated_documents_ is
  // non-empty, then run a time-capped loop forcing style recalc and
  // <input pattern> regexp evaluation.
  const evalPromise = dp.Runtime.evaluate({
    expression: `
      (() => {
        const s = document.createElement('style');
        s.textContent = '.extra { color: blue; }';
        document.head.appendChild(s);
        const i = document.getElementById('i');
        const cs = getComputedStyle(i);
        const a = 'a'.repeat(18) + 'b';
        const b = 'a'.repeat(19) + 'b';
        const deadline = performance.now() + 250;
        console.log('looping');
        for (let n = 0; n < 40 && performance.now() < deadline; ++n) {
          i.value = (n & 1) ? a : b;
          void cs.color;
        }
        return 'done';
      })()
    `,
  });

  await dp.Runtime.onceConsoleAPICalled();

  // Rapidly toggle Emulation.setScriptExecutionDisabled (an IO/interrupt
  // command) while the page is inside style recalc / ScriptRegexp::Match,
  // ending with script execution disabled.
  for (let n = 0; n < 10; ++n) {
    await dp.Emulation.setScriptExecutionDisabled({value: (n % 2) === 0});
  }
  await dp.Emulation.setScriptExecutionDisabled({value: true});

  const evalResult = await evalPromise;
  await mediaQueryChangedPromise;
  const colorWhenDisabled = await getTargetColor();

  await dp.Emulation.setScriptExecutionDisabled({value: false});
  const colorWhenReenabled = await getTargetColor();

  testRunner.log('evalResult: ' + evalResult.result.result.value);
  testRunner.log('mediaQueryResultChanged received');
  testRunner.log('colorWhenDisabled: ' + colorWhenDisabled);
  testRunner.log('colorWhenReenabled: ' + colorWhenReenabled);
  testRunner.completeTest();
})
