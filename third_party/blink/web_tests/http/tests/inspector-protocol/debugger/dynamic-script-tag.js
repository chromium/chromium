// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that inline scripts and dynamically created scripts get different URLs.');

  function isInlineScript(params) {
    const startsAtZero = !params.startLine && !params.startColumn;
    return Boolean(params.url) && !startsAtZero;
  }

  let dynamicMessagesSeen = new Set();
  let waitDynamicResolve = null;

  function resetDynamicMessageWaiter() {
    dynamicMessagesSeen = new Set();
    return new Promise(resolve => {
      waitDynamicResolve = resolve;
    });
  }

  dp.Runtime.onConsoleAPICalled(event => {
    const text = event.params.args.map(arg => arg.value).join(' ');
    if (text === 'DYNAMIC document.write()' || text === 'DYNAMIC <script>') {
      dynamicMessagesSeen.add(text);
      if (dynamicMessagesSeen.has('DYNAMIC document.write()') &&
          dynamicMessagesSeen.has('DYNAMIC <script>') && waitDynamicResolve) {
        const resolve = waitDynamicResolve;
        waitDynamicResolve = null;
        resolve();
      }
    }
  });

  await dp.Page.enable();
  await dp.Runtime.enable();

  async function verifyDynamicAndInlineScripts(scripts) {
    const nonInlineDocUrlScripts = scripts.filter(
        s => !isInlineScript(s) && s.url.includes('dynamic-script-tag.html'));
    testRunner.log(
        `Number of non-inline scripts with document url as a sourceURL: ${
            nonInlineDocUrlScripts.length}.`);
    if (nonInlineDocUrlScripts.length !== 0) {
      testRunner.fail(
          'Only inline scripts should have document url as a sourceURL.');
      return null;
    }

    let docWriteScript = null;
    let createElementScript = null;
    let externalLoaderScript = null;
    let inlineScript = null;

    for (let i = 0; i < scripts.length; ++i) {
      const script = scripts[i];
      const {result} =
          await dp.Debugger.getScriptSource({scriptId: script.scriptId});
      if (!result)
        continue;
      const source = result.scriptSource;
      if (source.includes('function loadDynamicScript()')) {
        externalLoaderScript = {script, index: i};
      } else if (source.includes('function foo()')) {
        docWriteScript = {script, index: i};
      } else if (source.includes('function bar()')) {
        createElementScript = {script, index: i};
      } else if (source.includes('/* inline script */')) {
        inlineScript = {script, index: i};
      }
    }

    const entries = [
      ['document.write script', docWriteScript],
      ['createElement script', createElementScript],
      ['external loader script', externalLoaderScript],
      ['inline script', inlineScript],
    ];
    for (const [label, entry] of entries) {
      if (!entry) {
        testRunner.fail(`Missing parsed script for ${label}.`);
        return null;
      }
      const urlPath =
          entry.script.url ? new URL(entry.script.url).pathname : '<empty>';
      testRunner.log(
          `${label}: url=${urlPath}, inline=${isInlineScript(entry.script)}`);
    }

    if (docWriteScript.script.url.includes('dynamic-script-tag.html') ||
        createElementScript.script.url.includes('dynamic-script-tag.html')) {
      testRunner.fail('Dynamic script unexpectedly received document URL.');
      return null;
    }
    if (!inlineScript.script.url.endsWith(
            '/inspector-protocol/debugger/resources/dynamic-script-tag.html') ||
        !isInlineScript(inlineScript.script)) {
      testRunner.fail('Inline script should receive document URL as inline.');
      return null;
    }
    return {
      docWriteScript,
      createElementScript,
      externalLoaderScript,
      inlineScript
    };
  }

  await testRunner.runTestSuite([
    async function testEnableDebuggerAfterLoad() {
      const bothDynamicLoaded = resetDynamicMessageWaiter();
      await session.navigate('./resources/dynamic-script-tag.html');
      await bothDynamicLoaded;
      testRunner.log('Both dynamic scripts were loaded.');

      const parsedScripts = [];
      const onScriptParsed = event => parsedScripts.push(event.params);
      dp.Debugger.onScriptParsed(onScriptParsed);
      await dp.Debugger.enable();
      dp.Debugger.offScriptParsed(onScriptParsed);

      await verifyDynamicAndInlineScripts(parsedScripts);
    },

    async function testReloadWithDebuggerEnabled() {
      const bothDynamicLoaded = resetDynamicMessageWaiter();
      const parsedScripts = [];
      let firstDocUrlScript = null;
      const onScriptParsed = event => {
        const script = event.params;
        parsedScripts.push(script);
        if (!firstDocUrlScript &&
            script.url.includes('dynamic-script-tag.html')) {
          firstDocUrlScript = script;
        }
      };
      dp.Debugger.onScriptParsed(onScriptParsed);

      testRunner.log('Reloading page.');
      const loadFired = dp.Page.onceLoadEventFired();
      await Promise.all([loadFired, bothDynamicLoaded, dp.Page.reload()]);
      dp.Debugger.offScriptParsed(onScriptParsed);

      testRunner.log('Page reloaded.');
      if (!firstDocUrlScript) {
        testRunner.fail(
            'Expected inline script with document url as a sourceURL.');
        return;
      }
      testRunner.log(
          `The first script with document url as a sourceURL to be seen is ${
              isInlineScript(firstDocUrlScript) ? '' : 'not '}inline script.`);
      if (!isInlineScript(firstDocUrlScript)) {
        testRunner.fail(
            'Only inline scripts should have document url as a sourceURL.');
        return;
      }

      const found = await verifyDynamicAndInlineScripts(parsedScripts);
      if (found &&
          (found.docWriteScript.index >= found.inlineScript.index ||
           found.createElementScript.index >= found.inlineScript.index)) {
        testRunner.fail(
            'Dynamic scripts should be parsed before inline script.');
      }
    },
  ]);
});
