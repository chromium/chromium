// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <style>
      html { scrollbar-width: none }
      body { margin: 0; height: 2000px }
      .abs { position: absolute }
      .clip { position: absolute; overflow: hidden }
      .rotated { transform: rotate(45deg) }
    </style>
    <div id="scroller" class="abs" style="left: 0; top: 0; width: 150px;
        height: 100px; overflow: auto; scrollbar-width: none">
      <div id="in-scroller" style="margin-top: 150px; width: 200px;
          height: 40px"></div>
      <div style="height: 200px"></div>
    </div>
    <iframe class="abs" style="left: 300px; top: 0; border: 0; width: 200px;
        height: 100px" srcdoc="
        <style>html { scrollbar-width: none }</style>
        <body style='margin: 0; height: 500px'>
          <div id='in-scrolled-iframe' style='margin-top: 150px;
              width: 300px; height: 40px'></div>
        </body>"></iframe>
    <div id="past-viewport" class="abs"
        style="left: 700px; top: 560px; width: 200px; height: 80px"></div>
    <div id="zero-height" class="abs"
        style="left: 0; top: 400px; width: 100px; height: 0"></div>
    <div id="zero-at-origin" class="abs"
        style="left: 0; top: 0; width: 0; height: 0"></div>
    <div class="clip" style="left: 0; top: 450px; width: 50px; height: 50px">
      <div id="zero-hidden" class="abs"
          style="left: 0; top: 100px; width: 0; height: 0"></div>
    </div>
    <div id="rotated-visible" class="abs rotated"
        style="left: 100px; top: 200px; width: 100px; height: 100px"></div>
    <div id="rotated-clipped" class="abs rotated"
        style="left: 700px; top: 300px; width: 100px; height: 100px"></div>
    <div id="in-scrolled-page" class="abs"
        style="left: 0; top: 1000px; width: 100px; height: 50px"></div>
  `,
      'Tests DOM.getVisibleContentQuads: scroll offsets, the viewport edge, ' +
          'zero-size and transformed elements.');

  const round = value => Math.round(value * 100) / 100;

  async function logQuads(name, expression) {
    const {result: {result: {objectId}}} =
        await dp.Runtime.evaluate({expression});
    const {result} = await dp.DOM.getVisibleContentQuads({objectId});
    const quads = result.quads.map(quad => quad.map(round));
    testRunner.log(
        `${name}: quads ${JSON.stringify(quads)}, ` +
        `intersectionRatio ${round(result.intersectionRatio)}`);
  }

  const byId = id => `document.getElementById("${id}")`;
  const iframeDocument = 'document.querySelector("iframe").contentDocument';

  // startHTML does not wait for the srcdoc iframe to load, so wait for it
  // before scrolling it.
  await dp.Runtime.evaluate({
    expression: `new Promise(resolve => {
      const frame = document.querySelector('iframe');
      if (frame.contentDocument?.getElementById('in-scrolled-iframe')) {
        resolve();
      } else {
        frame.addEventListener('load', () => resolve(), {once: true});
      }
    })`,
    awaitPromise: true,
  });
  await dp.Runtime.evaluate({
    expression: `
      ${byId('scroller')}.scrollTop = 120;
      document.querySelector('iframe').contentWindow.scrollTo(0, 120);
    `
  });
  await logQuads('in-scroller (scrollTop 120)', byId('in-scroller'));
  await logQuads(
      'in-scrolled-iframe (scrollTop 120)',
      `${iframeDocument}.getElementById("in-scrolled-iframe")`);
  await logQuads('past-viewport', byId('past-viewport'));
  await logQuads('zero-height', byId('zero-height'));
  await logQuads('zero-at-origin', byId('zero-at-origin'));
  await logQuads('zero-hidden', byId('zero-hidden'));
  await logQuads('rotated-visible', byId('rotated-visible'));
  await logQuads('rotated-clipped', byId('rotated-clipped'));

  await dp.Runtime.evaluate({expression: 'window.scrollTo(0, 1020)'});
  await logQuads('in-scrolled-page (scrollY 1020)', byId('in-scrolled-page'));
  await logQuads('past-viewport (scrollY 1020)', byId('past-viewport'));

  testRunner.completeTest();
})
