(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      'Verifies DevTools issues for rich interestfor popovers combined with click-triggered popover invokers.');

  await dp.DOM.enable();
  await dp.Audits.enable();

  const receivedIssues = [];
  dp.Audits.onIssueAdded(event => {
    const issue = event.params.issue;
    if (issue.code !== 'GenericIssue') {
      return;
    }
    const details = issue.details.genericIssueDetails;
    if (details.errorType === 'InterestForOnPopoverInvoker') {
      receivedIssues.push(details);
    }
  });

  async function waitForPostLifecycle() {
    await session.evaluateAsync(
        () => new Promise(
            r => requestAnimationFrame(
                () => requestAnimationFrame(() => setTimeout(r, 0)))));
  }

  const loggedNodeIds = new Set();
  async function logAndClearIssues(label, skipAlreadyLogged = false) {
    await waitForPostLifecycle();
    testRunner.log(`--- ${label} ---`);
    const issuesToLog = skipAlreadyLogged ?
        receivedIssues.filter(d => !loggedNodeIds.has(d.violatingNodeId)) :
        receivedIssues;
    if (issuesToLog.length === 0) {
      testRunner.log('(none)');
      receivedIssues.length = 0;
      return;
    }
    for (const details of issuesToLog) {
      let elementId = '(unresolved)';
      if (details.violatingNodeId) {
        loggedNodeIds.add(details.violatingNodeId);
        const desc =
            await dp.DOM.describeNode({backendNodeId: details.violatingNodeId});
        const attrs = desc.result?.node?.attributes || [];
        const idIdx = attrs.indexOf('id');
        if (idIdx !== -1) {
          elementId = attrs[idIdx + 1];
        }
      }
      testRunner.log({
        errorType: details.errorType,
        violatingNodeAttribute: details.violatingNodeAttribute,
        elementId,
      });
    }
    receivedIssues.length = 0;
  }

  // Test declarative HTML where targets appear AFTER the invokers.
  await page.loadHTML(`
    <!DOCTYPE html>
    <!-- Violating elements (rich interestfor popover + click-triggered popover invoker) -->
    <button id="violate-popovertarget" interestfor="rich-tip" popovertarget="pop">A</button>
    <button id="violate-commandfor-toggle" interestfor="rich-tip" commandfor="pop" command="toggle-popover">B</button>
    <button id="violate-commandfor-show" interestfor="rich-tip" commandfor="pop" command="show-popover">C</button>
    <button id="violate-commandfor-hide" interestfor="rich-tip" commandfor="pop" command="hide-popover">D</button>
    <!-- Explicit aria-expanded alone does not override aria-details, so still reports -->
    <button id="violate-aria-expanded-only" interestfor="rich-tip" popovertarget="pop" aria-expanded="false">E</button>

    <!-- Valid elements (must not trigger issues) -->
    <button id="valid-interestfor" interestfor="rich-tip">V1</button>
    <a id="valid-link" href="#" interestfor="rich-tip">V2</a>
    <button id="valid-popovertarget" popovertarget="pop">V3</button>
    <button id="valid-commandfor" commandfor="pop" command="toggle-popover">V4</button>
    <button id="valid-explicit-aria-expanded" interestfor="rich-tip" aria-expanded="false">V5</button>
    <!-- Plain-content interestfor popovers do not conflict with popover invokers -->
    <button id="valid-plain-text-popovertarget" interestfor="plain-text-tip" popovertarget="pop">V6</button>
    <button id="valid-plain-text-commandfor" interestfor="plain-text-tip" commandfor="pop" command="toggle-popover">V7</button>
    <button id="valid-plain-img-popovertarget" interestfor="plain-img-tip" popovertarget="pop">V8</button>
    <button id="valid-plain-tooltip-role" interestfor="plain-tooltip-tip" popovertarget="pop">V9</button>
    <!-- Non-popover interestfor target does not conflict -->
    <button id="valid-non-popover-interestfor" interestfor="non-pop-rich" popovertarget="pop">V10</button>
    <!-- Explicit aria-expanded + aria-details overrides both conflicting ARIA mappings -->
    <button id="valid-explicit-aria-override" interestfor="rich-tip" popovertarget="pop" aria-expanded="false" aria-details="pop">V11</button>
    <!-- Non-popover commands / non-popover targets -->
    <button id="valid-commandfor-dialog" interestfor="rich-tip" commandfor="dlg" command="show-modal">V12</button>
    <button id="valid-commandfor-custom" interestfor="rich-tip" commandfor="pop" command="--custom">V13</button>
    <button id="valid-popovertarget-non-popover" interestfor="rich-tip" popovertarget="not-pop">V14</button>
    <button id="valid-commandfor-non-popover" interestfor="rich-tip" commandfor="not-pop" command="toggle-popover">V15</button>
    <button id="valid-nonexistent-interestfor" interestfor="missing" popovertarget="pop">V16</button>
    <button id="valid-disabled-button" disabled interestfor="rich-tip" popovertarget="pop">V17</button>

    <!-- Targets declared after invokers -->
    <div id="rich-tip" popover="hint"><a href="#">Rich hint</a></div>
    <div id="plain-text-tip" popover="hint">Plain text tooltip</div>
    <div id="plain-img-tip" popover="hint"><img alt="icon"> Plain tooltip</div>
    <div id="plain-tooltip-tip" popover="hint" role="tooltip">Plain role tooltip</div>
    <div id="non-pop-rich"><a href="#">Not a popover</a></div>
    <div id="pop" popover="manual">
      Popover
      <!-- Close buttons inside their own popover do not get implicit
           aria-expanded / aria-details, so they do not conflict. -->
      <button id="valid-close-popovertarget" interestfor="rich-tip" popovertarget="pop">V18</button>
      <button id="valid-close-commandfor" interestfor="rich-tip" commandfor="pop" command="hide-popover">V19</button>
    </div>
    <dialog id="dlg">Dialog</dialog>
    <div id="not-pop">Not a popover</div>
  `);

  await logAndClearIssues('Initial parse');

  // Dynamically adding popovertarget to a rich interestfor button.
  await session.evaluate(() => {
    const valid = document.getElementById('valid-interestfor');
    valid.setAttribute('popovertarget', 'pop');
  });
  await logAndClearIssues('Dynamic popovertarget added');

  // Repeated attribute changes must not spam duplicate issues.
  await session.evaluate(() => {
    const valid = document.getElementById('valid-interestfor');
    valid.setAttribute('popovertarget', 'pop');
    valid.setAttribute('commandfor', 'pop');
    valid.setAttribute('command', 'toggle-popover');
  });
  await logAndClearIssues('Repeated attribute updates (no duplicates)');

  // Dynamically adding interestForElement + commandForElement via IDL.
  await session.evaluate(() => {
    const btn = document.createElement('button');
    btn.id = 'dynamic-idl-button';
    btn.interestForElement = document.getElementById('rich-tip');
    btn.commandForElement = document.getElementById('pop');
    btn.command = 'toggle-popover';
    document.body.appendChild(btn);
  });
  await logAndClearIssues('Dynamic IDL commandForElement + interestForElement');

  // Changing command value must not spam duplicate issues.
  await session.evaluate(() => {
    const btn = document.getElementById('dynamic-idl-button');
    btn.command = 'show-popover';
    btn.command = 'hide-popover';
  });
  await logAndClearIssues('Repeated command changes (no duplicates)');

  // Enabling a previously disabled button makes it a valid interest invoker.
  await session.evaluate(() => {
    const btn = document.getElementById('valid-disabled-button');
    btn.disabled = false;
  });
  await logAndClearIssues('Enabling previously disabled button');

  // Removing aria-details from an explicitly overridden button exposes the
  // conflict.
  await session.evaluate(() => {
    const btn = document.getElementById('valid-explicit-aria-override');
    btn.removeAttribute('aria-details');
  });
  await logAndClearIssues('Removing explicit aria-details override');

  // Violating elements added while Audits is disabled are queued and flushed
  // when Audits is enabled later.
  await dp.Audits.disable();
  await session.evaluate(() => {
    const btn = document.createElement('button');
    btn.id = 'delayed-audits-button';
    btn.setAttribute('interestfor', 'rich-tip');
    btn.setAttribute('popovertarget', 'pop');
    document.body.appendChild(btn);
  });
  await logAndClearIssues('Added while Audits disabled');
  await dp.Audits.enable();
  await logAndClearIssues('Flushed when Audits re-enabled', true);

  testRunner.completeTest();
});
