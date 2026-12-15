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

suite('NewTabPageModulesCalendarTimelineTest', () => {
  let element: CalendarTimelineElement;
  let windowProxy: TestMock<WindowProxy>;

  function getLabelTexts(): string[] {
    return Array.from(element.$.labels.querySelectorAll('.label'))
        .filter(el => isVisible(el))
        .map(el => el.textContent.trim());
  }

  function getEventBlocks(): HTMLElement[] {
    return Array.from(
        element.$.track.querySelectorAll<HTMLElement>('.event-block'));
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    windowProxy = installMock(WindowProxy);
  });

  test('renders default 9am to 5pm labels and now line', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T11:00:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    assertTrue(element instanceof CalendarTimelineElement);
    document.body.append(element);
    await microtasksFinished();

    assertTrue(isVisible(element));
    assertDeepEquals(['9', '11', '1', '3', '5'], getLabelTexts());

    const nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertEquals('25%', nowLine.style.getPropertyValue('--now-position'));
  });

  test('shifts window earlier before 9am', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T07:30:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    document.body.append(element);
    await microtasksFinished();

    assertDeepEquals(['7', '9', '11', '1', '3'], getLabelTexts());

    const nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertEquals('6.25%', nowLine.style.getPropertyValue('--now-position'));
  });

  test('shifts window later after 5pm', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T18:30:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    document.body.append(element);
    await microtasksFinished();

    assertDeepEquals(['12', '2', '4', '6', '8'], getLabelTexts());

    const nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertEquals('81.25%', nowLine.style.getPropertyValue('--now-position'));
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

    // Past event: 9:00-9:30 -> 0%, 6.25%.
    assertEquals('Past Sync', blocks[0]!.title);
    assertEquals('0%', blocks[0]!.style.getPropertyValue('--event-left'));
    assertEquals('6.25%', blocks[0]!.style.getPropertyValue('--event-width'));
    assertTrue(blocks[0]!.hasAttribute('past'));
    assertFalse(blocks[0]!.hasAttribute('expanded'));

    // Expanded event: 10:30-11:30 -> 18.75%, 12.5%.
    assertEquals('Project Leads', blocks[1]!.title);
    assertEquals('18.75%', blocks[1]!.style.getPropertyValue('--event-left'));
    assertEquals('12.5%', blocks[1]!.style.getPropertyValue('--event-width'));
    assertTrue(blocks[1]!.hasAttribute('expanded'));
    assertFalse(blocks[1]!.hasAttribute('past'));

    // Upcoming event: 13:00-14:00 -> 50%, 12.5%.
    assertEquals('Design Review', blocks[2]!.title);
    assertEquals('50%', blocks[2]!.style.getPropertyValue('--event-left'));
    assertEquals('12.5%', blocks[2]!.style.getPropertyValue('--event-width'));
    assertFalse(blocks[2]!.hasAttribute('expanded'));
    assertFalse(blocks[2]!.hasAttribute('past'));
  });

  test('clips overlapping events and skips out-of-window events', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T11:00:00')).valueOf());

    element = document.createElement('ntp-calendar-timeline');
    element.events = [
      // Completely before 9am: skipped.
      createEvent(0, {
        title: 'Early',
        startTime: toTime(new Date('2024-07-01T07:00:00')),
        endTime: toTime(new Date('2024-07-01T08:30:00')),
      }),
      // Overlaps left edge: clipped to 9:00-10:00 -> 0%, 12.5%.
      createEvent(1, {
        title: 'Left Overlap',
        startTime: toTime(new Date('2024-07-01T08:00:00')),
        endTime: toTime(new Date('2024-07-01T10:00:00')),
      }),
      // Overlaps right edge: clipped to 16:00-17:00 -> 87.5%, 12.5%.
      createEvent(2, {
        title: 'Right Overlap',
        startTime: toTime(new Date('2024-07-01T16:00:00')),
        endTime: toTime(new Date('2024-07-01T18:00:00')),
      }),
      // Completely after 5pm: skipped.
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

    assertEquals('Left Overlap', blocks[0]!.title);
    assertEquals('0%', blocks[0]!.style.getPropertyValue('--event-left'));
    assertEquals('12.5%', blocks[0]!.style.getPropertyValue('--event-width'));

    assertEquals('Right Overlap', blocks[1]!.title);
    assertEquals('87.5%', blocks[1]!.style.getPropertyValue('--event-left'));
    assertEquals('12.5%', blocks[1]!.style.getPropertyValue('--event-width'));
  });

  test('aligns window to local wall-clock hours on DST days', async () => {
    // US spring-forward day (2:00 AM -> 3:00 AM): 11:00 AM should still be at
    // 25% of the 9 AM-5 PM window.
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

    assertDeepEquals(['9', '11', '1', '3', '5'], getLabelTexts());
    let nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertEquals('25%', nowLine.style.getPropertyValue('--now-position'));

    const blocks = getEventBlocks();
    assertEquals(1, blocks.length);
    assertEquals('25%', blocks[0]!.style.getPropertyValue('--event-left'));
    assertEquals('12.5%', blocks[0]!.style.getPropertyValue('--event-width'));

    // US fall-back day (2:00 AM repeated): 23:30 local should remain inside the
    // 16:00-24:00 window so #nowLine stays visible at 93.75%.
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-11-03T23:30:00')).valueOf());
    element.events = [];
    await microtasksFinished();

    assertDeepEquals(['4', '6', '8', '10', '12'], getLabelTexts());
    nowLine = element.$.track.querySelector<HTMLElement>('#nowLine');
    assertTrue(!!nowLine);
    assertEquals('93.75%', nowLine.style.getPropertyValue('--now-position'));
  });

  test('shows hourly labels when format is wide', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T11:00:00')).valueOf());

    const container = document.createElement('div');
    container.setAttribute('format', 'narrow');
    element = document.createElement('ntp-calendar-timeline');
    container.append(element);
    document.body.append(container);
    await microtasksFinished();

    assertDeepEquals(['9', '11', '1', '3', '5'], getLabelTexts());

    container.setAttribute('format', 'wide');
    await microtasksFinished();

    assertDeepEquals(
        ['9', '10', '11', '12', '1', '2', '3', '4', '5'], getLabelTexts());
  });

  test('aligns visible labels to exact hour tick positions', async () => {
    windowProxy.setResultFor(
        'currentTimeMs', (new Date('2024-07-01T11:00:00')).valueOf());

    const container = document.createElement('div');
    container.style.width = '400px';
    container.setAttribute('format', 'wide');
    element = document.createElement('ntp-calendar-timeline');
    container.append(element);
    document.body.append(container);
    await microtasksFinished();

    const trackRect = element.$.track.getBoundingClientRect();
    // Reserve top clearance inside :host for the 8px #nowLine dot (top: -4px).
    assertEquals('4px', getComputedStyle(element).paddingTop);

    const labels = Array.from(
        element.$.labels.querySelectorAll<HTMLElement>('.label'));
    assertEquals(9, labels.length);
    for (const format of ['narrow', 'wide']) {
      container.setAttribute('format', format);
      await microtasksFinished();
      labels.forEach((label, index) => {
        const expectedPercent = (index / (labels.length - 1)) * 100;
        assertEquals(
            `${expectedPercent}%`,
            label.style.getPropertyValue('--label-position'));
        if (!isVisible(label)) {
          return;
        }
        const rect = label.getBoundingClientRect();
        if (index === 0) {
          assertTrue(Math.abs(rect.left - trackRect.left) <= 1);
        } else if (index === labels.length - 1) {
          assertTrue(Math.abs(rect.right - trackRect.right) <= 1);
        } else {
          const expectedCenter =
              trackRect.left + (trackRect.width * expectedPercent) / 100;
          const actualCenter = (rect.left + rect.right) / 2;
          assertTrue(Math.abs(actualCenter - expectedCenter) <= 1);
        }
      });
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
});
