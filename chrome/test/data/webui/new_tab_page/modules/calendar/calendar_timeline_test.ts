// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CalendarTimelineElement} from 'chrome://new-tab-page/lazy_load.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

import {createEvent, toTime} from './test_support.js';

function shortWeekday(date: Date): string {
  return Intl.DateTimeFormat(undefined, {weekday: 'short'}).format(date);
}

function assertNearPercent(expected: number, actualCssValue: string) {
  assertTrue(
      actualCssValue.endsWith('%'),
      `Expected percentage CSS value, got "${actualCssValue}"`);
  const actual = Number.parseFloat(actualCssValue);
  assertTrue(
      Math.abs(actual - expected) < 0.01,
      `Expected ${expected}%, got ${actual}%`);
}

function flushAnimationFrame(): Promise<void> {
  return new Promise(resolve => requestAnimationFrame(() => resolve()));
}

suite('NewTabPageModulesCalendarTimelineTest', () => {
  let element: CalendarTimelineElement;
  let windowProxy: TestMock<WindowProxy>;

  function getLabels(): HTMLElement[] {
    return Array.from(element.$.labels.querySelectorAll<HTMLElement>('.label'));
  }

  function getLabelTexts(): string[] {
    return getLabels()
        .filter(el => isVisible(el))
        .map(el => el.textContent.trim());
  }

  function getEventBlocks(): HTMLElement[] {
    return Array.from(
        element.$.track.querySelectorAll<HTMLElement>('.event-block'));
  }

  function getDayDividers(): HTMLElement[] {
    return Array.from(
        element.$.track.querySelectorAll<HTMLElement>('.day-divider'));
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    windowProxy = installMock(WindowProxy);
  });

  test('renders rolling 9-hour window starting 1 hour before now', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    assertTrue(element instanceof CalendarTimelineElement);
    document.body.append(element);
    await microtasksFinished();

    assertTrue(isVisible(element));
    assertDeepEquals(['10', '12', '2', '4', '6'], getLabelTexts());
    assertEquals(0, getDayDividers().length);

    const labels = getLabels();
    assertFalse(labels[0]!.hasAttribute('edge-start'));
    assertTrue(labels[labels.length - 1]!.hasAttribute('edge-end'));

    const nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertNearPercent(
        (1.25 / 9) * 100, nowLine.style.getPropertyValue('--now-position'));
  });

  test(
      'aligns start tick to edge when window starts on even hour', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T11:15:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    document.body.append(element);
    await microtasksFinished();

    assertDeepEquals(['10', '12', '2', '4', '6'], getLabelTexts());
    const labels = getLabels();
    assertTrue(labels[0]!.hasAttribute('edge-start'));
    assertFalse(labels[labels.length - 1]!.hasAttribute('edge-end'));
    assertNearPercent(0, labels[0]!.style.getPropertyValue('--label-position'));
    assertNearPercent(
        (8 / 9) * 100,
        labels[labels.length - 1]!.style.getPropertyValue('--label-position'));

    const nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertNearPercent(
        (1.25 / 9) * 100, nowLine.style.getPropertyValue('--now-position'));
  });

  test('expands timeline by 8 hours per column with day markers', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());
    const tue = shortWeekday(new Date('2024-07-02T00:00:00'));

    element = document.createElement('ntp-calendar-timeline');
    document.body.append(element);

    // 2x1: 17 hours (Mon 9:00 AM - Tue 2:00 AM).
    element.colSpan = 2;
    await microtasksFinished();
    assertDeepEquals(
        ['10', '12', '2', '4', '6', '8', '10', tue, '2'], getLabelTexts());
    let dividers = getDayDividers();
    assertEquals(1, dividers.length);
    assertNearPercent(
        (15 / 17) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));
    assertTrue(getLabels()[7]!.hasAttribute('day-boundary'));

    // 3x1: 25 hours (Mon 9:00 AM - Tue 10:00 AM).
    element.colSpan = 3;
    await microtasksFinished();
    assertDeepEquals(
        ['10', '12', '2', '4', '6', '8', '10', tue, '2', '4', '6', '8', '10'],
        getLabelTexts());
    dividers = getDayDividers();
    assertEquals(1, dividers.length);
    assertNearPercent(
        (15 / 25) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));

    // 4x1: 33 hours (Mon 9:00 AM - Tue 6:00 PM).
    element.colSpan = 4;
    await microtasksFinished();
    assertDeepEquals(
        [
          '10', '12', '2', '4', '6', '8', '10', tue, '2', '4', '6', '8', '10',
          '12', '2', '4', '6',
        ],
        getLabelTexts());
    dividers = getDayDividers();
    assertEquals(1, dividers.length);
    assertNearPercent(
        (15 / 33) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));
  });

  test('expands live when --widget-col-span and width change', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());
    const tue = shortWeekday(new Date('2024-07-02T00:00:00'));

    const container = document.createElement('div');
    container.style.width = '280px';
    container.style.setProperty('--widget-col-span', '1');

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      createEvent(0, {
        title: 'Today Sync',
        startTime: toTime(new Date('2024-07-01T10:30:00')),
        endTime: toTime(new Date('2024-07-01T11:00:00')),
      }),
      createEvent(1, {
        title: 'Tomorrow Crit',
        startTime: toTime(new Date('2024-07-02T09:00:00')),
        endTime: toTime(new Date('2024-07-02T09:30:00')),
      }),
    ];
    container.append(element);
    document.body.append(container);
    await microtasksFinished();

    assertDeepEquals(['10', '12', '2', '4', '6'], getLabelTexts());
    assertEquals(1, getEventBlocks().length);
    assertTrue((getEventBlocks()[0]!.getAttribute('aria-label') ??
                '').startsWith('Today Sync'));

    container.style.setProperty('--widget-col-span', '3');
    container.style.width = '920px';
    await flushAnimationFrame();
    await flushAnimationFrame();
    await microtasksFinished();

    assertDeepEquals(
        ['10', '12', '2', '4', '6', '8', '10', tue, '2', '4', '6', '8', '10'],
        getLabelTexts());
    assertEquals(1, getDayDividers().length);
    const blocks = getEventBlocks();
    assertEquals(2, blocks.length);
    assertTrue(
        (blocks[0]!.getAttribute('aria-label') ?? '').startsWith('Today Sync'));
    assertTrue((blocks[1]!.getAttribute('aria-label') ??
                '').startsWith('Tomorrow Crit'));
  });

  test('renders past, expanded, and upcoming event blocks', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      createEvent(0, {
        title: 'Past Sync',
        startTime: toTime(new Date('2024-07-01T09:00:00')),
        endTime: toTime(new Date('2024-07-01T09:30:00')),
      }),
      createEvent(1, {
        title: 'Project Leads',
        startTime: toTime(new Date('2024-07-01T10:30:00')),
        endTime: toTime(new Date('2024-07-01T11:30:00')),
      }),
      createEvent(2, {
        title: 'Design Review',
        startTime: toTime(new Date('2024-07-01T13:00:00')),
        endTime: toTime(new Date('2024-07-01T14:00:00')),
      }),
    ];
    element.expandedEventIndex = 1;
    document.body.append(element);
    await microtasksFinished();

    const blocks = getEventBlocks();
    assertEquals(3, blocks.length);

    // Past event: 9:00-9:30 in 9:00-18:00 -> 0%, 0.5/9.
    assertTrue(
        (blocks[0]!.getAttribute('aria-label') ?? '').startsWith('Past Sync'));
    assertNearPercent(0, blocks[0]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (0.5 / 9) * 100, blocks[0]!.style.getPropertyValue('--event-width'));
    assertTrue(blocks[0]!.hasAttribute('past'));
    assertFalse(blocks[0]!.hasAttribute('expanded'));

    // Expanded event: 10:30-11:30 -> 1.5/9, 1/9.
    assertTrue((blocks[1]!.getAttribute('aria-label') ??
                '').startsWith('Project Leads'));
    assertNearPercent(
        (1.5 / 9) * 100, blocks[1]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (1 / 9) * 100, blocks[1]!.style.getPropertyValue('--event-width'));
    assertTrue(blocks[1]!.hasAttribute('expanded'));
    assertFalse(blocks[1]!.hasAttribute('past'));

    // Upcoming event: 13:00-14:00 -> 4/9, 1/9.
    assertTrue((blocks[2]!.getAttribute('aria-label') ??
                '').startsWith('Design Review'));
    assertNearPercent(
        (4 / 9) * 100, blocks[2]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (1 / 9) * 100, blocks[2]!.style.getPropertyValue('--event-width'));
    assertFalse(blocks[2]!.hasAttribute('expanded'));
    assertFalse(blocks[2]!.hasAttribute('past'));
  });

  test('clips overlapping events and skips out-of-window events', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:00:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      // Completely before 9am: skipped.
      createEvent(0, {
        title: 'Early',
        startTime: toTime(new Date('2024-07-01T07:00:00')),
        endTime: toTime(new Date('2024-07-01T08:30:00')),
      }),
      // Overlaps left edge: clipped to 9:00-10:00 -> 0%, 1/9.
      createEvent(1, {
        title: 'Left Overlap',
        startTime: toTime(new Date('2024-07-01T08:00:00')),
        endTime: toTime(new Date('2024-07-01T10:00:00')),
      }),
      // Overlaps right edge: clipped to 17:00-18:00 -> 8/9, 1/9.
      createEvent(2, {
        title: 'Right Overlap',
        startTime: toTime(new Date('2024-07-01T17:00:00')),
        endTime: toTime(new Date('2024-07-01T19:00:00')),
      }),
      // Completely after 6pm: skipped.
      createEvent(3, {
        title: 'Late',
        startTime: toTime(new Date('2024-07-01T18:00:00')),
        endTime: toTime(new Date('2024-07-01T19:00:00')),
      }),
    ];
    document.body.append(element);
    await microtasksFinished();

    const blocks = getEventBlocks();
    assertEquals(2, blocks.length);

    assertTrue((blocks[0]!.getAttribute('aria-label') ??
                '').startsWith('Left Overlap'));
    assertNearPercent(0, blocks[0]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (1 / 9) * 100, blocks[0]!.style.getPropertyValue('--event-width'));

    assertTrue((blocks[1]!.getAttribute('aria-label') ??
                '').startsWith('Right Overlap'));
    assertNearPercent(
        (8 / 9) * 100, blocks[1]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (1 / 9) * 100, blocks[1]!.style.getPropertyValue('--event-width'));
  });

  test(
      'renders midnight crossing on 1x1 and two midnights on 4x1', async () => {
    // 12:30 AM Monday -> window Sun 11:00 PM - Mon 8:00 AM.
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T00:30:00')).valueOf());
    const mon = shortWeekday(new Date('2024-07-01T00:00:00'));

    element = document.createElement('ntp-calendar-timeline');
    document.body.append(element);
    await microtasksFinished();

    assertDeepEquals([mon, '2', '4', '6', '8'], getLabelTexts());
    assertTrue(getLabels()[0]!.hasAttribute('day-boundary'));
    let dividers = getDayDividers();
    assertEquals(1, dividers.length);
    assertNearPercent(
        (1 / 9) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));

    // 10:30 PM Monday at 4x1 -> window Mon 9:00 PM - Wed 6:00 AM (2 midnights).
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T22:30:00')).valueOf());
    const tue = shortWeekday(new Date('2024-07-02T00:00:00'));
    const wed = shortWeekday(new Date('2024-07-03T00:00:00'));
    element.colSpan = 4;
    await microtasksFinished();

    const texts = getLabelTexts();
    assertTrue(texts.includes(tue));
    assertTrue(texts.includes(wed));
    dividers = getDayDividers();
    assertEquals(2, dividers.length);
    assertNearPercent(
        (3 / 33) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));
    assertNearPercent(
        (27 / 33) * 100,
        dividers[1]!.style.getPropertyValue('--divider-position'));
  });

  test('aligns window to local wall-clock hours on DST days', async () => {
    // US spring-forward day (2:00 AM -> 3:00 AM): 11:00 AM yields 10:00-19:00
    // with now at 1/9.
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-03-10T11:00:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      createEvent(0, {
        title: 'Midday Sync',
        startTime: toTime(new Date('2024-03-10T11:00:00')),
        endTime: toTime(new Date('2024-03-10T12:00:00')),
      }),
    ];
    document.body.append(element);
    await microtasksFinished();

    assertDeepEquals(['10', '12', '2', '4', '6'], getLabelTexts());
    let nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertNearPercent(
        (1 / 9) * 100, nowLine.style.getPropertyValue('--now-position'));

    const blocks = getEventBlocks();
    assertEquals(1, blocks.length);
    assertNearPercent(
        (1 / 9) * 100, blocks[0]!.style.getPropertyValue('--event-left'));
    assertNearPercent(
        (1 / 9) * 100, blocks[0]!.style.getPropertyValue('--event-width'));

    // US fall-back day (2:00 AM repeated): 23:30 local yields Nov 3 22:00 to
    // Nov 4 07:00 with now at 1.5/9 and midnight divider at 2/9.
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-11-03T23:30:00')).valueOf());
    const mon = shortWeekday(new Date('2024-11-04T00:00:00'));
    element.events = [];
    await microtasksFinished();

    assertDeepEquals(['10', mon, '2', '4', '6'], getLabelTexts());
    nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertNearPercent(
        (1.5 / 9) * 100, nowLine.style.getPropertyValue('--now-position'));
    const dividers = getDayDividers();
    assertEquals(1, dividers.length);
    assertNearPercent(
        (2 / 9) * 100,
        dividers[0]!.style.getPropertyValue('--divider-position'));
  });

  test('aligns visible labels to exact tick positions', async () => {
    const container = document.createElement('div');
    container.style.width = '400px';
    element = document.createElement('ntp-calendar-timeline');
    container.append(element);
    document.body.append(container);

    // Reserve top clearance inside :host for the 8px #nowLine dot (top: -4px).
    assertEquals('4px', getComputedStyle(element).paddingTop);

    // Test both odd start hour (edge-end tick) and even start hour
    // (edge-start).
    for (const timeStr of ['2024-07-01T10:15:00', '2024-07-01T11:15:00']) {
      windowProxy.setResultFor(
          'currentTimeMs', (new Date(timeStr)).valueOf());
      element.events = [];
      await microtasksFinished();

      const trackRect = element.$.track.getBoundingClientRect();
      for (const label of getLabels()) {
        const percent = Number.parseFloat(
            label.style.getPropertyValue('--label-position'));
        const rect = label.getBoundingClientRect();
        if (label.hasAttribute('edge-start')) {
          assertTrue(Math.abs(rect.left - trackRect.left) <= 1);
        } else if (label.hasAttribute('edge-end')) {
          assertTrue(Math.abs(rect.right - trackRect.right) <= 1);
        } else {
          const expectedCenter =
              trackRect.left + (trackRect.width * percent) / 100;
          const actualCenter = (rect.left + rect.right) / 2;
          assertTrue(Math.abs(actualCenter - expectedCenter) <= 1);
        }
      }
    }
  });

  test(
      'splits overlapping events into lanes while keeping standalone full',
      async () => {
        windowProxy.setResultFor(
            'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

        element = document.createElement('ntp-calendar-timeline');
        element.events = [
          // Two overlapping hero meetings at 10:30 -> 2 lanes, both expanded.
          createEvent(0, {
            title: 'Hero A',
            startTime: toTime(new Date('2024-07-01T10:30:00')),
            endTime: toTime(new Date('2024-07-01T11:00:00')),
          }),
          createEvent(1, {
            title: 'Hero B',
            startTime: toTime(new Date('2024-07-01T10:30:00')),
            endTime: toTime(new Date('2024-07-01T11:00:00')),
          }),
          // Three mutually overlapping events -> 3 lanes.
          createEvent(2, {
            title: 'Mid A',
            startTime: toTime(new Date('2024-07-01T12:30:00')),
            endTime: toTime(new Date('2024-07-01T14:00:00')),
          }),
          createEvent(3, {
            title: 'Mid B',
            startTime: toTime(new Date('2024-07-01T13:00:00')),
            endTime: toTime(new Date('2024-07-01T13:30:00')),
          }),
          createEvent(4, {
            title: 'Mid C',
            startTime: toTime(new Date('2024-07-01T13:00:00')),
            endTime: toTime(new Date('2024-07-01T14:00:00')),
          }),
          // Immediately following non-overlapping event -> 1 full-height lane.
          createEvent(5, {
            title: 'Solo',
            startTime: toTime(new Date('2024-07-01T14:00:00')),
            endTime: toTime(new Date('2024-07-01T14:30:00')),
          }),
        ];
        element.expandedEventIndex = 0;
        element.doubleBookedIndices = [1];
        document.body.append(element);
        await microtasksFinished();

        const blocks = getEventBlocks();
        assertEquals(6, blocks.length);

        assertTrue(blocks[0]!.hasAttribute('expanded'));
        assertTrue(blocks[1]!.hasAttribute('expanded'));
        assertEquals('0', blocks[0]!.style.getPropertyValue('--lane-index'));
        assertEquals('2', blocks[0]!.style.getPropertyValue('--lane-count'));
        assertEquals('1', blocks[1]!.style.getPropertyValue('--lane-index'));
        assertEquals('2', blocks[1]!.style.getPropertyValue('--lane-count'));
        assertTrue(
            blocks[0]!.getBoundingClientRect().bottom <=
            blocks[1]!.getBoundingClientRect().top);

        assertEquals('0', blocks[2]!.style.getPropertyValue('--lane-index'));
        assertEquals('3', blocks[2]!.style.getPropertyValue('--lane-count'));
        assertEquals('1', blocks[3]!.style.getPropertyValue('--lane-index'));
        assertEquals('3', blocks[3]!.style.getPropertyValue('--lane-count'));
        assertEquals('2', blocks[4]!.style.getPropertyValue('--lane-index'));
        assertEquals('3', blocks[4]!.style.getPropertyValue('--lane-count'));

        assertEquals('0', blocks[5]!.style.getPropertyValue('--lane-index'));
        assertEquals('1', blocks[5]!.style.getPropertyValue('--lane-count'));
        assertTrue(
            blocks[5]!.getBoundingClientRect().height >
            blocks[0]!.getBoundingClientRect().height);

        // Reuses freed lane when a third event starts after the first ends.
        element.events = [
          createEvent(0, {
            title: 'First',
            startTime: toTime(new Date('2024-07-01T13:00:00')),
            endTime: toTime(new Date('2024-07-01T13:30:00')),
          }),
          createEvent(1, {
            title: 'Long',
            startTime: toTime(new Date('2024-07-01T13:00:00')),
            endTime: toTime(new Date('2024-07-01T14:00:00')),
          }),
          createEvent(2, {
            title: 'Second',
            startTime: toTime(new Date('2024-07-01T13:30:00')),
            endTime: toTime(new Date('2024-07-01T14:00:00')),
          }),
        ];
        element.expandedEventIndex = -1;
        element.doubleBookedIndices = [];
        await microtasksFinished();

        const reusedBlocks = getEventBlocks();
        assertEquals(3, reusedBlocks.length);
        assertEquals(
            '0', reusedBlocks[0]!.style.getPropertyValue('--lane-index'));
        assertEquals(
            '2', reusedBlocks[0]!.style.getPropertyValue('--lane-count'));
        assertEquals(
            '1', reusedBlocks[1]!.style.getPropertyValue('--lane-index'));
        assertEquals(
            '2', reusedBlocks[1]!.style.getPropertyValue('--lane-count'));
        assertEquals(
            '0', reusedBlocks[2]!.style.getPropertyValue('--lane-index'));
        assertEquals(
            '2', reusedBlocks[2]!.style.getPropertyValue('--lane-count'));
      });

  test('shows event label popover on hover and hides on leave', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

    const start = new Date('2024-07-01T10:30:00');
    const end = new Date('2024-07-01T11:30:00');
    const expectedRange = Intl.DateTimeFormat(undefined, {timeStyle: 'short'})
                              .formatRange(start, end);

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      createEvent(0, {
        title: 'Project Leads Sync',
        startTime: toTime(start),
        endTime: toTime(end),
      }),
    ];
    document.body.append(element);
    await microtasksFinished();

    const block = getEventBlocks()[0]!;
    assertEquals('img', block.getAttribute('role'));
    assertFalse(block.hasAttribute('title'));
    assertFalse(element.$.hoverLabel.matches(':popover-open'));

    block.dispatchEvent(new PointerEvent('pointerenter', {bubbles: false}));
    await microtasksFinished();

    assertTrue(element.$.hoverLabel.matches(':popover-open'));
    assertEquals(
        'Project Leads Sync',
        element.$.hoverLabel.querySelector(
                                '#hoverLabelTitle')!.textContent.trim());
    assertEquals(
        expectedRange,
        element.$.hoverLabel.querySelector(
                                '#hoverLabelTime')!.textContent.trim());

    block.dispatchEvent(new PointerEvent('pointerleave', {bubbles: false}));
    await microtasksFinished();
    assertFalse(element.$.hoverLabel.matches(':popover-open'));
  });

  test(
      'stops pointerdown propagation so timeline does not start drag',
      async () => {
        windowProxy.setResultFor(
            'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

        const card = document.createElement('div');
        card.style.cursor = 'grab';
        let parentPointerdownCount = 0;
        card.addEventListener('pointerdown', () => {
          parentPointerdownCount++;
        });

        element = document.createElement('ntp-calendar-timeline');
        element.events = [
          createEvent(0, {
            title: 'Sync',
            startTime: toTime(new Date('2024-07-01T10:30:00')),
            endTime: toTime(new Date('2024-07-01T11:00:00')),
          }),
        ];
        card.append(element);
        document.body.append(card);
        await microtasksFinished();

        assertEquals('default', getComputedStyle(element).cursor);

        const block = getEventBlocks()[0]!;
        for (const target of [element.$.track, block, element.$.labels]) {
          target.dispatchEvent(
              new PointerEvent('pointerdown', {bubbles: true, composed: true}));
        }
        assertEquals(0, parentPointerdownCount);
      });
});
