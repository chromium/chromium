// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
      <a href="http://chromium.org"></a>
      <p id="test"></p>
      `,
      'Tests $x for iterator and non-iterator types.');

  await dp.Runtime.enable();
  await dp.DOM.enable();
  await dp.DOM.getDocument();

  async function evaluateXPath(expression) {
    testRunner.log(expression);
    const response = await dp.Runtime.evaluate({
      expression,
      objectGroup: 'console',
      includeCommandLineAPI: true,
      generatePreview: true,
    });
    if (response.error) {
      testRunner.fail(`Error: ${JSON.stringify(response.error)}`);
      return;
    }
    const {result, exceptionDetails} = response.result;
    if (exceptionDetails) {
      const description = exceptionDetails.exception?.description ?? '';
      testRunner.log(description.split('\n')[0]);
    } else if (result.subtype === 'array') {
      const items =
          (result.preview?.properties ?? []).map(prop => prop.value).join(', ');
      testRunner.log(`${result.className} (${result.subtype}): ${
          result.description} [${items}]`);
    } else if (result.subtype === 'node' && result.className === 'Attr') {
      const {result: {nodeId}} =
          await dp.DOM.requestNode({objectId: result.objectId});
      const {result: {node}} = await dp.DOM.describeNode({nodeId});
      testRunner.log(`${result.className} (${result.subtype}): nodeType=${
          node.nodeType}, name=${node.name}, localName=${
          node.localName}, value=${
          JSON.stringify(node.value)}, nodeIdAssigned=${nodeId > 0}`);
    } else {
      testRunner.log(`${result.type}: ${JSON.stringify(result.value)}`);
    }
  }

  await evaluateXPath(`$x('42')`);
  await evaluateXPath(`$x('name(/html)')`);
  await evaluateXPath(`$x('not(42)')`);
  await evaluateXPath(`$x('/html/body/p')`);
  await evaluateXPath(`$x('/html/body/p').length`);
  await evaluateXPath(`$x('//a/@href')[0]`);
  await evaluateXPath(`$x('./a/@href', document.body)[0]`);
  await evaluateXPath(`$x('./a@href', document.body)`);

  const consolePromise = dp.Runtime.onceConsoleAPICalled();
  await dp.Runtime.evaluate({expression: `console.log('complete')`});
  const {params} = await consolePromise;
  const args = params.args.map(arg => arg.value ?? arg.description);
  testRunner.log(`console.${params.type}: ${args.join(' ')}`);

  testRunner.completeTest();
});
