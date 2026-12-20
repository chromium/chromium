(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests Web Haptics rejection Issues and JavaScript call sites');
  await dp.Audits.enable();
  await dp.Page.enable();

  const nextHapticsIssue = () => dp.Audits.onceIssueAdded(
      event => event.params.issue.code === 'HapticsIssue');
  let issuePromise = nextHapticsIssue();
  await session.evaluate(
      'navigator.playHaptics(\'tick\', 0.5);\n//# sourceURL=https://example.test/haptics-callsite.js');
  let {hapticsIssueDetails: details} =
      (await issuePromise).params.issue.details;
  const {frameTree} = (await dp.Page.getFrameTree()).result;
  testRunner.log(details.reason);
  testRunner.log('Attributed to main frame: ' +
                 (details.frame.frameId === frameTree.frame.id));
  testRunner.log('Attributed to call site: ' +
                 (details.sourceCodeLocation.url ===
                  'https://example.test/haptics-callsite.js'));
  testRunner.log('Zero-based source line: ' +
                 (details.sourceCodeLocation.lineNumber === 0));
  testRunner.log('Source column provided: ' +
                 (details.sourceCodeLocation.columnNumber >= 0));

  await session.evaluateAsync(`
    new Promise(resolve => {
      const frame = document.createElement('iframe');
      frame.allow = "haptics 'none'";
      frame.onload = resolve;
      frame.src = 'about:blank';
      document.body.appendChild(frame);
    });
  `);
  issuePromise = nextHapticsIssue();
  await session.evaluate(`
    document.querySelector('iframe').contentWindow.eval(
        "navigator.playHaptics('hint', 0);\\n//# sourceURL=https://example.test/haptics-blocked.js");
  `);
  ({hapticsIssueDetails: details} = (await issuePromise).params.issue.details);
  const {frameTree: updatedTree} = (await dp.Page.getFrameTree()).result;
  testRunner.log(details.reason);
  testRunner.log(
      'Attributed to blocked frame: ' +
      (details.frame.frameId === updatedTree.childFrames[0].frame.id));
  testRunner.log('Attributed to blocked call site: ' +
                 (details.sourceCodeLocation.url ===
                  'https://example.test/haptics-blocked.js'));
  testRunner.completeTest();
})
