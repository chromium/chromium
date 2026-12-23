// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://history/history.js';

import type {CriticalAction, HistoryEntry, HistoryItemElement, HistoryListElement} from 'chrome://history/history.js';
import {BrowserProxyImpl, CriticalActionType} from 'chrome://history/history.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {pressAndReleaseKeyOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, hasStyle, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestHistoryBrowserProxy} from './test_browser_proxy.js';
import {assertPx, createHistoryEntry, createSearchEntry} from './test_util.js';

const TEST_HISTORY_RESULTS = [
  createHistoryEntry('2016-03-16 10:00', 'http://www.google.com'),
  createHistoryEntry('2016-03-16 9:00', 'http://www.example.com'),
  createHistoryEntry('2016-03-16 7:01', 'http://www.badssl.com'),
  createHistoryEntry('2016-03-16 7:00', 'http://www.website.com'),
  createHistoryEntry('2016-03-16 4:00', 'http://www.website.com'),
  createHistoryEntry('2016-03-15 11:00', 'http://www.example.com'),
];

const SEARCH_HISTORY_RESULTS = [
  createSearchEntry('2016-03-16', 'http://www.google.com'),
  createSearchEntry('2016-03-14 11:00', 'http://calendar.google.com'),
  createSearchEntry('2016-03-14 10:00', 'http://mail.google.com'),
];

function createCriticalAction(overrides: Partial<CriticalAction> = {}):
    CriticalAction {
  return {
    id: 'action-1',
    label: 'Card details filled',
    tooltip: 'Payment methods',
    serviceLinkoutUrl: 'chrome://settings/payments',
    actionType: CriticalActionType.kFormFillPayments,
    canOpenChat: false,
    visitTime: new Date('2016-03-16T14:05:00'),
    isFirstInVisit: true,
    ...overrides,
  };
}

// Formats `time` the way <history-item> shows a visit's time.
function visitTimeText(time: Date): string {
  return time.toLocaleTimeString(
      undefined, {hour: 'numeric', minute: '2-digit'});
}

suite('<history-item> unit test', function() {
  let item: HistoryItemElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    BrowserProxyImpl.setInstance(new TestHistoryBrowserProxy());

    item = document.createElement('history-item');
    item.item = TEST_HISTORY_RESULTS[0]!;
    document.body.appendChild(item);
  });

  test('click targets for selection', async function() {
    let selectionCount = 0;
    item.addEventListener('history-checkbox-select', function() {
      selectionCount++;
    });

    // Checkbox should trigger selection.
    item.$.checkbox.click();
    await microtasksFinished();
    assertEquals(1, selectionCount);

    // Non-interactive text should trigger selection.
    item.$.timeAccessed.click();
    assertEquals(2, selectionCount);

    // Menu button should not trigger selection.
    item.$.menuButton.click();
    assertEquals(2, selectionCount);
  });

  test('title changes with item', async function() {
    const time = item.$.timeAccessed;
    assertEquals('', time.title);

    time.dispatchEvent(new CustomEvent('mouseover'));
    const initialTitle = time.title;
    item.item = TEST_HISTORY_RESULTS[5]!;
    await microtasksFinished();
    time.dispatchEvent(new CustomEvent('mouseover'));
    assertNotEquals(initialTitle, time.title);
  });

  // <if expr="not is_android">
  test(
      'website title margin adapts to critical actions flag', async function() {
        loadTimeData.overrideValues({isCriticalActionsEnabled: true});
        const enabledItem = document.createElement('history-item');
        document.body.appendChild(enabledItem);
        await microtasksFinished();
        assertTrue(enabledItem.hasAttribute('is-critical-actions-enabled_'));
        assertEquals(
            '24px',
            window.getComputedStyle(enabledItem)
                .getPropertyValue('--website-title-margin-start')
                .trim());

        loadTimeData.overrideValues({isCriticalActionsEnabled: false});
        const disabledItem = document.createElement('history-item');
        document.body.appendChild(disabledItem);
        await microtasksFinished();
        assertFalse(disabledItem.hasAttribute('is-critical-actions-enabled_'));
        assertEquals(
            '8px',
            window.getComputedStyle(disabledItem)
                .getPropertyValue('--website-title-margin-start')
                .trim());
      });
  // </if>

  test('debug info visibility follows isUrlInLocalDatabase', async function() {
    item.item = {
      ...createHistoryEntry('2016-03-16 10:00', 'http://www.google.com'),
      debug: {
        isUrlInLocalDatabase: true,
        visitCount: 5,
        typedCount: 2,
      },
    };
    await microtasksFinished();

    let debugInfos = item.shadowRoot.querySelectorAll<HTMLElement>(
        '#debug-container .debug-info');
    assertEquals(5, debugInfos.length);
    assertEquals('typed count: 2', debugInfos[3]!.textContent.trim());
    assertEquals('visit count: 5', debugInfos[4]!.textContent.trim());
    assertTrue(isVisible(debugInfos[3]!));
    assertTrue(isVisible(debugInfos[4]!));

    item.item = {
      ...createHistoryEntry('2016-03-16 10:00', 'http://www.google.com'),
      debug: {
        isUrlInLocalDatabase: false,
        visitCount: 5,
        typedCount: 2,
      },
    };
    await microtasksFinished();

    debugInfos = item.shadowRoot.querySelectorAll<HTMLElement>(
        '#debug-container .debug-info');
    assertFalse(isVisible(debugInfos[3]!));
    assertFalse(isVisible(debugInfos[4]!));
  });

  test('checkbox uses aria-label without visible label container', async () => {
    item.isCardStart = true;
    await microtasksFinished();

    const checkbox = item.$.checkbox;
    const focusable = checkbox.getFocusableElement();
    const initialLabel = focusable.getAttribute('aria-label');
    assertTrue(!!initialLabel);
    assertTrue(initialLabel.includes(item.item!.title));
    assertTrue(initialLabel.includes(item.item!.domain));
    assertTrue(initialLabel.includes(item.item!.dateRelativeDay));
    assertFalse(focusable.hasAttribute('aria-labelledby'));
    assertEquals('', checkbox.textContent.trim());
    assertTrue(hasStyle(checkbox.$.labelContainer, 'display', 'none'));

    // Updating the item (e.g. when cr-lazy-list recycles rows) refreshes the
    // checkbox's accessible name.
    const updatedItem = TEST_HISTORY_RESULTS[1]!;
    item.item = updatedItem;
    await microtasksFinished();
    const updatedLabel = focusable.getAttribute('aria-label');
    assertTrue(!!updatedLabel);
    assertTrue(updatedLabel.includes(updatedItem.title));
    assertTrue(updatedLabel.includes(updatedItem.domain));
    assertNotEquals(initialLabel, updatedLabel);
  });
});

