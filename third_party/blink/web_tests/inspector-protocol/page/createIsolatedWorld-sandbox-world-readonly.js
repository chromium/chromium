(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `<div id="target">original</div>`,
      'Tests that a script in a sandbox world gets a sandbox world node ' +
          'from document.querySelector() and cannot write innerHTML.');

  await dp.Runtime.enable();
  await dp.Page.enable();
  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;

  async function evaluateIn(contextId, expression) {
    const result =
        await dp.Runtime.evaluate({expression, contextId, returnByValue: true});
    if (result.error) {
      return `protocol error: ${result.error.message}`;
    }
    if (result.result.exceptionDetails) {
      return `exception: ${
          result.result.exceptionDetails.exception.description.split('\n')[0]}`;
    }
    return JSON.stringify(result.result.result.value);
  }

  const mainWorldInnerHTML = () =>
      session.evaluate(`document.querySelector('#target').innerHTML`);

  // The same script runs in two worlds. Only the world differs.
  // The block keeps `domNode` out of the global scope, so each evaluation can
  // declare it again.
  const writeScript = `{ const domNode = document.querySelector('#target'); ` +
      `domNode.innerHTML = 'fails'; domNode.innerHTML; }`;
  const sloppyWrite = writeScript;
  const strictWrite = `'use strict'; ${writeScript}`;

  testRunner.log('\nControl: a regular isolated world can write innerHTML:');
  const isolatedContextId =
      (await dp.Page.createIsolatedWorld({frameId, worldName: 'Regular world'}))
          .result.executionContextId;
  testRunner.log(`Class of the node: ${
      await evaluateIn(
          isolatedContextId,
          `Object.prototype.toString.call(document.querySelector('#target'))`)}`);
  testRunner.log(`Strict mode script result: ${
      await evaluateIn(isolatedContextId, strictWrite)}`);
  testRunner.log(`Main world innerHTML: ${await mainWorldInnerHTML()}`);
  await session.evaluate(
      `document.querySelector('#target').innerHTML = 'original'`);

  testRunner.log('\nA sandbox world cannot write innerHTML:');
  const sandboxContextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;
  const log = async expression => testRunner.log(
      `${expression} => ${await evaluateIn(sandboxContextId, expression)}`);

  testRunner.log('document.querySelector() returns a sandbox world node:');
  await log(
      `Object.prototype.toString.call(document.querySelector('#target'))`);
  await log(`document.querySelector('#target').textContent`);
  await log(`typeof Element`);

  testRunner.log('The node has no innerHTML getter and no innerHTML setter:');
  await log(`'innerHTML' in document.querySelector('#target')`);
  await log(`(function() {
    for (let object = document.querySelector('#target'); object; object = Object.getPrototypeOf(object)) {
      const descriptor = Object.getOwnPropertyDescriptor(object, 'innerHTML');
      if (descriptor) {
        return 'found a descriptor';
      }
    }
    return 'no descriptor in the prototype chain';
  })()`);
  await log(`Object.isExtensible(document.querySelector('#target'))`);

  testRunner.log('The write fails:');
  testRunner.log(`Strict mode script result: ${
      await evaluateIn(sandboxContextId, strictWrite)}`);
  testRunner.log(`Sloppy mode script result: ${
      await evaluateIn(sandboxContextId, sloppyWrite)}`);
  await log(
      `Object.defineProperty(document.querySelector('#target'), 'innerHTML', {value: 'fails'})`);
  await log(
      `Reflect.set(document.querySelector('#target'), 'innerHTML', 'fails')`);
  await log(
      `'use strict'; document.querySelector('#target').textContent = 'fails'`);
  testRunner.log(`Main world innerHTML: ${await mainWorldInnerHTML()}`);

  testRunner.completeTest();
})
