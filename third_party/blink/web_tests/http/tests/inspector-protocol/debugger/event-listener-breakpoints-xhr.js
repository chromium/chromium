// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} =
      await testRunner.startBlank('Tests event listener breakpoints on XHRs.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  await dp.Runtime.enable();
  await dp.Debugger.enable();

  await session.evaluate(`
      function testFunction()
      {
          sendXHR();
      }

      function sendXHR(onLoadEnd)
      {
          var xhr = new XMLHttpRequest();
          xhr.onreadystatechange = function()
          {
              xhr.onreadystatechange = null;
          };
          function downloadEnd()
          {
              xhr.removeEventListener("loadend", downloadEnd, false);
          }
          function uploadEnd()
          {
              xhr.upload.removeEventListener("loadend", uploadEnd, false);
          }
          function downloadProgress()
          {
              xhr.removeEventListener("progress", downloadProgress, false);
          }
          function uploadProgress()
          {
              xhr.upload.removeEventListener("progress", uploadProgress, false);
          }
          function loadCallback()
          {
              xhr.onload = null;
              xhr.onerror = null;
          }
          xhr.onload = loadCallback;
          xhr.onerror = loadCallback;
          xhr.addEventListener("loadend", downloadEnd, false);
          xhr.addEventListener("progress", downloadProgress, false);
          xhr.upload.addEventListener("loadend", uploadEnd, false);
          xhr.upload.addEventListener("progress", uploadProgress, false);
          if (onLoadEnd) {
              xhr.addEventListener("loadend", onLoadEnd, {once: true});
          }
          xhr.open("POST", "/?now=" + Date.now(), true);
          xhr.send(String(sendXHR));
      }
      //# sourceURL=event-listener-breakpoints-xhr.js`);

  const events = ['load', 'error', 'loadend', 'progress', 'readystatechange'];
  const targets = ['xmlhttprequest', 'xmlhttprequestupload'];

  for (const eventName of events) {
    for (const targetName of targets) {
      await dp.DOMDebugger.setEventListenerBreakpoint({eventName, targetName});
    }
  }

  let breakpointsRemoved = false;
  dp.Debugger.onPaused(async ({params}) => {
    if (breakpointsRemoved) {
      testRunner.log(
          `FAIL: paused unexpectedly after breakpoints were removed (${
              params.reason}: ${JSON.stringify(params.data)}).`);
      await dp.Debugger.resume({terminateOnResume: false});
    }
  });

  function formatCallFrames(callFrames) {
    const lines = ['Call stack:'];
    for (let i = 0; i < callFrames.length; ++i) {
      const frame = callFrames[i];
      const url = scripts.get(frame.location.scriptId) || frame.url;
      lines.push(`    ${i}) ${frame.functionName} (${url}:${
          frame.location.lineNumber + 1})`);
    }
    return lines.join('\n');
  }

  const callStacksOutput = [];
  let pausedPromise = dp.Debugger.oncePaused();
  await session.evaluate('setTimeout(testFunction, 0)');

  for (let i = 0; i < 6; ++i) {
    const {params} = await pausedPromise;
    const lines = [
      formatCallFrames(params.callFrames),
      `Reason: ${params.reason}`,
      `Event name: ${params.data && params.data.eventName}`,
      `Event target: ${params.data && params.data.targetName}`,
    ];
    callStacksOutput.push(lines.join('\n') + '\n');

    if (i === 5) {
      for (const eventName of events) {
        for (const targetName of targets) {
          await dp.DOMDebugger.removeEventListenerBreakpoint(
              {eventName, targetName});
        }
      }
      breakpointsRemoved = true;
    } else {
      pausedPromise = dp.Debugger.oncePaused();
    }
    const resumedPromise = dp.Debugger.onceResumed();
    await dp.Debugger.resume({terminateOnResume: false});
    await resumedPromise;
  }

  // Verify removing all breakpoints prevents further pauses on another XHR.
  await session.evaluateAsync('new Promise(resolve => sendXHR(resolve))');

  testRunner.log('Captured call stacks in no particular order:');
  callStacksOutput.sort();
  for (const entry of callStacksOutput) {
    testRunner.log(entry);
  }

  testRunner.completeTest();
});
