// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// META: --screen-info={800x600}

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests Emulation.addScreen and updateScreen reject empty work areas ' +
      'and invalid bounds.');

  const {screenInfos} = (await dp.Emulation.getScreenInfos()).result;
  const screenId = screenInfos[0].id;
  const {result: {screenInfo: secondaryScreen}} = await dp.Emulation.addScreen(
      {left: 800, top: 0, width: 800, height: 600});
  const secondaryScreenId = secondaryScreen.id;

  const cases = [
    [
      'updateScreen oversized insets',
      () => {
        return dp.Emulation.updateScreen({
          screenId,
          workAreaInsets: {top: 1000, bottom: 1000, left: 1000, right: 1000},
        });
      },
    ],
    [
      'updateScreen out-of-range width',
      () => dp.Emulation.updateScreen({screenId, width: 16385}),
    ],
    [
      'updateScreen out-of-range left',
      () => {
        return dp.Emulation.updateScreen({
          screenId: secondaryScreenId,
          left: -10000001,
        });
      },
    ],
    [
      'updateScreen out-of-range devicePixelRatio',
      () => dp.Emulation.updateScreen({screenId, devicePixelRatio: 1e30}),
    ],
    [
      'updateScreen low devicePixelRatio',
      () => dp.Emulation.updateScreen({screenId, devicePixelRatio: 0.1}),
    ],
    [
      'addScreen empty work area',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 800,
          height: 600,
          workAreaInsets: {top: 300, bottom: 300},
        });
      },
    ],
    [
      'addScreen scaled empty work area',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 100,
          height: 100,
          devicePixelRatio: 2,
          workAreaInsets: {left: 50, right: 50},
        });
      },
    ],
    [
      'addScreen huge devicePixelRatio',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 100,
          height: 100,
          devicePixelRatio: 1e30,
        });
      },
    ],
    [
      'addScreen zero width',
      () => dp.Emulation.addScreen({left: 1600, top: 0, width: 0, height: 600}),
    ],
    [
      'addScreen max width',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 2147483647,
          height: 600,
        });
      },
    ],
    [
      'addScreen above limit width',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 16385,
          height: 600,
        });
      },
    ],
    [
      'addScreen negative inset',
      () => {
        return dp.Emulation.addScreen({
          left: 1600,
          top: 0,
          width: 800,
          height: 600,
          workAreaInsets: {top: -10},
        });
      },
    ],
  ];

  for (const [label, fn] of cases) {
    const res = await fn();
    testRunner.log(`${label}: ${res.error ? res.error.code : 'ok'}`);
  }

  const created = await testRunner.browserP().Target.createTarget({
    url: 'about:blank',
    newWindow: true,
  });
  testRunner.log(`createTarget after rejections: ${
      created.error ? created.error.code : 'ok'}`);

  testRunner.completeTest();
});