// <if expr="is_android">
suite('<history-item> android test', function() {
  let startItem: HistoryItemElement;
  let middleItem: HistoryItemElement;
  let nextItem: HistoryItemElement;
  let dir: string;

  setup(async function() {
    dir = document.documentElement.dir;
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isBrowsingHistoryCollapsibleDayCardsEnabled: true,
      isCriticalActionsEnabled: false,
    });
    BrowserProxyImpl.setInstance(new TestHistoryBrowserProxy());

    startItem = document.createElement('history-item');
    startItem.item = TEST_HISTORY_RESULTS[0]!;
    startItem.toggleAttribute('is-card-start', true);
    document.body.appendChild(startItem);
    middleItem = document.createElement('history-item');
    middleItem.item = TEST_HISTORY_RESULTS[2]!;
    document.body.appendChild(middleItem);
    nextItem = document.createElement('history-item');
    nextItem.item = TEST_HISTORY_RESULTS[1]!;
    nextItem.toggleAttribute('is-card-end', true);
    document.body.appendChild(nextItem);
    await microtasksFinished();
  });

  teardown(function() {
    document.documentElement.dir = dir;
  });

  function rectOf(item: HistoryItemElement, selector: string): DOMRect {
    const element = item.shadowRoot.querySelector(selector);
    assertTrue(!!element, selector);
    return element.getBoundingClientRect();
  }

  function assertRectContained(
      inner: DOMRect, outer: DOMRect, label: string): void {
    assertTrue(inner.left >= outer.left - 0.05, `${label} left`);
    assertTrue(inner.right <= outer.right + 0.05, `${label} right`);
    assertTrue(inner.top >= outer.top - 0.05, `${label} top`);
    assertTrue(inner.bottom <= outer.bottom + 0.05, `${label} bottom`);
  }

  function contentWidthOf(item: HistoryItemElement, selector: string): number {
    const element = item.shadowRoot.querySelector(selector);
    assertTrue(!!element, selector);
    const style = element.computedStyleMap();
    return element.getBoundingClientRect().width -
        Number.parseFloat(String(style.get('padding-left'))) -
        Number.parseFloat(String(style.get('padding-right')));
  }

  test('DomainUnderTitle', function() {
    const titleRect = rectOf(startItem, '.website-title');
    const domainRect = rectOf(startItem, '#domain');
    assertPx(titleRect.left, domainRect.left);
    // Allow for layout rounding at fractional device scale factors.
    assertTrue(domainRect.top >= titleRect.bottom - 0.05);
  });

  test('TimeGapSeparator', async function() {
    startItem.hasTimeGap = true;
    await microtasksFinished();
    const separator = startItem.shadowRoot.querySelector('#time-gap-separator');
    assertTrue(!!separator);
    assertFalse(isVisible(separator));
  });

  test('ActorIconKeepsDomainUnderTitle', async function() {
    loadTimeData.overrideValues({isCriticalActionsEnabled: true});
    const item = document.createElement('history-item');
    item.item = {...TEST_HISTORY_RESULTS[0]!, isActorVisit: true};
    document.body.appendChild(item);
    await microtasksFinished();
    const titleRect = rectOf(item, '.website-title');
    assertPx(titleRect.left, rectOf(item, '#domain').left);
    assertTrue(
        rectOf(item, '#title-and-domain #actor-icon').right <= titleRect.left);
  });

  function corners(item: HistoryItemElement, selector: string): string {
    const element = item.shadowRoot.querySelector(selector);
    assertTrue(!!element, selector);
    const style = element.computedStyleMap();
    return [
      'border-top-left-radius',
      'border-top-right-radius',
      'border-bottom-left-radius',
      'border-bottom-right-radius',
    ].map(property => String(style.get(property)))
        .join(' ');
  }

  function radiusOf(
      item: HistoryItemElement, selector: string, property: string): number {
    const element = item.shadowRoot.querySelector(selector);
    assertTrue(!!element, selector);
    return Number.parseFloat(String(element.computedStyleMap().get(property)));
  }

  test('HoverLayerFollowsCardCorners', function() {
    for (const item of [startItem, middleItem, nextItem]) {
      assertEquals(
          corners(item, '#background'), corners(item, '#item-container'));
    }
    const outerRadius =
        radiusOf(startItem, '#background', 'border-top-left-radius');
    const innerRadius =
        radiusOf(middleItem, '#background', 'border-top-left-radius');
    assertTrue(innerRadius > 0, `inner radius: ${innerRadius}`);
    assertTrue(
        innerRadius < outerRadius,
        `inner: ${innerRadius}, outer: ${outerRadius}`);
  });

  test('RowTilesAreSeparated', function() {
    const rows = [startItem, middleItem, nextItem];
    for (let i = 1; i < rows.length; i++) {
      const gap = rectOf(rows[i]!, '#background').top -
          rectOf(rows[i - 1]!, '#background').bottom;
      assertTrue(gap > 0, `gap above row ${i}: ${gap}`);
    }
  });

  test('LongDateHeaderStaysInHeader', async function() {
    startItem.style.width = '320px';
    startItem.item = {
      ...TEST_HISTORY_RESULTS[0]!,
      dateRelativeDay: 'Today - Wednesday, November 4, 2026 '.repeat(3),
    };
    await microtasksFinished();
    const header = startItem.shadowRoot.querySelector('#date-accessed');
    assertTrue(!!header);
    for (const direction of ['ltr', 'rtl']) {
      document.documentElement.dir = direction;
      const headerRect = header.getBoundingClientRect();
      const style = header.computedStyleMap();
      const contentLeft = headerRect.left +
          Number.parseFloat(String(style.get('padding-left')));
      const contentRight = headerRect.right -
          Number.parseFloat(String(style.get('padding-right')));
      const headingRect = rectOf(startItem, '[role=heading]');
      assertTrue(headingRect.left >= contentLeft - 0.05, direction);
      assertTrue(headingRect.right <= contentRight + 0.05, direction);
    }
  });

  test('DateHeaderAlignsWithFirstTile', async function() {
    loadTimeData.overrideValues(
        {isBrowsingHistoryCollapsibleDayCardsEnabled: false});
    const staticHeaderItem = document.createElement('history-item');
    staticHeaderItem.item = TEST_HISTORY_RESULTS[0]!;
    staticHeaderItem.toggleAttribute('is-card-start', true);
    document.body.appendChild(staticHeaderItem);
    await microtasksFinished();
    for (const item of [startItem, staticHeaderItem]) {
      const header = rectOf(item, '#date-accessed');
      const heading = rectOf(item, '[role=heading]');
      const offset =
          (heading.top + heading.bottom) / 2 - (header.top + header.bottom) / 2;
      assertTrue(Math.abs(offset) <= 0.5, `heading offset: ${offset}`);
      assertPx(header.bottom, rectOf(item, '#background').top);
    }
  });

  test('CollapsedHeaderKeepsLayout', async function() {
    const expandedHeader = rectOf(startItem, '#date-accessed');
    const expandedTitle = rectOf(startItem, '[role=heading]');
    const expandedButton = rectOf(startItem, '#cardCollapseButton');
    startItem.isCardCollapsed = true;
    await microtasksFinished();
    assertTrue(startItem.hasAttribute('is-card-collapsed'));
    assertPx(expandedHeader.height, rectOf(startItem, '#date-accessed').height);
    assertPx(expandedTitle.top, rectOf(startItem, '[role=heading]').top);
    assertPx(expandedButton.top, rectOf(startItem, '#cardCollapseButton').top);
  });

  function getOffsets(
      item: HistoryItemElement, fromRight: boolean): Record<string, number> {
    const rowRect = item.getBoundingClientRect();
    const offsets: Record<string, number> = {};
    for (const selector
             of ['#checkbox', '#timeAccessed', '.website-icon',
                 '.website-title', '#domain']) {
      const rect = rectOf(item, selector);
      offsets[selector] =
          fromRight ? rowRect.right - rect.right : rect.left - rowRect.left;
    }
    return offsets;
  }

  test('SearchResultsUseFixedDateColumn', async function() {
    startItem.item = {...TEST_HISTORY_RESULTS[0]!, readableTimestamp: 'Jun 6'};
    nextItem.item = {
      ...TEST_HISTORY_RESULTS[1]!,
      readableTimestamp: 'A date much longer than the date column',
    };
    await microtasksFinished();
    const longTime = nextItem.$.timeAccessed;

    // Long times are truncated without moving the tile.
    const browseIconLeft = startItem.$.icon.getBoundingClientRect().left;
    assertPx(browseIconLeft, nextItem.$.icon.getBoundingClientRect().left);
    assertTrue(longTime.scrollWidth > longTime.clientWidth);

    // Search results get a wider date column. Short and long dates still
    // leave the tiles in one column, and long dates are truncated.
    startItem.toggleAttribute('is-search', true);
    nextItem.toggleAttribute('is-search', true);
    const searchIconLeft = startItem.$.icon.getBoundingClientRect().left;
    assertTrue(searchIconLeft > browseIconLeft);
    assertPx(searchIconLeft, nextItem.$.icon.getBoundingClientRect().left);
    assertTrue(longTime.scrollWidth > longTime.clientWidth);
  });

  test('RightToLeft', function() {
    const ltrOffsets = getOffsets(startItem, /* fromRight= */ false);
    document.documentElement.dir = 'rtl';
    const rtlOffsets = getOffsets(startItem, /* fromRight= */ true);
    for (const [selector, offset] of Object.entries(ltrOffsets)) {
      assertPx(offset, rtlOffsets[selector]!, selector);
    }
  });

  test('LinkEnclosesIconTitleAndDomain', function() {
    const domain = startItem.shadowRoot.querySelector('#domain');
    assertTrue(!!domain);
    assertTrue(startItem.$.link.contains(domain));

    for (const direction of ['ltr', 'rtl']) {
      document.documentElement.dir = direction;
      const containerRect = rectOf(startItem, '#title-and-domain');
      const linkRect = rectOf(startItem, '#link');
      assertRectContained(linkRect, containerRect, `${direction} link`);
      assertPx(
          contentWidthOf(startItem, '#title-and-domain'), linkRect.width,
          `${direction} width`);

      for (const selector of ['.website-icon', '.website-title', '#domain']) {
        assertRectContained(
            rectOf(startItem, selector), linkRect, `${direction} ${selector}`);
      }
    }
  });

  test('LongTitleAndDomainTruncateInsideLink', async function() {
    startItem.style.width = '320px';
    startItem.item = {
      ...TEST_HISTORY_RESULTS[0]!,
      title: 'A very long history entry title that should truncate '.repeat(4),
      domain: 'very-long-subdomain.example-history-domain.com/'.repeat(3),
    };
    await microtasksFinished();

    const rowRect = startItem.getBoundingClientRect();
    const containerRect = rectOf(startItem, '#title-and-domain');
    const linkRect = rectOf(startItem, '#link');
    assertRectContained(linkRect, containerRect, 'long title link');
    assertPx(
        contentWidthOf(startItem, '#title-and-domain'), linkRect.width,
        'long title width');

    for (const selector of ['.website-title', '#domain']) {
      const element = startItem.shadowRoot.querySelector<HTMLElement>(selector);
      assertTrue(!!element, selector);
      assertRectContained(element.getBoundingClientRect(), linkRect, selector);
      assertTrue(
          element.scrollWidth > element.clientWidth, `${selector} truncates`);
    }

    const menuRect = rectOf(startItem, '#menuButton');
    assertTrue(menuRect.right <= rowRect.right + 0.05);
  });

  test('DomainClickNavigatesInsteadOfSelecting', function() {
    let linkClicks = 0;
    let selectionCount = 0;
    startItem.$.link.addEventListener('click', e => e.preventDefault());
    startItem.addEventListener('record-history-link-click', () => {
      linkClicks++;
    });
    startItem.addEventListener('history-checkbox-select', () => {
      selectionCount++;
    });

    const domain = startItem.shadowRoot.querySelector<HTMLElement>('#domain');
    assertTrue(!!domain);
    domain.click();

    assertEquals(1, linkClicks);
    assertEquals(0, selectionCount);
  });

  test('ActorIconPositionInRtl', async function() {
    loadTimeData.overrideValues({isCriticalActionsEnabled: true});
    const item = document.createElement('history-item');
    item.item = {...TEST_HISTORY_RESULTS[0]!, isActorVisit: true};
    document.body.appendChild(item);
    await microtasksFinished();

    const ltrLinkRect = rectOf(item, '#link');
    const ltrActorIconRect = rectOf(item, '#title-and-domain #actor-icon');
    const ltrOffset = ltrActorIconRect.left - ltrLinkRect.left;

    document.documentElement.dir = 'rtl';
    const linkRect = rectOf(item, '#link');
    const titleRect = rectOf(item, '.website-title');
    const iconRect = rectOf(item, '.website-icon');
    const actorIconRect = rectOf(item, '#title-and-domain #actor-icon');
    assertPx(titleRect.right, rectOf(item, '#domain').right);
    assertRectContained(actorIconRect, linkRect, 'rtl actor icon');
    assertTrue(actorIconRect.left >= titleRect.right);
    assertTrue(actorIconRect.left < iconRect.left);
    assertTrue(actorIconRect.right > iconRect.left);
    assertTrue(actorIconRect.right <= iconRect.right);
    assertPx(ltrOffset, linkRect.right - actorIconRect.right);
    assertPx(ltrActorIconRect.top, actorIconRect.top);
  });

  test('EmptyDomainEnclosesIconAndTitle', async function() {
    startItem.item = {
      ...TEST_HISTORY_RESULTS[0]!,
      url: 'chrome://settings/',
      title: 'Settings',
      domain: '',
    };
    await microtasksFinished();

    const containerRect = rectOf(startItem, '#title-and-domain');
    const linkRect = rectOf(startItem, '#link');
    const iconRect = rectOf(startItem, '.website-icon');
    assertRectContained(linkRect, containerRect, 'empty domain link');
    assertPx(
        contentWidthOf(startItem, '#title-and-domain'), linkRect.width,
        'empty domain width');
    assertTrue(iconRect.height > 0);
    assertPx(iconRect.width, iconRect.height);
    assertRectContained(iconRect, linkRect, 'empty domain icon');
    assertRectContained(
        rectOf(startItem, '.website-title'), linkRect, 'empty domain title');
  });

  test('LinkFocusDoesNotOutlineContainer', function() {
    const titleAndDomain =
        startItem.shadowRoot.querySelector('#title-and-domain');
    assertTrue(!!titleAndDomain);

    startItem.$.link.focus({focusVisible: true});
    assertEquals(startItem.$.link, startItem.shadowRoot.activeElement);
    assertTrue(startItem.$.link.matches(':focus-visible'));
    assertEquals(
        'solid',
        startItem.$.link.computedStyleMap().get('outline-style')?.toString());
    assertEquals(
        'none',
        titleAndDomain.computedStyleMap().get('outline-style')?.toString());
  });
});
// </if>

