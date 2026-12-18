// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// META: --screen-info={800x600}

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  await testRunner.startBlank(
      'Tests Target.createTarget rejects out-of-range window bounds.');

  const cases = [
    [
      'max width',
      {url: 'about:blank', newWindow: true, width: 2147483647, height: 2},
    ],
    [
      'above limit width',
      {url: 'about:blank', newWindow: true, width: 131073, height: 2},
    ],
    [
      'above area limit',
      {url: 'about:blank', newWindow: true, width: 32768, height: 32768},
    ],
    [
      'negative width',
      {url: 'about:blank', newWindow: true, width: -1, height: 100},
    ],
    [
      'zero width',
      {url: 'about:blank', newWindow: true, width: 0, height: 100},
    ],
    [
      'max left',
      {
        url: 'about:blank',
        newWindow: true,
        left: 2147483647,
        width: 100,
        height: 100,
      },
    ],
    [
      'negative left',
      {
        url: 'about:blank',
        newWindow: true,
        left: -10000001,
        width: 100,
        height: 100,
      },
    ],
  ];

  for (const [label, params] of cases) {
    const res = await testRunner.browserP().Target.createTarget(params);
    testRunner.log(`${label}: ${res.error ? res.error.code : 'ok'}`);
  }

  testRunner.completeTest();
});
