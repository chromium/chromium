// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that CSS.getStyleSheetText returns stylesheet text when the same URL is also requested via fetch(), <link rel="preload" as="fetch">, or a divergent XHR with Network enabled.');

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.DOM.enable();
  await dp.CSS.enable();

  async function runCase(label, pagePath, urlMatch) {
    testRunner.log(`\n=== ${label} ===`);
    const styleSheetAddedPromise = dp.CSS.onceStyleSheetAdded(
        event => event.params.header.sourceURL.includes(urlMatch));
    const loadPromise = dp.Page.onceLoadEventFired();

    await dp.Page.navigate({url: testRunner.url(pagePath)});
    await loadPromise;
    const {params: {header}} = await styleSheetAddedPromise;

    const {result: {text}} = await dp.CSS.getStyleSheetText({
      styleSheetId: header.styleSheetId,
    });
    const liveRuleCount =
        await session.evaluate('document.styleSheets[0].cssRules.length');

    const {result: {root}} = await dp.DOM.getDocument();
    const {result: {nodeId}} = await dp.DOM.querySelector({
      nodeId: root.nodeId,
      selector: '.target',
    });
    const {result: {matchedCSSRules}} = await dp.CSS.getMatchedStylesForNode({
      nodeId,
    });
    const targetRule =
        matchedCSSRules.find(m => m.rule.selectorList.text === '.target')?.rule;

    testRunner.log(`loadingFailed: ${Boolean(header.loadingFailed)}`);
    testRunner.log(`liveRuleCount: ${liveRuleCount}`);
    testRunner.log(`hasStyleRange: ${Boolean(targetRule?.style?.range)}`);
    testRunner.log(`text: ${JSON.stringify(text.trim())}`);
  }

  await runCase('fetch() same URL',
                'resources/stylesheet-text-after-fetch.html',
                'stylesheet-text-after-fetch.css');
  await runCase('preload as="fetch" same URL',
                'resources/stylesheet-text-after-preload-fetch.html',
                'stylesheet-text-after-fetch.css');
  await runCase('divergent 404 XHR same no-store URL',
                'resources/stylesheet-text-after-fetch-divergent.html',
                'stylesheet-text-after-fetch-divergent.php');

  testRunner.completeTest();
});
