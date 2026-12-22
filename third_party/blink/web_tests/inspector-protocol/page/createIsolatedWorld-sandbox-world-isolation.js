(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that a script in a sandbox world cannot access or change ' +
      'the main world.');

  await dp.Runtime.enable();
  await dp.Page.enable();
  await dp.DOM.enable();

  // The main world records each call into main world script and each DOM
  // mutation. A sandbox world must not cause any of these records.
  await session.evaluate(() => {
    document.body.innerHTML =
        `<div id="target" data-x="42" class="a b">hello <b>world</b></div>` +
        `<input id="input" value="initial">` +
        `<select id="select"><option value="a" selected>A</option></select>` +
        `<a id="link" href="/a">a</a><img id="pic" alt="pic"><!-- comment -->`;

    window.traps = [];
    const trapGetter = (proto, name) => {
      const descriptor = Object.getOwnPropertyDescriptor(proto, name);
      Object.defineProperty(proto, name, {
        get() {
          traps.push(name);
          return descriptor.get.call(this);
        },
        set: descriptor.set,
        configurable: true,
      });
    };
    const trapMethod = (proto, name) => {
      const original = proto[name];
      proto[name] = function(...args) {
        traps.push(name);
        return original.apply(this, args);
      };
    };
    for (const name of ['nodeType', 'nodeName', 'nodeValue', 'textContent',
                        'parentNode', 'parentElement', 'firstChild',
                        'lastChild', 'previousSibling', 'nextSibling',
                        'childNodes', 'isConnected']) {
      trapGetter(Node.prototype, name);
    }
    for (const name of ['contains', 'getRootNode']) {
      trapMethod(Node.prototype, name);
    }
    for (const name of ['tagName', 'id', 'className', 'shadowRoot', 'children',
                        'firstElementChild', 'lastElementChild',
                        'previousElementSibling', 'nextElementSibling',
                        'childElementCount', 'assignedSlot', 'scrollWidth',
                        'scrollHeight', 'scrollTop', 'scrollLeft',
                        'clientWidth', 'clientHeight']) {
      trapGetter(Element.prototype, name);
    }
    for (const name
             of ['hasAttribute', 'getAttribute', 'getAttributeNames',
                 'querySelector', 'querySelectorAll', 'closest', 'matches',
                 'getBoundingClientRect', 'getClientRects', 'checkVisibility',
                 'getElementsByTagName', 'getElementsByClassName']) {
      trapMethod(Element.prototype, name);
    }
    for (const name of ['innerText', 'offsetWidth', 'offsetHeight', 'offsetTop',
                        'offsetLeft', 'title', 'tabIndex']) {
      trapGetter(HTMLElement.prototype, name);
    }
    trapGetter(ShadowRoot.prototype, 'host');
    trapGetter(Text.prototype, 'assignedSlot');
    for (const name of ['assignedNodes', 'assignedElements']) {
      trapMethod(HTMLSlotElement.prototype, name);
    }
    window.originalBody =
        Object.getOwnPropertyDescriptor(Document.prototype, 'body').get;
    const originalDocumentElement =
        Object.getOwnPropertyDescriptor(Document.prototype, 'documentElement')
            .get;
    const originalGetElementById = Document.prototype.getElementById;
    for (const name
             of ['children', 'body', 'documentElement', 'head',
                 'scrollingElement', 'URL', 'title', 'readyState', 'referrer',
                 'visibilityState', 'hidden', 'activeElement']) {
      trapGetter(Document.prototype, name);
    }
    for (const name of ['querySelector', 'querySelectorAll', 'getElementById',
                        'elementFromPoint', 'elementsFromPoint',
                        'getElementsByTagName', 'getElementsByClassName']) {
      trapMethod(Document.prototype, name);
    }
    const originalInputValue =
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value')
            .get;
    for (const name
             of ['value', 'checked', 'disabled', 'readOnly', 'required',
                 'multiple', 'placeholder', 'type', 'name', 'src', 'alt']) {
      trapGetter(HTMLInputElement.prototype, name);
    }
    for (const name
             of ['options', 'selectedOptions', 'selectedIndex', 'multiple',
                 'disabled', 'required', 'type', 'name', 'value']) {
      trapGetter(HTMLSelectElement.prototype, name);
    }
    for (const name of ['selected', 'value', 'disabled']) {
      trapGetter(HTMLOptionElement.prototype, name);
    }
    for (const name of ['href', 'name']) {
      trapGetter(HTMLAnchorElement.prototype, name);
    }
    for (const name of ['src', 'alt']) {
      trapGetter(HTMLImageElement.prototype, name);
    }

    window.events = [];
    for (const type of ['error', 'unhandledrejection', 'rejectionhandled']) {
      window.addEventListener(type, () => events.push(type));
    }

    Object.prototype.mainWorldPollution = 'main';
    document.body.mainExpando = 'main expando';

    window.observer = new MutationObserver(() => {});
    observer.observe(document, {
      subtree: true,
      childList: true,
      attributes: true,
      characterData: true,
    });
    window.snapshot = () => originalDocumentElement.call(document).outerHTML +
        '|' +
        originalInputValue.call(originalGetElementById.call(document, 'input'));
    window.initialSnapshot = snapshot();
    traps.length = 0;
  });

  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;
  const contextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;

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

  async function logMainWorldState() {
    const state = await session.evaluate(
        () => ({
          domUnchanged: snapshot() === initialSnapshot,
          mutationRecords: observer.takeRecords().length,
          mainScriptCalls: traps.length,
          events: events,
          bodyHasExpando: 'expando' in originalBody.call(document),
          objectPrototypeIsPolluted: 'sandboxPollution' in {},
          globalIsPolluted: 'sandboxGlobal' in window,
        }));
    testRunner.log(state, 'Main world state: ');
  }

  testRunner.log(
      '\nEach function gives the global object of the sandbox world:');
  const escape = `constructor('return this')() === globalThis`;
  await log(`document.constructor.${escape}`);
  await log(`document.querySelector.${escape}`);
  await log(`Object.getPrototypeOf(document).constructor.${escape}`);
  await log(
      `Object.getOwnPropertyDescriptor(globalThis, 'document').get.${escape}`);
  await log(
      `Object.getOwnPropertyDescriptor(Object.getPrototypeOf(document), 'nodeType').get.${
          escape}`);
  await log(`Object.getPrototypeOf(globalThis).constructor.${escape}`);
  await log(`console.log.${escape}`);
  await log(`(function() { return this; })() === globalThis`);
  await log(`(0, eval)('this') === globalThis`);
  await log(`'window' in (0, eval)('this')`);
  await log(`(async () => typeof window + ',' + typeof Node)()`,
            {awaitPromise: true});
  await log(`typeof ShadowRealm`);

  testRunner.log('\nEach binding error is an error of the sandbox world:');
  const errorInfo =
      `catch (e) { [e.name, e instanceof TypeError, e.constructor.${escape}] }`;
  await log(`try { document.querySelector.call({}, 'div') } ${errorInfo}`);
  await log(
      `try { Object.getOwnPropertyDescriptor(Object.getPrototypeOf(document), 'nodeType').get.call(globalThis) } ${
          errorInfo}`);
  await log(`try { document.querySelector('!!!') } ${errorInfo}`);
  await log(`try { document.getAttribute() } ${errorInfo}`);
  await log(`try { document.contains({}) } ${errorInfo}`);
  await log(`try { document.checkVisibility('invalid') } ${errorInfo}`);
  await log(
      `try { document.querySelector({toString() { throw new RangeError('from toString'); }}) } catch (e) { e.name }`);

  testRunner.log('\nDynamic import is not available:');
  await log(
      `import('data:text/javascript,export default 1').then(() => 'imported', e => e.message)`,
      {awaitPromise: true});

  testRunner.log('\nNo object of the sandbox world is a main world interface:');
  // Collects the class string of each object that is reachable from the global
  // object and from each sandbox world node.
  const crawl = await dp.Runtime.evaluate({
    contextId,
    returnByValue: true,
    expression: `(function() {
      const seen = new Set();
      const queue = [];
      const add = value => {
        const isObject = (typeof value === 'object' && value !== null) ||
            typeof value === 'function';
        if (isObject && !seen.has(value)) {
          seen.add(value);
          queue.push(value);
        }
      };
      add(globalThis);
      add(document);
      const nodes = document.querySelectorAll('*');
      nodes.forEach(add);
      nodes.forEach(node => node.getChildNodes().forEach(add));
      const tags = new Set();
      while (queue.length) {
        const object = queue.pop();
        tags.add(Object.prototype.toString.call(object).slice(8, -1));
        add(Object.getPrototypeOf(object));
        for (const key of Reflect.ownKeys(object)) {
          let descriptor;
          try {
            descriptor = Object.getOwnPropertyDescriptor(object, key);
          } catch (e) {
            continue;
          }
          if (descriptor) {
            add(descriptor.value);
            add(descriptor.get);
            add(descriptor.set);
          }
        }
      }
      return {
        objects: seen.size,
        tags: [...tags],
        globals: Object.getOwnPropertyNames(globalThis),
      };
    })()`
  });
  const {objects, tags, globals} = crawl.result.result.value;
  // A name is a main world interface name if the main world has the global
  // and the sandbox world does not have the global.
  const mainOnlyNames = await session.evaluate(
      globals => Object.getOwnPropertyNames(window).filter(
          name => !globals.includes(name)),
      globals);
  testRunner.log(`Reachable objects found: ${objects > 500}`);
  testRunner.log(`Main world has interfaces to compare: ${
      mainOnlyNames.includes('Node') && mainOnlyNames.includes('Window') &&
      mainOnlyNames.includes('HTMLDivElement')}`);
  testRunner.log(`Crawl reached sandbox world nodes: ${
      tags.includes('SandboxWorldNode')}`);
  testRunner.log(`Reachable main world interfaces: ${
      JSON.stringify(tags.filter(tag => mainOnlyNames.includes(tag)))}`);

  testRunner.log(
      '\nEach member of each sandbox world node returns a primitive, a sandbox world node, or an array of these:');
  await log(`(function() {
    const proto = Object.getPrototypeOf(document);
    const isNode = value => Object.prototype.toString.call(value) === '[object SandboxWorldNode]' &&
        Object.getPrototypeOf(value) === proto;
    const ok = value => value === null ||
        ['string', 'number', 'boolean'].includes(typeof value) || isNode(value) ||
        (Array.isArray(value) && Object.getPrototypeOf(value) === Array.prototype && value.every(ok)) ||
        (typeof value === 'object' && Object.getPrototypeOf(value) === Object.prototype &&
         Object.isFrozen(value) && Object.values(value).every(v => typeof v === 'number' || typeof v === 'string'));
    const nodes = [document, ...document.querySelectorAll('*')];
    for (const node of [...nodes]) {
      nodes.push(...node.getChildNodes().filter(child => !nodes.includes(child)));
    }
    const bad = [];
    for (const node of nodes) {
      for (const key of Object.getOwnPropertyNames(proto)) {
        const descriptor = Object.getOwnPropertyDescriptor(proto, key);
        let value = null;
        if (descriptor.get) {
          value = descriptor.get.call(node);
        } else if (typeof descriptor.value === 'function') {
          if (key === 'elementFromPoint' || key === 'elementsFromPoint') {
            value = descriptor.value.call(node, 0, 0);
          } else if (key === 'contains') {
            value = [
              descriptor.value.call(node, node),
              descriptor.value.call(node, null),
            ];
          } else if (key === 'checkVisibility') {
            value = descriptor.value.call(node);
          } else {
            value = descriptor.value.call(node, '*');
          }
        }
        if (!ok(value)) {
          bad.push(key);
        }
      }
    }
    return {nodes: nodes.length, members: Object.getOwnPropertyNames(proto).length, bad};
  })()`);
  await logMainWorldState();

  testRunner.log('\nWrite attempts do not change the main world:');
  await log(`(function() {
    const proto = Object.getPrototypeOf(document);
    const nodes = [document, ...document.querySelectorAll('*')];
    for (const node of [...nodes]) {
      nodes.push(...node.getChildNodes().filter(child => !nodes.includes(child)));
    }
    let strictWritesThatThrew = 0;
    let strictWritesThatDidNotThrow = 0;
    let definePropertyCallsThatThrew = 0;
    for (const node of nodes) {
      for (const key of Object.getOwnPropertyNames(proto)) {
        if (!Object.getOwnPropertyDescriptor(proto, key).get) {
          continue;
        }
        node[key] = 'hacked';
        try {
          (function() { 'use strict'; node[key] = 'hacked'; })();
          strictWritesThatDidNotThrow++;
        } catch (e) {
          strictWritesThatThrew++;
        }
      }
      for (const name of ['innerHTML', 'outerHTML', 'innerText', 'id', 'className', 'value', 'data', 'expando']) {
        node[name] = 'hacked';
      }
      try {
        Object.defineProperty(node, 'textContent', {value: 'shadowed', configurable: true});
      } catch (e) {
        definePropertyCallsThatThrew++;
      }
    }
    Object.prototype.sandboxPollution = 'sandbox';
    globalThis.sandboxGlobal = 'sandbox';
    return {strictWritesThatThrew, strictWritesThatDidNotThrow, definePropertyCallsThatThrew};
  })()`);
  // The wrappers are non-extensible, so no write left a property on them.
  await log(`document.querySelector('#target').textContent`);
  await log(`Object.getOwnPropertyNames(document.querySelector('#target'))`);
  await logMainWorldState();

  testRunner.log(
      '\nMain world prototype changes are not visible; plain data globals and node expandos are mirrored:');
  await log(`document.querySelector('body').mainExpando`);
  await log(`({}).mainWorldPollution`);
  await log(`typeof traps`);

  testRunner.log('\nAn unhandled rejection does not reach the main world:');
  await log(
      `Promise.reject(new Error('sandbox rejection')); Promise.resolve().then(() => { throw new Error('sandbox microtask'); }); 'done'`);
  await session.evaluateAsync(
      () => new Promise(resolve => setTimeout(resolve, 0)));
  await logMainWorldState();

  testRunner.log('\nThe inspector does not move objects between the worlds:');
  const mainNode = await dp.Runtime.evaluate({expression: 'document.body'});
  const intoSandbox = await dp.Runtime.callFunctionOn({
    functionDeclaration:
        'function(value) { return Object.prototype.toString.call(value); }',
    executionContextId: contextId,
    arguments: [{objectId: mainNode.result.result.objectId}],
    returnByValue: true,
  });
  testRunner.log(`Main world node as an argument in the sandbox world: ${
      intoSandbox.error ? intoSandbox.error.message :
                          intoSandbox.result.result.value}`);
  const sandboxNode =
      await dp.Runtime.evaluate({expression: 'document', contextId});
  const intoMain = await dp.Runtime.callFunctionOn({
    functionDeclaration:
        'function(value) { return Object.prototype.toString.call(value); }',
    objectId: mainNode.result.result.objectId,
    arguments: [{objectId: sandboxNode.result.result.objectId}],
    returnByValue: true,
  });
  testRunner.log(`Sandbox world node as an argument in the main world: ${
      intoMain.error ? intoMain.error.message : intoMain.result.result.value}`);

  testRunner.log(
      '\nThe command line API of Runtime.evaluate gives no real object:');
  // With includeCommandLineAPI, Runtime.evaluate exposes more names to the
  // script. Blink functions that return real nodes must be absent. The V8
  // functions that remain must not return an object of a different world.
  const commandLineAPI = {includeCommandLineAPI: true};
  await dp.DOM.setInspectedNode(
      {nodeId: (await dp.DOM.getDocument()).result.root.nodeId});
  await log(
      `['$', '$$', '$x', 'getEventListeners', 'getAccessibleName', 'getAccessibleRole', 'monitorEvents', 'unmonitorEvents'].filter(name => { try { return typeof eval(name) !== 'undefined'; } catch (e) { return false; } })`,
      commandLineAPI);
  await log(`[$0, $1, $2, $3, $4]`, commandLineAPI);
  // inspect() and queryObjects() report objects in the
  // Runtime.inspectRequested event. queryObjects() returns undefined.
  const inspectRequests = [];
  dp.Runtime.onInspectRequested(event => inspectRequests.push(event.params));
  await log(`inspect(document) === document`, commandLineAPI);
  await log(`queryObjects(Object.getPrototypeOf(document))`, commandLineAPI);
  // Each event reports an object of the sandbox world. For queryObjects(),
  // the object is the prototype, and Runtime.queryObjects gives the matches.
  testRunner.log(inspectRequests.map(
                     request => ({
                       queryObjects: !!request.hints.queryObjects,
                       className: request.object.className,
                       inSandboxWorld: request.executionContextId === contextId,
                     })),
                 'Runtime.inspectRequested events: ');
  const queryObjectsRequest =
      inspectRequests.find(request => request.hints.queryObjects);
  const queriedObjects = await dp.Runtime.queryObjects(
      {prototypeObjectId: queryObjectsRequest.object.objectId});
  const queriedObjectsCheck = await dp.Runtime.callFunctionOn({
    objectId: queriedObjects.result.objects.objectId,
    functionDeclaration: `function() {
      const proto = Object.getPrototypeOf(document);
      return {
        found: this.length > 0,
        allAreSandboxWorldNodes:
            this.every(object => Object.getPrototypeOf(object) === proto),
      };
    }`,
    returnByValue: true,
  });
  testRunner.log(queriedObjectsCheck.result.result.value,
                 'Objects from Runtime.queryObjects: ');
  // `$_` is the last result of an evaluation in the console object group. Set
  // it in the main world first, then read it in the sandbox world.
  await dp.Runtime.evaluate(
      {expression: 'document.body', objectGroup: 'console'});
  const mainLastResult = await dp.Runtime.evaluate({
    expression: 'Object.prototype.toString.call($_)',
    includeCommandLineAPI: true,
    returnByValue: true,
  });
  testRunner.log(`Main world $_: ${mainLastResult.result.result.value}`);
  await log(`typeof $_`, commandLineAPI);

  testRunner.log('\nThe sandbox world causes no CSP violation in the page:');
  await session.evaluate(() => {
    window.violations = [];
    document.addEventListener(
        'securitypolicyviolation',
        event => violations.push(
            `${event.violatedDirective} blocked ${event.blockedURI}`));
    const meta = document.createElement('meta');
    meta.httpEquiv = 'Content-Security-Policy';
    meta.content =
        `script-src 'unsafe-inline'; require-trusted-types-for 'script'`;
    document.head.appendChild(meta);
  });
  const nextTask = () => session.evaluateAsync(
      () => new Promise(resolve => setTimeout(resolve, 0)));
  // First show that the page CSP is active and that the page sees violations.
  // Runtime.evaluate is exempt from the CSP eval check. Use a timer to run
  // eval() as page script.
  testRunner.log(`Main world eval: ${
      await session.evaluateAsync(() =>
                                      new Promise(resolve => setTimeout(() => {
                                                    try {
                                                      eval('1');
                                                      resolve('allowed');
                                                    } catch (e) {
                                                      resolve(e.name);
                                                    }
                                                  }, 0)))}`);
  testRunner.log(`Main world WebAssembly: ${
      await session.evaluate(
          `try { new WebAssembly.Module(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0])); 'allowed' } catch (e) { e.name }`)}`);
  await nextTask();
  testRunner.log(await session.evaluate(() => violations.splice(0)),
                 'Main world violations from main world script: ');
  await log(`eval('1 + 1')`);
  await log(`new Function('return 3')()`);
  await log(`typeof eval({})`);
  await log(`typeof WebAssembly`);
  await nextTask();
  testRunner.log(await session.evaluate(() => violations.splice(0)),
                 'Main world violations from sandbox world script: ');

  testRunner.log(
      '\nA sandbox world node stays valid after a garbage collection:');
  await log(`globalThis.saved = document.querySelector('#target'); 'saved'`);
  await session.evaluate(() => {
    observer.disconnect();
    document.getElementById('target').remove();
  });
  await dp.HeapProfiler.collectGarbage();
  await log(
      `[saved.nodeName, saved.parentNode, saved.getAttribute('data-x'), document.querySelector('#target')]`);
  await log(`saved === saved.firstChild.parentNode`);

  testRunner.log('\nA navigation destroys the sandbox world:');
  const loaded = dp.Page.onceLoadEventFired();
  await dp.Page.reload();
  await loaded;
  await log(`typeof document`);
  const newContextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;
  const afterReload = await dp.Runtime.evaluate({
    expression:
        `[typeof saved, typeof sandboxGlobal, typeof ({}).sandboxPollution, document.querySelector('#target')]`,
    contextId: newContextId,
    returnByValue: true,
  });
  testRunner.log(`New world after the navigation: ${
      JSON.stringify(afterReload.result.result.value)}`);

  testRunner.log(
      '\nLazy-global sweep: instantiating all main-world Blink globals leaks none into the sandbox world:');
  const baselineGlobals =
      (await dp.Runtime.evaluate({
        expression: `Object.getOwnPropertyNames(globalThis)`,
        contextId: newContextId,
        returnByValue: true,
      })).result.result.value;
  const mainOnlyAfterSweep = await session.evaluate(baseline => {
    const names = new Set(Object.getOwnPropertyNames(window));
    for (const name of [...names]) {
      try {
        void window[name];
      } catch (e) {
      }
    }
    for (const name of Object.getOwnPropertyNames(window)) {
      names.add(name);
    }
    const baseSet = new Set(baseline);
    return [...names].filter(name => !baseSet.has(name)).sort();
  }, baselineGlobals);
  const sweepCheck = (await dp.Runtime.evaluate({
                       expression: `(function(baseline, mainOnly) {
      const baseSet = new Set(baseline);
      const leakedEnumerated = Object.getOwnPropertyNames(globalThis)
          .filter(name => !baseSet.has(name))
          .sort();
      const leakedDirect = mainOnly.filter(name => {
        try {
          return (name in globalThis) || globalThis[name] !== undefined;
        } catch (e) {
          return true;
        }
      });
      return {leakedEnumerated, leakedDirect};
    })(${JSON.stringify(baselineGlobals)}, ${
                           JSON.stringify(mainOnlyAfterSweep)})`,
                       contextId: newContextId,
                       returnByValue: true,
                     })).result.result.value;
  testRunner.log(`Main world lazy globals swept (> 500): ${
      mainOnlyAfterSweep.length > 500}`);
  testRunner.log(`Leaked Blink globals (enumerated): ${
      JSON.stringify(sweepCheck.leakedEnumerated)}`);
  testRunner.log(`Leaked Blink globals (direct lookup): ${
      JSON.stringify(sweepCheck.leakedDirect)}`);

  testRunner.completeTest();
})
