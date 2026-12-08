(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests CacheStorage.requestEntries with out-of-range skipCount values.');

  await session.evaluateAsync(`
    caches.open('c1').then(c => c.put('/item', new Response('ok')))
  `);
  const securityOrigin = await session.evaluate('location.origin');
  const {result: {caches}} =
      await dp.CacheStorage.requestCacheNames({securityOrigin});
  const cacheId = caches[0].cacheId;

  async function requestEntries(skipCount, pageSize) {
    const response =
        await dp.CacheStorage.requestEntries({cacheId, skipCount, pageSize});
    testRunner.log(`skipCount=${skipCount}, pageSize=${pageSize}: ` +
        (response.error ?
             `Error: ${response.error.message}` :
             `entries=${response.result.cacheDataEntries.length}, ` +
                 `returnCount=${response.result.returnCount}`));
  }

  await requestEntries(0, 10);
  await requestEntries(1, 10);
  await requestEntries(100, 10);
  await requestEntries(-1, 10);

  testRunner.completeTest();
})
