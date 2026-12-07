(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {tabTargetSession} = await testRunner.startBlankWithTabTarget(
      'Tests that Input.imeSetComposition fails on a prerendered page.');

  const childTargetManager =
      testRunner.createChildTargetManagerFor(tabTargetSession);
  await childTargetManager.startAutoAttach();

  const session1 = childTargetManager.findAttachedSessionPrimaryMainFrame();
  const dp1 = session1.protocol;
  await dp1.Preload.enable();

  const prerenderReady =
      dp1.Preload.oncePrerenderStatusUpdated(e => e.params.status === 'Ready');
  await session1.navigate('resources/simple-prerender.html');
  await prerenderReady;

  const session2 = childTargetManager.findAttachedSessionPrerender();
  const result = await session2.protocol.Input.imeSetComposition({
    text: 'a',
    selectionStart: 0,
    selectionEnd: 0,
  });
  testRunner.log(result.error);

  testRunner.completeTest();
});
