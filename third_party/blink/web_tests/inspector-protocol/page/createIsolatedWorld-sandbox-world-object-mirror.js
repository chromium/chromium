(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests SandboxWorldObjectMirror (window === self === globalThis with ' +
      'sandbox-local shadow-on-write, DOM/layout primitives, and ' +
      'non-executing main-world object mirroring) in a sandbox world.');

  await dp.Runtime.enable();
  await dp.Page.enable();

  await session.evaluate(() => {
    document.body.innerHTML =
        `<style>#root { width: 100px; height: 25px; color: rgb(1, 2, 3); }</style>` +
        `<section id="wrap" class="outer"><div id="root" class="app main">app</div></section>` +
        `<div id="untouched">plain</div>` +
        `<div id="host"></div>` +
        `<input id="name" value="initial">` +
        `<input id="pw" type="password" value="s3cr3t">` +
        `<input id="cb" type="checkbox" checked>` +
        `<form id="form"><input name="field"></form>`;

    document.getElementById('name').value = 'Ada Lovelace';
    const host = document.getElementById('host');
    host.attachShadow({mode: 'closed'}).innerHTML =
        `<span id="plan">Pro Plan</span>`;

    window.traps = [];
    Object.prototype.inheritedProp = 'from-proto';
    Object.defineProperty(Array.prototype, '1', {
      get() {
        window.traps.push('array-proto-get');
        return 'trapped';
      },
      configurable: true,
    });

    window.foo = 42;
    window.result = 'HOSTILE';
    window.i = 0;
    window.__NEXT_DATA__ = {page: '/checkout', props: {total: '$49.00'}};
    Object.defineProperty(window, 'trapGlobal', {
      get() {
        window.traps.push('global-getter');
        return 'trapped';
      },
      enumerable: true,
      configurable: true,
    });
    void window.CSS;

    function CheckoutApp() {}
    CheckoutApp.displayName = 'CheckoutApp';

    const items = ['Widget', , 'Secret'];
    Object.defineProperty(items, 2, {
      get() {
        window.traps.push('array-own-getter');
        return 'trapped';
      },
      enumerable: true,
      configurable: true,
    });

    const root = document.getElementById('root');
    const stateMap = new Map([['coupon', 'SAVE20'], ['el', root]]);
    const stateSet = new Set(['ready', root]);
    const proxy = new Proxy({hidden: 42}, {
      get() {
        window.traps.push('proxy-get');
        return 99;
      },
      ownKeys() {
        window.traps.push('proxy-ownKeys');
        return ['trappedKey'];
      },
    });
    const childState = {
      memoizedProps: {
        total: '$49.00',
        items,
        proxy,
        stateMap,
        stateSet,
        win: window,
      },
    };
    const appState = {
      type: CheckoutApp,
      stateNode: root,
      child: childState,
    };
    childState.return = appState;
    Object.defineProperty(appState, 'sideEffectGetter', {
      get() {
        window.traps.push('state-getter');
        return 'trapped';
      },
      enumerable: true,
      configurable: true,
    });
    root.__reactFiber$demo = appState;

    const form = document.getElementById('form');
    form.__reactFiber$form = {submitted: false};
  });

  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;
  const contextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;

  async function evaluate(expression) {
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

  async function log(expression) {
    testRunner.log(`${expression} => ${await evaluate(expression)}`);
  }

  testRunner.log(
      '\nNormal global semantics (window === self === globalThis), shadow-on-write, and WebIDL filtering:');
  await log(
      `[window === globalThis, self === globalThis, window.document === document, window.getComputedStyle === getComputedStyle, foo, window.foo, globalThis.foo, __NEXT_DATA__.props.total, window.__NEXT_DATA__.props.total, globalThis.__NEXT_DATA__.props.total]`);
  await log(
      `(function() { result = 'sandbox-own'; let sum = 0; for (i = 0; i < 3; i++) { sum++; } return [result, sum, i]; })()`);
  await log(
      `[typeof fetch, typeof window.fetch, typeof XMLHttpRequest, typeof WebSocket, typeof Node, typeof localStorage, typeof CSS, typeof WebAssembly, typeof trapGlobal, typeof document.cookie]`);

  testRunner.log(
      '\nExpanded SandboxWorldNode reads (DOM, layout, shadow DOM, and form state):');
  await log(
      `({id: document.querySelector('#root').id, className: document.querySelector('#root').className, tagName: document.querySelector('#root').tagName, children: document.querySelector('#wrap').children.length, closest: document.querySelector('#root').closest('.outer').id, matches: document.querySelector('#root').matches('div.app'), rectW: document.querySelector('#root').getBoundingClientRect().width, rectH: document.querySelector('#root').getBoundingClientRect().height, color: getComputedStyle(document.querySelector('#root')).color, shadow: document.querySelector('#host').shadowRoot.textContent, name: document.querySelector('#name').value, pw: document.querySelector('#pw').value, checked: document.querySelector('#cb').checked})`);

  testRunner.log(
      '\nTransparent DOM expando traversal (no .mainWorldObject / .get()):');
  await log(`(function() {
    const root = document.querySelector('#root');
    const fiber = root.__reactFiber$demo;
    const props = fiber.child.memoizedProps;
    return {
      untouchedKeys: Object.keys(document.querySelector('#untouched')),
      rootKeys: Object.keys(root),
      fiberKeys: Object.keys(fiber).sort(),
      stateNodeMatchesRoot: fiber.stateNode === root,
      cyclePreserved: fiber.child.return === fiber,
      fnType: typeof fiber.type,
      fnName: fiber.type.name,
      fnDisplayName: fiber.type.displayName,
      total: props.total,
      isArray: Array.isArray(props.items),
      itemsJson: JSON.stringify(props.items),
      mapped0: props.items.map(x => x)[0],
      mapSize: props.stateMap.size,
      mapCoupon: props.stateMap.get('coupon'),
      mapElMatchesRoot: props.stateMap.get('el') === root,
      setSize: props.stateSet.size,
      setHasRoot: props.stateSet.has(root),
      proxyKeys: Object.keys(props.proxy),
      proxyRead: String(props.proxy.hidden),
      winKeys: Object.keys(props.win),
      winDoc: String(props.win.document),
      getterVal: String(fiber.sideEffectGetter),
      protoVal: String(fiber.inheritedProp),
    };
  })()`);

  testRunner.log(
      '\nInterceptor-bearing form element fails closed on enumeration:');
  await log(
      `({keys: Object.keys(document.querySelector('#form')), directRead: document.querySelector('#form').__reactFiber$form.submitted})`);

  testRunner.log(
      '\nTop-level writes shadow locally; nested writes, deletes, and calls throw in strict mode:');
  await log(`(function() {
    'use strict';
    const root = document.querySelector('#root');
    const tryWrite = fn => { try { fn(); return 'ok'; } catch (e) { return e.name; } };
    const localBinding = 123;
    globalThis.localScratch = 456;
    window.foo = 99;
    return {
      shadowedFoo: [window.foo, globalThis.foo, foo],
      deleteMirrored: tryWrite(() => { delete window.__NEXT_DATA__; }),
      writeNodeExpando: tryWrite(() => { root.__reactFiber$demo = null; }),
      writeProxy: tryWrite(() => { root.__reactFiber$demo.hacked = 1; }),
      writeArray: tryWrite(() => { root.__reactFiber$demo.child.memoizedProps.items.push('x'); }),
      writeStyle: tryWrite(() => { getComputedStyle(root).color = 'red'; }),
      callFn: tryWrite(() => { root.__reactFiber$demo.type(); }),
      localBinding,
      localScratch,
    };
  })()`);

  const traps = await session.evaluate(() => ({
                                         traps: window.traps,
                                         foo: window.foo,
                                         result: window.result,
                                         i: window.i,
                                         hasScratch: 'localScratch' in window,
                                       }));
  testRunner.log(`Main world state: ${JSON.stringify(traps)}`);

  testRunner.completeTest();
})
