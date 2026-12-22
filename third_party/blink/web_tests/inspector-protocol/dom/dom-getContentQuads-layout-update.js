// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <style>body { margin: 0 }</style>
    <div id="target" style="margin-left: 10px; width: 100px; height: 50px"></div>
  `,
      'Tests that DOM.getContentQuads updates layout before collecting quads.');

  const {result: {result: {objectId}}} = await dp.Runtime.evaluate(
      {expression: 'document.getElementById("target")'});

  // Change the layout and request the quads before a lifecycle update can run.
  for (const marginLeft of [60, 110]) {
    const [, {result: {quads}}] = await Promise.all([
      dp.Runtime.evaluate({
        expression: `document.getElementById("target").style.marginLeft =
            "${marginLeft}px"`,
      }),
      dp.DOM.getContentQuads({objectId}),
    ]);
    testRunner.log(`margin-left ${marginLeft}px, quad left: ${quads[0][0]}`);
  }

  testRunner.completeTest();
})
