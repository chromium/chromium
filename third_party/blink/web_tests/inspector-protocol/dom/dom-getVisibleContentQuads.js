// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <style>
      body { margin: 0 }
      .abs { position: absolute; overflow: hidden }
    </style>
    <div class="abs" style="left: 0; top: 0; width: 150px; height: 100px">
      <div id="wider" style="width: 600px; height: 40px"></div>
    </div>
    <div class="abs" style="left: 0; top: 120px; width: 150px; height: 100px">
      <div id="scrolled-out" style="margin-top: 200px; height: 40px"></div>
    </div>
    <div id="visible" class="abs"
        style="left: 0; top: 240px; width: 100px; height: 30px"></div>
    <div class="abs" style="left: 0; top: 290px; width: 200px; height: 50px;
        clip-path: inset(0 50% 0 0)">
      <div id="clip-path" style="width: 200px; height: 50px"></div>
    </div>
    <svg class="abs" style="left: 300px; top: 0" width="100" height="100">
      <rect id="svg-rect" x="50" y="0" width="100" height="20"></rect>
    </svg>
    <div class="abs" style="left: 300px; top: 150px; width: 100px;
        height: 100px">
      <iframe style="border: 0; width: 300px; height: 100px" srcdoc="
          <body style='margin: 0'>
            <div id='in-iframe' style='width: 200px; height: 50px'></div>
          </body>"></iframe>
    </div>
    <div class="abs" style="left: 300px; top: 300px; width: 100px;
        height: 100px">
      <span id="inline">Lorem ipsum dolor sit amet, consectetur adipiscing
        elit, sed do eiusmod tempor incididunt ut labore et dolore magna
        aliqua. Ut enim ad minim veniam, quis nostrud exercitation.</span>
    </div>
    <div id="contents" style="display: contents">
      <div class="abs" style="left: 0; top: 400px; width: 10px; height: 10px">
      </div>
    </div>
  `,
      'Tests DOM.getVisibleContentQuads.');

  async function objectIdFor(expression) {
    const {result: {result: {objectId}}} =
        await dp.Runtime.evaluate({expression});
    return objectId;
  }

  async function logQuads(name, expression) {
    const objectId = await objectIdFor(expression);
    const {result} = await dp.DOM.getVisibleContentQuads({objectId});
    testRunner.log(
        `${name}: quads ${JSON.stringify(result.quads)}, ` +
        `intersectionRatio ${result.intersectionRatio}`);
  }

  const wider = await objectIdFor('document.getElementById("wider")');
  const {result: unclipped} = await dp.DOM.getContentQuads({objectId: wider});
  testRunner.log(
      `wider, getContentQuads: quads ${JSON.stringify(unclipped.quads)}`);

  await logQuads('wider', 'document.getElementById("wider")');
  await logQuads('scrolled-out', 'document.getElementById("scrolled-out")');
  await logQuads('visible', 'document.getElementById("visible")');
  await logQuads('clip-path', 'document.getElementById("clip-path")');
  await logQuads('svg-rect', 'document.getElementById("svg-rect")');

  // startHTML does not wait for the srcdoc iframe to load, so wait for it
  // before querying it.
  await dp.Runtime.evaluate({
    expression: `new Promise(resolve => {
      const frame = document.querySelector('iframe');
      if (frame.contentDocument?.getElementById('in-iframe')) {
        resolve();
      } else {
        frame.addEventListener('load', () => resolve(), {once: true});
      }
    })`,
    awaitPromise: true,
  });
  await logQuads(
      'in-iframe',
      'document.querySelector("iframe").contentDocument' +
          '.getElementById("in-iframe")');
  await logQuads('contents', 'document.getElementById("contents")');

  // Line boxes depend on the font, so only check that the clipped quads are
  // fewer and inside the scroll container.
  const inline = await objectIdFor('document.getElementById("inline")');
  const {result: {quads: inlineQuads}} =
      await dp.DOM.getContentQuads({objectId: inline});
  const {result: inlineVisible} =
      await dp.DOM.getVisibleContentQuads({objectId: inline});
  const fewer = inlineVisible.quads.length < inlineQuads.length;
  const some = inlineVisible.quads.length > 0;
  const inside = inlineVisible.quads.every(
      quad => quad.every(value => value >= 300 && value <= 400));
  const ratio = inlineVisible.intersectionRatio;
  const partly = ratio > 0 && ratio < 1;
  testRunner.log(
      `inline: fewer quads ${fewer}, some quads ${some}, ` +
      `inside container ${inside}, partly visible ${partly}`);

  const textNode = await objectIdFor('document.createTextNode("text")');
  const {error} = await dp.DOM.getVisibleContentQuads({objectId: textNode});
  testRunner.log(`text node: ${error.message}`);

  testRunner.completeTest();
})
