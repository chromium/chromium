// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `<p id="node"></p>`,
      'Tests that Runtime.consoleAPICalled preview generation does not invoke overridden toString methods or hang/crash on recursive, huge sparse, dense, or deeply nested arrays.');

  await dp.Runtime.enable();
  await dp.DOM.enable();
  await dp.DOM.getDocument();

  const messages = [];
  dp.Runtime.onConsoleAPICalled(({params}) => {
    messages.push(params);
  });

  await session.evaluate(`
    function overrideToString() {
      console.error("FAIL: side effects, should not be called.");
      return "FAIL";
    }

    [Object, Array, Number, Boolean, String, Uint32Array, Node, Element].forEach(function(type) {
      type.prototype.toString = overrideToString;
    });

    console.log('string');
    console.log(42);
    console.log(false);
    console.log(undefined);
    console.log(null);
    console.log(NaN);
    console.log(-Infinity);
    console.log(-0);
    console.log(new Number(42));
    console.log(new Number(-42.42e-12));
    console.log(new Boolean(true));
    console.log(new String('foo'));
    console.log({__proto__: null});
    console.log(window);

    // Test DOMWrapper object.
    var node = document.getElementById('node');
    node.toString = overrideToString;
    node.__proto__.toString = overrideToString;
    console.log(node);

    var obj = {foo: 1, bar: 2};
    var arr = [1, 2, 3];
    console.log(obj);
    console.log(arr);

    console.log(new Uint32Array([1, 2, 3]));

    arr.push(obj);
    console.log(arr);

    var overridden = {toString: overrideToString};
    console.log(overridden);

    arr.push(overridden);
    console.log(arr);

    // Test recursive arrays.
    var a1 = [[1, [[2], 3], [[[[4]]], 5]]];
    var a2 = [];
    a2[3] = null;
    a2[5] = NaN;
    a1.push(a2);
    a2.push(a1);
    var a3 = [[a1], [[a2]]];
    a3.push(a3);
    console.log(a3);

    // This used to timeout.
    var timeout = {
      toString: function() {
        while (true) {
        }
      }
    };
    console.log(timeout);

    arr.push(timeout);
    console.log(arr);

    // This used to crash out of memory.
    const maxArrayLength = 4294967295;
    for (var i = 100000; i < maxArrayLength; i *= 10) {
      arr[i] = i;
      console.log(arr);
    }
    arr[maxArrayLength - 1] = a3;
    console.log(arr);

    // Test array length limit.
    const arrayLengthLimit = 10000;
    var arr = [];
    for (var i = 0; i < arrayLengthLimit + 1; ++i)
      arr[i] = i;
    console.log(arr);

    // Test array stack depth limit.
    var arr = [];
    for (var i = 0; i < arrayLengthLimit; ++i)
      arr = [arr];
    console.log(arr);
    //# sourceURL=runtime-console-log-side-effects.js
  `);

  for (const msg of messages) {
    const frame = msg.stackTrace.callFrames[0];
    const loc = `${frame.url}:${frame.lineNumber + 1}`;
    const arg = msg.args[0];
    if (msg.type !== 'log') {
      testRunner.log(`${loc} [${msg.type}] ${arg.value ?? arg.description}`);
      continue;
    }
    if (arg.subtype === 'node') {
      const {result: {nodeId}} =
          await dp.DOM.requestNode({objectId: arg.objectId});
      const {result: {outerHTML}} = await dp.DOM.getOuterHTML({nodeId});
      testRunner.log(`${loc} node ${arg.description}: ${outerHTML}`);
    } else if (arg.preview) {
      const shown = arg.preview.properties.slice(0, 15).map(
          p => `${p.name}: ${p.value ?? p.type}`);
      if (arg.preview.properties.length > 15) {
        shown.push(`... (${arg.preview.properties.length} previewed)`);
      }
      const overflow = arg.preview.overflow ? ' (overflow)' : '';
      testRunner.log(
          `${loc} ${arg.preview.description}${overflow} [${shown.join(', ')}]`);
    } else {
      testRunner.log(`${loc} ${arg.type}: ${
          arg.unserializableValue ?? String(arg.value)}`);
    }
  }

  testRunner.completeTest();
});
