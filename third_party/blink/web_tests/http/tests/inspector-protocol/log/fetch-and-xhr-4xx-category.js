// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that fetch() and XMLHttpRequest 4xx responses tag Log.LogEntry.category.');

  await dp.Log.enable();

  async function runCase(label, code) {
    const entryPromise = dp.Log.onceEntryAdded();
    const url = testRunner.url(`resources/status.php?code=${code}`);
    await session.evaluateAsync(codeForCase(label, url));
    const {params: {entry}} = await entryPromise;
    testRunner.log(
        `${label}: level=${entry.level}, category=${entry.category ?? 'none'}`);
  }

  function codeForCase(label, url) {
    switch (label) {
      case 'fetch-404':
      case 'fetch-500':
        return `fetch(${JSON.stringify(url)})`;
      case 'xhr-async-400':
      case 'xhr-async-500':
        return `new Promise(resolve => {
          const xhr = new XMLHttpRequest();
          xhr.open('GET', ${JSON.stringify(url)}, true);
          xhr.onloadend = resolve;
          xhr.send();
        })`;
      case 'xhr-sync-404':
        return `(() => {
          const xhr = new XMLHttpRequest();
          xhr.open('GET', ${JSON.stringify(url)}, false);
          xhr.send();
        })()`;
      case 'img-404':
        return `new Promise(resolve => {
          const img = document.createElement('img');
          img.onload = resolve;
          img.onerror = resolve;
          img.src = ${JSON.stringify(url)};
          document.body.appendChild(img);
        })`;
    }
  }

  await runCase('fetch-404', 404);
  await runCase('xhr-async-400', 400);
  await runCase('xhr-sync-404', 404);
  await runCase('fetch-500', 500);
  await runCase('xhr-async-500', 500);
  await runCase('img-404', 404);

  testRunner.completeTest();
});
