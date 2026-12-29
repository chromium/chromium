// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, CrRouter} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {createHistoryEntry, createHistoryInfo} from 'chrome/test/data/webui/history/test_util.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import type {HistoryEntry, QueryResult} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {PromiseResolver} from 'ui/webui/resources/js/promise_resolver.js';
// <if expr="is_android">
import type {HistoryToolbarElement} from 'chrome/browser/resources/history/history.js';
import {assertPx} from 'chrome/test/data/webui/history/test_util.js';
import {MockTimer} from 'chrome/test/data/webui/mock_timer.js';
// </if>
// clang-format on

suite('history-toolbar', function() {
  let app: HistoryAppElement;
  let testProxy: TestHistoryBrowserProxy;
  const TEST_HISTORY_RESULTS: [HistoryEntry] =
      [createHistoryEntry('2016-03-15', 'https://google.com')];

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);

    app = document.createElement('history-app');
    document.body.appendChild(app);
    await testProxy.handler.whenCalled('queryHistory');
    return microtasksFinished();
  });

  test('selecting checkbox causes toolbar to change', async function() {
    testProxy.handler.setResultFor('queryHistoryContinuation', Promise.resolve({
      results: {info: createHistoryInfo(), value: TEST_HISTORY_RESULTS},
    }));
    app.$.history.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');
    await microtasksFinished();
    const item = app.$.history.shadowRoot.querySelector('history-item')!;
    item.$.checkbox.click();
    await microtasksFinished();

    const toolbar = app.$.toolbar;

    // Ensure that when an item is selected that the count held by the
    // toolbar increases.
    assertEquals(1, toolbar.count);
    assertTrue(toolbar.$.mainToolbar.hasAttribute('has-overlay'));

    item.$.checkbox.click();
    await item.$.checkbox.updateComplete;
    await microtasksFinished();

    // Ensure that when an item is deselected the count held by the
    // toolbar decreases.
    assertEquals(0, toolbar.count);
    assertFalse(toolbar.$.mainToolbar.hasAttribute('has-overlay'));
  });

  test('search term gathered correctly from toolbar', async function() {
    testProxy.handler.resetResolver('queryHistory');
    const toolbar = app.$.toolbar;
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {info: createHistoryInfo('Test'), value: TEST_HISTORY_RESULTS},
    }));
    toolbar.$.mainToolbar.fire('search-changed', 'Test');
    const queryArgs = await testProxy.handler.whenCalled('queryHistory');
    assertEquals('Test', queryArgs[0]);
  });

  test('spinner is active on search', async function() {
    testProxy.handler.resetResolver('queryHistory');

    const delayedQuery = new PromiseResolver<{results: QueryResult}>();

    testProxy.handler.setResultFor('queryHistory', delayedQuery.promise);

    const toolbar = app.$.toolbar;
    toolbar.$.mainToolbar.fire('search-changed', 'Test2');
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();

    assertTrue(toolbar.spinnerActive);
    delayedQuery.resolve({
      results: {
        info: createHistoryInfo('Test2'),
        value: TEST_HISTORY_RESULTS,
      },
    });
    await microtasksFinished();
    assertFalse(toolbar.spinnerActive);
  });

  // <if expr="not is_android">
  test('UsesDefaultSearchDelayOnDesktop', async function() {
    const toolbar = app.$.toolbar;
    await toolbar.$.mainToolbar.updateComplete;
    assertEquals(undefined, toolbar.searchField.searchDelay);
  });
  // </if>
});

