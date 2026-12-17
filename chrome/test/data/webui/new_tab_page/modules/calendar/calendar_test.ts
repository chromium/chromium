// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CalendarElement, CalendarTimelineElement} from 'chrome://new-tab-page/lazy_load.js';
import {CalendarAction} from 'chrome://new-tab-page/lazy_load.js';
import type {CalendarEvent} from 'chrome://new-tab-page/new_tab_page.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

import {createEvent, createEvents, toTime} from './test_support.js';

suite('NewTabPageModulesCalendarTest', () => {
  let element: CalendarElement;
  let windowProxy: TestMock<WindowProxy>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({widgetPlatformEnabled: false});
    windowProxy = installMock(WindowProxy);
    element = document.createElement('ntp-calendar');
    document.body.append(element);
  });

  suite('general', () => {
    test('events are listed', async () => {
      const numEvents = 2;
      element.events = createEvents(numEvents);
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(eventElements.length, numEvents);
      eventElements.forEach((element) => {
        assertTrue(isVisible(element));
      });
    });

    test(
        'first event that is not over is expanded when no overlap',
        async () => {
          const events: CalendarEvent[] = [];
          // Create 3 concurrent events, each one 30 minutes long.
          // The first event starts 30 minutes ago and ends now.
          const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
          windowProxy.setResultFor('currentTimeMs', mockTime);
          for (let i = 0; i < 3; ++i) {
            const startTimeMs = mockTime + ((i - 1) * 30 * 60000);
            const endTimeMs = mockTime + (i * 30 * 60000);
            events.push(createEvent(i, {
              startTime: toTime(new Date(startTimeMs)),
              endTime: toTime(new Date(endTimeMs)),
            }));
          }
          element.events = events;
          await microtasksFinished();

          // Assert.
          const eventElements =
              element.shadowRoot.querySelectorAll('ntp-calendar-event');
          assertEquals(eventElements.length, 3);
          const expandedEvent = eventElements[1];
          assertTrue(expandedEvent!.hasAttribute('expanded'));
        });

    test('prioritize expanding concurrent event', async () => {
      const events: CalendarEvent[] = [];
      const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);
      // Event that ends in the next 5 minutes.
      events.push(createEvent(0, {
        startTime: toTime(new Date(mockTime - (30 * 60000))),
        endTime: toTime(new Date(mockTime + (5 * 60000))),
      }));
      // Event that starts in 5 minutes.
      events.push(createEvent(1, {
        startTime: toTime(new Date(mockTime + (5 * 60000))),
        endTime: toTime(new Date(mockTime + (30 * 60000))),
      }));
      element.events = events;
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(eventElements.length, 2);
      const expandedEvent = eventElements[1];
      assertTrue(expandedEvent!.hasAttribute('expanded'));
    });

    test('prioritize accepted event', async () => {
      const events: CalendarEvent[] = [];
      const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);
      events.push(createEvent(0, {
        startTime: toTime(new Date(mockTime + (30 * 60000))),
        endTime: toTime(new Date(mockTime + (60 * 60000))),
        isAccepted: false,
      }));
      events.push(createEvent(1, {
        startTime: toTime(new Date(mockTime + (30 * 60000))),
        endTime: toTime(new Date(mockTime + (60 * 60000))),
        isAccepted: true,
      }));
      element.events = events;
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(eventElements.length, 2);
      const expandedEvent = eventElements[0];
      assertTrue(!!expandedEvent);
      assertTrue(expandedEvent.hasAttribute('expanded'));
      assertEquals(expandedEvent.event.title, 'Test Event 1');
    });

    test('prioritize event with other attendee', async () => {
      const events: CalendarEvent[] = [];
      const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);
      events.push(createEvent(0, {
        startTime: toTime(new Date(mockTime + (30 * 60000))),
        endTime: toTime(new Date(mockTime + (60 * 60000))),
        hasOtherAttendee: false,
      }));
      events.push(createEvent(1, {
        startTime: toTime(new Date(mockTime + (30 * 60000))),
        endTime: toTime(new Date(mockTime + (60 * 60000))),
      }));
      element.events = events;
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(eventElements.length, 2);
      const expandedEvent = eventElements[0];
      assertTrue(!!expandedEvent);
      assertTrue(expandedEvent.hasAttribute('expanded'));
      assertEquals(expandedEvent.event.title, 'Test Event 1');
    });

    test('do not expand any meetings if they are all over', async () => {
      const events: CalendarEvent[] = [];
      const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);
      events.push(createEvent(0, {
        startTime: toTime(new Date(mockTime - (30 * 60000))),
        endTime: toTime(new Date(mockTime)),
      }));
      element.events = events;
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(eventElements.length, 1);
      assertFalse(eventElements[0]!.hasAttribute('expanded'));
    });

    test('see more link is displayed', async () => {
      element.calendarLink = 'https://foo.com/';
      await microtasksFinished();

      // Assert.
      const seeMore = element.shadowRoot.querySelector<HTMLElement>('#seeMore');
      assertTrue(!!seeMore);
      assertTrue(isVisible(seeMore));
      const anchor = seeMore.querySelector<HTMLAnchorElement>('a');
      assertTrue(!!anchor);
      assertEquals('https://foo.com/', anchor.href);
      assertEquals('See more', anchor.innerText);
    });

    test('double booked events are marked', async () => {
      const events: CalendarEvent[] = [];
      const mockTime = (new Date('2024-07-01T03:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);
      // Create 3 events with the same start time, but each ends 30 minutes
      // later.
      for (let i = 0; i < 3; ++i) {
        const endTimeMs = mockTime + ((i + 1) * 30 * 60000);
        events.push(createEvent(i, {
          startTime: toTime(new Date(mockTime)),
          endTime: toTime(new Date(endTimeMs)),
          isAccepted: i === 1,
        }));
      }
      // Create future event.
      events.push(createEvent(3, {
        startTime: toTime(new Date(mockTime + ((4) * 30 * 60000))),
        endTime: toTime(new Date(mockTime + ((5) * 30 * 60000))),
      }));
      element.events = events;
      await microtasksFinished();

      // Assert.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(4, eventElements.length);
      assertTrue(eventElements[0]!.hasAttribute('expanded'));
      assertTrue(eventElements[1]!.hasAttribute('double-booked'));
      assertTrue(eventElements[2]!.hasAttribute('double-booked'));
      assertFalse(eventElements[3]!.hasAttribute('double-booked'));
    });

    test('timeline hidden when widget platform disabled', async () => {
      element.events = createEvents(2);
      await microtasksFinished();

      assertEquals(
          null, element.shadowRoot.querySelector('ntp-calendar-timeline'));
    });

    test('timeline shown when widget platform enabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      const mockTime = (new Date('2024-07-01T10:00:00')).valueOf();
      windowProxy.setResultFor('currentTimeMs', mockTime);

      element = document.createElement('ntp-calendar');
      document.body.append(element);
      element.events = [
        createEvent(0, {
          startTime: toTime(new Date('2024-07-01T09:00:00')),
          endTime: toTime(new Date('2024-07-01T09:30:00')),
        }),
        createEvent(1, {
          startTime: toTime(new Date('2024-07-01T10:30:00')),
          endTime: toTime(new Date('2024-07-01T11:00:00')),
        }),
      ];
      await microtasksFinished();

      const timeline =
          element.shadowRoot.querySelector<CalendarTimelineElement>(
              'ntp-calendar-timeline');
      assertTrue(!!timeline);
      assertTrue(isVisible(timeline));
      assertEquals(2, timeline.events.length);
      assertEquals(1, timeline.expandedEventIndex);

      // Past events remain on the timeline strip but are omitted from the list.
      const eventElements =
          element.shadowRoot.querySelectorAll('ntp-calendar-event');
      assertEquals(1, eventElements.length);
      assertEquals('Test Event 1', eventElements[0]!.event.title);
      assertTrue(eventElements[0]!.expanded);

      const footerLink =
          element.shadowRoot.querySelector<HTMLAnchorElement>('#seeMore a');
      assertTrue(!!footerLink);
      assertEquals('Open Calendar', footerLink.innerText.trim());
    });

    test('hides all rows when all events have ended', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      windowProxy.setResultFor(
          'currentTimeMs', (new Date('2024-07-01T12:00:00')).valueOf());

      element = document.createElement('ntp-calendar');
      document.body.append(element);
      element.events = [
        createEvent(0, {
          startTime: toTime(new Date('2024-07-01T09:00:00')),
          endTime: toTime(new Date('2024-07-01T09:30:00')),
        }),
        createEvent(1, {
          startTime: toTime(new Date('2024-07-01T10:30:00')),
          endTime: toTime(new Date('2024-07-01T11:00:00')),
        }),
      ];
      await microtasksFinished();

      assertEquals(
          0, element.shadowRoot.querySelectorAll('ntp-calendar-event').length);
      const timeline =
          element.shadowRoot.querySelector<CalendarTimelineElement>(
              'ntp-calendar-timeline');
      assertTrue(!!timeline);
      assertEquals(2, timeline.events.length);
      assertEquals(-1, timeline.expandedEventIndex);
      const seeMore = element.shadowRoot.querySelector<HTMLElement>('#seeMore');
      assertTrue(!!seeMore);
      assertTrue(isVisible(seeMore));
      assertEquals('Open Calendar', seeMore.innerText.trim());
    });

    test(
        'shows double-booked hero partner and collapses upcoming overlaps',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({
            widgetPlatformEnabled: true,
            modulesCalendarAlsoAt: 'Also at $1',
            modulesCalendarMoreAtTime: '+$1 more at $2',
          });
          windowProxy.setResultFor(
              'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

          element = document.createElement('ntp-calendar');
          document.body.append(element);
          element.events = [
            createEvent(0, {
              startTime: toTime(new Date('2024-07-01T10:30:00')),
              endTime: toTime(new Date('2024-07-01T11:00:00')),
            }),
            createEvent(1, {
              startTime: toTime(new Date('2024-07-01T10:30:00')),
              endTime: toTime(new Date('2024-07-01T11:00:00')),
            }),
            createEvent(2, {
              startTime: toTime(new Date('2024-07-01T13:30:00')),
              endTime: toTime(new Date('2024-07-01T14:00:00')),
            }),
            createEvent(3, {
              startTime: toTime(new Date('2024-07-01T13:30:00')),
              endTime: toTime(new Date('2024-07-01T14:00:00')),
            }),
            createEvent(4, {
              startTime: toTime(new Date('2024-07-01T13:30:00')),
              endTime: toTime(new Date('2024-07-01T14:00:00')),
            }),
            createEvent(5, {
              startTime: toTime(new Date('2024-07-01T15:00:00')),
              endTime: toTime(new Date('2024-07-01T15:30:00')),
            }),
          ];
          await microtasksFinished();

          const timeline =
              element.shadowRoot.querySelector<CalendarTimelineElement>(
                  'ntp-calendar-timeline');
          assertTrue(!!timeline);
          assertEquals(6, timeline.events.length);
          assertEquals(0, timeline.expandedEventIndex);
          assertEquals(1, timeline.doubleBookedIndices.length);
          assertEquals(1, timeline.doubleBookedIndices[0]);

          const eventElements =
              element.shadowRoot.querySelectorAll('ntp-calendar-event');
          assertEquals(4, eventElements.length);

          assertTrue(eventElements[0]!.expanded);
          assertFalse(eventElements[0]!.doubleBooked);
          assertEquals(0, eventElements[0]!.additionalEventsCount);

          assertFalse(eventElements[1]!.expanded);
          assertTrue(eventElements[1]!.doubleBooked);
          assertEquals(0, eventElements[1]!.additionalEventsCount);

          assertFalse(eventElements[2]!.expanded);
          assertFalse(eventElements[2]!.doubleBooked);
          assertEquals(2, eventElements[2]!.additionalEventsCount);

          assertFalse(eventElements[3]!.expanded);
          assertFalse(eventElements[3]!.doubleBooked);
          assertEquals(0, eventElements[3]!.additionalEventsCount);
        });

    test(
        'hides overflowing rows and pins footer in constrained widget height',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({widgetPlatformEnabled: true});
          windowProxy.setResultFor(
              'currentTimeMs', (new Date('2024-07-01T10:15:00')).valueOf());

          const host = document.createElement('div');
          host.setAttribute('widget-platform-enabled', '');
          host.style.display = 'flex';
          host.style.flexDirection = 'column';
          host.style.width = '280px';
          host.style.height = '296px';

          element = document.createElement('ntp-calendar');
          host.append(element);
          document.body.append(host);
          element.events = [
            createEvent(0, {
              startTime: toTime(new Date('2024-07-01T10:30:00')),
              endTime: toTime(new Date('2024-07-01T11:00:00')),
            }),
            createEvent(1, {
              startTime: toTime(new Date('2024-07-01T11:30:00')),
              endTime: toTime(new Date('2024-07-01T12:00:00')),
            }),
            createEvent(2, {
              startTime: toTime(new Date('2024-07-01T12:30:00')),
              endTime: toTime(new Date('2024-07-01T13:00:00')),
            }),
            createEvent(3, {
              startTime: toTime(new Date('2024-07-01T13:30:00')),
              endTime: toTime(new Date('2024-07-01T14:00:00')),
            }),
            createEvent(4, {
              startTime: toTime(new Date('2024-07-01T14:30:00')),
              endTime: toTime(new Date('2024-07-01T15:00:00')),
            }),
          ];
          await microtasksFinished();
          await new Promise(resolve => requestAnimationFrame(resolve));

          const hostRect = host.getBoundingClientRect();
          const seeMore =
              element.shadowRoot.querySelector<HTMLElement>('#seeMore');
          assertTrue(!!seeMore);
          const seeMoreRect = seeMore.getBoundingClientRect();
          assertTrue(Math.abs(seeMoreRect.height - 32) <= 1);
          assertTrue(Math.abs(seeMoreRect.bottom - hostRect.bottom) <= 1);

          const footerLink = seeMore.querySelector<HTMLAnchorElement>('a');
          assertTrue(!!footerLink);
          const footerLinkStyle = getComputedStyle(footerLink);
          assertEquals('12px', footerLinkStyle.fontSize);
          assertEquals('18px', footerLinkStyle.lineHeight);
          assertEquals('0px', footerLinkStyle.paddingLeft);
          const footerLinkRect = footerLink.getBoundingClientRect();
          assertTrue(Math.abs(footerLinkRect.height - 18) <= 1);
          assertTrue(Math.abs(footerLinkRect.left - hostRect.left) <= 1);
          assertEquals(null, footerLink.querySelector('#hoverContainer'));

          const rows = Array.from(
              element.shadowRoot.querySelectorAll<HTMLElement>(
                  '#eventsList > .row'));
          assertEquals(5, rows.length);
          const listRect =
              element.shadowRoot.querySelector('#eventsList')!
                  .getBoundingClientRect();
          const visibleRows = rows.filter(row => !row.hidden);
          const hiddenRows = rows.filter(row => row.hidden);
          assertTrue(visibleRows.length >= 1);
          assertTrue(hiddenRows.length >= 1);
          for (const row of visibleRows) {
            assertTrue(row.getBoundingClientRect().bottom <=
                       listRect.bottom + 0.5);
          }

          // Growing the widget reveals previously hidden rows and keeps the
          // footer pinned at the bottom even for a single expanded event.
          host.style.height = '500px';
          await new Promise(resolve => requestAnimationFrame(resolve));
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();
          assertEquals(5, rows.filter(row => !row.hidden).length);

          element.events = [element.events[0]!];
          await microtasksFinished();
          assertTrue(
              Math.abs(
                  seeMore.getBoundingClientRect().bottom -
                  host.getBoundingClientRect().bottom) <= 1);
        });
  });

  suite('zero state', () => {
    const mockTime = (new Date('2024-07-01T10:00:00')).valueOf();

    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesCalendarZeroStateTitle:
            'Meetings for today and tomorrow show up here',
        modulesCalendarZeroStateText:
            'Meetings for the next 7 days show up here',
        modulesCalendarZeroStateTodayTitle: 'No meetings today',
        modulesCalendarZeroStateNextTomorrowText:
            'Your next meeting is tomorrow at $1',
        modulesCalendarZeroStateNextDayText: 'Your next meeting is $1 at $2',
      });
      windowProxy.setResultFor('currentTimeMs', mockTime);
      element = document.createElement('ntp-calendar');
      element.moduleName = 'GoogleCalendar';
      document.body.append(element);
      await microtasksFinished();
    });

    test('hidden when widget platform disabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({widgetPlatformEnabled: false});
      element = document.createElement('ntp-calendar');
      element.events = [];
      document.body.append(element);
      await microtasksFinished();

      assertEquals(null, element.shadowRoot.querySelector('#zeroState'));
    });

    test('renders empty schedule state and hides when today has an event',
         async () => {
           const metrics = fakeMetricsPrivate();
           element.events = [];
           await microtasksFinished();
           assertEquals(
               0, metrics.count('NewTabPage.GoogleCalendar.ShownEvents'));
           const zeroState =
               element.shadowRoot.querySelector<HTMLElement>('#zeroState');
           assertTrue(!!zeroState);
           assertTrue(isVisible(zeroState));
           assertTrue(isVisible(
               element.shadowRoot.querySelector('ntp-calendar-timeline')));
           assertEquals(
               'Meetings for today and tomorrow show up here',
               zeroState.querySelector('#zeroStateTitle')!.textContent.trim());
           assertEquals(
               'Meetings for the next 7 days show up here',
               zeroState.querySelector('#zeroStateDescription')!
                   .textContent.trim());

           let usageFired = false;
           element.addEventListener('usage', () => {
             usageFired = true;
           });
           zeroState.click();
           await microtasksFinished();
           assertFalse(usageFired);
           assertEquals(
               0, metrics.count('NewTabPage.GoogleCalendar.UserAction'));

           element.events = [
             createEvent(0, {
               startTime: toTime(new Date('2024-07-01T13:00:00')),
               endTime: toTime(new Date('2024-07-01T14:00:00')),
             }),
           ];
           await microtasksFinished();
           assertEquals(null, element.shadowRoot.querySelector('#zeroState'));
           assertEquals(
               1, metrics.count('NewTabPage.GoogleCalendar.ShownEvents'));
         });

    test('renders tomorrow meeting time when free today', async () => {
      element.events = [
        createEvent(0, {
          startTime: toTime(new Date('2024-07-02T13:00:00')),
          endTime: toTime(new Date('2024-07-02T14:00:00')),
        }),
        createEvent(1, {
          startTime: toTime(new Date('2024-07-02T09:00:00')),
          endTime: toTime(new Date('2024-07-02T09:30:00')),
        }),
      ];
      await microtasksFinished();

      const zeroState =
          element.shadowRoot.querySelector<HTMLElement>('#zeroState');
      assertTrue(!!zeroState);
      assertTrue(isVisible(zeroState));
      assertEquals(
          'No meetings today',
          zeroState.querySelector('#zeroStateTitle')!.textContent.trim());
      assertEquals(
          'Your next meeting is tomorrow at 9:00',
          zeroState.querySelector('#zeroStateDescription')!.textContent.trim());
      assertEquals(
          0, element.shadowRoot.querySelectorAll('ntp-calendar-event').length);
      assertTrue(isVisible(element.shadowRoot.querySelector('#seeMore')));
    });

    test('renders weekday and time when next meeting is after tomorrow',
         async () => {
           element.events = [
             createEvent(0, {
               startTime: toTime(new Date('2024-07-03T09:00:00')),
               endTime: toTime(new Date('2024-07-03T09:30:00')),
             }),
           ];
           await microtasksFinished();

           const zeroState =
               element.shadowRoot.querySelector<HTMLElement>('#zeroState');
           assertTrue(!!zeroState);
           assertEquals(
               'No meetings today',
               zeroState.querySelector('#zeroStateTitle')!.textContent.trim());
           assertEquals(
               'Your next meeting is Wednesday at 9:00',
               zeroState.querySelector('#zeroStateDescription')!
                   .textContent.trim());
         });
  });

  suite('metrics', () => {
    let metrics: MetricsTracker;

    setup(() => {
      metrics = fakeMetricsPrivate();
    });

    test('see more click', async () => {
      const usagePromise = eventToPromise('usage', element);
      const moduleName = 'GoogleCalendar';
      const numEvents = 2;
      element.events = createEvents(numEvents);
      element.moduleName = moduleName;
      await microtasksFinished();

      // Act.
      // Prevent navigating to href.
      const seeMoreLink =
          element.shadowRoot.querySelector<HTMLAnchorElement>('#seeMore a')!;
      seeMoreLink.addEventListener('click', (e) => e.preventDefault());
      seeMoreLink.click();

      // Assert.
      const usageEvent: Event = await usagePromise;
      assertTrue(!!usageEvent);
      assertEquals(
          1,
          metrics.count(
              `NewTabPage.${moduleName}.UserAction`,
              CalendarAction.SEE_MORE_CLICKED));
    });

    test('shown events count', async () => {
      const moduleName = 'GoogleCalendar';
      const numEvents = 3;
      element.events = createEvents(numEvents);
      element.moduleName = moduleName;
      await microtasksFinished();

      // Assert.
      assertEquals(
          1, metrics.count(`NewTabPage.${moduleName}.ShownEvents`, numEvents));
    });
  });
});
