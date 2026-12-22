(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `<div id="target" data-x="42" class="a b">hello <b>world</b></div>`,
      'Tests Page.createIsolatedWorld with the sandboxWorld parameter.');

  const contexts = [];
  dp.Runtime.onExecutionContextCreated(
      message => contexts.push(message.params.context));
  await dp.Runtime.enable();
  await dp.Page.enable();

  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;
  const response = await dp.Page.createIsolatedWorld(
      {frameId, worldName: 'Sandbox world', sandboxWorld: true});
  const contextId = response.result.executionContextId;
  const reported = contexts.find(context => context.id === contextId);
  testRunner.log(`Reported name: ${reported?.name}`);
  testRunner.log(`Reported type: ${reported?.auxData.type}`);
  testRunner.log(`Reported isDefault: ${reported?.auxData.isDefault}`);
  testRunner.log(
      `Reported frame matches: ${reported?.auxData.frameId === frameId}`);

  const second = await dp.Page.createIsolatedWorld(
      {frameId, worldName: 'Sandbox world', sandboxWorld: true});
  testRunner.log(`Second call creates a new context: ${
      second.result.executionContextId !== contextId}`);

  testRunner.log('\nParameters that a sandbox world does not support:');
  for (const params of [{grantUniveralAccess: true},
                        {contentSecurityPolicy: `script-src 'none'`},
                        {grantUniveralAccess: true, contentSecurityPolicy: ''},
                        {grantUniveralAccess: false}]) {
    const result = await dp.Page.createIsolatedWorld(
        {frameId, sandboxWorld: true, ...params});
    testRunner.log(`${JSON.stringify(params)}: ${
        result.error ? result.error.message : 'created'}`);
  }

  async function evaluate(expression, options = {}) {
    const result = await dp.Runtime.evaluate(
        {expression, contextId, returnByValue: true, ...options});
    if (result.error) {
      return `protocol error: ${result.error.message}`;
    }
    if (result.result.exceptionDetails) {
      return `exception: ${
          result.result.exceptionDetails.exception.description.split('\n')[0]}`;
    }
    return JSON.stringify(result.result.result.value);
  }

  async function log(expression, options) {
    testRunner.log(`${expression} => ${await evaluate(expression, options)}`);
  }

  // SandboxWorldContextTest.GlobalsMatchPlainV8Context compares the complete
  // list of globals with a plain V8 context. This test has no complete list,
  // because a V8 roll can change the list.
  testRunner.log('\nReal bindings are absent:');
  const names = [
    'window',         'self',         'top',          'parent',
    'frames',         'location',     'navigator',    'Window',
    'Node',           'Element',      'Document',     'HTMLElement',
    'EventTarget',    'Event',        'DOMException', 'MutationObserver',
    'XMLHttpRequest', 'fetch',        'setTimeout',   'queueMicrotask',
    'postMessage',    'localStorage', 'URL',          'SandboxWorldNode',
    'WebAssembly'
  ];
  await log(`${JSON.stringify(names)}.filter(name => name in globalThis)`);
  await log(
      `Object.getPrototypeOf(Object.getPrototypeOf(globalThis)) === Object.prototype`);
  await log(`Object.getOwnPropertyNames(Object.getPrototypeOf(globalThis))`);
  await log(
      `Object.getPrototypeOf(Object.getPrototypeOf(document)) === Object.prototype`);
  await log(`Object.getPrototypeOf(document).constructor === Object`);
  await log(`String(document)`);
  await log(`typeof console.log`);
  await log(`'memory' in console`);
  await log(`typeof $`, {includeCommandLineAPI: true});
  await log(`typeof getEventListeners`, {includeCommandLineAPI: true});

  testRunner.log('\nThe sandbox world reads the main world DOM:');
  await log(`document.nodeType`);
  await log(`document.nodeName`);
  await log(`document.parentNode`);
  await log(`document.firstChild.nodeName`);
  await log(`document.querySelector('#target').nodeName`);
  await log(`document.querySelector('#target').textContent`);
  await log(`document.querySelector('#target').getAttribute('data-x')`);
  await log(`document.querySelector('#target').getAttribute('missing')`);
  await log(`document.querySelector('#target').hasAttribute('class')`);
  await log(`document.querySelector('#target').getAttributeNames()`);
  await log(
      `document.querySelector('#target').getChildNodes().map(n => n.nodeType + ':' + n.nodeName + ':' + n.nodeValue)`);
  await log(
      `document.querySelector('#target').firstChild.nextSibling.parentNode.nodeName`);
  await log(`document.querySelectorAll('div, b').map(n => n.nodeName)`);
  await log(`document.querySelector('#missing')`);
  await log(
      `document.querySelector('#target') === document.querySelector('div')`);
  await log(`document === document`);
  await log(`document.querySelector('#target').firstChild.querySelector('b')`);
  await log(`document.querySelector('!!!')`);

  testRunner.log('\nThe sandbox world is read-only:');
  await log(
      `'use strict'; try { document.querySelector('#target').textContent = 'changed'; 'no error' } catch (e) { e.name }`);
  await log(
      `'use strict'; try { document = null; 'no error' } catch (e) { e.name }`);
  await log(`delete globalThis.document`);
  await log(`Object.getOwnPropertyDescriptor(globalThis, 'document').set`);
  await log(
      `['appendChild', 'removeChild', 'setAttribute', 'remove', 'addEventListener', 'innerHTML', 'ownerDocument', 'defaultView'].filter(name => name in document)`);
  await log(
      `document.querySelector('#target').getChildNodes().length = 0, document.querySelector('#target').getChildNodes().length`);
  testRunner.log(`Main world textContent: ${
      await session.evaluate(
          `document.querySelector('#target').textContent`)}`);

  testRunner.log('\nThe sandbox world reads read-only window state:');
  await log(
      `Object.isFrozen(location) && Object.getPrototypeOf(location) === Object.prototype`);
  await log(`location.protocol`);
  await log(
      `typeof innerWidth + ':' + typeof innerHeight + ':' + typeof scrollX + ':' + typeof scrollY + ':' + (pageXOffset === scrollX) + ':' + (pageYOffset === scrollY) + ':' + (devicePixelRatio > 0)`);
  await log(
      `Object.isFrozen(visualViewport) && typeof visualViewport.width === 'number' && typeof visualViewport.scale === 'number'`);

  testRunner.log('\nThe sandbox world follows main world changes:');
  await session.evaluate(
      `document.querySelector('#target').setAttribute('data-x', '43')`);
  await log(`document.querySelector('#target').getAttribute('data-x')`);

  testRunner.log('\nThe inspector does not put real nodes in the world:');
  const root = (await dp.DOM.getDocument()).result.root;
  const resolved = await dp.DOM.resolveNode(
      {nodeId: root.nodeId, executionContextId: contextId});
  testRunner.log(
      `DOM.resolveNode subtype: ${resolved.result?.object?.subtype}`);
  await dp.DOM.setInspectedNode({nodeId: root.nodeId});
  await log(`$0`, {includeCommandLineAPI: true});

  testRunner.log('\nThe main world has no sandbox world bindings:');
  testRunner.log(`typeof SandboxWorldNode: ${
      await session.evaluate(`typeof SandboxWorldNode`)}`);

  testRunner.completeTest();
})
