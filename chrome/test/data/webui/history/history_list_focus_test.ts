// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HistoryAppElement, HistoryEntry, HistoryListElement, QueryResult} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl} from 'chrome/browser/resources/history/history.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {createHistoryEntry, createHistoryInfo} from 'chrome/test/data/webui/history/test_util.js';
import {pressAndReleaseKeyOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';
import {isMac} from 'ui/webui/resources/js/platform.js';
import {PromiseResolver} from 'ui/webui/resources/js/promise_resolver.js';
import {getDeepActiveElement} from 'ui/webui/resources/js/util.js';

const TEST_HISTORY_RESULTS = [
  createHistoryEntry('2016-03-15', 'https://www.google.com'),
  createHistoryEntry('2016-03-14 10:00', 'https://www.example.com'),
  createHistoryEntry('2016-03-14 9:00', 'https://www.google.com'),
  createHistoryEntry('2016-03-13', 'https://en.wikipedia.org'),
];
TEST_HISTORY_RESULTS[2]!.starred = true;

suite('<history-list>', function() {
  let app: HistoryAppElement;
  let element: HistoryListElement;
  let testProxy: TestHistoryBrowserProxy;

  setup(function() {
    window.history.replaceState({}, '', '/');
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make viewport tall enough to render all items.
    document.body.style.height = '1000px';
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo(),
        value: TEST_HISTORY_RESULTS,
      },
    }));

    app = document.createElement('history-app');
    document.body.appendChild(app);
    element = app.$.history;
    return Promise.all([
      testProxy.handler.whenCalled('queryHistory'),
      microtasksFinished(),
      eventToPromise('viewport-filled', element.$.infiniteList),
    ]);
  });

  function getHistoryData(): HistoryEntry[] {
    return (element.$.infiniteList.items || []);
  }

  test('list focus and keyboard nav', async () => {
    let focused;
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);
    items[2]!.$.checkbox.focus();
    focused = items[2]!.$.checkbox.getFocusableElement();

    pressAndReleaseKeyOn(focused, 39, [], 'ArrowRight');
    await microtasksFinished();
    focused = items[2]!.$.link;
    assertEquals(focused, getDeepActiveElement());
    assertTrue(items[2]!.getFocusRow().isActive());
    assertFalse(items[3]!.getFocusRow().isActive());

    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    await microtasksFinished();
    focused = items[3]!.$.link;
    assertEquals(focused, getDeepActiveElement());
    assertFalse(items[2]!.getFocusRow().isActive());
    assertTrue(items[3]!.getFocusRow().isActive());

    pressAndReleaseKeyOn(focused, 39, [], 'ArrowRight');
    await microtasksFinished();
    focused = items[3]!.$.menuButton;
    assertEquals(focused, getDeepActiveElement());
    assertFalse(items[2]!.getFocusRow().isActive());
    assertTrue(items[3]!.getFocusRow().isActive());

    pressAndReleaseKeyOn(focused, 38, [], 'ArrowUp');
    await microtasksFinished();
    focused = items[2]!.$.menuButton;
    assertEquals(focused, getDeepActiveElement());
    assertTrue(items[2]!.getFocusRow().isActive());
    assertFalse(items[3]!.getFocusRow().isActive());

    pressAndReleaseKeyOn(focused, 37, [], 'ArrowLeft');
    await microtasksFinished();
    focused = items[2]!.$.link;
    assertEquals(focused, getDeepActiveElement());
    assertTrue(items[2]!.getFocusRow().isActive());
    assertFalse(items[3]!.getFocusRow().isActive());

    pressAndReleaseKeyOn(focused, 40, [], 'ArrowDown');
    await microtasksFinished();
    focused = items[3]!.$.link;
    assertEquals(focused, getDeepActiveElement());
    assertFalse(items[2]!.getFocusRow().isActive());
    assertTrue(items[3]!.getFocusRow().isActive());
  });

  test('selection of all items using ctrl + a', async () => {
    const toolbar = app.$.toolbar;
    const field = toolbar.$.mainToolbar.getSearchField();
    field.blur();
    assertFalse(field.showingSearch);

    const modifier = isMac ? 'meta' : 'ctrl';
    let promise = eventToPromise('keydown', document);
    pressAndReleaseKeyOn(document.body, 65, modifier, 'a');
    await microtasksFinished();
    let keydownEvent = await promise;
    assertTrue(keydownEvent.defaultPrevented);

    assertDeepEquals(
        [true, true, true, true], getHistoryData().map(i => i.selected));

    // If everything is already selected, the same shortcut will trigger
    // cancelling selection.
    pressAndReleaseKeyOn(document.body, 65, modifier, 'a');
    await microtasksFinished();
    assertDeepEquals(
        [false, false, false, false], getHistoryData().map(i => i.selected));

    // If the search field is focused, the keyboard event should be handled by
    // the browser (which triggers selection of the text within the search
    // input).
    field.narrow = false;  // Force search input to be visible.
    await microtasksFinished();
    field.getSearchInput().focus();

    promise = eventToPromise('keydown', document);
    pressAndReleaseKeyOn(document.body, 65, modifier, 'a');
    keydownEvent = await promise;
    assertFalse(keydownEvent.defaultPrevented);
    assertDeepEquals(
        [false, false, false, false], getHistoryData().map(i => i.selected));
  });

  test('deleting last item will focus on new last item', async () => {
    testProxy.handler.setResultFor(
        'removeVisits', Promise.resolve([getHistoryData()[3]]));
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(4, getHistoryData().length);
    assertEquals(4, items.length);
    items[3]!.$.menuButton.click();
    await microtasksFinished();
    element.shadowRoot.querySelector<HTMLElement>('#menuRemoveButton')!.click();
    await microtasksFinished();
    assertNotEquals(items[2]!.$.menuButton, getDeepActiveElement());
    await testProxy.handler.whenCalled('removeVisits');
    await microtasksFinished();
    assertEquals(3, getHistoryData().length);
    assertEquals(items[2]!.$.menuButton, getDeepActiveElement());
  });
});

