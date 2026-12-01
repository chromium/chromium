// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests stepping out from custom element callbacks.');

  await dp.Runtime.enable();
  const debuggerId = (await dp.Debugger.enable()).result.debuggerId;
  const debuggers = new Map([[debuggerId, dp.Debugger]]);
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 32});

  dp.Runtime.onExceptionThrown(event => {
    testRunner.log(
        `FAIL: Unexpected exception: ${JSON.stringify(event.params)}`);
  });

  await dp.Runtime.evaluate({
    expression: `
      function output(message) {
        if (!self._output) {
          self._output = [];
        }
        self._output.push('[page] ' + message);
      }

      function testFunction() {
        class FooElement extends HTMLElement {
          constructor() {
            super();
            debugger;
            output('Invoked constructor.');
          }
          connectedCallback() {
            output('Invoked connectedCallback.');
          }
          disconnectedCallback() {
            output('Invoked disconnectedCallback.');
          }
          adoptedCallback() {
            output('Invoked adoptedCallback.');
          }
          attributeChangedCallback() {
            output('Invoked attributeChangedCallback.');
          }
          static get observedAttributes() {
            return ['x'];
          }
        }
        customElements.define('x-foo', FooElement);
        var foo = new FooElement();
        foo.setAttribute('x', 'b');
        document.body.appendChild(foo);
        foo.remove();
      }
      //# sourceURL=test.js
    `,
    objectGroup: 'console',
  });

  async function logPauseStackTrace({params}) {
    testRunner.log('Call stack:');
    await testRunner.logStackTrace(debuggers, {
      callFrames: params.callFrames,
      parent: params.asyncStackTrace,
      parentId: params.asyncStackTraceId,
    },
                                   debuggerId);
    testRunner.log('');
  }

  testRunner.log('Set timer for test function.');
  const initialPausedPromise = dp.Debugger.oncePaused();
  await dp.Runtime.evaluate({
    expression: 'setTimeout(testFunction, 0)',
    objectGroup: 'console',
  });
  let pauseEvent = await initialPausedPromise;
  await logPauseStackTrace(pauseEvent);

  const actions = [
    'StepOut',
    'StepInto',
    'StepOut',
    'StepInto',
    'StepOut',
    'StepInto',
    'StepOut',
  ];

  for (const action of actions) {
    testRunner.log(`Executing ${action}...`);
    const resumedPromise = dp.Debugger.onceResumed();
    const nextPausedPromise = dp.Debugger.oncePaused();
    if (action === 'StepOut') {
      await dp.Debugger.stepOut();
    } else {
      await dp.Debugger.stepInto();
    }
    await resumedPromise;
    pauseEvent = await nextPausedPromise;
    await logPauseStackTrace(pauseEvent);
  }

  let extraPauseCount = 0;
  dp.Debugger.onPaused(() => {
    ++extraPauseCount;
  });

  const finalResumedPromise = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await finalResumedPromise;

  if (extraPauseCount !== 0) {
    testRunner.log(`FAIL: Unexpected extra pause count: ${extraPauseCount}`);
  }

  const output = await session.evaluate(() => self._output);
  for (const line of output) {
    testRunner.log(line);
  }

  testRunner.completeTest();
});
