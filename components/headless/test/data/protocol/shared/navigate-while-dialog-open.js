// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests navigating away while a JavaScript dialog is open.');

  await dp.Page.enable();

  const HttpInterceptor =
      await testRunner.loadScriptAbsolute('../resources/http-interceptor.js');
  const httpInterceptor = await (new HttpInterceptor(testRunner, dp)).init();
  httpInterceptor.setDisableRequestedUrlsLogging(true);

  const page1Url = 'https://a.example/page1.html';
  const page2Url = 'https://b.example/page2.html';
  const page3Url = 'https://b.example/page3.html';
  const page3HashUrl = 'https://b.example/page3.html#section';
  const htmlHeaders = ['HTTP/1.1 200 OK', 'Content-Type: text/html'];
  httpInterceptor.addResponse(page1Url, '<h1>First</h1>', [...htmlHeaders]);
  httpInterceptor.addResponse(page2Url, '<h1>Second</h1>', [...htmlHeaders]);
  httpInterceptor.addResponse(page3Url, '<h1>Third</h1>', [...htmlHeaders]);

  async function navigateWhileDialogOpen(label, targetUrl, isSameDocument) {
    testRunner.log(`--- ${label} ---`);
    const dialogOpening = dp.Page.onceJavascriptDialogOpening();
    const evalPromise = dp.Runtime.evaluate({expression: `alert("${label}")`});
    const openingEvent = await dialogOpening;
    testRunner.log(
        `Dialog opening: ${openingEvent.params.type} ` +
        `"${openingEvent.params.message}"`);

    const dialogClosed = dp.Page.onceJavascriptDialogClosed();
    const navDone = isSameDocument ? dp.Page.onceNavigatedWithinDocument() :
                                     dp.Page.onceLoadEventFired();
    const navResult = await dp.Page.navigate({url: targetUrl});
    testRunner.log(navResult, 'Page.navigate result: ');
    const [closedEvent] =
        await Promise.all([dialogClosed, navDone, evalPromise]);
    testRunner.log(`Dialog closed: result=${closedEvent.params.result}`);
    testRunner.log(`URL: ${await session.evaluate('location.href')}`);
  }

  dp.Page.navigate({url: page1Url});
  await dp.Page.onceLoadEventFired();
  testRunner.log(`Initial URL: ${await session.evaluate('location.href')}`);

  await navigateWhileDialogOpen('cross-process', page2Url, false);
  await navigateWhileDialogOpen('same-process', page3Url, false);
  await navigateWhileDialogOpen('same-document', page3HashUrl, true);

  // Verify that opening and handling a new dialog works after navigating away.
  const secondDialogOpening = dp.Page.onceJavascriptDialogOpening();
  const secondEvalPromise = dp.Runtime.evaluate({expression: 'alert("after")'});
  const secondOpeningEvent = await secondDialogOpening;
  testRunner.log(
      `Dialog opening: ${secondOpeningEvent.params.type} ` +
      `"${secondOpeningEvent.params.message}"`);
  const secondDialogClosed = dp.Page.onceJavascriptDialogClosed();
  await dp.Page.handleJavaScriptDialog({accept: true});
  const [secondClosedEvent] =
      await Promise.all([secondDialogClosed, secondEvalPromise]);
  testRunner.log(`Dialog closed: result=${secondClosedEvent.params.result}`);

  testRunner.completeTest();
});
