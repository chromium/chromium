// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests pausing virtual time with a hidden cross-origin frame.`);

  const FetchHelper =
      await testRunner.loadScriptAbsolute('../fetch/resources/fetch-test.js');
  const fetcher = new FetchHelper(testRunner, dp);
  await fetcher.enable();

  // The frame is same-site, so it stays in the main frame's process, but
  // cross-origin and outside the viewport, which normally gets its timers
  // throttled.
  fetcher.onceRequest('http://a.test.com/index.html')
      .fulfill(FetchHelper.makeContentResponse(`
          <iframe src="http://b.test.com/frame.html" width="10" height="10"
              style="position: absolute; left: -1000px; top: -1000px">
          </iframe>`));

  fetcher.onceRequest('http://b.test.com/frame.html')
      .fulfill(FetchHelper.makeContentResponse(`
          <script>
            window.addEventListener('message', () => {
              const start = Date.now();
              let count = 0;
              function tick() {
                console.log(
                    \`frame tick \${++count} at \${Date.now() - start}ms\`);
                setTimeout(tick, 300);
              }
              setTimeout(tick, 300);
            });
          </script>`));

  await dp.Page.enable();
  await dp.Runtime.enable();
  dp.Runtime.onConsoleAPICalled(
      event => testRunner.log(event.params.args[0].value));

  dp.Page.navigate({url: 'http://a.test.com/index.html'});
  await dp.Page.onceLoadEventFired();

  await dp.Emulation.setVirtualTimePolicy(
      {policy: 'pause', initialVirtualTime: 10000});
  await session.evaluate(`window.frames[0].postMessage('start', '*')`);

  await dp.Emulation.setVirtualTimePolicy({policy: 'advance', budget: 1000});
  await dp.Emulation.onceVirtualTimeBudgetExpired();
  testRunner.log('Virtual time budget expired');

  await dp.Emulation.setVirtualTimePolicy({policy: 'advance', budget: 1000});
  await dp.Emulation.onceVirtualTimeBudgetExpired();
  testRunner.log('Virtual time budget expired');

  await dp.Emulation.setVirtualTimePolicy({policy: 'pause'});
  testRunner.log('Virtual time paused');

  testRunner.completeTest();
})
