(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  testRunner.log(
      'Tests activating a prerendered page while script execution is paused in the debugger.');

  const bp = testRunner.browserP();
  const initiatorUrl = testRunner.url('resources/empty.html');
  const prerenderUrl =
      testRunner.url('resources/debugger-pause-prerender.html');

  async function createAutoAttachedTab() {
    const {targetId} =
        (await bp.Target.createTarget({url: 'about:blank', forTab: true}))
            .result;
    const {sessionId} =
        (await bp.Target.attachToTarget({targetId, flatten: true})).result;
    const tabTargetSession = testRunner.createSessionFor(sessionId);
    const tp = tabTargetSession.protocol;

    const firstAttached = tp.Target.onceAttachedToTarget();
    await tp.Target.setAutoAttach(
        {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});
    const primaryAttached = (await firstAttached).params;
    const primarySession =
        tabTargetSession.createChild(primaryAttached.sessionId);
    primarySession.protocol.Page.enable();
    primarySession.protocol.Preload.enable();
    await primarySession.protocol.Runtime.runIfWaitingForDebugger();
    await primarySession.navigate(initiatorUrl);

    return {targetId, tabTargetSession, tp, primarySession};
  }

  testRunner.runTestSuite([
    async function testActivateRegularPrerenderWhilePaused() {
      const {targetId, tabTargetSession, tp, primarySession} =
          await createAutoAttachedTab();
      const dp1 = primarySession.protocol;

      const prerenderReady = dp1.Preload.oncePrerenderStatusUpdated(
          e =>
              e.params.status === 'Ready' && e.params.key.url === prerenderUrl);
      const prerenderAttached = tp.Target.onceAttachedToTarget(
          e => e.params.targetInfo.subtype === 'prerender');

      await primarySession.evaluate(`
        const spec = document.createElement('script');
        spec.type = 'speculationrules';
        spec.textContent = JSON.stringify({
          prerender: [{urls: ['debugger-pause-prerender.html']}]
        });
        document.head.appendChild(spec);
      `);

      const attached = (await prerenderAttached).params;
      const prerenderSession = tabTargetSession.createChild(attached.sessionId);
      const dp2 = prerenderSession.protocol;
      dp2.Page.enable();
      dp2.Preload.enable();
      dp2.Runtime.enable();
      dp2.Debugger.enable();

      const pausedPromise = dp2.Debugger.oncePaused();
      dp2.Runtime.runIfWaitingForDebugger();

      await Promise.all([pausedPromise, prerenderReady]);
      testRunner.log('Paused in prerender before activation');

      const activatedPromise = dp2.Preload.oncePrerenderStatusUpdated(
          e => e.params.status === 'Success' &&
              e.params.key.url === prerenderUrl);
      const detachedPromise = tp.Target.onceDetachedFromTarget();

      // Activate while the renderer main thread is still paused at `debugger;`.
      primarySession.evaluate(
          `location.href = 'debugger-pause-prerender.html'`);
      await Promise.all([activatedPromise, detachedPromise]);
      testRunner.log('Activated prerender while paused in debugger');

      await dp2.Debugger.resume();

      const {result} = await dp2.Runtime.evaluate({
        expression: `({
          prerenderingBeforeDebugger: window.prerenderingBeforeDebugger,
          prerenderingAfterDebugger: window.prerenderingAfterDebugger,
          childPrerendering:
              document.querySelector('iframe').contentDocument.prerendering,
        })`,
        returnByValue: true,
      });
      testRunner.log(result.result.value, 'State after resume');

      await bp.Target.closeTarget({targetId});
    },

    async function testActivatePrerenderUntilScriptUnblocksAndPauses() {
      const {targetId, tabTargetSession, tp, primarySession} =
          await createAutoAttachedTab();
      const dp1 = primarySession.protocol;

      const prerenderReady = dp1.Preload.oncePrerenderStatusUpdated(
          e =>
              e.params.status === 'Ready' && e.params.key.url === prerenderUrl);
      const prerenderAttached = tp.Target.onceAttachedToTarget(
          e => e.params.targetInfo.subtype === 'prerender');

      await primarySession.evaluate(`
        const spec = document.createElement('script');
        spec.type = 'speculationrules';
        spec.textContent = JSON.stringify({
          prerender_until_script: [{urls: ['debugger-pause-prerender.html']}]
        });
        document.head.appendChild(spec);
      `);

      const attached = (await prerenderAttached).params;
      const prerenderSession = tabTargetSession.createChild(attached.sessionId);
      const dp2 = prerenderSession.protocol;
      dp2.Page.enable();
      dp2.Preload.enable();
      dp2.Runtime.enable();
      dp2.Debugger.enable();

      let pausedBeforeActivation = false;
      const pausedPromise = dp2.Debugger.oncePaused().then(() => {
        pausedBeforeActivation = true;
      });
      dp2.Runtime.runIfWaitingForDebugger();

      await prerenderReady;
      testRunner.log('Paused before activation: ' + pausedBeforeActivation);

      const activatedPromise = dp2.Preload.oncePrerenderStatusUpdated(
          e => e.params.status === 'Success' &&
              e.params.key.url === prerenderUrl);
      const detachedPromise = tp.Target.onceDetachedFromTarget();

      primarySession.evaluate(
          `location.href = 'debugger-pause-prerender.html'`);
      await pausedPromise;
      testRunner.log('Paused upon activation after unblocking script');

      await dp2.Debugger.resume();
      await Promise.all([activatedPromise, detachedPromise]);

      const {result} = await dp2.Runtime.evaluate({
        expression: `({
          prerenderingBeforeDebugger: window.prerenderingBeforeDebugger,
          prerenderingAfterDebugger: window.prerenderingAfterDebugger,
          childPrerendering:
              document.querySelector('iframe').contentDocument.prerendering,
        })`,
        returnByValue: true,
      });
      testRunner.log(result.result.value, 'State after resume');

      await bp.Target.closeTarget({targetId});
    },
  ]);
});
