// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests console message and network failure when script is loaded with 404 text/html mime type and the URL contains the '^' character.\n`);

  await dp.Network.enable();
  await dp.Log.enable();

  const scriptUrl = testRunner.url(
      'resources/this-is-a-weird?querystring=with^carats^like^these^because^who^doesnt^love^strange^characters^in^urls');

  await session.evaluate(`
      function loadScript() {
        const s = document.createElement('script');
        s.src = '${scriptUrl}';
        document.body.appendChild(s);
      }
      //# sourceURL=script-as-text-loading-with-caret.js`);

  const logEntries = [];
  dp.Log.onEntryAdded(event => logEntries.push(event.params.entry));

  const requestWillBeSentPromise = dp.Network.onceRequestWillBeSent();
  const responseReceivedPromise = dp.Network.onceResponseReceived();
  const loadingFailedPromise = dp.Network.onceLoadingFailed();
  const entryAddedPromise = dp.Log.onceEntryAdded();

  await session.evaluate(
      `loadScript()\n//# sourceURL=script-as-text-loading-with-caret.js`);

  const [requestEvent, responseEvent, loadingFailedEvent, logEvent] =
      await Promise.all([
        requestWillBeSentPromise,
        responseReceivedPromise,
        loadingFailedPromise,
        entryAddedPromise,
      ]);
  // Ensure no extra trailing log entries are emitted for this script load.
  await session.evaluate('undefined');

  const request = requestEvent.params;
  const response = responseEvent.params;
  const failed = loadingFailedEvent.params;
  const entry = logEvent.params.entry;

  testRunner.log(`Request method: ${request.request.method}`);
  testRunner.log(`Request URL: ${request.request.url}`);
  testRunner.log(`Initiator type: ${request.initiator.type}`);
  for (const frame of request.initiator.stack?.callFrames ?? []) {
    const file = frame.url ? frame.url.split('/').pop() : '';
    testRunner.log(`${frame.functionName || '(anonymous)'} @ ${file}:${
        frame.lineNumber + 1}`);
  }
  testRunner.log(`Response type: ${response.type}`);
  testRunner.log(`Response URL: ${response.response.url}`);
  testRunner.log(`Response status: ${response.response.status} (${
      response.response.statusText})`);
  testRunner.log(`Response mimeType: ${response.response.mimeType}`);
  testRunner.log(`Loading failed type: ${failed.type}`);
  testRunner.log(`Loading failed errorText: ${failed.errorText}`);
  testRunner.log(`Loading failed canceled: ${Boolean(failed.canceled)}`);
  testRunner.log(`Matching requestId: ${
      request.requestId === response.requestId &&
      request.requestId === failed.requestId &&
      request.requestId === entry.networkRequestId}`);
  testRunner.log(`Log entry count: ${logEntries.length}`);
  testRunner.log(`Log entry source: ${entry.source}`);
  testRunner.log(`Log entry level: ${entry.level}`);
  testRunner.log(`Log entry text: ${entry.text}`);
  testRunner.log(`Log entry URL: ${entry.url}`);

  testRunner.completeTest();
});
