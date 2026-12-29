// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryFilterChipsElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, TimePeriodOptionId} from 'chrome/browser/resources/history/history.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {isVisible, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

suite('HistoryFilterChipsTest', function() {
  let element: HistoryFilterChipsElement;
  let browserService: TestHistoryBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes?.emptyHTML || '';
    loadTimeData.overrideValues({isCriticalActionsEnabled: false});

    browserService = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(browserService);

    element = document.createElement('history-filter-chips');
    document.body.appendChild(element);

    await microtasksFinished();
    browserService.resetResolver('recordAction');
  });

  suite('ActorFilter', function() {
    setup(() => {
      loadTimeData.overrideValues({
        isBrowsingHistoryFilterByActorEnabled: true,
      });
    });

    test('VisibilityAndInitialState', async () => {
      // If the parent does not pass `showActorFilter`, do not show the filter
      // by default.
      assertFalse(!!element.shadowRoot.querySelector('#userVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorFilterChip'));

      element.showActorFilter = true;
      await microtasksFinished();
      const actorFilterChip =
          element.shadowRoot.querySelector<HTMLSelectElement>(
              '#actorFilterChip');
      assertTrue(!!actorFilterChip);
      assertFalse(!!element.shadowRoot.querySelector('#userVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorVisitsChip'));
      assertEquals(3, actorFilterChip.options.length);
      assertEquals(
          loadTimeData.getString('sourceFilterAllActors'),
          actorFilterChip.options[0]!.textContent.trim());
      assertTrue(actorFilterChip.options[0]!.selected);
      assertEquals(
          loadTimeData.getString('sourceFilterChipUser'),
          actorFilterChip.options[1]!.textContent.trim());
      assertFalse(actorFilterChip.options[1]!.selected);
      assertEquals(
          loadTimeData.getString('sourceFilterChipActor'),
          actorFilterChip.options[2]!.textContent.trim());
      assertFalse(actorFilterChip.options[2]!.selected);

      element.showActorFilter = false;
      await microtasksFinished();
      assertFalse(!!element.shadowRoot.querySelector('#userVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorFilterChip'));
    });

    test('SelectActorOptions', async () => {
      element.showActorFilter = true;
      await microtasksFinished();
      const actorFilterChip =
          element.shadowRoot.querySelector<HTMLSelectElement>(
              '#actorFilterChip');
      assertTrue(!!actorFilterChip);

      const icon = element.shadowRoot.querySelector<HTMLElement>(
          '.filter-chips cr-icon');
      assertTrue(!!icon);
      assertFalse(isVisible(icon));

      let eventDetail: {userVisits: boolean, actorVisits: boolean}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      actorFilterChip.dispatchEvent(new MouseEvent('mousedown'));
      assertEquals(
          'HistoryPage_OpenActorFilterSheet',
          await browserService.whenCalled('recordAction'));
      browserService.resetResolver('recordAction');

      // Select 'User' visits only.
      actorFilterChip.value = 'user';
      actorFilterChip.dispatchEvent(new Event('change'));
      const action1 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowUserOnlyEnabled', action1);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertFalse(eventDetail.actorVisits);
      assertFalse(actorFilterChip.options[0]!.selected);
      assertTrue(actorFilterChip.options[1]!.selected);
      assertFalse(actorFilterChip.options[2]!.selected);
      assertTrue(isVisible(icon));
      eventDetail =
          undefined as {userVisits: boolean, actorVisits: boolean} | undefined;

      // Select 'Actor' visits only.
      actorFilterChip.value = 'actor';
      actorFilterChip.dispatchEvent(new Event('change'));
      const action2 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowActorOnlyEnabled', action2);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertFalse(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertFalse(actorFilterChip.options[0]!.selected);
      assertFalse(actorFilterChip.options[1]!.selected);
      assertTrue(actorFilterChip.options[2]!.selected);
      assertTrue(isVisible(icon));
      eventDetail =
          undefined as {userVisits: boolean, actorVisits: boolean} | undefined;

      // Select 'All sources' (both user and actor visits).
      actorFilterChip.value = 'all';
      actorFilterChip.dispatchEvent(new Event('change'));
      const action3 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowAllEnabled', action3);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertTrue(actorFilterChip.options[0]!.selected);
      assertFalse(actorFilterChip.options[1]!.selected);
      assertFalse(actorFilterChip.options[2]!.selected);
      assertFalse(isVisible(icon));
    });
  });

  suite('ActorFilterAsChips', function() {
    setup(() => {
      loadTimeData.overrideValues({
        isBrowsingHistoryFilterByActorEnabled: false,
      });
    });

    test('VisibilityAndInitialState', async () => {
      // If the parent does not pass `showActorFilter`, do not show the filter
      // by default.
      assertFalse(!!element.shadowRoot.querySelector('#userVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorFilterChip'));

      element.showActorFilter = true;
      await microtasksFinished();
      const userChip =
          element.shadowRoot.querySelector<HTMLElement>('#userVisitsChip');
      const actorChip =
          element.shadowRoot.querySelector<HTMLElement>('#actorVisitsChip');
      assertTrue(!!userChip);
      assertTrue(!!actorChip);
      assertFalse(!!element.shadowRoot.querySelector('#actorFilterChip'));
      assertFalse(userChip.hasAttribute('selected'));
      assertFalse(actorChip.hasAttribute('selected'));

      element.showActorFilter = false;
      await microtasksFinished();
      assertFalse(!!element.shadowRoot.querySelector('#userVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorVisitsChip'));
      assertFalse(!!element.shadowRoot.querySelector('#actorFilterChip'));
    });

    test('ToggleUserChip', async () => {
      element.showActorFilter = true;
      await microtasksFinished();
      const userChip =
          element.shadowRoot.querySelector<HTMLElement>('#userVisitsChip');
      assertTrue(!!userChip);
      const userIcon = userChip.querySelector('cr-icon');
      assertTrue(!!userIcon);

      let eventDetail: {userVisits: boolean, actorVisits: boolean}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      // Show user visits only.
      userChip.click();
      await microtasksFinished();
      const action1 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowUserOnlyEnabled', action1);
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertFalse(eventDetail.actorVisits);
      assertTrue(userChip.hasAttribute('selected'));
      assertEquals('cr:check', userIcon.icon);

      // Show all visits by a second click on the user chip.
      userChip.click();
      await microtasksFinished();
      const action2 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowAllEnabled', action2);

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertFalse(userChip.hasAttribute('selected'));
      assertEquals('cr:person-filled', userIcon.icon);
    });

    test('ToggleActorChip', async () => {
      element.showActorFilter = true;
      await microtasksFinished();
      const actorChip =
          element.shadowRoot.querySelector<HTMLElement>('#actorVisitsChip');
      assertTrue(!!actorChip);
      const actorIcon = actorChip.querySelector('cr-icon');
      assertTrue(!!actorIcon);

      let eventDetail: {userVisits: boolean, actorVisits: boolean}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      // Show actor visits only.
      actorChip.click();
      const action1 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowActorOnlyEnabled', action1);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertFalse(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertTrue(actorChip.hasAttribute('selected'));
      assertEquals('cr:check', actorIcon.icon);

      // Show all visits by a second click on the actor chip.
      actorChip.click();
      const action2 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowAllEnabled', action2);
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertFalse(actorChip.hasAttribute('selected'));
      // <if expr="_google_chrome">
      assertEquals('history-internal:screensaver-auto', actorIcon.icon);
      // </if>
      // <if expr="not _google_chrome">
      assertEquals('', actorIcon.icon);
      // </if>
    });

    test('ToggleBothChips', async () => {
      element.showActorFilter = true;
      await microtasksFinished();
      const userChip =
          element.shadowRoot.querySelector<HTMLElement>('#userVisitsChip');
      const actorChip =
          element.shadowRoot.querySelector<HTMLElement>('#actorVisitsChip');
      assertTrue(!!userChip && !!actorChip);

      let eventDetail: {userVisits: boolean, actorVisits: boolean}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      // Start at 'User Only' by clicking the user chip.
      userChip.click();
      const action1 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowUserOnlyEnabled', action1);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertFalse(eventDetail.actorVisits);
      assertTrue(userChip.hasAttribute('selected'));
      assertFalse(actorChip.hasAttribute('selected'));

      // Clicking Actor Chip while 'User Only' is active should
      // switch directly to 'Actor Only'.
      actorChip.click();
      const action2 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowActorOnlyEnabled', action2);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertFalse(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertFalse(userChip.hasAttribute('selected'));
      assertTrue(actorChip.hasAttribute('selected'));

      // Clicking User Chip while 'Actor Only' is active should
      // switch back to 'User Only'.
      userChip.click();
      const action3 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowUserOnlyEnabled', action3);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertFalse(eventDetail.actorVisits);
      assertTrue(userChip.hasAttribute('selected'));
      assertFalse(actorChip.hasAttribute('selected'));

      // Clicking User Chip again while 'User Only' is active
      // should return to 'Show All'.
      userChip.click();
      const action4 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ShowAllEnabled', action4);
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertTrue(eventDetail.userVisits);
      assertTrue(eventDetail.actorVisits);
      assertFalse(userChip.hasAttribute('selected'));
      assertFalse(actorChip.hasAttribute('selected'));
    });

    test('CriticalActionsIcons', async () => {
      element.showActorFilter = true;
      loadTimeData.overrideValues({
        isCriticalActionsEnabled: true,
      });
      element.requestUpdate();
      await element.updateComplete;

      const userChip =
          element.shadowRoot.querySelector<HTMLElement>('#userVisitsChip');
      const actorChip =
          element.shadowRoot.querySelector<HTMLElement>('#actorVisitsChip');
      assertTrue(!!userChip && !!actorChip);

      const userIcon = userChip.querySelector('cr-icon');
      const actorIcon = actorChip.querySelector('cr-icon');
      assertTrue(!!userIcon && !!actorIcon);

      assertEquals('cr:person', userIcon.icon);

      // <if expr="_google_chrome">
      assertEquals('history-internal:arrow-selector-spark-new', actorIcon.icon);
      // </if>
      // <if expr="not _google_chrome">
      assertEquals('', actorIcon.icon);
      // </if>
    });
  });

  suite('DeviceFilter', function() {
    test('VisibilityAndInitialState', async () => {
      // If the parent does not pass `showDeviceFilter`, do not show the filter
      // by default.
      assertFalse(!!element.shadowRoot.querySelector('#deviceFilterChip'));

      element.devices = [
        {name: 'Device 1', isLocalDevice: true, ids: ['id1']},
        {name: 'Device 2', isLocalDevice: false, ids: ['id2']},
      ];
      element.showDeviceFilter = true;
      await microtasksFinished();
      const deviceChip = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#deviceFilterChip');
      assertTrue(!!deviceChip);
      assertEquals(3, deviceChip.options.length);
      assertEquals(
          loadTimeData.getString('deviceFilterAllDevices'),
          deviceChip.options[0]!.textContent.trim());
      assertTrue(deviceChip.options[0]!.selected);
      assertEquals('Device 1', deviceChip.options[1]!.textContent.trim());
      assertFalse(deviceChip.options[1]!.selected);
      assertEquals('Device 2', deviceChip.options[2]!.textContent.trim());
      assertFalse(deviceChip.options[2]!.selected);

      const icon = element.shadowRoot.querySelector<HTMLElement>(
          '.filter-chips cr-icon');
      assertTrue(!!icon);
      assertFalse(isVisible(icon));

      element.showDeviceFilter = false;
      await microtasksFinished();
      assertFalse(!!element.shadowRoot.querySelector('#deviceFilterChip'));
    });

    test('SelectDeviceOptions', async () => {
      element.showDeviceFilter = true;
      element.devices = [
        {name: 'Device 1', isLocalDevice: true, ids: ['id1', 'id2']},
        {name: 'Device 2', isLocalDevice: false, ids: ['id3']},
      ];
      await microtasksFinished();
      const deviceChip = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#deviceFilterChip');
      assertTrue(!!deviceChip);
      const icon = element.shadowRoot.querySelector<HTMLElement>(
          '.filter-chips cr-icon');
      assertTrue(!!icon);
      assertFalse(isVisible(icon));

      let eventDetail: {clientIds: string[]}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      deviceChip.dispatchEvent(new MouseEvent('mousedown'));
      assertEquals(
          'HistoryPage_OpenDeviceFilterSheet',
          await browserService.whenCalled('recordAction'));
      browserService.resetResolver('recordAction');

      // Select 'Device 1'.
      deviceChip.value = '0';
      deviceChip.dispatchEvent(new Event('change'));
      const action1 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_DeviceFilterSelected', action1);
      await microtasksFinished();
      browserService.resetResolver('recordAction');

      assertTrue(!!eventDetail);
      assertDeepEquals(['id1', 'id2'], eventDetail.clientIds);
      assertFalse(deviceChip.options[0]!.selected);
      assertTrue(deviceChip.options[1]!.selected);
      assertFalse(deviceChip.options[2]!.selected);
      assertTrue(isVisible(icon));
      eventDetail = undefined as {clientIds: string[]} | undefined;

      // Select 'All devices'.
      deviceChip.value = '-1';
      deviceChip.dispatchEvent(new Event('change'));
      await microtasksFinished();
      assertEquals(0, browserService.getCallCount('recordAction'));

      assertTrue(!!eventDetail);
      assertDeepEquals([], eventDetail.clientIds);
      assertTrue(deviceChip.options[0]!.selected);
      assertFalse(deviceChip.options[1]!.selected);
      assertFalse(deviceChip.options[2]!.selected);
      assertFalse(isVisible(icon));
      eventDetail = undefined as {clientIds: string[]} | undefined;

      // Select 'Device 2'.
      deviceChip.value = '1';
      deviceChip.dispatchEvent(new Event('change'));
      const action2 = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_DeviceFilterSelected', action2);
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertDeepEquals(['id3'], eventDetail.clientIds);
      assertFalse(deviceChip.options[0]!.selected);
      assertFalse(deviceChip.options[1]!.selected);
      assertTrue(deviceChip.options[2]!.selected);
      assertTrue(isVisible(icon));
    });
  });

  suite('TimePeriodFilter', function() {
    interface TimePeriodEventDetail {
      timePeriodOptionId: TimePeriodOptionId;
    }
    const options = [
      {
        id: TimePeriodOptionId.kAllTime,
        label: 'All time',
        beginTime: null,
        endTime: null,
      },
      {
        id: TimePeriodOptionId.kYesterday,
        label: 'Yesterday',
        beginTime: {internalValue: BigInt(1000)},
        endTime: {internalValue: BigInt(2000)},
      },
      {
        id: TimePeriodOptionId.kLastWeek,
        label: 'Last week',
        beginTime: {internalValue: BigInt(3000)},
        endTime: {internalValue: BigInt(4000)},
      },
    ];

    test('VisibilityAndInitialState', async () => {
      // Hidden unless the parent passes `showTimePeriodFilter`.
      assertFalse(!!element.shadowRoot.querySelector('#timePeriodSelect'));

      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      assertEquals(3, select.options.length);
      assertEquals('All time', select.options[0]!.textContent.trim());
      assertEquals('Yesterday', select.options[1]!.textContent.trim());
      assertEquals('Last week', select.options[2]!.textContent.trim());
      assertEquals(
          String(TimePeriodOptionId.kAllTime), select.options[0]!.value);
      assertEquals(
          String(TimePeriodOptionId.kYesterday), select.options[1]!.value);
      assertEquals(
          String(TimePeriodOptionId.kLastWeek), select.options[2]!.value);
      // "All time" is selected by default and no filter is active.
      assertTrue(select.options[0]!.selected);
      assertEquals(
          TimePeriodOptionId.kAllTime, element.selectedTimePeriodOptionId);
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    });

    test('ReflectsSelectionFromParent', async () => {
      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      element.selectedTimePeriodOptionId = TimePeriodOptionId.kLastWeek;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      assertFalse(select.options[0]!.selected);
      assertFalse(select.options[1]!.selected);
      assertTrue(select.options[2]!.selected);
      assertTrue(!!element.shadowRoot.querySelector('#clearAllButton'));
    });

    test('SelectionFiresFilterChanged', async () => {
      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      const icon = element.shadowRoot.querySelector<HTMLElement>(
          '.filter-chips cr-icon');
      assertTrue(!!icon);
      assertFalse(isVisible(icon));

      let eventDetail: TimePeriodEventDetail|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      // Select 'Yesterday'.
      select.value = String(TimePeriodOptionId.kYesterday);
      select.dispatchEvent(new Event('change'));
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertEquals(
          TimePeriodOptionId.kYesterday, eventDetail.timePeriodOptionId);
      assertEquals(
          TimePeriodOptionId.kYesterday, element.selectedTimePeriodOptionId);
      assertFalse(select.options[0]!.selected);
      assertTrue(select.options[1]!.selected);
      assertTrue(isVisible(icon));
      assertTrue(!!element.shadowRoot.querySelector('#clearAllButton'));
      eventDetail = undefined as TimePeriodEventDetail | undefined;

      // Select 'Last week'.
      select.value = String(TimePeriodOptionId.kLastWeek);
      select.dispatchEvent(new Event('change'));
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertEquals(
          TimePeriodOptionId.kLastWeek, eventDetail.timePeriodOptionId);
      assertTrue(select.options[2]!.selected);
      assertTrue(isVisible(icon));
      eventDetail = undefined as TimePeriodEventDetail | undefined;

      // Select 'All time' again.
      select.value = String(TimePeriodOptionId.kAllTime);
      select.dispatchEvent(new Event('change'));
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertEquals(TimePeriodOptionId.kAllTime, eventDetail.timePeriodOptionId);
      assertTrue(select.options[0]!.selected);
      assertFalse(isVisible(icon));
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    });

    test('ClearAllResetsTimePeriod', async () => {
      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      select.value = String(TimePeriodOptionId.kYesterday);
      select.dispatchEvent(new Event('change'));
      await microtasksFinished();

      const clearAllButton =
          element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
      assertTrue(!!clearAllButton);

      let eventDetail: TimePeriodEventDetail|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);
      clearAllButton.click();
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertEquals(TimePeriodOptionId.kAllTime, eventDetail.timePeriodOptionId);
      assertEquals(
          TimePeriodOptionId.kAllTime, element.selectedTimePeriodOptionId);
      assertTrue(select.options[0]!.selected);
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    });

    test('OpeningDropdownRecordsAction', async () => {
      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      assertEquals(0, browserService.getCallCount('recordAction'));

      select.dispatchEvent(new MouseEvent('mousedown'));
      assertDeepEquals(
          ['HistoryPage_OpenTimePeriodFilterSheet'],
          browserService.getArgs('recordAction'));
    });

    test('SelectionRecordsHistogram', async () => {
      const histogram = 'HistoryPage.TimePeriodFilterSelected';
      element.showTimePeriodFilter = true;
      element.timePeriodOptions = options;
      await microtasksFinished();

      const select = element.shadowRoot.querySelector<HTMLSelectElement>(
          '#timePeriodSelect');
      assertTrue(!!select);
      assertFalse(histogram in browserService.histogramMap);

      // Selecting an option records its id.
      select.value = String(TimePeriodOptionId.kYesterday);
      select.dispatchEvent(new Event('change'));
      await browserService.whenCalled('recordHistogram');
      assertEquals(
          1,
          browserService
              .histogramMap[histogram]![TimePeriodOptionId.kYesterday]);

      // Switching back to "All time" is recorded as well.
      browserService.resetResolver('recordHistogram');
      select.value = String(TimePeriodOptionId.kAllTime);
      select.dispatchEvent(new Event('change'));
      await browserService.whenCalled('recordHistogram');
      assertEquals(
          1,
          browserService.histogramMap[histogram]![TimePeriodOptionId.kAllTime]);

      // "Clear all" resets the filter without recording a selection.
      select.value = String(TimePeriodOptionId.kLastWeek);
      select.dispatchEvent(new Event('change'));
      await microtasksFinished();
      browserService.resetResolver('recordHistogram');
      const clearAllButton =
          element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
      assertTrue(!!clearAllButton);
      clearAllButton.click();
      await microtasksFinished();
      assertEquals(0, browserService.getCallCount('recordHistogram'));
      assertEquals(
          1,
          browserService
              .histogramMap[histogram]![TimePeriodOptionId.kLastWeek]);
      assertEquals(
          1,
          browserService.histogramMap[histogram]![TimePeriodOptionId.kAllTime]);
    });
  });

  suite('DomainFilter', function() {
    test('VisibilityAndSelectedState', async () => {
      // Hidden unless the parent passes `showDomainFilter`.
      assertFalse(!!element.shadowRoot.querySelector('#domainFilterChip'));

      element.domain = 'example.com';
      element.showDomainFilter = true;
      await microtasksFinished();
      const domainChip =
          element.shadowRoot.querySelector<HTMLElement>('#domainFilterChip');
      assertTrue(!!domainChip);
      assertEquals('example.com', domainChip.textContent.trim());
      const icon = domainChip.querySelector('cr-icon');
      assertTrue(!!icon);
      assertEquals('cr:check', icon.getAttribute('icon'));

      element.showDomainFilter = false;
      await microtasksFinished();
      assertFalse(!!element.shadowRoot.querySelector('#domainFilterChip'));
      // A hidden domain filter does not count as an active filter.
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    });

    test('ClearAllResetsDomain', async () => {
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));

      element.domain = 'example.com';
      element.showDomainFilter = true;
      await microtasksFinished();

      const clearAllButton =
          element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
      assertTrue(!!clearAllButton);

      let eventDetail: {domain: string}|undefined;
      element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                   eventDetail = e.detail;
                                                 }) as EventListener);

      clearAllButton.click();
      const action = await browserService.whenCalled('recordAction');
      assertEquals('HistoryPage_ClearAllFilters', action);
      await microtasksFinished();

      assertTrue(!!eventDetail);
      assertEquals('', eventDetail.domain);
      assertEquals('', element.domain);
      assertFalse(!!element.shadowRoot.querySelector('#domainFilterChip'));
      assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    });
  });

  test('FiltersWrapWhenTooNarrow', async () => {
    element.devices = [
      {name: 'Device 1', isLocalDevice: true, ids: ['id1']},
      {name: 'Device 2', isLocalDevice: false, ids: ['id2']},
    ];
    element.showDeviceFilter = true;
    element.domain = 'example.com';
    element.showDomainFilter = true;
    await microtasksFinished();

    const container =
        element.shadowRoot.querySelector<HTMLElement>('.filter-chip-container');
    const deviceFilterChip =
        element.shadowRoot.querySelector<HTMLElement>('#deviceFilterChip');
    const clearAllButton =
        element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
    assertTrue(!!container);
    assertTrue(!!deviceFilterChip);
    assertTrue(!!clearAllButton);

    // With enough space, all filters are on one line.
    element.style.width = '1000px';
    assertTrue(
        clearAllButton.getBoundingClientRect().top <
        deviceFilterChip.getBoundingClientRect().bottom);

    // Without enough space, the filters wrap instead of overflowing.
    element.style.width = '200px';
    assertTrue(
        clearAllButton.getBoundingClientRect().top >=
        deviceFilterChip.getBoundingClientRect().bottom);
    assertTrue(container.scrollWidth <= container.clientWidth);
  });

  test('ClearAllButton', async () => {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: true,
    });
    element.showActorFilter = true;
    element.showDeviceFilter = true;
    element.devices = [
      {name: 'Device 1', isLocalDevice: true, ids: ['id1', 'id2']},
      {name: 'Device 2', isLocalDevice: false, ids: ['id3']},
    ];
    await microtasksFinished();

    const actorFilterChip =
        element.shadowRoot.querySelector<HTMLSelectElement>('#actorFilterChip');
    const deviceFilterChip =
        element.shadowRoot.querySelector<HTMLSelectElement>(
            '#deviceFilterChip');
    assertTrue(!!actorFilterChip);
    assertTrue(!!deviceFilterChip);
    assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));

    // Selecting an actor filter shows the clear all button.
    actorFilterChip.value = 'user';
    actorFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();
    assertTrue(!!element.shadowRoot.querySelector('#clearAllButton'));

    // Selecting a device keeps the clear all button visible.
    deviceFilterChip.value = '0';
    deviceFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();
    assertTrue(!!element.shadowRoot.querySelector('#clearAllButton'));

    // Deselecting one filter while another is still active keeps the clear all
    // button visible.
    actorFilterChip.value = 'all';
    actorFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();
    assertTrue(!!element.shadowRoot.querySelector('#clearAllButton'));

    // Deselecting the last active filter hides the clear all button.
    deviceFilterChip.value = '-1';
    deviceFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();
    assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));

    // Clicking the clear all button resets all active filters and hides the
    // button.
    actorFilterChip.value = 'user';
    actorFilterChip.dispatchEvent(new Event('change'));
    deviceFilterChip.value = '0';
    deviceFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();

    const clearAllButton =
        element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
    assertTrue(!!clearAllButton);
    browserService.resetResolver('recordAction');

    let eventDetail: {
      userVisits: boolean,
      actorVisits: boolean,
      clientIds: string[],
      timePeriodOptionId: TimePeriodOptionId,
      domain: string,
    }|undefined;
    element.addEventListener('filter-changed', ((e: CustomEvent) => {
                                                 eventDetail = e.detail;
                                               }) as EventListener);

    clearAllButton.click();
    const action = await browserService.whenCalled('recordAction');
    assertEquals('HistoryPage_ClearAllFilters', action);
    await microtasksFinished();
    // Resetting filters should not record individual filter actions.
    assertEquals(1, browserService.getCallCount('recordAction'));

    assertFalse(!!element.shadowRoot.querySelector('#clearAllButton'));
    assertEquals('all', actorFilterChip.value);
    assertTrue(actorFilterChip.options[0]!.selected);
    assertEquals('-1', deviceFilterChip.value);
    assertTrue(deviceFilterChip.options[0]!.selected);

    assertTrue(!!eventDetail);
    assertTrue(eventDetail.userVisits);
    assertTrue(eventDetail.actorVisits);
    assertDeepEquals([], eventDetail.clientIds);
    assertEquals(TimePeriodOptionId.kAllTime, eventDetail.timePeriodOptionId);
    assertEquals('', eventDetail.domain);
  });

  test('ClearAllButtonFocusesFirstAvailableFilter', async () => {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: true,
    });
    element.devices = [
      {name: 'Device 1', isLocalDevice: true, ids: ['id1', 'id2']},
      {name: 'Device 2', isLocalDevice: false, ids: ['id3']},
    ];
    element.showActorFilter = true;
    element.showDeviceFilter = true;
    await microtasksFinished();

    const actorFilterChip =
        element.shadowRoot.querySelector<HTMLSelectElement>('#actorFilterChip');
    const deviceFilterChip =
        element.shadowRoot.querySelector<HTMLSelectElement>(
            '#deviceFilterChip');
    assertTrue(!!actorFilterChip);
    assertTrue(!!deviceFilterChip);

    // When both filters are shown, focus moves to the device filter (first).
    actorFilterChip.value = 'user';
    actorFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();

    let clearAllButton =
        element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
    assertTrue(!!clearAllButton);
    clearAllButton.focus();
    assertEquals(clearAllButton, element.shadowRoot.activeElement);
    clearAllButton.click();
    await microtasksFinished();

    assertEquals(deviceFilterChip, element.shadowRoot.activeElement);

    // When the device filter is hidden, focus moves to the actor filter.
    element.showDeviceFilter = false;
    actorFilterChip.value = 'user';
    actorFilterChip.dispatchEvent(new Event('change'));
    await microtasksFinished();

    clearAllButton =
        element.shadowRoot.querySelector<HTMLElement>('#clearAllButton');
    assertTrue(!!clearAllButton);
    clearAllButton.focus();
    assertEquals(clearAllButton, element.shadowRoot.activeElement);
    clearAllButton.click();
    await microtasksFinished();

    assertEquals(actorFilterChip, element.shadowRoot.activeElement);
  });

  test('FilterOrder', async () => {
    loadTimeData.overrideValues({
      isBrowsingHistoryFilterByActorEnabled: true,
    });
    element.showActorFilter = true;
    element.showDeviceFilter = true;
    element.showTimePeriodFilter = true;
    element.showDomainFilter = true;
    element.domain = 'example.com';
    await microtasksFinished();

    const filterIds = Array.from(
        element.shadowRoot.querySelectorAll(
            'select, #domainFilterChip, #clearAllButton'),
        el => el.id);
    assertDeepEquals(
        [
          'timePeriodSelect',
          'deviceFilterChip',
          'actorFilterChip',
          'domainFilterChip',
          'clearAllButton',
        ],
        filterIds);
  });
});
