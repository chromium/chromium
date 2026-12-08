(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      'Tests that a navigation committed while the page waits for the ' +
          'debugger does not load its body until the page resumes.');

  await dp.Page.enable();
  await dp.Runtime.enable();
  dp.Page.waitForDebugger();

  const navigated = dp.Page.onceFrameNavigated();
  await dp.Page.navigate({
    url: 'http://127.0.0.1:8000/inspector-protocol/resources/basic.html',
  });
  testRunner.log(`navigated to ${(await navigated).params.frame.url}`);

  const loaded = dp.Page.onceLoadEventFired();
  await dp.Runtime.runIfWaitingForDebugger();
  await loaded;
  testRunner.log(`resumed, readyState: ${
      await session.evaluate('document.readyState')}, has image: ${
      await session.evaluate('!!document.querySelector("img")')}`);

  testRunner.completeTest();
});
