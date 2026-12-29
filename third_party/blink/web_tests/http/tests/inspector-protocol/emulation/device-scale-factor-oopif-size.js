// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      'Tests that an emulated device scale factor keeps out-of-process iframe ' +
          'viewports equal to their frame boxes.');

  const createIframe = (url, width, height) => new Promise(resolve => {
    document.body.style.margin = '0';
    const iframe = document.createElement('iframe');
    iframe.style.cssText =
        `display: block; border: 0; width: ${width}px; height: ${height}px`;
    iframe.src = url;
    iframe.onload = resolve;
    document.body.appendChild(iframe);
  });

  const addIframe = async (parentSession, url, width, height) => {
    await parentSession.protocol.Target.setAutoAttach(
        {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
    const attached = parentSession.protocol.Target.onceAttachedToTarget();
    await parentSession.evaluateAsync(
        `(${createIframe.toString()})('${url}', ${width}, ${height})`);
    return parentSession.createChild((await attached).params.sessionId);
  };

  const resources = 'inspector-protocol/resources/empty.html';
  const childUrl = `http://devtools.oopif.test:8000/${resources}`;
  const child = await addIframe(session, childUrl, 400, 300);
  const grandchild =
      await addIframe(child, `http://localhost:8000/${resources}`, 200, 150);

  // Each override sets a different screen width. It reaches the frame in the
  // same visual properties update as the frame size, so wait for it and log
  // whatever size the frame has then. The real screen width differs between
  // bots, so it is only logged for the emulated screens.
  const viewport = (screenWidth, logScreenWidth) => new Promise(resolve => {
    const check = () => {
      if (screen.width === screenWidth) {
        const size = `${innerWidth}x${innerHeight} @${devicePixelRatio}`;
        resolve(logScreenWidth ? `${size} screen width ${screen.width}` : size);
      } else {
        setTimeout(check, 10);
      }
    };
    check();
  });
  const realScreenWidth = await session.evaluate('screen.width');
  const frameViewport = (frameSession, screenWidth) => {
    const emulated = screenWidth !== realScreenWidth;
    return frameSession.evaluateAsync(
        `(${viewport.toString()})(${screenWidth}, ${emulated})`);
  };

  const logState = async (label, screenWidth) => {
    testRunner.log(`${label}:`);
    testRunner.log(`  child ${await frameViewport(child, screenWidth)}`);
    testRunner.log(
        `  grandchild ${await frameViewport(grandchild, screenWidth)}`);
  };

  await logState('Without emulation', realScreenWidth);
  for (const [deviceScaleFactor, screenWidth] of [[3, 733], [2.625, 734]]) {
    await dp.Emulation.setDeviceMetricsOverride({
      width: 0,
      height: 0,
      deviceScaleFactor,
      mobile: false,
      screenWidth,
      screenHeight: 977,
    });
    await logState(`deviceScaleFactor ${deviceScaleFactor}`, screenWidth);
  }
  const late = await addIframe(session, childUrl, 400, 300);
  testRunner.log(
      `  child added during emulation ${await frameViewport(late, 734)}`);
  await dp.Emulation.clearDeviceMetricsOverride();
  await logState('After clearing the override', realScreenWidth);

  testRunner.completeTest();
});
