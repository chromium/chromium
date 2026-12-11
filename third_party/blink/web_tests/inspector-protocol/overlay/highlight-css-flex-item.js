// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <style>
      .container {
        display: flex;
        position: absolute;
        width: 150px;
        height: 150px;
        outline: 1px dashed red;
      }
      .scaled {
        transform: scale(2);
        transform-origin: top left;
      }
      </style>
      <div class="container" style="top:50px;left:50px;">
        <div id="fixed-flex-basis" style="flex:1 1 20px;">Defined flex-basis in px</div>
      </div>
      <div class="container" style="top:50px;left:250px;">
        <div id="zero-flex-basis" style="flex:1;">flex-basis 0</div>
      </div>
      <div class="container" style="top:250px;left:50px;">
        <div id="fixed-width" style="flex-grow:1;width:30px;">Defined width in px</div>
      </div>
      <div class="container" style="top:250px;left:250px;">
        <div id="missing-basis-width" style="flex-grow:1;">No flex-basis or width</div>
      </div>
      <div class="container" style="flex-direction:column;top:450px;left:50px;">
        <div id="column-fixed-height" style="flex-grow:1;height:40px;">Defined height in px</div>
      </div>
      <div class="container" style="top:50px;left:450px;">
        <div id="scaled-fixed-width" class="scaled" style="width:30px;">Scaled</div>
      </div>
      <div class="container" style="top:250px;left:450px;">
        <div id="scaled-content-box-padding" class="scaled" style="width:30px;padding-left:10px;">Scaled</div>
      </div>
      <div class="container" style="top:50px;left:650px;">
        <div id="scaled-border-box-padding" class="scaled" style="box-sizing:border-box;width:50px;padding-left:10px;">Scaled</div>
      </div>
      <p id="description">This test verifies the base size returned when highlighting flex items.</p>
    `,
      `This test verifies the base size returned when highlighting flex items.\n`);

  const OverlayHelper =
      await testRunner.loadScript('./resources/highlight-test-helper.js');
  const helper = new OverlayHelper(testRunner, dp, session);
  await helper.init();


  function dumFlexHighlight(id) {
    return helper.dumpHighlight(id, ['flexItemInfo']);
  }

  await dumFlexHighlight('fixed-flex-basis');
  await dumFlexHighlight('zero-flex-basis');
  await dumFlexHighlight('fixed-width');
  await dumFlexHighlight('missing-basis-width');
  await dumFlexHighlight('column-fixed-height');
  // The base size path of a transformed item must be transformed like the item.
  await dumFlexHighlight('scaled-fixed-width');
  // The base size path starts at the content box or at the border box depending
  // on box-sizing.
  await dumFlexHighlight('scaled-content-box-padding');
  await dumFlexHighlight('scaled-border-box-padding');

  testRunner.completeTest();
});
