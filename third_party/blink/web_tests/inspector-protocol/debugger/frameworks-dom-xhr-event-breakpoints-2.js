// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      '<input type="button" id="test">',
      'Tests framework black-boxing on event listener breakpoints.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  await dp.Runtime.enable();
  await dp.DOM.enable();
  await dp.Debugger.enable();
  await dp.DOMDebugger.enable();

  await dp.Runtime.evaluate({
    expression: `
      var Framework = {};

      Framework.safeRun = function(callback, onSuccess, onException, breakOnUncaught)
      {
          try {
              callback();
              if (onSuccess)
                  Framework.safeRun(onSuccess, undefined, onException, breakOnUncaught);
          } catch (e) {
              if (onException)
                  Framework.safeRun(onException, undefined, breakOnUncaught ? Framework.breakInFramework : undefined);
              else if (breakOnUncaught)
                  Framework.breakInFramework();
          }
      }

      Framework.throwFrameworkException = function(msg)
      {
          throw Error("FrameworkException" + (msg ? ": " + msg : ""));
      }

      Framework.breakInFramework = function()
      {
          debugger;
      }

      Framework.empty = function()
      {
      }

      Framework.addEventListener = function(element, eventType, listener, capture)
      {
          function Framework_eventListener()
          {
              var result = listener ? listener() : void 0;
              return result;
          }

          function Framework_remover()
          {
              element.removeEventListener(eventType, Framework_eventListener, capture);
          }

          element.addEventListener(eventType, Framework_eventListener, capture);
          return Framework_remover;
      }

      Framework.bind = function(func, thisObject, var_args)
      {
          var args = Array.prototype.slice.call(arguments, 2);

          function Framework_bound(var_args)
          {
              return func.apply(thisObject, args.concat(Array.prototype.slice.call(arguments)));
          }
          Framework_bound.toString = function()
          {
              return "Framework_bound: " + func;
          };
          return Framework_bound;
      }
      //# sourceURL=framework.js
    `,
  });

  await dp.Runtime.evaluate({
    expression: `
      function addListenerAndClick(stop)
      {
          function testElementClicked()
          {
              return 0;
          }

          var button = document.getElementById("test");
          var remover = Framework.addEventListener(button, "click", Framework.bind(Framework.empty, null), true); // Should be ignored.
          if (stop)
              debugger;
          button.click();
          remover();

          remover = Framework.addEventListener(button, "click", Framework.bind(testElementClicked, null), true);
          button.click();
          remover();

          // Test both handlers together.
          var remover1 = Framework.addEventListener(button, "click", Framework.bind(Framework.empty, null), true); // Should be ignored.
          var remover2 = Framework.addEventListener(button, "click", Framework.bind(testElementClicked, null), true);
          button.click();
          remover1();
          remover2();
      }

      function addFewBlackboxedListenersAndClick(addNonBlackboxedListener)
      {
          function testElementClicked()
          {
              return 0;
          }
          function inner()
          {
              var button = document.getElementById("test");
              var remover1 = Framework.addEventListener(button, "click", Framework.empty, true);
              var remover2 = Framework.addEventListener(button, "click", Framework.bind(Framework.throwFrameworkException, null, "EXPECTED"), true);
              var remover3 = Framework.addEventListener(button, "click", Framework.bind(Framework.safeRun, null, Framework.empty, Framework.empty, Framework.empty), true);
              var remover4 = function() {};
              if (addNonBlackboxedListener)
                  remover4 = Framework.addEventListener(button, "click", Framework.bind(Framework.safeRun, null, Framework.empty, testElementClicked, Framework.empty), true);
              debugger;
              button.click();
              remover1();
              remover2();
              remover3();
              remover4();
          }
          return inner();
      }
      //# sourceURL=frameworks-dom-xhr-event-breakpoints-2.js
    `,
  });

  const frameworkRegex = /framework\.js$/;
  await dp.Debugger.setBlackboxPatterns({patterns: [frameworkRegex.source]});
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 8});
  await dp.DOMDebugger.setEventListenerBreakpoint({
    eventName: 'click',
    targetName: '*',
  });

  function formatStackTrace(callFrames, asyncStackTrace) {
    const results = ['Call stack:'];
    function printFrames(frames) {
      let printed = 0;
      for (const frame of frames) {
        const {scriptId, lineNumber} = frame.location || frame;
        const url = scripts.get(scriptId) || frame.url || '';
        const isFramework = frameworkRegex.test(url);
        const prefix = isFramework ? '  * ' : '    ';
        const fileName = url ? url.split('/').pop() : '(anonymous)';
        results.push(`${prefix}${printed++}) ${
            frame.functionName ||
            '(anonymous)'} (${fileName}:${lineNumber + 1})`);
      }
      return printed;
    }

    printFrames(callFrames);
    for (let st = asyncStackTrace; st; st = st.parent) {
      results.push(`    [${st.description || 'Async Call'}]`);
      if (!printFrames(st.callFrames)) {
        results.pop();
      }
    }
    return results.join('\n');
  }

  async function runSteppingActions(actions) {
    let params = (await dp.Debugger.oncePaused()).params;
    for (const action of actions) {
      if (action === 'Print') {
        testRunner.log(
            formatStackTrace(params.callFrames, params.asyncStackTrace));
        testRunner.log('');
        continue;
      }
      testRunner.log(`Executing ${action}...`);
      if (action === 'Resume') {
        await dp.Debugger.resume();
        break;
      }
      const pausedPromise = dp.Debugger.oncePaused();
      if (action === 'StepOver') {
        await dp.Debugger.stepOver();
      } else if (action === 'StepOut') {
        await dp.Debugger.stepOut();
      } else {
        throw new Error(`Unknown action: ${action}`);
      }
      params = (await pausedPromise).params;
    }
  }

  async function runSubtest(name, expression, actions) {
    testRunner.log(`\nRunning: ${name}`);
    const stepPromise = runSteppingActions(actions);
    const evalPromise = dp.Runtime.evaluate({
      expression: `new Promise(resolve => setTimeout(() => { ${
          expression}; resolve(); }, 0))`,
      awaitPromise: true,
    });
    await stepPromise;
    await evalPromise;
  }

  await runSubtest('testSteppingThroughEventListenerBreakpoint',
                   'addListenerAndClick(true)', [
                     'StepOver', 'Print',    'StepOver', 'Print',   'StepOver',
                     'StepOver', 'StepOver', 'Print',    'StepOut', 'StepOver',
                     'StepOver', 'StepOver', 'StepOver', 'Print',   'StepOver',
                     'StepOver', 'StepOver', 'Print',    'Resume',
                   ]);

  await runSubtest('testSteppingOutOnEventListenerBreakpoint',
                   'addListenerAndClick(true)', [
                     'StepOut',
                     'Print',
                     'StepOut',
                     'StepOut',
                     'Print',
                     'StepOut',
                     'Print',
                     'Resume',
                   ]);

  await runSubtest(
      'testSteppingOutOnEventListenerBreakpointAllBlackboxedButOne',
      'addFewBlackboxedListenersAndClick(true)', [
        'StepOut',
        'Print',
        'StepOut',
        'Print',
        'StepOut',
        'Print',
        'Resume',
      ]);

  testRunner.completeTest();
});