suite('<history-item> integration test', function() {
  let element: HistoryListElement;
  let testProxy: TestHistoryBrowserProxy;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    // Force a super tall body so that cr-lazy-list renders all items.
    document.body.style.height = '1000px';
    const app = document.createElement('history-app');
    document.body.appendChild(app);
    element = app.$.history;
    return Promise.all([
      testProxy.handler.whenCalled('queryHistory'),
      microtasksFinished(),
    ]);
  });

  function getHistoryData(): HistoryEntry[] {
    return (element.$.infiniteList.items || []);
  }

  test('basic separator insertion', async function() {
    element.addNewResults(TEST_HISTORY_RESULTS, false, true);
    await eventToPromise('viewport-filled', element.$.infiniteList);

    // Check that the correct number of time gaps are inserted.
    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);
    assertTrue(items[0]!.hasTimeGap);
    assertTrue(items[1]!.hasTimeGap);
    assertFalse(items[2]!.hasTimeGap);
    assertTrue(items[3]!.hasTimeGap);
    assertFalse(items[4]!.hasTimeGap);
    assertFalse(items[5]!.hasTimeGap);
  });

  test('separator insertion for search', async function() {
    element.addNewResults(SEARCH_HISTORY_RESULTS, false, true);
    element.searchedTerm = 'search';

    await microtasksFinished();
    const items = element.shadowRoot.querySelectorAll('history-item');

    assertTrue(items[0]!.hasTimeGap, '0');
    assertFalse(items[1]!.hasTimeGap, '1');
    assertFalse(items[2]!.hasTimeGap, '2');
  });

  test('separator insertion after deletion', async function() {
    element.addNewResults(TEST_HISTORY_RESULTS, false, true);
    await microtasksFinished();
    const items = element.shadowRoot.querySelectorAll('history-item');

    element.removeItemsByIndexForTesting([3]);
    await microtasksFinished();

    // Checks that a new time gap separator has been inserted.
    assertEquals(5, getHistoryData().length);
    assertTrue(items[2]!.hasTimeGap);

    element.removeItemsByIndexForTesting([3]);
    await microtasksFinished();

    // Checks time gap separator is removed.
    assertEquals(4, element.$.infiniteList.items.length);
    assertFalse(items[2]!.hasTimeGap);
  });

  test('remove bookmarks', async function() {
    const newResults = [...TEST_HISTORY_RESULTS];
    newResults[1]!.starred = true;
    newResults[5]!.starred = true;
    element.addNewResults(newResults, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);
    const star =
        items[1]!.shadowRoot.querySelector<HTMLElement>('#bookmark-star');
    assertTrue(!!star);
    star.focus();
    star.click();
    await microtasksFinished();

    // Check that all items matching this url are unstarred.
    assertFalse(getHistoryData()[1]!.starred);
    assertFalse(getHistoryData()[5]!.starred);
  });

  test('actor-initiated visit annotation enabled', async function() {
    loadTimeData.overrideValues(
        {enableBrowsingHistoryActorIntegrationM1: true});

    const newResults = [...TEST_HISTORY_RESULTS];
    // Actor initiated history visit.
    newResults[1]!.isActorVisit = true;
    // Actor initiated history visit that is also bookmarked.
    newResults[5]!.isActorVisit = true;
    newResults[5]!.starred = true;
    element.addNewResults(newResults, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);
    assertFalse(isVisible(
        items[0]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertTrue(isVisible(
        items[1]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertFalse(isVisible(
        items[2]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertFalse(isVisible(
        items[3]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertFalse(isVisible(
        items[4]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertTrue(isVisible(
        items[5]!.shadowRoot.querySelector<HTMLElement>('#actor-icon')));
    assertTrue(isVisible(
        items[5]!.shadowRoot.querySelector<HTMLElement>('#bookmark-star')));
  });

  test('actor-initiated visit with critical actions enabled', async function() {
    loadTimeData.overrideValues({
      enableBrowsingHistoryActorIntegrationM1: true,
      isCriticalActionsEnabled: true,
    });

    const expectedCriticalActions: CriticalAction[] = [
      {
        id: 'phone',
        label: 'Phone number filled',
        tooltip: 'Contact info',
        serviceLinkoutUrl: 'chrome://settings/addresses',
        actionType: CriticalActionType.kFormFill,
        canOpenChat: false,
        visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
        isFirstInVisit: true,
      },
      {
        id: 'email',
        label: 'Email filled',
        tooltip: 'Contact info',
        serviceLinkoutUrl: 'chrome://settings/addresses',
        actionType: CriticalActionType.kFormFill,
        canOpenChat: false,
        visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
        isFirstInVisit: false,
      },
      {
        id: 'payment',
        label: 'Payment method filled',
        tooltip: 'Payment methods',
        serviceLinkoutUrl: 'chrome://settings/payments',
        actionType: CriticalActionType.kFormFill,
        canOpenChat: false,
        visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
        isFirstInVisit: false,
      },
    ];

    const newResults = [...TEST_HISTORY_RESULTS];
    newResults[1]!.isActorVisit = true;
    newResults[1]!.criticalActions = expectedCriticalActions;
    element.addNewResults(newResults, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    const startActorIcon = items[1]!.shadowRoot.querySelector<HTMLElement>(
        '#title-and-domain #actor-icon');
    const endActorIcon =
        items[1]!.shadowRoot.querySelector<HTMLElement>('#icons #actor-icon');
    assertTrue(isVisible(startActorIcon));
    assertEquals('CR-ICON', startActorIcon!.tagName);
    assertFalse(isVisible(endActorIcon));

    // Verify expand button for actor visit item.
    const nonActorExpandBtn =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
    assertFalse(isVisible(nonActorExpandBtn));

    const actorExpandBtn =
        items[1]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
    assertTrue(isVisible(actorExpandBtn));
    assertEquals(
        'cr:keyboard-arrow-down', actorExpandBtn!.getAttribute('iron-icon'));
    const menuBtn = items[1]!.$.menuButton;
    assertEquals(
        menuBtn.getAttribute('aria-describedby'),
        actorExpandBtn!.getAttribute('aria-describedby'));

    const collapse =
        items[1]!.shadowRoot.querySelector<HTMLElement>('#collapse');
    assertTrue(!!collapse);
    assertFalse(collapse.hasAttribute('opened'));
    const timeGapSeparator =
        items[1]!.shadowRoot.querySelector<HTMLElement>('#time-gap-separator');
    // <if expr="not is_android">
    // The time gap separator is removed when the history page refresh is
    // enabled.
    const showsSeparator =
        !loadTimeData.getBoolean('isHistoryPageRefreshEnabled');
    assertEquals(showsSeparator, isVisible(timeGapSeparator));
    // </if>

    actorExpandBtn!.click();
    await microtasksFinished();

    assertEquals(
        'cr:keyboard-arrow-up', actorExpandBtn!.getAttribute('iron-icon'));
    assertTrue(collapse.hasAttribute('opened'));
    assertFalse(isVisible(timeGapSeparator));
    assertEquals(1, testProxy.actionMap['HistoryPage_CriticalActionsExpanded']);

    const criticalActionsTitle =
        items[1]!.shadowRoot.querySelector<HTMLElement>(
            '.critical-actions-title');
    assertTrue(!!criticalActionsTitle);
    assertTrue(isVisible(criticalActionsTitle));
    assertEquals(
        loadTimeData.getString('geminiKeyBrowsingActionsTitle'),
        criticalActionsTitle.textContent.trim());

    const actionsList = items[1]!.shadowRoot.querySelector<HTMLElement>(
        '.critical-actions-list');
    assertTrue(!!actionsList);
    assertEquals('list', actionsList.getAttribute('role'));

    const actionRows = items[1]!.shadowRoot.querySelectorAll<HTMLElement>(
        '.critical-action-row');
    assertEquals(expectedCriticalActions.length, actionRows.length);

    actionRows.forEach((row, i) => {
      const expectedAction = expectedCriticalActions[i]!;
      assertEquals('listitem', row.getAttribute('role'));
      assertFalse(row.hasAttribute('focus-row-control'));
      assertFalse(row.hasAttribute('focus-type'));
      assertFalse(row.hasAttribute('tabindex'));
      assertFalse(row.hasAttribute('aria-label'));
      assertFalse(row.hasAttribute('aria-describedby'));

      const label = row.querySelector<HTMLElement>('.critical-action-label');
      assertTrue(!!label);
      assertEquals(`critical-action-label-${i}`, label.id);
      assertEquals(expectedAction.label, label.textContent.trim());
      // Rows with a linkout button don't make the label a focus stop.
      assertFalse(label.hasAttribute('focus-row-control'));
      assertFalse(label.hasAttribute('role'));

      const linkoutBtn = row.querySelector<HTMLElement>(
          '.critical-action-service-linkout-button');
      assertTrue(!!linkoutBtn);
      assertEquals('CR-ICON-BUTTON', linkoutBtn.tagName);
      assertEquals(`critical-action-service-linkout-${i}`, linkoutBtn.id);
      assertTrue(linkoutBtn.hasAttribute('focus-row-control'));
      assertEquals(
          'critical-action-service-linkout',
          linkoutBtn.getAttribute('focus-type'));
      assertEquals('cr:open-in-new', linkoutBtn.getAttribute('iron-icon'));
      assertEquals(expectedAction.tooltip, linkoutBtn.getAttribute('title'));
      assertEquals(
          `${expectedAction.tooltip}, opens in a new tab`,
          linkoutBtn.getAttribute('aria-label'));
      assertEquals(
          `critical-action-label-${i} critical-action-time-0`,
          linkoutBtn.getAttribute('aria-describedby'));
    });

    // Clicking the non-interactive row itself should do nothing.
    actionRows[0]!.click();
    assertEquals(0, testProxy.handler.getCallCount('navigateToUrl'));
    assertFalse(items[1]!.selected);

    // Clicking the service linkout icon button opens the destination URL and
    // records the click histogram.
    const linkoutBtn = actionRows[0]!.querySelector<HTMLElement>(
        '.critical-action-service-linkout-button')!;
    linkoutBtn.click();
    const [url, openInNewTab, modifiers] =
        await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals(expectedCriticalActions[0]!.serviceLinkoutUrl, url);
    assertTrue(openInNewTab);
    assertDeepEquals(
        {
          middleButton: false,
          altKey: false,
          ctrlKey: false,
          metaKey: false,
          shiftKey: false,
        },
        modifiers);
    assertFalse(items[1]!.selected);
    assertEquals(
        1,
        testProxy.histogramMap['HistoryPage.CriticalAction.Click']!
            [CriticalActionType.kFormFill]);

    testProxy.handler.resetResolver('navigateToUrl');
    const secondLinkoutBtn = actionRows[2]!.querySelector<HTMLElement>(
        '.critical-action-service-linkout-button')!;
    secondLinkoutBtn.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    const [keyboardUrl, keyboardOpenInNewTab, keyboardModifiers] =
        await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals(expectedCriticalActions[2]!.serviceLinkoutUrl, keyboardUrl);
    assertTrue(keyboardOpenInNewTab);
    assertDeepEquals(
        {
          middleButton: false,
          altKey: false,
          ctrlKey: false,
          metaKey: false,
          shiftKey: false,
        },
        keyboardModifiers);

    // Collapsing the item should restore the time gap separator.
    actorExpandBtn!.click();
    await microtasksFinished();
    assertFalse(collapse.hasAttribute('opened'));
    // <if expr="not is_android">
    assertEquals(showsSeparator, isVisible(timeGapSeparator));
    // </if>
    assertEquals(
        1, testProxy.actionMap['HistoryPage_CriticalActionsCollapsed']);
  });

  test(
      'actor visit with WebMCP critical action renders row without linkout',
      async function() {
        loadTimeData.overrideValues({
          enableBrowsingHistoryActorIntegrationM1: true,
          isCriticalActionsEnabled: true,
        });

        const expectedCriticalActions: CriticalAction[] = [
          {
            id: 'phone',
            label: 'Phone number filled',
            tooltip: 'Contact info',
            serviceLinkoutUrl: 'chrome://settings/addresses',
            actionType: CriticalActionType.kFormFill,
            canOpenChat: false,
            visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
            isFirstInVisit: true,
          },
          {
            id: 'webmcp',
            label: 'Used a WebMCP tool',
            tooltip: 'Website actions',
            serviceLinkoutUrl: null,
            actionType: CriticalActionType.kWebMcpTool,
            canOpenChat: false,
            visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
            isFirstInVisit: false,
          },
        ];

        const newResults = [...TEST_HISTORY_RESULTS];
        newResults[1]!.isActorVisit = true;
        newResults[1]!.criticalActions = expectedCriticalActions;
        element.addNewResults(newResults, false, true);
        await microtasksFinished();

        const items = element.shadowRoot.querySelectorAll('history-item');
        const actorExpandBtn =
            items[1]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
        assertTrue(isVisible(actorExpandBtn));
        actorExpandBtn!.click();
        await microtasksFinished();

        const actionRows = items[1]!.shadowRoot.querySelectorAll<HTMLElement>(
            '.critical-action-row');
        assertEquals(2, actionRows.length);

        // First row (FormFill) is a non-interactive listitem with a focusable
        // linkout button.
        const formFillRow = actionRows[0]!;
        assertEquals('listitem', formFillRow.getAttribute('role'));
        assertFalse(formFillRow.hasAttribute('focus-row-control'));
        assertFalse(formFillRow.hasAttribute('tabindex'));
        const formFillLinkoutBtn = formFillRow.querySelector<HTMLElement>(
            '.critical-action-service-linkout-button');
        assertTrue(!!formFillLinkoutBtn);
        assertEquals(
            'critical-action-service-linkout',
            formFillLinkoutBtn.getAttribute('focus-type'));
        assertEquals(
            'critical-action-label-0 critical-action-time-0',
            formFillLinkoutBtn.getAttribute('aria-describedby'));

        // Second row (WebMcpTool) is a non-interactive listitem with no
        // linkout button. Its label is a non-actionable focus stop so that it
        // stays reachable by keyboard and screen reader users.
        const webMcpRow = actionRows[1]!;
        assertEquals('listitem', webMcpRow.getAttribute('role'));
        assertFalse(webMcpRow.hasAttribute('focus-row-control'));
        assertFalse(webMcpRow.hasAttribute('tabindex'));
        assertEquals(
            null,
            webMcpRow.querySelector('.critical-action-service-linkout-button'));
        const webMcpLabel =
            webMcpRow.querySelector<HTMLElement>('.critical-action-label');
        assertTrue(!!webMcpLabel);
        assertEquals('Used a WebMCP tool', webMcpLabel.textContent.trim());
        assertTrue(webMcpLabel.hasAttribute('focus-row-control'));
        assertEquals(
            'critical-action-time-0',
            webMcpLabel.getAttribute('aria-describedby'));
        assertEquals(
            'critical-action-label', webMcpLabel.getAttribute('focus-type'));
        assertEquals('note', webMcpLabel.getAttribute('role'));
        assertEquals(
            'Used a WebMCP tool', webMcpLabel.getAttribute('aria-label'));
        assertTrue(webMcpLabel.hasAttribute('tabindex'));

        // FocusRow includes the linkout button and the WebMCP label when
        // expanded.
        assertDeepEquals(
            [
              'cr-checkbox',
              'link',
              'expand-button',
              'critical-action-service-linkout',
              'critical-action-label',
              'cr-menu-button',
            ],
            items[1]!.getFocusRow().getFocusableElements().map(
                el => el.getAttribute('focus-type')));
      });

  const OPEN_CHAT_TEST_ACTIONS: CriticalAction[] = [
    {
      id: 'action-with-chat',
      label: 'Contact info filled',
      tooltip: 'Go to contact info',
      serviceLinkoutUrl: 'chrome://settings/addresses',
      actionType: CriticalActionType.kFormFill,
      canOpenChat: true,
      visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
      isFirstInVisit: true,
    },
    {
      id: 'action-without-chat',
      label: 'File downloaded',
      tooltip: 'Go to downloads',
      serviceLinkoutUrl: 'chrome://downloads',
      actionType: CriticalActionType.kDownload,
      canOpenChat: false,
      visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
      isFirstInVisit: false,
    },
    {
      id: 'webmcp-with-chat',
      label: 'Used website tool: book_flight',
      tooltip: 'See website actions',
      serviceLinkoutUrl: null,
      actionType: CriticalActionType.kWebMcpTool,
      canOpenChat: true,
      visitTime: new Date(TEST_HISTORY_RESULTS[1]!.time),
      isFirstInVisit: false,
    },
  ];

  // Enables critical actions and sets whether action-level chat linkouts are
  // enabled. Returns a function that restores the overridden values.
  function overrideOpenChatFlags(actionLevelChatLinkoutsEnabled: boolean): () =>
      void {
    const previousValues = {
      isCriticalActionsEnabled:
          loadTimeData.getBoolean('isCriticalActionsEnabled'),
      isCriticalActionsActionLevelChatLinkoutsEnabled: loadTimeData.getBoolean(
          'isCriticalActionsActionLevelChatLinkoutsEnabled'),
    };
    loadTimeData.overrideValues({
      isCriticalActionsEnabled: true,
      isCriticalActionsActionLevelChatLinkoutsEnabled:
          actionLevelChatLinkoutsEnabled,
    });
    return () => loadTimeData.overrideValues(previousValues);
  }

  // Renders the second history entry as an actor visit with
  // OPEN_CHAT_TEST_ACTIONS, expands it and returns its action rows.
  async function renderExpandedOpenChatItem():
      Promise<{item: HistoryItemElement, rows: HTMLElement[]}> {
    const newResults = [...TEST_HISTORY_RESULTS];
    newResults[1] = {
      ...TEST_HISTORY_RESULTS[1]!,
      isActorVisit: true,
      criticalActions: OPEN_CHAT_TEST_ACTIONS,
    };
    element.addNewResults(newResults, false, true);
    await microtasksFinished();

    const item = element.shadowRoot.querySelectorAll('history-item')[1]!;
    const expandBtn =
        item.shadowRoot.querySelector<HTMLElement>('#expand-button');
    assertTrue(!!expandBtn);
    expandBtn.click();
    await microtasksFinished();

    const rows = Array.from(
        item.shadowRoot.querySelectorAll<HTMLElement>('.critical-action-row'));
    assertEquals(OPEN_CHAT_TEST_ACTIONS.length, rows.length);
    return {item, rows};
  }

  test(
      'Open chat hidden when action-level chat linkouts disabled',
      async function() {
        const restoreFlags = overrideOpenChatFlags(false);
        try {
          const {item, rows} = await renderExpandedOpenChatItem();
          assertEquals(
              0,
              item.shadowRoot
                  .querySelectorAll('.critical-action-chat-linkout-button')
                  .length);
          // Without Open chat, the WebMCP row has no actionable control, so
          // its label is the focus stop.
          assertTrue(
              rows[2]!.querySelector('.critical-action-label')!.hasAttribute(
                  'focus-row-control'));
        } finally {
          restoreFlags();
        }
      });

  test('Open chat rendered only for canOpenChat rows', async function() {
    const restoreFlags = overrideOpenChatFlags(true);
    try {
      const {item, rows} = await renderExpandedOpenChatItem();

      // Row 0: both Open chat and linkout buttons.
      const row0ChatBtn = rows[0]!.querySelector<HTMLElement>(
          '.critical-action-chat-linkout-button');
      assertTrue(!!row0ChatBtn);
      assertTrue(
          !!rows[0]!.querySelector('.critical-action-service-linkout-button'));
      assertEquals('CR-BUTTON', row0ChatBtn.tagName);
      assertEquals('critical-action-chat-linkout-0', row0ChatBtn.id);
      assertEquals('Open chat', row0ChatBtn.textContent.trim());
      assertEquals(
          'Open chat for Contact info filled',
          row0ChatBtn.getAttribute('aria-label'));
      assertEquals(
          'critical-action-chat-linkout',
          row0ChatBtn.getAttribute('focus-type'));

      // Row 1: canOpenChat=false -> only the linkout button.
      assertEquals(
          null, rows[1]!.querySelector('.critical-action-chat-linkout-button'));
      assertTrue(
          !!rows[1]!.querySelector('.critical-action-service-linkout-button'));

      // Row 2 (WebMCP): canOpenChat=true, serviceLinkoutUrl=null -> only Open
      // chat, so its label is no longer a focus stop.
      const row2ChatBtn = rows[2]!.querySelector<HTMLElement>(
          '.critical-action-chat-linkout-button');
      assertTrue(!!row2ChatBtn);
      assertEquals(
          'Open chat for Used website tool: book_flight',
          row2ChatBtn.getAttribute('aria-label'));
      assertEquals(
          null,
          rows[2]!.querySelector('.critical-action-service-linkout-button'));
      assertFalse(
          rows[2]!.querySelector('.critical-action-label')!.hasAttribute(
              'focus-row-control'));

      // FocusRow places each row's Open chat button before its linkout.
      assertDeepEquals(
          [
            'cr-checkbox',
            'link',
            'expand-button',
            'critical-action-chat-linkout',
            'critical-action-service-linkout',
            'critical-action-service-linkout',
            'critical-action-chat-linkout',
            'cr-menu-button',
          ],
          item.getFocusRow().getFocusableElements().map(
              el => el.getAttribute('focus-type')));
    } finally {
      restoreFlags();
    }
  });

  test('Open chat click fires event and records metrics', async function() {
    const restoreFlags = overrideOpenChatFlags(true);
    try {
      const {item, rows} = await renderExpandedOpenChatItem();
      const chatBtn = rows[2]!.querySelector<HTMLElement>(
          '.critical-action-chat-linkout-button');
      assertTrue(!!chatBtn);

      const whenOpenChat = eventToPromise('open-critical-action-chat', item);
      chatBtn.click();
      const chatEvent = await whenOpenChat;
      assertEquals('webmcp-with-chat', chatEvent.detail.actionId);
      assertEquals(
          1, testProxy.actionMap['HistoryPage_CriticalActionOpenChat']);
      assertEquals(
          1,
          testProxy.histogramMap['HistoryPage.CriticalAction.OpenChatClick']!
              [CriticalActionType.kWebMcpTool]);
      // Open chat doesn't record the linkout click histogram.
      assertEquals(
          undefined,
          testProxy.histogramMap['HistoryPage.CriticalAction.Click']);
    } finally {
      restoreFlags();
    }
  });

  test('Open chat activates with Enter and Space', async function() {
    const restoreFlags = overrideOpenChatFlags(true);
    try {
      const {item, rows} = await renderExpandedOpenChatItem();
      const chatBtn = rows[0]!.querySelector<HTMLElement>(
          '.critical-action-chat-linkout-button');
      assertTrue(!!chatBtn);

      let whenOpenChat = eventToPromise('open-critical-action-chat', item);
      pressAndReleaseKeyOn(chatBtn, 13, [], 'Enter');
      let chatEvent = await whenOpenChat;
      assertEquals('action-with-chat', chatEvent.detail.actionId);

      whenOpenChat = eventToPromise('open-critical-action-chat', item);
      pressAndReleaseKeyOn(chatBtn, 32, [], ' ');
      chatEvent = await whenOpenChat;
      assertEquals('action-with-chat', chatEvent.detail.actionId);

      assertEquals(
          2, testProxy.actionMap['HistoryPage_CriticalActionOpenChat']);
    } finally {
      restoreFlags();
    }
  });

  test(
      'actor visit without critical actions has no expand button',
      async function() {
        loadTimeData.overrideValues({
          enableBrowsingHistoryActorIntegrationM1: true,
          isCriticalActionsEnabled: true,
        });

        const newResults = [...TEST_HISTORY_RESULTS];
        newResults[1]!.isActorVisit = true;
        newResults[1]!.criticalActions = [];
        element.addNewResults(newResults, false, true);
        await microtasksFinished();

        const items = element.shadowRoot.querySelectorAll('history-item');
        const expandBtn =
            items[1]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
        assertFalse(isVisible(expandBtn));
        const collapse =
            items[1]!.shadowRoot.querySelector<HTMLElement>('#collapse');
        assertFalse(isVisible(collapse));
      });

  test('non-actor visit with critical actions enabled', async function() {
    loadTimeData.overrideValues({
      enableBrowsingHistoryActorIntegrationM1: true,
      isCriticalActionsEnabled: true,
    });

    const newResults = [...TEST_HISTORY_RESULTS];
    newResults[0]!.isActorVisit = false;
    newResults[0]!.criticalActions = [];
    element.addNewResults(newResults, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    const expandBtn =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
    assertFalse(isVisible(expandBtn));
    const collapse =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#collapse');
    assertFalse(isVisible(collapse));
  });

  test(
      'non-actor visit with critical actions has expand button',
      async function() {
        loadTimeData.overrideValues({
          isCriticalActionsEnabled: true,
        });

        const newResults = [...TEST_HISTORY_RESULTS];
        newResults[0]!.isActorVisit = false;
        newResults[0]!.criticalActions = [
          {
            id: 'action-456',
            label: 'Password filled',
            tooltip: 'Saved passwords',
            serviceLinkoutUrl: 'chrome://password-manager',
            actionType: CriticalActionType.kCredentialAccess,
            canOpenChat: false,
            visitTime: new Date('2016-03-16T10:00:00'),
            isFirstInVisit: true,
          },
        ];
        element.addNewResults(newResults, false, true);
        await microtasksFinished();

        const items = element.shadowRoot.querySelectorAll('history-item');
        const expandBtn =
            items[0]!.shadowRoot.querySelector<HTMLElement>('#expand-button');
        assertTrue(isVisible(expandBtn));
        const collapse =
            items[0]!.shadowRoot.querySelector<HTMLElement>('#collapse');
        assertTrue(!!collapse);
        assertFalse(collapse.hasAttribute('opened'));

        expandBtn!.click();
        await microtasksFinished();
        assertTrue(collapse.hasAttribute('opened'));

        const actionRows =
            items[0]!.shadowRoot.querySelectorAll('.critical-action-row');
        assertEquals(1, actionRows.length);
      });

  // Shows browse or search results whose first entry has `criticalActions`,
  // with `readableTimestamp` set as history-list does, and returns that
  // entry's <history-item>. In browse results, the entry's latest visit is at
  // `latestVisitTime`: by default, the first action's visit time.
  async function showCriticalActions(
      isSearch: boolean, criticalActions: CriticalAction[],
      latestVisitTime: Date =
          criticalActions[0]!.visitTime): Promise<HistoryItemElement> {
    loadTimeData.overrideValues({isCriticalActionsEnabled: true});
    const results = (isSearch ? SEARCH_HISTORY_RESULTS : TEST_HISTORY_RESULTS)
                        .map(result => {
                          return {
                            ...result,
                            readableTimestamp: isSearch ? result.dateShort :
                                                          result.dateTimeOfDay,
                          };
                        });
    results[0] = {...results[0]!, isActorVisit: true, criticalActions};
    if (isSearch) {
      element.searchedTerm = 'google';
    } else {
      results[0].time = latestVisitTime.getTime();
      results[0].dateTimeOfDay = visitTimeText(latestVisitTime);
      results[0].readableTimestamp = visitTimeText(latestVisitTime);
    }
    element.addNewResults(results, false, true);
    await microtasksFinished();
    return element.shadowRoot.querySelector('history-item')!;
  }

  // Clicks the expand button and skips the row time's transition.
  async function clickExpandButton(item: HistoryItemElement) {
    item.shadowRoot.querySelector<HTMLElement>('#expand-button')!.click();
    await microtasksFinished();
    item.$.timeAccessed.getAnimations().forEach(
        animation => animation.finish());
  }

  [false, true].forEach(isSearch => {
    test(
        `expanded critical actions group by visit (search: ${isSearch})`,
        async function() {
          const firstVisitTime = new Date('2016-03-16T14:05:00');
          const secondVisitTime = new Date('2016-03-16T12:30:00');
          const item = await showCriticalActions(isSearch, [
            createCriticalAction({id: 'a1', visitTime: firstVisitTime}),
            createCriticalAction(
                {id: 'a2', visitTime: firstVisitTime, isFirstInVisit: false}),
            createCriticalAction({
              id: 'a3',
              serviceLinkoutUrl: 'chrome://downloads',
              actionType: CriticalActionType.kDownload,
              visitTime: secondVisitTime,
            }),
          ]);
          const iconLeft = item.$.icon.getBoundingClientRect().left;
          await clickExpandButton(item);

          // Browse results hide the entry's time and move the favicon into its
          // place. Search results keep it, since it shows the date.
          if (isSearch) {
            assertEquals(
                SEARCH_HISTORY_RESULTS[0]!.dateShort,
                item.$.timeAccessed.textContent.trim());
            assertEquals(iconLeft, item.$.icon.getBoundingClientRect().left);
          } else {
            assertFalse(isVisible(item.$.timeAccessed));
            assertTrue(item.$.icon.getBoundingClientRect().left < iconLeft);
          }

          // Each visit's time is shown once and describes each of its actions.
          const times =
              Array.from(item.shadowRoot.querySelectorAll<HTMLElement>(
                  '.critical-action-time'));
          assertDeepEquals(
              [
                ['critical-action-time-0', visitTimeText(firstVisitTime)],
                ['critical-action-time-1', visitTimeText(secondVisitTime)],
              ],
              times.map(time => [time.id, time.textContent.trim()]));
          const rows = Array.from(item.shadowRoot.querySelectorAll<HTMLElement>(
              '.critical-action-row'));
          const linkoutBtns =
              Array.from(item.shadowRoot.querySelectorAll<HTMLElement>(
                  '.critical-action-service-linkout-button'));
          assertDeepEquals(
              [
                'critical-action-label-0 critical-action-time-0',
                'critical-action-label-1 critical-action-time-0',
                'critical-action-label-2 critical-action-time-1',
              ],
              linkoutBtns.map(btn => btn.getAttribute('aria-describedby')));

          // All labels line up after the widest time, which isn't truncated,
          // even in locales with long times.
          times[1]!.textContent = '12:30 nachm. (long localized time)';
          const rowLefts = rows.map(row => row.getBoundingClientRect().left);
          assertDeepEquals(rows.map(() => rowLefts[0]), rowLefts);
          for (const time of times) {
            assertTrue(time.scrollWidth <= time.clientWidth);
          }

          // Clicking an action's linkout button in a later visit uses its flat
          // index.
          linkoutBtns[2]!.click();
          const [url, openInNewTab] =
              await testProxy.handler.whenCalled('navigateToUrl');
          assertEquals('chrome://downloads', url);
          assertTrue(openInNewTab);
          assertEquals(
              1,
              testProxy.histogramMap['HistoryPage.CriticalAction.Click']!
                  [CriticalActionType.kDownload]);

          // Collapsing shows the row's time again.
          await clickExpandButton(item);
          assertTrue(isVisible(item.$.timeAccessed));
          assertEquals(iconLeft, item.$.icon.getBoundingClientRect().left);
        });
  });

  ['ltr', 'rtl'].forEach(direction => {
    test(
        `critical action linkout buttons align with expand button (${
            direction})`,
        async function() {
          const previousDir = document.documentElement.dir;
          const restoreFlags = overrideOpenChatFlags(true);
          document.documentElement.dir = direction;
          try {
            const item = await showCriticalActions(/*isSearch=*/ false, [
              createCriticalAction({id: 'a1', label: 'Signed in with account'}),
              createCriticalAction({
                id: 'a2',
                label: 'A very long critical action label '.repeat(8),
                canOpenChat: true,
                isFirstInVisit: false,
              }),
            ]);
            await clickExpandButton(item);

            const expandBtn =
                item.shadowRoot.querySelector<HTMLElement>('#expand-button')!;
            const expandRect = expandBtn.getBoundingClientRect();
            assertTrue(expandRect.width > 0);
            const expandCenter = (expandRect.left + expandRect.right) / 2;

            const linkoutBtns =
                Array.from(item.shadowRoot.querySelectorAll<HTMLElement>(
                    '.critical-action-service-linkout-button'));
            assertEquals(2, linkoutBtns.length);
            for (const btn of linkoutBtns) {
              const rect = btn.getBoundingClientRect();
              const rowRect =
                  btn.closest('.critical-action-row')!.getBoundingClientRect();
              assertTrue(rect.width > 0);
              assertPx(expandCenter, (rect.left + rect.right) / 2, btn.id);
              assertPx(
                  (rowRect.top + rowRect.bottom) / 2,
                  (rect.top + rect.bottom) / 2, btn.id);
            }
          } finally {
            document.documentElement.dir = previousDir;
            restoreFlags();
          }
        });
  });

  // The action's visit is at 2:05 PM, and the latest visit has no actions.
  const latestVisitsWithoutActions = [
    {name: 'an hour later', latestVisitTime: new Date('2016-03-16T15:10:00')},
    {name: 'same minute', latestVisitTime: new Date('2016-03-16T14:05:20')},
  ];
  latestVisitsWithoutActions.forEach(({name, latestVisitTime}) => {
    test(
        'expanded critical actions list a latest visit without actions ' +
            `(${name})`,
        async function() {
          const actionVisitTime = new Date('2016-03-16T14:05:00');
          const item = await showCriticalActions(
              /*isSearch=*/ false,
              [createCriticalAction({visitTime: actionVisitTime})],
              latestVisitTime);
          await clickExpandButton(item);

          // The row's time is hidden, so the latest visit is listed first.
          assertDeepEquals(
              [
                ['critical-action-time-0', visitTimeText(latestVisitTime)],
                ['critical-action-time-1', visitTimeText(actionVisitTime)],
              ],
              Array.from(
                  item.shadowRoot.querySelectorAll<HTMLElement>(
                      '.critical-action-time'),
                  time => [time.id, time.textContent.trim()]));
          const noActions = item.shadowRoot.querySelector<HTMLElement>(
              '.critical-action-no-actions')!;
          assertEquals(
              loadTimeData.getString('criticalActionNoActionsLogged'),
              noActions.textContent.trim());
          assertFalse(noActions.hasAttribute('focus-row-control'));
          assertEquals(
              'critical-action-time-0',
              noActions.getAttribute('aria-describedby'));
          assertEquals(
              'critical-action-label-0 critical-action-time-1',
              item.shadowRoot
                  .querySelector('.critical-action-service-linkout-button')!
                  .getAttribute('aria-describedby'));
        });
  });

  test('day card collapse disabled by default', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryCollapsibleDayCardsEnabled: false,
    });
    element.addNewResults(TEST_HISTORY_RESULTS, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);
    assertEquals(
        null, items[0]!.shadowRoot.querySelector('#cardCollapseButton'));

    const dateAccessed =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#date-accessed')!;
    dateAccessed.click();
    await microtasksFinished();

    assertFalse(items[0]!.isCardCollapsed);
    assertTrue(isVisible(items[1]!));
  });

  test('collapse and expand day card', async function() {
    loadTimeData.overrideValues({
      isBrowsingHistoryCollapsibleDayCardsEnabled: true,
    });
    element.addNewResults(TEST_HISTORY_RESULTS, false, true);
    await microtasksFinished();

    const items = element.shadowRoot.querySelectorAll('history-item');
    assertEquals(TEST_HISTORY_RESULTS.length, items.length);

    assertTrue(items[0]!.isCardStart);
    assertFalse(items[0]!.isCardEnd);
    assertFalse(items[0]!.isCardCollapsed);
    assertTrue(items[4]!.isCardEnd);

    const dateAccessed =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#date-accessed')!;
    assertEquals('true', dateAccessed.getAttribute('aria-expanded'));
    const collapseBtn = items[0]!.shadowRoot.querySelector<HTMLElement>(
        '#cardCollapseButton')!;
    assertTrue(!!collapseBtn);
    assertEquals(
        'cr:keyboard-arrow-up', collapseBtn.getAttribute('iron-icon'));
    const cardCollapse =
        items[0]!.shadowRoot.querySelector<HTMLElement>('#card-collapse')!;
    assertTrue(cardCollapse.hasAttribute('opened'));
    assertTrue(isVisible(items[1]!));
    assertTrue(isVisible(items[4]!));

    // Collapse the 2016-03-16 card via the header collapse button.
    collapseBtn.click();
    await microtasksFinished();

    assertTrue(items[0]!.isCardCollapsed);
    assertTrue(items[0]!.isCardEnd);
    assertEquals('false', dateAccessed.getAttribute('aria-expanded'));
    assertEquals(
        'cr:keyboard-arrow-down', collapseBtn.getAttribute('iron-icon'));
    assertFalse(cardCollapse.hasAttribute('opened'));
    assertFalse(isVisible(
        items[0]!.shadowRoot.querySelector<HTMLElement>('#item-container')));
    assertFalse(isVisible(items[1]!));
    assertFalse(isVisible(items[2]!));
    assertFalse(isVisible(items[3]!));
    assertFalse(isVisible(items[4]!));

    // The 2016-03-15 card remains visible and expanded.
    assertFalse(items[5]!.isCardCollapsed);
    assertTrue(isVisible(items[5]!));

    // Re-expand the 2016-03-16 card by clicking the card header.
    dateAccessed.click();
    await microtasksFinished();

    assertFalse(items[0]!.isCardCollapsed);
    assertFalse(items[0]!.isCardEnd);
    assertTrue(items[4]!.isCardEnd);
    assertEquals('true', dateAccessed.getAttribute('aria-expanded'));
    assertEquals(
        'cr:keyboard-arrow-up', collapseBtn.getAttribute('iron-icon'));
    assertTrue(cardCollapse.hasAttribute('opened'));
    assertTrue(isVisible(items[1]!));
    assertTrue(isVisible(items[4]!));
  });
});
