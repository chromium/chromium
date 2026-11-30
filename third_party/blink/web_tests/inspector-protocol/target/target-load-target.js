(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      'Tests Target.loadTarget validation and no-op behavior on loaded tabs.');

  const browserSession = await testRunner.attachFullBrowserSession();
  const bp = browserSession.protocol;

  const {result: {targetInfos}} =
      await bp.Target.getTargets({filter: [{type: 'tab'}]});
  const tabTargetId = targetInfos[0].targetId;
  const {result: {targetInfo: browserInfo}} = await bp.Target.getTargetInfo();

  await session.evaluate(() => {
    window.__marker = 'alive';
  });

  testRunner.log('Load already-loaded tab from browser session:');
  testRunner.log(await bp.Target.loadTarget({targetId: tabTargetId}));
  testRunner.log('Marker after browser loadTarget: ' +
                 await session.evaluate(() => window.__marker));

  testRunner.log('Load already-loaded tab from regular page session:');
  testRunner.log(await dp.Target.loadTarget({targetId: tabTargetId}));
  testRunner.log('Marker after page loadTarget: ' +
                 await session.evaluate(() => window.__marker));

  testRunner.log('Load page target (unsupported):');
  testRunner.log(await bp.Target.loadTarget({targetId: page.targetId()}));

  testRunner.log('Load browser target (unsupported):');
  testRunner.log(await bp.Target.loadTarget({targetId: browserInfo.targetId}));

  testRunner.log('Load unknown target:');
  testRunner.log(await bp.Target.loadTarget({targetId: 'unknown-target-id'}));

  testRunner.completeTest();
})
