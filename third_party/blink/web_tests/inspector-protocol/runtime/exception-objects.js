// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that expressions have thrown objects.');

  await dp.Runtime.enable();
  await dp.Debugger.enable();
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 32});

  let pendingResolve = null;
  dp.Runtime.onExceptionThrown(event => {
    if (!pendingResolve) {
      testRunner.fail('Unexpected Runtime.exceptionThrown: ' +
                      JSON.stringify(event.params.exceptionDetails));
      return;
    }
    const resolve = pendingResolve;
    pendingResolve = null;
    resolve(event.params.exceptionDetails);
  });

  function expectExceptionThrown() {
    if (pendingResolve) {
      testRunner.fail('Concurrent exceptionThrown waiter');
    }
    return new Promise(resolve => {
      pendingResolve = resolve;
    });
  }

  function summarizeStackTrace(stackTrace) {
    if (!stackTrace) {
      return undefined;
    }
    return {
      ...(stackTrace.description ? {description: stackTrace.description} : {}),
      callFrames: stackTrace.callFrames.map(
          frame => ({
            functionName: frame.functionName || '(anonymous)',
            url: frame.url,
            lineNumber: frame.lineNumber,
            columnNumber: frame.columnNumber,
          })),
      ...(stackTrace.parent ? {parent: summarizeStackTrace(stackTrace.parent)} :
                              {}),
    };
  }

  async function logExceptionDetails(exceptionDetails) {
    const ex = exceptionDetails.exception;
    let ownProperties;
    if (ex && ex.type === 'object' && ex.subtype !== 'error' && ex.objectId) {
      const props = await dp.Runtime.getProperties({
        objectId: ex.objectId,
        ownProperties: true,
      });
      if (props.error) {
        testRunner.fail(JSON.stringify(props.error));
        return;
      }
      ownProperties = props.result.result.filter(p => p.enumerable)
                          .map(p => ({
                                 name: p.name,
                                 type: p.value?.type,
                                 value: p.value?.value,
                               }));
    }
    testRunner.log({
      text: exceptionDetails.text,
      ...(exceptionDetails.url !== undefined ? {url: exceptionDetails.url} :
                                               {}),
      lineNumber: exceptionDetails.lineNumber,
      columnNumber: exceptionDetails.columnNumber,
      stackTrace: summarizeStackTrace(exceptionDetails.stackTrace),
      exception: ex ? {
        type: ex.type,
        ...(ex.subtype !== undefined ? {subtype: ex.subtype} : {}),
        ...(ex.className !== undefined ? {className: ex.className} : {}),
        ...(ex.value !== undefined ? {value: ex.value} : {}),
        ...(ex.description !== undefined ? {description: ex.description} : {}),
        hasObjectId: Boolean(ex.objectId),
        ...(ex.preview !== undefined ? {preview: ex.preview} : {}),
        ...(ownProperties !== undefined ? {ownProperties} : {}),
      } :
                      undefined,
    });
  }

  await session.evaluate(`
function throwError() {
  throw new Error("error_text");
}

function throwObject() {
  throw {a: 42};
}

function throwNumber() {
  throw 42;
}

function rejectWithError() {
  Promise.reject(new Error("promise_error"));
}

function rejectWithObject() {
  Promise.reject({b: 42});
}
//# sourceURL=foo.js`);

  const expressions = [
    {expression: 'setTimeout(throwError, 0); undefined', expectAsync: true},
    {expression: 'throwError();', expectAsync: false},
    {expression: 'setTimeout(throwObject, 0); undefined', expectAsync: true},
    {expression: 'throwObject();', expectAsync: false},
    {expression: 'setTimeout(throwNumber, 0); undefined', expectAsync: true},
    {expression: 'throwNumber();', expectAsync: false},
    {
      expression: 'setTimeout(rejectWithError, 0); undefined',
      expectAsync: true,
    },
    {expression: 'rejectWithError();', expectAsync: true},
    {
      expression: 'setTimeout(rejectWithObject, 0); undefined',
      expectAsync: true,
    },
    {expression: 'rejectWithObject();', expectAsync: true},
  ];

  for (const {expression, expectAsync} of expressions) {
    testRunner.log(expression);
    const exceptionPromise = expectAsync ? expectExceptionThrown() : null;
    const response = await dp.Runtime.evaluate({
      expression,
      objectGroup: 'console',
      includeCommandLineAPI: true,
      generatePreview: true,
      replMode: true,
    });
    if (response.error) {
      testRunner.fail(JSON.stringify(response.error));
      return;
    }
    if (expectAsync) {
      if (response.result.exceptionDetails) {
        testRunner.fail('Unexpected synchronous exceptionDetails: ' +
                        JSON.stringify(response.result.exceptionDetails));
        return;
      }
      testRunner.log(response.result.result.type);
      await logExceptionDetails(await exceptionPromise);
    } else {
      if (!response.result.exceptionDetails) {
        testRunner.fail('Expected synchronous exceptionDetails');
        return;
      }
      await logExceptionDetails(response.result.exceptionDetails);
    }
  }

  await session.evaluateAsync('new Promise(resolve => setTimeout(resolve, 0))');
  testRunner.completeTest();
});