suite('HistoryListDomainFilterFocusTest', function() {
  let app: HistoryAppElement;
  let element: HistoryListElement;
  let testProxy: TestHistoryBrowserProxy;

  setup(function() {
    window.history.replaceState({}, '', '/');
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Make viewport tall enough to render all items.
    document.body.style.height = '1000px';
    // Set before <history-app> is created, which reads the flag on creation.
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByDomainEnabled: true,
    });
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    testProxy.handler.setResultFor('queryHistory', Promise.resolve({
      results: {
        info: createHistoryInfo(),
        value: TEST_HISTORY_RESULTS,
      },
    }));

    app = document.createElement('history-app');
    document.body.appendChild(app);
    element = app.$.history;
    return Promise.all([
      testProxy.handler.whenCalled('queryHistory'),
      microtasksFinished(),
      eventToPromise('viewport-filled', element.$.infiniteList),
    ]);
  });

  test('MoreFromThisSiteFocusesSearchField', async () => {
    const filteredResults = new PromiseResolver<{results: QueryResult}>();
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor('queryHistory', filteredResults.promise);

    // The filtered results below have two entries, so the row of this entry
    // (the third one) is removed from the list.
    const searchInput = app.$.toolbar.searchField.getSearchInput();
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[2]!.$.menuButton.click();
    await microtasksFinished();
    assertNotEquals(searchInput, getDeepActiveElement());

    // Focus moves to the search field right away, before the filtered results
    // arrive.
    element.shadowRoot.querySelector<HTMLElement>('#menuMoreButton')!.click();
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();
    assertEquals(searchInput, getDeepActiveElement());

    // Focus stays in the search field once the filtered results are shown.
    const viewportFilled =
        eventToPromise('viewport-filled', element.$.infiniteList);
    filteredResults.resolve({
      results: {
        info: createHistoryInfo(),
        value: [TEST_HISTORY_RESULTS[0]!, TEST_HISTORY_RESULTS[2]!],
      },
    });
    await viewportFilled;
    await microtasksFinished();
    assertEquals(2, element.$.infiniteList.items.length);
    assertEquals(searchInput, getDeepActiveElement());
  });

  test('MoreFromThisSiteFocusesSearchFieldWithSelectedItems', async () => {
    // Never resolved: the selection has to be cleared before the filtered
    // results arrive.
    testProxy.handler.resetResolver('queryHistory');
    testProxy.handler.setResultFor(
        'queryHistory', new PromiseResolver<{results: QueryResult}>().promise);

    // While an entry is selected, the toolbar is hidden behind the selection
    // overlay and cannot take focus. Skip the animation that hides it.
    app.style.setProperty('--cr-toolbar-overlay-animation-duration', '0s');
    const toolbar = app.$.toolbar;
    const items = element.shadowRoot.querySelectorAll('history-item');
    items[0]!.$.checkbox.click();
    await microtasksFinished();
    assertEquals(1, toolbar.count);
    assertEquals('hidden', getComputedStyle(toolbar.$.mainToolbar).visibility);

    items[2]!.$.menuButton.click();
    await microtasksFinished();
    element.shadowRoot.querySelector<HTMLElement>('#menuMoreButton')!.click();
    await testProxy.handler.whenCalled('queryHistory');
    await microtasksFinished();

    // The selection is cleared, so that the search field can take focus.
    assertEquals(toolbar.searchField.getSearchInput(), getDeepActiveElement());
    assertEquals(0, toolbar.count);
  });
});
