// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that Fetch interception preserves partitioned cookies when request headers are echoed back.');
  const origin = 'https://127.0.0.1:8443';
  const otherOrigin = 'https://localhost:8443';
  const emptyPath = '/inspector-protocol/resources/empty.html';
  const echoPath =
      '/inspector-protocol/fetch/resources/cors-echo-headers.php?headers=HTTP_COOKIE';

  // Seed an ordinary cookie so the bug leaves an incomplete Cookie header.
  // Echoing it explicitly overrides cookies instead of letting the network
  // layer generate the header when it is absent.
  const ordinary = await dp.Network.setCookie({
    name: 'unpartitioned',
    value: 'ordinary',
    url: origin,
    secure: true,
    httpOnly: true,
    sameSite: 'None',
  });
  if (!ordinary.result?.success) {
    testRunner.fail('Could not set unpartitioned cookie: ' +
                    JSON.stringify(ordinary));
  }

  // The cookie name and domain are identical in all three partitions. Only the
  // request's top-level site and ancestor chain bit select the right value.
  for (const [topLevelSite, hasCrossSiteAncestor, value] of [
           ['https://127.0.0.1', false, 'same-site'],
           ['https://127.0.0.1', true, 'cross-site-ancestor'],
           ['https://localhost', true, 'other-top-level-site'],
  ]) {
    const result = await dp.Network.setCookie({
      name: 'partitioned',
      value,
      url: origin,
      secure: true,
      httpOnly: true,
      sameSite: 'None',
      partitionKey: {topLevelSite, hasCrossSiteAncestor},
    });
    if (!result.result?.success) {
      testRunner.fail('Could not set partitioned cookie: ' +
                      JSON.stringify(result));
    }
  }

  const fetch = testRunner.browserP().Fetch;
  await fetch.enable({
    patterns: [
      {urlPattern: '*cors-echo-headers.php*'},
      {urlPattern: '*partitioned-cookie-worker.php*'},
      {
        urlPattern: '*partitioned-cookie-navigation.php',
        resourceType: 'Document'
      },
    ]
  });
  fetch.onRequestPaused(async ({params: {requestId, request}}) => {
    testRunner.log('Paused Cookie: ' + request.headers.Cookie);
    const result = await fetch.continueRequest({
      requestId,
      headers:
          Object.entries(request.headers).map(([name,
                                                value]) => ({name, value})),
    });
    if (result.error)
      testRunner.fail(JSON.stringify(result.error));
  });

  await session.navigate(origin + emptyPath);
  testRunner.log('Same-site subresource:');
  testRunner.log((await session.evaluateAsync(`
      fetch('${origin + echoPath}').then(response => response.text())`))
                     .trim());

  // Returning to the top-level origin through a cross-site ancestor must keep
  // the cross-site ancestor bit, even though the leaf frame is same-origin.
  testRunner.log('Subresource in A -> B -> A frames:');
  testRunner.log(
      (await session.evaluateAsync(`
      new Promise(resolve => {
        function onMessage(event) {
          if (event.origin !== '${origin}' || typeof event.data !== 'string')
            return;
          window.removeEventListener('message', onMessage);
          resolve(event.data);
        }
        window.addEventListener('message', onMessage);
        const frame = document.createElement('iframe');
        frame.src = '${
           otherOrigin}/inspector-protocol/fetch/resources/partitioned-cookie-frame.html?nested';
        document.body.appendChild(frame);
      })`))
          .trim());

  // The worker factory forces cross-site cookie semantics, while the main
  // script request carries the creator's same-site isolation info. The factory
  // context must take precedence, just as it does in the network service.
  testRunner.log('SharedWorker main script with sameSiteCookies: none:');
  testRunner.log(await session.evaluateAsync(`
      new Promise((resolve, reject) => {
        const worker = new SharedWorker(
            '/inspector-protocol/fetch/resources/partitioned-cookie-worker.php',
            {sameSiteCookies: 'none'});
        worker.port.onmessage = event => {
          worker.port.close();
          resolve(event.data);
        };
        worker.onerror = () => reject(new Error('SharedWorker failed to load'));
      })`));

  testRunner.log('Same-site navigation:');
  await session.navigate(origin + echoPath);
  testRunner.log((await session.evaluate('document.body.innerText')).trim());

  // The destination navigation context differs from the committed document.
  await session.navigate(otherOrigin + emptyPath);
  testRunner.log('Cross-site iframe navigation:');
  testRunner.log(await session.evaluateAsync(`
      new Promise(resolve => {
        const frame = document.createElement('iframe');
        window.addEventListener('message', event => {
          if (event.source === frame.contentWindow && event.origin === '${
      origin}')
            resolve(event.data);
        });
        frame.src = '${
      origin}/inspector-protocol/fetch/resources/partitioned-cookie-navigation.php';
        document.body.appendChild(frame);
      })`));

  testRunner.log('Cross-site navigation:');
  await session.navigate(origin + echoPath);
  testRunner.log((await session.evaluate('document.body.innerText')).trim());
  await fetch.disable();
  testRunner.completeTest();
})
