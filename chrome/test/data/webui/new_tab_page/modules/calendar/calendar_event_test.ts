// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CalendarEventElement} from 'chrome://new-tab-page/lazy_load.js';
import {CalendarAction} from 'chrome://new-tab-page/lazy_load.js';
import {$$, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

import {createAttachments, createEvent, toTime} from './test_support.js';

// Microseconds between windows and unix epoch.
const kWindowsToUnixEpochOffset: bigint = 11644473600000000n;

suite('NewTabPageModulesCalendarEventTest', () => {
  let element: CalendarEventElement;
  let windowProxy: TestMock<WindowProxy>;

  const startTime = (new Date('2024-07-01T03:00:00')).valueOf();

  setup(async () => {
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('currentTimeMs', startTime);
    loadTimeData.overrideValues({widgetPlatformEnabled: false});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.width = '300px';
    element = document.createElement('ntp-calendar-event');
    element.event = createEvent(1);
    element.expanded = false;
    document.body.append(element);
    await microtasksFinished();
  });

  suite('general', () => {
    test('event is visible', async () => {
      // Create a test startTime and turn it into microseconds from
      // Windows epoch.
      const startTime = (new Date('02 Feb 2024 03:04')).valueOf();
      const convertedStartTime =
          (BigInt(startTime) * 1000n) + kWindowsToUnixEpochOffset;

      element.event =
          createEvent(1, {startTime: {internalValue: convertedStartTime}});
      await microtasksFinished();

      // Assert.
      assertTrue(isVisible(element));
      assertTrue(isVisible(element.$.title));
      assertTrue(isVisible(element.$.startTime));
      assertEquals(element.$.title.textContent, 'Test Event 1');
      assertEquals(element.$.startTime.textContent, '3:04am');
      assertEquals(element.$.header.href, element.event.url);
    });

    test('time status hidden if not expanded', async () => {
      const startTimeFromUnixEpoch =
          (BigInt(startTime) * 1000n) + kWindowsToUnixEpochOffset;

      element.event =
          createEvent(1, {startTime: {internalValue: startTimeFromUnixEpoch}});
      await microtasksFinished();

      // Assert.
      assertFalse(isVisible(element.$.timeStatus));
      assertEquals('', element.$.timeStatus.textContent.trim());
    });

    test('time status displays correctly', async () => {
      let startTimeFromUnixEpoch =
          (BigInt(startTime) * 1000n) + kWindowsToUnixEpochOffset;

      element.event =
          createEvent(1, {startTime: {internalValue: startTimeFromUnixEpoch}});
      element.expanded = true;
      await microtasksFinished();

      assertTrue(isVisible(element.$.timeStatus));
      assertEquals(element.$.timeStatus.innerText, 'In Progress');

      // Make the event 5 minutes in the future.
      startTimeFromUnixEpoch += (1000000n * 60n * 5n);
      element.event =
          createEvent(1, {startTime: {internalValue: startTimeFromUnixEpoch}});
      await microtasksFinished();

      assertEquals(element.$.timeStatus.innerText, 'In 5 min');

      // Make the event 1 hour in the future.
      startTimeFromUnixEpoch += (1000000n * 60n * 60n);
      element.event =
          createEvent(1, {startTime: {internalValue: startTimeFromUnixEpoch}});
      await microtasksFinished();

      assertEquals(element.$.timeStatus.innerText, 'In 1 hr');
    });

    test('Expanded event shows extra info', async () => {
      element.expanded = true;
      await microtasksFinished();

      // Assert.
      const locationElement = $$(element, '#location');
      const attachmentsElement = $$(element, '#attachments');
      const conferenceElement = $$(element, '#conference');
      assertTrue(!!locationElement);
      assertTrue(!!attachmentsElement);
      assertTrue(!!conferenceElement);
      assertTrue(isVisible(locationElement));
      assertTrue(isVisible(attachmentsElement));
      assertTrue(isVisible(conferenceElement));

      const attachmentChips = element.shadowRoot.querySelectorAll('cr-chip');
      assertEquals(attachmentChips.length, 3);
    });

    test('Non-expanded event hides extra info', () => {
      // Assert.
      const locationElement = $$(element, '#location');
      const attachmentsElement = $$(element, '#attachments');
      const conferenceElement = $$(element, '#conference');
      assertTrue(!locationElement);
      assertTrue(!attachmentsElement);
      assertTrue(!conferenceElement);
    });

    test('location hidden if empty', async () => {
      element.expanded = true;
      element.event = createEvent(1, {location: ''});
      await microtasksFinished();

      // Assert.
      const locationElement = $$(element, '#location');
      assertTrue(!!locationElement);
      assertFalse(isVisible(locationElement));
    });

    test('attachments hidden if empty', async () => {
      element.expanded = true;
      element.event = createEvent(1, {attachments: []});
      await microtasksFinished();

      // Assert.
      const attachmentsElement = $$(element, '#attachments');
      assertTrue(!!attachmentsElement);
      assertFalse(isVisible(attachmentsElement));
    });

    test('attachments fade on edge of scroll', async () => {
      element.expanded = true;
      element.event = createEvent(1, {attachments: createAttachments(10)});
      await microtasksFinished();

      // Assert.
      const attachmentListElement = $$(element, '#attachmentList');
      assertTrue(!!attachmentListElement);
      assertEquals(attachmentListElement.children.length, 10);

      function whenVisibilityChanged(e: Element): Promise<void> {
        return new Promise(resolve => {
          const pageObserver =
              new IntersectionObserver((_entries, observer) => {
                resolve();
                observer.unobserve(e);
              }, {root: document.documentElement});
          pageObserver.observe(e);
        });
      }

      // Act.
      attachmentListElement.scrollTo({top: 0, left: 0, behavior: 'instant'});
      await whenVisibilityChanged(attachmentListElement.children[0]!);
      await microtasksFinished();

      // Assert.
      assertEquals(attachmentListElement.className, 'scrollable-right');

      // Act.
      attachmentListElement.scrollTo({top: 0, left: 100, behavior: 'instant'});
      await whenVisibilityChanged(attachmentListElement.children[0]!);
      await microtasksFinished();

      // Assert.
      assertEquals(attachmentListElement.className, 'scrollable');

      // Act.
      const maxLeft =
          attachmentListElement.scrollWidth - attachmentListElement.clientWidth;
      attachmentListElement.scrollTo(
          {top: 0, left: maxLeft, behavior: 'instant'});
      await whenVisibilityChanged(attachmentListElement.children[9]!);
      await microtasksFinished();

      // Assert.
      assertEquals(attachmentListElement.className, 'scrollable-left');
    });

    test('attachment is disabled when resourceUrl does not exist', async () => {
      const moduleName = 'OutlookCalendar';
      element.expanded = true;
      element.event = createEvent(
          1, {attachments: createAttachments(3, {resourceUrl: ''})});
      element.moduleName = moduleName;
      await microtasksFinished();

      const attachments = element.renderRoot.querySelectorAll('.attachment');
      assertEquals(attachments.length, 3);

      // Assert attachments are disabled.
      for (let i = 0; i < attachments.length; i++) {
        const attachment = attachments[i];
        assertTrue(!!attachment);
        assertTrue(attachment.hasAttribute('disabled'));
      }
    });

    test('attachment not disabled when resourceUrl exists', async () => {
      const moduleName = 'OutlookCalendar';
      element.expanded = true;
      element.event = createEvent(1, {attachments: createAttachments(3)});
      element.moduleName = moduleName;
      await microtasksFinished();

      // Assert.
      const attachments = element.renderRoot.querySelectorAll('.attachment');
      assertEquals(attachments.length, 3);

      for (let i = 0; i < attachments.length; i++) {
        const attachment = attachments[i];
        assertTrue(!!attachment);
        assertFalse(attachment.hasAttribute('disabled'));
      }
    });

    test('conference button hidden if empty', async () => {
      element.expanded = true;
      element.event = createEvent(1, {conferenceUrl: ''});
      await microtasksFinished();

      // Assert.
      const conferenceElement = $$(element, '#conference');
      assertTrue(!!conferenceElement);
      assertFalse(isVisible(conferenceElement));
    });

    test('conference button aria-label with html in title', async () => {
      element.expanded = true;
      element.event = createEvent(1, {
        title: '<CLOH< Test Meeting',
        conferenceUrl: 'https://google.com/',
      });
      await microtasksFinished();

      const conferenceButton = element.renderRoot.querySelector<HTMLElement>(
          '#conference cr-button');
      assertTrue(!!conferenceButton);
      assertEquals(
          'Join meeting <CLOH< Test Meeting',
          conferenceButton.getAttribute('aria-label'));
    });
  });

  suite('metrics', () => {
    let metrics: MetricsTracker;

    setup(() => {
      metrics = fakeMetricsPrivate();
    });

    test('basic event click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      element.event = createEvent(1);
      element.moduleName = moduleName;
      element.index = 1;
      await microtasksFinished();

      // Act.
      // Prevent navigating to href.
      element.$.header.addEventListener('click', (e) => e.preventDefault());
      element.$.header.click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.BASIC_EVENT_HEADER_CLICKED));
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.EventClickIndex`, element.index));
    });

    test('expanded event click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      element.expanded = true;
      element.event = createEvent(1);
      element.moduleName = moduleName;
      element.index = 3;
      await microtasksFinished();

      // Act.
      // Prevent navigating to href.
      element.$.header.addEventListener('click', (e) => e.preventDefault());
      element.$.header.click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.EXPANDED_EVENT_HEADER_CLICKED));
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.EventClickIndex`, element.index));
    });

    test('double booked event click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      element.doubleBooked = true;
      element.event = createEvent(1);
      element.moduleName = moduleName;
      element.index = 0;
      await microtasksFinished();

      // Act.
      // Prevent navigating to href.
      element.$.header.addEventListener('click', (e) => e.preventDefault());
      element.$.header.click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.DOUBLE_BOOKED_EVENT_HEADER_CLICKED));
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.EventClickIndex`, element.index));
    });

    test('attachment click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      element.expanded = true;
      element.event = createEvent(1, {attachments: createAttachments(3)});
      element.moduleName = moduleName;
      await microtasksFinished();

      // Act.
      const attachments = element.renderRoot.querySelectorAll('.attachment');
      assertEquals(attachments.length, 3);
      (attachments[1]! as HTMLElement).click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.ATTACHMENT_CLICKED));
    });

    test('conference call click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      element.expanded = true;
      element.event = createEvent(1, {conferenceUrl: 'https://google.com/'});
      element.moduleName = moduleName;
      await microtasksFinished();

      // Act.
      const conference =
          element.renderRoot.querySelector('#conference cr-button');
      assertTrue(!!conference);
      (conference as HTMLElement).click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.CONFERENCE_CALL_CLICKED));
    });
  });

  suite('WidgetPlatform', () => {
    let container: HTMLDivElement;

    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesCalendarAlsoAt: 'Also at $1',
        modulesCalendarMoreAtTime: '+$1 more at $2',
      });
      windowProxy.setResultFor(
          'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());
      container = document.createElement('div');
      container.setAttribute('format', 'narrow');
      element = document.createElement('ntp-calendar-event');
      element.event = createEvent(1, {
        startTime: toTime(new Date('2024-07-01T10:30:00')),
        endTime: toTime(new Date('2024-07-01T11:00:00')),
        location: 'Room 4B',
        conferenceUrl: 'https://meet.google.com/abc-defg-hij',
      });
      element.expanded = false;
      container.append(element);
      document.body.append(container);
      await microtasksFinished();
    });

    test('formats times without am/pm', async () => {
      assertEquals('10:30', element.$.startTime.textContent.trim());

      element.event = createEvent(2, {
        startTime: toTime(new Date('2024-07-01T13:30:00')),
        endTime: toTime(new Date('2024-07-01T14:00:00')),
      });
      await microtasksFinished();

      assertEquals('1:30', element.$.startTime.textContent.trim());
    });

    test('expanded hero card hides legacy info and shows join', async () => {
      const metrics = fakeMetricsPrivate();
      const moduleName = 'GoogleCalendar';
      element.moduleName = moduleName;
      element.expanded = true;
      await microtasksFinished();

      assertTrue(element.hasAttribute('widget-platform-enabled'));
      assertEquals(null, $$(element, '#expandedInfo'));
      assertEquals(null, $$(element, '#location'));
      assertEquals(null, $$(element, '#attachments'));
      assertEquals(null, $$(element, '#conference'));

      assertTrue(isVisible(element.$.title));
      assertTrue(isVisible(element.$.timeStatus));
      assertEquals('In 15 min', element.$.timeStatus.textContent.trim());

      const endTime = $$(element, '#endTime');
      assertTrue(!!endTime);
      assertTrue(isVisible(endTime));
      assertEquals('Until 11:00', endTime.textContent.trim());
      const subtitle = $$<HTMLElement>(element, '#subtitle');
      assertTrue(!!subtitle);
      assertEquals(
          'In 15 min · Until 11:00',
          subtitle.innerText.replace(/\s+/g, ' ').trim());

      const joinButton = $$<HTMLElement>(element, '#joinButton');
      assertTrue(!!joinButton);
      assertTrue(isVisible(joinButton));
      assertFalse(element.$.header.contains(joinButton));
      assertEquals('Join', joinButton.textContent.trim());
      assertEquals(
          'Join meeting Test Event 1', joinButton.getAttribute('aria-label'));

      let headerClicked = false;
      element.$.header.addEventListener('click', (e) => {
        e.preventDefault();
        headerClicked = true;
      });
      const usagePromise = eventToPromise('usage', element);
      joinButton.click();

      await usagePromise;
      assertFalse(headerClicked);
      assertEquals(1, windowProxy.getCallCount('navigate'));
      assertEquals(
          'https://meet.google.com/abc-defg-hij',
          windowProxy.getArgs('navigate')[0]);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.CONFERENCE_CALL_CLICKED));
      assertEquals(
          0,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.EXPANDED_EVENT_HEADER_CLICKED));
    });

    test('expanded hero card hides join button without url', async () => {
      element.event = createEvent(1, {
        startTime: toTime(new Date('2024-07-01T10:30:00')),
        endTime: toTime(new Date('2024-07-01T11:00:00')),
        conferenceUrl: '',
      });
      element.expanded = true;
      await microtasksFinished();

      assertEquals(null, $$(element, '#joinButton'));
    });

    test('right meta shows only when format is wide', async () => {
      const normalizedText = (el: Element) =>
          el.textContent.replace(/\s+/g, ' ').trim();

      let rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Room 4B · Meet', normalizedText(rightMeta));
      assertFalse(isVisible(rightMeta));

      container.style.width = '608px';
      container.setAttribute('format', 'wide');
      await microtasksFinished();
      assertTrue(isVisible(rightMeta));

      const locationMeta = $$(element, '#locationMeta');
      const conferenceMeta = $$(element, '#conferenceMeta');
      assertTrue(!!locationMeta);
      assertTrue(!!conferenceMeta);
      assertEquals('Room 4B', locationMeta.getAttribute('title'));
      assertEquals('Meet', conferenceMeta.textContent.trim());

      // Conference URL only -> "Meet".
      element.event = createEvent(1, {
        location: '',
        conferenceUrl: 'https://meet.google.com/abc-defg-hij',
      });
      await microtasksFinished();
      rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Meet', normalizedText(rightMeta));
      assertEquals(null, $$(element, '#locationMeta'));

      // Teams URL + location -> "Room 4B · Teams".
      element.event = createEvent(1, {
        location: 'Room 4B',
        conferenceUrl: 'https://teams.microsoft.com/l/meetup-join/123',
      });
      await microtasksFinished();
      rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Room 4B · Teams', normalizedText(rightMeta));

      // Unrecognized conference URL -> omit conference label.
      element.event = createEvent(1, {
        location: 'Room 4B',
        conferenceUrl: 'https://example.com/call/123',
      });
      await microtasksFinished();
      rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Room 4B', normalizedText(rightMeta));
      assertEquals(null, $$(element, '#conferenceMeta'));

      // Unrecognized conference URL without location -> omit #rightMeta.
      element.event = createEvent(1, {
        location: '',
        conferenceUrl: 'https://example.com/call/123',
      });
      await microtasksFinished();
      assertEquals(null, $$(element, '#rightMeta'));

      // Invalid conference URL -> omit conference label.
      element.event = createEvent(1, {
        location: 'Room 4B',
        conferenceUrl: 'not-a-url',
      });
      await microtasksFinished();
      rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Room 4B', normalizedText(rightMeta));
      assertEquals(null, $$(element, '#conferenceMeta'));

      // Zoom URL + location -> "Room 4B · Zoom".
      element.event = createEvent(1, {
        location: 'Room 4B',
        conferenceUrl: 'https://google.zoom.us/j/123456',
      });
      await microtasksFinished();
      rightMeta = $$(element, '#rightMeta');
      assertTrue(!!rightMeta);
      assertEquals('Room 4B · Zoom', normalizedText(rightMeta));

      // Moves from #rightMeta into #heroMeta on expanded hero card when wide.
      element.expanded = true;
      await microtasksFinished();
      assertEquals(null, $$(element, '#rightMeta'));
      const heroMeta = $$(element, '#heroMeta');
      assertTrue(!!heroMeta);
      assertTrue(isVisible(heroMeta));
      assertEquals('· Room 4B · Zoom', normalizedText(heroMeta));

      container.setAttribute('format', 'narrow');
      await microtasksFinished();
      assertFalse(isVisible(heroMeta));
    });

    test(
        'double-booked row shows Also at metadata and Join button',
        async () => {
          const normalizedText = (el: Element) =>
              el.textContent.replace(/\s+/g, ' ').trim();
          container.style.width = '608px';
          container.setAttribute('format', 'wide');
          element.doubleBooked = true;
          await microtasksFinished();

          const joinButton = $$<HTMLElement>(element, '#joinButton');
          assertTrue(!!joinButton);
          assertTrue(isVisible(joinButton));

          const rightMeta = $$(element, '#rightMeta');
          assertTrue(!!rightMeta);
          assertTrue(isVisible(rightMeta));
          assertEquals(
              'Also at 10:30 · Room 4B · Meet', normalizedText(rightMeta));

          // Without location or conference URL, keeps "Also at" and hides Join.
          element.event = createEvent(1, {
            startTime: toTime(new Date('2024-07-01T10:30:00')),
            endTime: toTime(new Date('2024-07-01T11:00:00')),
            location: '',
            conferenceUrl: '',
          });
          await microtasksFinished();
          assertEquals(null, $$(element, '#joinButton'));
          assertEquals(
              'Also at 10:30', normalizedText($$(element, '#rightMeta')!));
        });

    test(
        'collapsed upcoming group shows +N more summary in narrow and wide',
        async () => {
          const normalizedText = (el: Element) =>
              el.textContent.replace(/\s+/g, ' ').trim();
          element.event = createEvent(2, {
            startTime: toTime(new Date('2024-07-01T13:30:00')),
            endTime: toTime(new Date('2024-07-01T14:00:00')),
            location: 'Room 4B',
            conferenceUrl: 'https://meet.google.com/abc-defg-hij',
          });
          element.additionalEventsCount = 2;
          await microtasksFinished();

          assertEquals(null, $$(element, '#joinButton'));
          assertEquals(null, $$(element, '#locationMeta'));
          assertEquals(null, $$(element, '#conferenceMeta'));

          const rightMeta = $$(element, '#rightMeta');
          assertTrue(!!rightMeta);
          assertTrue(isVisible(rightMeta));
          assertEquals('+2 more at 1:30', normalizedText(rightMeta));

          container.style.width = '608px';
          container.setAttribute('format', 'wide');
          await microtasksFinished();
          assertTrue(isVisible(rightMeta));
          assertEquals('+2 more at 1:30', normalizedText(rightMeta));
        });
  });
});
