(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      'Tests that FrameWithStorageKey skips frames with opaque origins.');

  const attachedPromise = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'iframe');
  await dp.Target.setAutoAttach({
    autoAttach: true,
    waitForDebuggerOnStart: false,
    flatten: true,
  });

  await session.evaluateAsync(`new Promise(resolve => {
    const oopif = document.createElement('iframe');
    oopif.sandbox = 'allow-scripts';
    oopif.onload = resolve;
    oopif.src = 'http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html';
    document.body.appendChild(oopif);
  })`);
  const childSession =
      session.createChild((await attachedPromise).params.sessionId);
  const childDp = childSession.protocol;

  // Same-process sandboxed iframe so the main frame's InspectedFrames iterator
  // visits an opaque-origin LocalFrame directly.
  await session.evaluateAsync(`new Promise(resolve => {
    const localFrame = document.createElement('iframe');
    localFrame.sandbox = 'allow-scripts';
    localFrame.onload = resolve;
    localFrame.src = 'about:blank';
    document.body.appendChild(localFrame);
  })`);

  const idbResult = await childDp.IndexedDB.deleteDatabase({
    storageKey: 'http://127.0.0.1:8000/',
    databaseName: 'test-db',
  });
  testRunner.log('IndexedDB.deleteDatabase error: ' + idbResult.error?.message);

  const fsResult = await childDp.FileSystem.getDirectory({
    bucketFileSystemLocator: {
      storageKey: 'http://127.0.0.1:8000/',
      pathComponents: [],
    },
  });
  testRunner.log('FileSystem.getDirectory error: ' + fsResult.error?.message);

  const sameProcessResult = await dp.IndexedDB.deleteDatabase({
    storageKey: 'http://devtools.oopif.test:8000/',
    databaseName: 'test-db',
  });
  testRunner.log('Main frame IndexedDB.deleteDatabase error: ' +
                 sameProcessResult.error?.message);

  const domStorageResult = await childDp.DOMStorage.getDOMStorageItems({
    storageId: {
      storageKey: 'http://127.0.0.1:8000/',
      isLocalStorage: true,
    },
  });
  testRunner.log('DOMStorage.getDOMStorageItems error: ' +
                 domStorageResult.error?.message);

  testRunner.completeTest();
});