suite('history-superseded-query', function() {
  let app: HistoryAppElement;
  let testProxy: TestHistoryBrowserProxy;
  // One resolver per queryHistory call, in call order.
  let queryResolvers: Array<PromiseResolver<{results: QueryResult}>>;
  const TEST_HISTORY_RESULTS: [HistoryEntry] =
      [createHistoryEntry('2016-03-15', 'https://google.com')];

  // The handler resolves a superseded call with null `info`.
  const SUPERSEDED_RESULT = {results: {info: null, value: []}};

  function realResult(term: string, value: HistoryEntry[] = []) {
    return {results: {info: createHistoryInfo(term), value}};
  }

  async function createApp(expectedQueries = 1) {
    queryResolvers = [];
    testProxy = new TestHistoryBrowserProxy();
    testProxy.handler.setResultMapperFor('queryHistory', () => {
      const resolver = new PromiseResolver<{results: QueryResult}>();
      queryResolvers.push(resolver);
      return resolver.promise;
    });
    BrowserProxyImpl.setInstance(testProxy);

    app = document.createElement('history-app');
    document.body.appendChild(app);
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertEquals(expectedQueries, queryResolvers.length);
  }

  async function search(term: string) {
    const callCount = queryResolvers.length;
    app.$.toolbar.$.mainToolbar.fire('search-changed', term);
    await microtasksFinished();
    assertEquals(callCount + 1, queryResolvers.length);
  }

  async function resolveQuery(index: number, result: {results: QueryResult}) {
    queryResolvers[index]!.resolve(result);
    await microtasksFinished();
  }

  setup(function() {
    // Earlier searches leave `?q=` in the URL, which the new app would query.
    window.history.replaceState({}, '', '/');
    CrRouter.resetForTesting();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  teardown(function() {
    document.body.classList.remove('loading');
  });

  test('SupersededResultKeepsSpinnerAndSearchedTerm', async function() {
    await createApp();
    await resolveQuery(0, realResult(''));
    await search('a');
    await resolveQuery(1, realResult('a', TEST_HISTORY_RESULTS));
    assertEquals('a', app.$.history.searchedTerm);

    await search('ab');
    await search('abc');
    assertTrue(app.$.toolbar.spinnerActive);

    await resolveQuery(2, SUPERSEDED_RESULT);
    assertTrue(app.$.toolbar.spinnerActive);
    assertEquals('a', app.$.history.searchedTerm);

    await resolveQuery(3, realResult('abc', TEST_HISTORY_RESULTS));
    assertFalse(app.$.toolbar.spinnerActive);
    assertEquals('abc', app.$.history.searchedTerm);
  });

  test('SupersededResultDoesNotRevealPage', async function() {
    document.body.classList.add('loading');
    await createApp();
    await search('a');

    await resolveQuery(0, SUPERSEDED_RESULT);
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertTrue(document.body.classList.contains('loading'));
    assertEquals(0, testProxy.getCallCount('recordTime'));

    await resolveQuery(1, realResult('a', TEST_HISTORY_RESULTS));
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertFalse(document.body.classList.contains('loading'));
    assertEquals(
        document.visibilityState === 'visible',
        testProxy.getArgs('recordTime')
            .some(args => args[0] === 'HistoryPage.TimeToFirstVisibleContent'));
  });

  test('SupersededStartupQueryDoesNotRevealPage', async function() {
    // A `?q=` load queries from the router and again from initialize().
    window.history.replaceState({}, '', '/?q=x');
    CrRouter.resetForTesting();
    document.body.classList.add('loading');
    await createApp(/* expectedQueries= */ 2);
    assertEquals('x', testProxy.handler.getArgs('queryHistory')[0][0]);

    await resolveQuery(0, SUPERSEDED_RESULT);
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertTrue(document.body.classList.contains('loading'));
    assertEquals(0, testProxy.getCallCount('recordTime'));

    await resolveQuery(1, realResult('x', TEST_HISTORY_RESULTS));
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertFalse(document.body.classList.contains('loading'));
    assertEquals(
        document.visibilityState === 'visible',
        testProxy.getArgs('recordTime')
            .some(args => args[0] === 'HistoryPage.TimeToFirstVisibleContent'));
  });

  test('SupersededResultDoesNotAppend', async function() {
    await createApp();
    // Unfinished, so scrolling may request a continuation.
    await resolveQuery(
        0, {results: {info: {finished: false, term: ''}, value: []}});
    app.$.history.setScrollDebounceForTest(0);

    await search('a');
    await search('ab');
    await resolveQuery(1, SUPERSEDED_RESULT);
    assertTrue(app.$.history.queryState.querying);

    const scrollTimeout =
        eventToPromise('scroll-timeout-for-test', app.$.history);
    app.getScrollTargetForTesting().dispatchEvent(new Event('scroll'));
    await scrollTimeout;
    assertEquals(0, testProxy.handler.getCallCount('queryHistoryContinuation'));

    await resolveQuery(2, realResult('ab', TEST_HISTORY_RESULTS));
    // Only checks that the real result renders. The initial result is empty,
    // so an append would give the same count.
    assertEquals(
        TEST_HISTORY_RESULTS.length,
        app.$.history.shadowRoot.querySelectorAll('history-item').length);
  });

  test('SupersededContinuationIsDropped', async function() {
    await createApp();
    await resolveQuery(0, realResult(''));
    const continuation = new PromiseResolver<{results: QueryResult}>();
    testProxy.handler.setResultFor(
        'queryHistoryContinuation', continuation.promise);
    app.$.history.fire('query-history', true);
    await testProxy.handler.whenCalled('queryHistoryContinuation');

    await search('a');
    continuation.resolve(SUPERSEDED_RESULT);
    await microtasksFinished();
    assertTrue(app.$.toolbar.spinnerActive);
    assertTrue(app.$.history.queryState.querying);

    await resolveQuery(1, realResult('a', TEST_HISTORY_RESULTS));
    assertFalse(app.$.toolbar.spinnerActive);
    assertEquals('a', app.$.history.searchedTerm);
    assertEquals(
        TEST_HISTORY_RESULTS.length,
        app.$.history.shadowRoot.querySelectorAll('history-item').length);
  });
});

// <if expr="is_android">
suite('history-toolbar-android', function() {
  const sideBarWidth = 256;
  const cardPadding = 16;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    BrowserProxyImpl.setInstance(new TestHistoryBrowserProxy());
    document.documentElement.style.setProperty(
        '--side-bar-width', `${sideBarWidth}px`);
    document.documentElement.style.setProperty(
        '--card-padding-side', `${cardPadding}px`);
  });

  teardown(function() {
    document.documentElement.style.removeProperty('--card-max-width');
    document.documentElement.style.removeProperty('--card-padding-side');
    document.documentElement.style.removeProperty('--side-bar-width');
  });

  // Creates a toolbar in wide mode, independent of the test window size.
  async function createToolbar(): Promise<HistoryToolbarElement> {
    const toolbar = document.createElement('history-toolbar');
    document.body.appendChild(toolbar);
    await microtasksFinished();
    toolbar.$.mainToolbar.narrowThreshold = 0;
    await microtasksFinished();
    assertFalse(toolbar.$.mainToolbar.narrow);
    // Skip the field's width transition so its box can be measured.
    toolbar.searchField.style.transition = 'none';
    return toolbar;
  }

  test('SearchFieldAndOverlayMatchCards', async function() {
    const cardWidth = 300;
    document.documentElement.style.setProperty(
        '--card-max-width', `${cardWidth}px`);
    const toolbar = await createToolbar();
    const toolbarRect = toolbar.getBoundingClientRect();
    const cardLeft =
        sideBarWidth + (toolbarRect.width - sideBarWidth - cardWidth) / 2;
    const fieldRect = toolbar.searchField.getBoundingClientRect();
    assertPx(cardLeft, fieldRect.left - toolbarRect.left);
    assertPx(cardLeft + cardWidth, fieldRect.right - toolbarRect.left);

    const overlay =
        toolbar.shadowRoot.querySelector('cr-toolbar-selection-overlay');
    assertTrue(!!overlay);
    assertPx(
        toolbar.$.mainToolbar.getBoundingClientRect().height,
        overlay.getBoundingClientRect().height);
    const content =
        overlay.shadowRoot.querySelector<HTMLElement>('#overlay-content');
    assertTrue(!!content);
    const contentRect = content.getBoundingClientRect();
    assertPx(cardLeft - cardPadding, contentRect.left - toolbarRect.left);
    assertPx(
        cardLeft + cardWidth + cardPadding,
        contentRect.right - toolbarRect.left);
  });

  test('SearchFieldShrinksWithCardColumn', async function() {
    document.documentElement.style.setProperty('--card-max-width', '600px');
    const toolbar = await createToolbar();
    // Leave less room beside the side bar than the cards' max width.
    toolbar.style.width = `${sideBarWidth + 400}px`;
    await microtasksFinished();
    const toolbarRect = toolbar.getBoundingClientRect();
    const fieldRect = toolbar.searchField.getBoundingClientRect();
    assertPx(sideBarWidth + cardPadding, fieldRect.left - toolbarRect.left);
    assertPx(
        toolbarRect.width - cardPadding, fieldRect.right - toolbarRect.left);
  });

  test('SearchFieldIsCenteredInToolbar', async function() {
    const toolbar = await createToolbar();
    const toolbarRect = toolbar.$.mainToolbar.getBoundingClientRect();
    const wideFieldRect = toolbar.searchField.getBoundingClientRect();
    assertPx(
        toolbarRect.top + toolbarRect.height / 2,
        wideFieldRect.top + wideFieldRect.height / 2);

    toolbar.$.mainToolbar.narrow = true;
    await microtasksFinished();
    const narrowFieldRect = toolbar.searchField.getBoundingClientRect();
    assertPx(
        toolbarRect.top + toolbarRect.height / 2,
        narrowFieldRect.top + narrowFieldRect.height / 2);
    assertTrue(
        narrowFieldRect.height < wideFieldRect.height,
        `narrow: ${narrowFieldRect.height}, wide: ${wideFieldRect.height}`);
  });

  test('UsesFixedSearchDelayOnAndroid', async function() {
    const toolbar = document.createElement('history-toolbar');
    document.body.appendChild(toolbar);
    await toolbar.$.mainToolbar.updateComplete;
    assertEquals(150, toolbar.searchField.searchDelay);

    const mockTimer = new MockTimer();
    mockTimer.install();
    try {
      const searches: string[] = [];
      toolbar.addEventListener('search-changed', (e: Event) => {
        searches.push((e as CustomEvent<string>).detail);
      });

      const searchInput = toolbar.searchField.getSearchInput();
      searchInput.value = 'p';
      searchInput.dispatchEvent(new InputEvent('input'));

      mockTimer.tick(149);
      assertEquals(0, searches.length);
      mockTimer.tick(1);
      assertEquals(1, searches.length);
      assertEquals('p', searches[0]);
    } finally {
      mockTimer.uninstall();
    }
  });
});
// </if>
