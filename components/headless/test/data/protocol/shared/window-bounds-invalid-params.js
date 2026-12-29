// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// META: --screen-info={800x600}

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests Browser.setContentsSize and setWindowBounds reject ' +
      'out-of-range bounds.');

  const {result: {windowId}} = await dp.Browser.getWindowForTarget();

  const cases = [
    [
      'setContentsSize max width',
      () => dp.Browser.setContentsSize({windowId, width: 2147483647}),
    ],
    [
      'setContentsSize above limit',
      () => dp.Browser.setContentsSize({windowId, width: 131073}),
    ],
    [
      'setContentsSize above area limit',
      () => dp.Browser.setContentsSize({windowId, width: 32768, height: 32768}),
    ],
    [
      'setContentsSize zero height',
      () => dp.Browser.setContentsSize({windowId, height: 0}),
    ],
    [
      'setContentsSize max height',
      () => dp.Browser.setContentsSize({windowId, height: 2147483647}),
    ],
    // Run before setWindowBounds zero height collapses contents height to 0 on
    // Windows, which would make Browser.setContentsSize fail with ServerError.
    [
      'setContentsSize valid',
      () => dp.Browser.setContentsSize({windowId, width: 800, height: 600}),
    ],
    [
      'setWindowBounds max width',
      () => dp.Browser.setWindowBounds({windowId, bounds: {width: 2147483647}}),
    ],
    [
      'setWindowBounds above area limit',
      () => {
        return dp.Browser.setWindowBounds(
            {windowId, bounds: {width: 32768, height: 32768}});
      },
    ],
    [
      'setWindowBounds negative height',
      () => dp.Browser.setWindowBounds({windowId, bounds: {height: -1}}),
    ],
    [
      'setWindowBounds zero height',
      () => dp.Browser.setWindowBounds({windowId, bounds: {height: 0}}),
    ],
    [
      'setWindowBounds max left',
      () => dp.Browser.setWindowBounds({windowId, bounds: {left: 2147483647}}),
    ],
    [
      'setWindowBounds valid',
      () => {
        return dp.Browser.setWindowBounds(
            {windowId, bounds: {width: 800, height: 600}});
      },
    ],
  ];

  for (const [label, fn] of cases) {
    const res = await fn();
    testRunner.log(`${label}: ${res.error ? res.error.code : 'ok'}`);
  }

  await session.evaluate(
      'new Promise(' +
      'r => requestAnimationFrame(() => requestAnimationFrame(r)))');
  testRunner.completeTest();
});
