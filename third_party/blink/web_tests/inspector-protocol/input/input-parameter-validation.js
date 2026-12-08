// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that Input domain commands validate parameter bounds and reject invalid inputs.');

  await session.evaluate(`
    new PerformanceObserver(() => {}).observe({type: 'event', durationThreshold: 0});
    const input = document.createElement('input');
    document.body.appendChild(input);
    input.focus();
    window.addEventListener('keydown', () => {});
  `);

  function checkInvalidParams(label, response) {
    const ok = Boolean(response.error && response.error.code === -32602);
    testRunner.log(`${ok ? 'PASS' : 'FAIL'}: ${label}`);
    if (!ok) {
      testRunner.log(response);
    }
  }

  function checkSuccess(label, response) {
    const ok = !response.error;
    testRunner.log(`${ok ? 'PASS' : 'FAIL'}: ${label}`);
    if (!ok) {
      testRunner.log(response);
    }
  }

  // 1. Input.imeSetComposition replacementStart/replacementEnd validation.
  checkInvalidParams('imeSetComposition negative replacementStart',
                     await dp.Input.imeSetComposition({
                       text: 'a',
                       selectionStart: 0,
                       selectionEnd: 1,
                       replacementStart: -1,
                       replacementEnd: 1,
                     }));
  checkInvalidParams('imeSetComposition negative replacementEnd',
                     await dp.Input.imeSetComposition({
                       text: 'a',
                       selectionStart: 0,
                       selectionEnd: 1,
                       replacementStart: 0,
                       replacementEnd: -1,
                     }));
  checkInvalidParams(
      'imeSetComposition replacementEnd without replacementStart',
      await dp.Input.imeSetComposition({
        text: 'a',
        selectionStart: 0,
        selectionEnd: 1,
        replacementEnd: 1,
      }));
  checkSuccess('imeSetComposition valid replacement range',
               await dp.Input.imeSetComposition({
                 text: 'a',
                 selectionStart: 0,
                 selectionEnd: 1,
                 replacementStart: 0,
                 replacementEnd: 0,
               }));

  // 2. Input.synthesizeTapGesture duration and tapCount validation.
  checkInvalidParams(
      'synthesizeTapGesture negative duration',
      await dp.Input.synthesizeTapGesture({x: 2, y: 2, duration: -1}));
  checkInvalidParams(
      'synthesizeTapGesture negative tapCount',
      await dp.Input.synthesizeTapGesture({x: 2, y: 2, tapCount: -1}));
  checkSuccess('synthesizeTapGesture zero duration and zero tapCount',
               await dp.Input.synthesizeTapGesture(
                   {x: 2, y: 2, duration: 0, tapCount: 0}));

  // 3. Input.synthesizePinchGesture scaleFactor and relativeSpeed validation.
  checkInvalidParams('synthesizePinchGesture overflow scaleFactor',
                     await dp.Input.synthesizePinchGesture(
                         {x: 10, y: 10, scaleFactor: 1e308}));
  checkInvalidParams(
      'synthesizePinchGesture zero scaleFactor',
      await dp.Input.synthesizePinchGesture({x: 10, y: 10, scaleFactor: 0}));
  checkInvalidParams(
      'synthesizePinchGesture negative scaleFactor',
      await dp.Input.synthesizePinchGesture({x: 10, y: 10, scaleFactor: -1}));
  checkInvalidParams('synthesizePinchGesture huge relativeSpeed',
                     await dp.Input.synthesizePinchGesture({
                       x: 5,
                       y: 5,
                       scaleFactor: 2,
                       relativeSpeed: 2147483647,
                       gestureSourceType: 'mouse',
                     }));
  checkInvalidParams('synthesizePinchGesture zero relativeSpeed',
                     await dp.Input.synthesizePinchGesture({
                       x: 5,
                       y: 5,
                       scaleFactor: 2,
                       relativeSpeed: 0,
                       gestureSourceType: 'mouse',
                     }));
  checkInvalidParams('synthesizePinchGesture negative relativeSpeed',
                     await dp.Input.synthesizePinchGesture({
                       x: 5,
                       y: 5,
                       scaleFactor: 2,
                       relativeSpeed: -10,
                       gestureSourceType: 'mouse',
                     }));
  checkSuccess('synthesizePinchGesture valid scaleFactor and SPEED_INSTANT',
               await dp.Input.synthesizePinchGesture({
                 x: 10,
                 y: 10,
                 scaleFactor: 1.5,
                 relativeSpeed: 400000,
                 gestureSourceType: 'mouse',
               }));

  // 4. Input.dispatchTouchEvent pointer id range [0, 31].
  await dp.Emulation.setTouchEmulationEnabled({enabled: true});
  checkInvalidParams(
      'dispatchTouchEvent id 32',
      await dp.Input.dispatchTouchEvent(
          {type: 'touchStart', touchPoints: [{x: 10, y: 10, id: 32}]}));
  checkInvalidParams(
      'dispatchTouchEvent id 1000',
      await dp.Input.dispatchTouchEvent(
          {type: 'touchStart', touchPoints: [{x: 10, y: 10, id: 1000}]}));
  checkInvalidParams(
      'dispatchTouchEvent id 1e308',
      await dp.Input.dispatchTouchEvent(
          {type: 'touchStart', touchPoints: [{x: 10, y: 10, id: 1e308}]}));
  checkSuccess(
      'dispatchTouchEvent valid id 31 start',
      await dp.Input.dispatchTouchEvent(
          {type: 'touchStart', touchPoints: [{x: 10, y: 10, id: 31}]}));
  checkSuccess(
      'dispatchTouchEvent valid id 31 end',
      await dp.Input.dispatchTouchEvent({type: 'touchEnd', touchPoints: []}));

  // 5. Input.dispatchKeyEvent virtual key code range.
  checkInvalidParams('dispatchKeyEvent windowsVirtualKeyCode INT_MAX',
                     await dp.Input.dispatchKeyEvent(
                         {type: 'keyDown', windowsVirtualKeyCode: 2147483647}));
  checkInvalidParams('dispatchKeyEvent windowsVirtualKeyCode -1',
                     await dp.Input.dispatchKeyEvent(
                         {type: 'keyDown', windowsVirtualKeyCode: -1}));
  checkInvalidParams('dispatchKeyEvent nativeVirtualKeyCode -1',
                     await dp.Input.dispatchKeyEvent(
                         {type: 'keyDown', nativeVirtualKeyCode: -1}));
  checkSuccess('dispatchKeyEvent valid windowsVirtualKeyCode',
               await dp.Input.dispatchKeyEvent(
                   {type: 'keyDown', windowsVirtualKeyCode: 65}));
  checkSuccess('dispatchKeyEvent windowsVirtualKeyCode 0',
               await dp.Input.dispatchKeyEvent(
                   {type: 'keyDown', windowsVirtualKeyCode: 0}));
  checkInvalidParams('dispatchKeyEvent windowsVirtualKeyCode above 0xFFFF',
                     await dp.Input.dispatchKeyEvent(
                         {type: 'keyDown', windowsVirtualKeyCode: 65536}));

  // 6. Input.synthesizeScrollGesture parameter validation.
  checkInvalidParams(
      'synthesizeScrollGesture zero speed',
      await dp.Input.synthesizeScrollGesture({x: 10, y: 10, speed: 0}));
  checkInvalidParams(
      'synthesizeScrollGesture negative speed',
      await dp.Input.synthesizeScrollGesture({x: 10, y: 10, speed: -5}));
  checkInvalidParams(
      'synthesizeScrollGesture negative repeatCount',
      await dp.Input.synthesizeScrollGesture({x: 10, y: 10, repeatCount: -1}));
  checkInvalidParams('synthesizeScrollGesture negative repeatDelayMs',
                     await dp.Input.synthesizeScrollGesture(
                         {x: 10, y: 10, repeatDelayMs: -1}));
  checkInvalidParams(
      'synthesizeScrollGesture overflow yDistance',
      await dp.Input.synthesizeScrollGesture({x: 10, y: 10, yDistance: 1e308}));

  // 7. Input.dispatchMouseEvent and emulateTouchFromMouseEvent overflow checks.
  checkInvalidParams(
      'dispatchMouseEvent overflow coordinates',
      await dp.Input.dispatchMouseEvent({type: 'mouseMoved', x: 1e308, y: 10}));
  checkInvalidParams('emulateTouchFromMouseEvent overflow wheel delta',
                     await dp.Input.emulateTouchFromMouseEvent({
                       type: 'mouseWheel',
                       x: 10,
                       y: 10,
                       button: 'none',
                       deltaX: 1e308,
                       deltaY: 0,
                     }));

  testRunner.completeTest();
});
