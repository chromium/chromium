// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `<script src="${
          testRunner.url('resources/jquery-1.11.1.min.js')}"></script>
      <input type="button" onclick="testFunction()" value="Test">
      <p></p>`,
      'Tests framework blackboxing feature on jQuery.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });
  await dp.Debugger.enable();

  const frameworkRegex = /\/jquery-1\.11\.1\.min\.js$/;
  await dp.Debugger.setBlackboxPatterns({patterns: [frameworkRegex.source]});
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 8});

  await session.evaluate(`
    function output(message) {
      if (!self._output)
        self._output = [];
      self._output.push('[page] ' + message);
    }

    function testFunction() {
      var pp = $("p");
      var scripts = $("script");
      pp.on("testevent", onTestEvent1);
      pp.on("testevent", onTestEvent2);

      debugger;

      scripts.each(onEachScript);
      pp.trigger("testevent");
    }

    function onTestEvent1() { output("onTestEvent1"); }
    function onTestEvent2() { output("onTestEvent2"); }
    function onEachScript(index, script) { return script.textContent; }
    //# sourceURL=frameworks-jquery.js
  `);

  function dumpCallStack(params) {
    testRunner.log('Call stack:');
    for (let i = 0; i < params.callFrames.length; ++i) {
      const frame = params.callFrames[i];
      const url = scripts.get(frame.location.scriptId) || '';
      const prefix = frameworkRegex.test(url) ? '  * ' : '    ';
      const fileName = url.split('/').pop();
      testRunner.log(`${prefix}${i}) ${frame.functionName} (${fileName}:${
          frame.location.lineNumber + 1})`);
    }
    let asyncStackTrace = params.asyncStackTrace;
    while (asyncStackTrace) {
      testRunner.log(`    [${asyncStackTrace.description}]`);
      for (let i = 0; i < asyncStackTrace.callFrames.length; ++i) {
        const frame = asyncStackTrace.callFrames[i];
        const prefix = frameworkRegex.test(frame.url) ? '  * ' : '    ';
        const fileName = frame.url.split('/').pop();
        testRunner.log(`${prefix}${i}) ${frame.functionName} (${fileName}:${
            frame.lineNumber + 1})`);
      }
      asyncStackTrace = asyncStackTrace.parent;
    }
  }

  const actions = [
    'Print',     // "debugger" in testFunction()
    'StepInto',  // scripts.each(onEachScript)
    'StepInto',  // onEachScript()
    'Print',
    'StepOut',  // pp.trigger("testevent")
    'Print',
    'StepInto',  // onTestEvent1()
    'Print',
    'StepOver',  // onTestEvent1() return
    'StepOver',  // onTestEvent2()
    'Print',
  ];

  testRunner.log('Set timer for test function.');
  const initialPausedPromise = dp.Debugger.oncePaused();
  session.evaluate(`
    function scheduleTestFunction() {
      setTimeout(testFunction, 0);
    }
    scheduleTestFunction();
    //# sourceURL=schedule-test-function.js
  `);

  let {params: pausedParams} = await initialPausedPromise;
  for (const action of actions) {
    if (action === 'Print') {
      dumpCallStack(pausedParams);
      continue;
    }
    testRunner.log(`Executing ${action}...`);
    const pausedPromise = dp.Debugger.oncePaused();
    if (action === 'StepInto')
      await dp.Debugger.stepInto();
    else if (action === 'StepOver')
      await dp.Debugger.stepOver();
    else if (action === 'StepOut')
      await dp.Debugger.stepOut();
    ({params: pausedParams} = await pausedPromise);
  }

  await dp.Debugger.resume();
  const outputLines = await session.evaluate('self._output || []');
  for (const line of outputLines)
    testRunner.log(line);

  testRunner.completeTest();
})
