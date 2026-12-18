// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {IconContainerElement, TabGroupsModuleElement} from 'chrome://new-tab-page/lazy_load.js';
import {COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX, COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX, colorIdToString, NTPPluralStringProxyImpl, tabGroupsDescriptor, TabGroupsProxyImpl} from 'chrome://new-tab-page/lazy_load.js';
import {Color, TabGroupsPageHandlerRemote as PageHandlerRemote} from 'chrome://new-tab-page/new_tab_page.js';
import type {TabGroup} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {TestPluralStringProxy} from 'chrome://webui-test/test_plural_string_proxy.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

suite('NewTabPageModulesTabGroupsModuleTest', () => {
  let handler: TestMock<PageHandlerRemote>;
  let metrics: MetricsTracker;

  setup(() => {
    loadTimeData.overrideValues({widgetPlatformEnabled: false});
    handler = installMock(
        PageHandlerRemote,
        mock => TabGroupsProxyImpl.setInstance(new TabGroupsProxyImpl(mock)));
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metrics = fakeMetricsPrivate();
  });

  function createTabGroup(overrides: Partial<TabGroup> = {}): TabGroup {
    return {
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: [],
      totalTabCount: 1,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
      ...overrides,
    };
  }

  async function createModule(
      tabGroups: TabGroup[]|null,
      showZeroState: boolean = false): Promise<TabGroupsModuleElement> {
    handler.setPromiseResolveFor('getTabGroups', {tabGroups, showZeroState});
    const module =
        await tabGroupsDescriptor.initialize(0) as TabGroupsModuleElement;
    document.body.append(module);
    await microtasksFinished();
    return module;
  }

  test('create module', async () => {
    // Arrange.
    const tabGroups: TabGroup[] = [
      {
        id: '0',
        color: Color.kBlue,
        title: 'Tab Group 1',
        updateTime: 'Recently used',
        deviceName: 'Test Device',
        faviconUrls: [
          'https://www.google.com',
          'https://www.youtube.com',
          'https://www.wikipedia.org',
          'https://maps.google.com',
        ],
        totalTabCount: 4,
        isSharedTabGroup: true,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
      {
        id: '0',
        color: Color.kGrey,
        title: 'Tab Group 2',
        updateTime: 'Recently used',
        deviceName: 'Test Device',
        faviconUrls: [
          'https://www.google.com',
          'https://www.youtube.com',
          'https://www.wikipedia.org',
          'https://maps.google.com',
        ],
        totalTabCount: 8,
        isSharedTabGroup: false,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
      {
        id: '0',
        color: Color.kRed,
        title: 'Tab Group 3',
        updateTime: 'Recently used',
        deviceName: null,
        faviconUrls: [
          'https://www.google.com',
          'https://www.youtube.com',
          'https://www.wikipedia.org',
          'https://maps.google.com',
        ],
        totalTabCount: 188,
        isSharedTabGroup: true,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
    ];
    const module = await createModule(tabGroups);

    // Assert.
    // Verify the module was created and is visible.
    assertTrue(!!module);
    assertTrue(isVisible(module.shadowRoot.querySelector('ntp-module-header')));

    // Verify the tab groups info is correct.
    const groups =
        module.shadowRoot.querySelectorAll<HTMLAnchorElement>('.tab-group');
    assertTrue(!!groups);
    assertEquals(tabGroups.length, groups.length);

    for (let i = 0; i < groups.length; ++i) {
      assertTrue(
          groups[i]!.querySelector('.color-dot')!.getAttribute('style')!
              .includes(`background-color: var(${
                  colorIdToString(
                      COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX,
                      tabGroups[i]!.color)})`));
      assertEquals(
          `Tab Group ${i + 1}`,
          groups[i]!.querySelector('.tab-group-title')!.textContent);
      const iconContainer =
          groups[i]!.querySelector<IconContainerElement>('ntp-icon-container')!;
      assertTrue(!!iconContainer);
      assertDeepEquals(tabGroups[i]!.faviconUrls, iconContainer.faviconUrls);
      assertEquals(tabGroups[i]!.totalTabCount, iconContainer.totalTabCount);
      assertTrue(iconContainer.getAttribute('style')!.includes(
          `background-color: var(${
              colorIdToString(
                  COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX,
                  tabGroups[i]!.color)})`));
      const sharedTabGroupIcon =
          groups[i]!.querySelector<CrIconElement>('#sharedTabGroupIcon');
      assertEquals(tabGroups[i]!.isSharedTabGroup, !!sharedTabGroupIcon);
    }

    // Verify that optional device info is parsed correclty.
    assertEquals(
        'Recently used • Test Device',
        groups[0]!.querySelector('.tab-group-description')!.textContent);
    assertEquals(
        'Recently used • Test Device',
        groups[1]!.querySelector('.tab-group-description')!.textContent);
    assertEquals(
        'Recently used',
        groups[2]!.querySelector('.tab-group-description')!.textContent);
  });

  test('module not created when getTabGroups returns null', async () => {
    const module = await createModule(null);
    assertFalse(!!module);
  });

  function getIconContainerElement(
      module: TabGroupsModuleElement, index: number): IconContainerElement {
    const groups =
        module.shadowRoot.querySelectorAll<HTMLAnchorElement>('.tab-group');
    return groups[index]!.querySelector<IconContainerElement>(
        'ntp-icon-container')!;
  }

  test('show empty cells if there are less than four tabs', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: ['https://www.google.com'],
      totalTabCount: 1,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);

    // Assert.
    const iconContainer = getIconContainerElement(module, 0);
    const cells = iconContainer.shadowRoot.querySelectorAll('.cell');
    assertEquals(4, cells.length);

    const iconCells = iconContainer.shadowRoot.querySelectorAll('.cell.icon');
    const emptyCells = iconContainer.shadowRoot.querySelectorAll('.cell.empty');
    const overflowCells =
        iconContainer.shadowRoot.querySelectorAll('.cell.overflow-count');
    assertEquals(1, iconCells.length);
    assertEquals(3, emptyCells.length);
    assertEquals(0, overflowCells.length);
  });

  test('show four favicons when there are exactly four tabs', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: [
        'https://www.google.com',
        'https://www.youtube.com',
        'https://www.wikipedia.org',
        'https://maps.google.com',
      ],
      totalTabCount: 4,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);

    // Assert.
    const iconContainer = getIconContainerElement(module, 0);
    const cells = iconContainer.shadowRoot.querySelectorAll('.cell');
    assertEquals(4, cells.length);

    const iconCells = iconContainer.shadowRoot.querySelectorAll('.cell.icon');
    const overflowCells =
        iconContainer.shadowRoot.querySelectorAll('.cell.overflow-count');
    assertEquals(4, iconCells.length);
    assertEquals(0, overflowCells.length);
  });

  test('show +N when more than one tab remains', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: [
        'https://www.google.com',
        'https://www.youtube.com',
        'https://www.wikipedia.org',
        'https://maps.google.com',
      ],
      totalTabCount: 8,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);

    // Assert.
    const iconContainer = getIconContainerElement(module, 0);
    const cells = iconContainer.shadowRoot.querySelectorAll('.cell');
    assertEquals(4, cells.length);

    const iconCells = iconContainer.shadowRoot.querySelectorAll('.cell.icon');
    const overflowCells =
        iconContainer.shadowRoot.querySelectorAll('.cell.overflow-count');
    assertEquals(3, iconCells.length);
    assertEquals(1, overflowCells.length);

    const overflowText = overflowCells[0]!.textContent.trim();
    assertEquals('+5', overflowText);
  });

  test('caps at 99+ when more than 99 tabs remain', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: [
        'https://www.google.com',
        'https://www.youtube.com',
        'https://www.wikipedia.org',
        'https://maps.google.com',
      ],
      totalTabCount: 188,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);

    // Assert.
    const iconContainer = getIconContainerElement(module, 0);
    const cells = iconContainer.shadowRoot.querySelectorAll('.cell');
    assertEquals(4, cells.length);

    const iconCells = iconContainer.shadowRoot.querySelectorAll('.cell.icon');
    const overflowCells =
        iconContainer.shadowRoot.querySelectorAll('.cell.overflow-count');
    assertEquals(3, iconCells.length);
    assertEquals(1, overflowCells.length);

    const overflowText = overflowCells[0]!.textContent.trim();
    assertEquals('99+', overflowText);
  });

  test('action menu - open and close info dialog', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: ['https://www.google.com'],
      totalTabCount: 1,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);

    // Assert.
    // Open the dialog.
    assertTrue(!!module);
    const headerElement = module.shadowRoot.querySelector('ntp-module-header');
    assertTrue(!!headerElement);
    const infoButton =
        headerElement.shadowRoot.querySelector<HTMLButtonElement>('#info');
    assertTrue(!!infoButton);
    infoButton.click();
    await microtasksFinished();
    const dialog = module.shadowRoot.querySelector('ntp-info-dialog');
    assertTrue(!!dialog);

    // Validate dialog text.
    const text = dialog.textContent.replace(/\s+/g, ' ').trim();
    assertTrue(text.includes(
        'You’re seeing your recently used tab groups to help you easily pick up where you left off.'));
    assertTrue(text.includes(
        'You can manage settings from the card menu or see more options in Customize Chrome.'));

    // Close the dialog.
    dialog.dispatchEvent(new CustomEvent('close'));
    await microtasksFinished();
    assertFalse(!!module.shadowRoot.querySelector('ntp-info-dialog'));
  });


  test('action menu - disable button fires disable toast', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Tab Group',
      updateTime: 'Recently used',
      deviceName: 'Test Device',
      faviconUrls: ['https://www.google.com'],
      totalTabCount: 1,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);
    assertTrue(!!module);

    // Act.
    const whenFired = eventToPromise('disable-module', module);
    const headerElement = module.shadowRoot.querySelector('ntp-module-header');
    assertTrue(!!headerElement);
    headerElement.dispatchEvent(new Event('disable-button-click'));

    // Assert.
    const {detail} = await whenFired;
    assertEquals(
        loadTimeData.getString('modulesTabGroupsDisableToastMessage'),
        detail.message);
  });

  test('create new tab group from the footer button', async () => {
    // Arrange.
    const module = await createModule([{
      id: '0',
      color: Color.kBlue,
      title: 'Group',
      updateTime: 'Recently used',
      deviceName: null,
      faviconUrls: ['https://www.google.com'],
      totalTabCount: 1,
      isSharedTabGroup: false,
      isOpen: false,
      isOpenInCurrentWindow: false,
      isOwner: true,
      tabTitles: [],
    }]);
    assertTrue(!!module);

    const createNewTabGroupButton =
        module.shadowRoot.querySelector<CrButtonElement>(
            '#createNewTabGroupFooterButton');
    assertTrue(!!createNewTabGroupButton);
    assertTrue(isVisible(createNewTabGroupButton));

    // Act.
    createNewTabGroupButton.click();
    await microtasksFinished();

    // Assert.
    assertEquals(1, handler.getCallCount('createNewTabGroup'));
    assertEquals(1, metrics.count('NewTabPage.TabGroups.CreateNewTabGroup'));
    assertEquals(
        1, metrics.count('NewTabPage.TabGroups.CreateNewTabGroup.SteadyState'));
  });

  test('open a tab group and fire openTabGroup with the group ID', async () => {
    // Arrange.
    const module = await createModule([
      {
        id: '0',
        color: Color.kBlue,
        title: 'Group 1',
        updateTime: 'Recently used',
        deviceName: null,
        faviconUrls: ['https://www.google.com'],
        totalTabCount: 1,
        isSharedTabGroup: false,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
      {
        id: '1',
        color: Color.kBlue,
        title: 'Group 2',
        updateTime: 'Recently used',
        deviceName: null,
        faviconUrls: [],
        totalTabCount: 0,
        isSharedTabGroup: false,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
    ]);
    assertTrue(!!module);

    const groups =
        module.shadowRoot.querySelectorAll<HTMLAnchorElement>('.tab-group');
    assertEquals(2, groups.length);

    const index = 1;

    // Act.
    groups[index]!.click();
    await microtasksFinished();

    // Assert.
    assertEquals(1, handler.getCallCount('openTabGroup'));
    assertEquals(
        1, metrics.count('NewTabPage.TabGroups.ClickTabGroupIndex', index));
    const groupId = handler.getArgs('openTabGroup')[0];
    assertEquals(`${index}`, groupId);
  });

  test('do not show zero-state card when there are no tab groups', async () => {
    // Arrange.
    const module = await createModule([]);

    // Assert.
    assertFalse(!!module);
  });

  test('compute aria lables for tab groups', async () => {
    // Arrange.
    const pluralString = new TestPluralStringProxy();
    pluralString.text = '2 tabs';
    NTPPluralStringProxyImpl.setInstance(pluralString);

    const module = await createModule([
      {
        id: '0',
        color: Color.kBlue,
        title: 'Group 1',
        updateTime: 'Recently used',
        deviceName: 'Test Device',
        faviconUrls: [],
        totalTabCount: 2,
        isSharedTabGroup: true,
        isOpen: false,
        isOpenInCurrentWindow: false,
        isOwner: true,
        tabTitles: [],
      },
    ]);
    assertTrue(!!module);

    const groups =
        module.shadowRoot.querySelectorAll<CrButtonElement>('.tab-group');
    assertEquals(1, groups.length);

    // Assert.
    const expectedLabel = '2 tabs Group 1 Recently used • Test Device shared';
    assertEquals(expectedLabel, groups[0]!.getAttribute('aria-label'));
  });

  suite('with zero state flag enabled', () => {
    test('show zero state card when there are no tab groups', async () => {
      // Arrange.
      const module = await createModule([], true);

      // Assert.
      // The module must still exist without tab groups data.
      assertTrue(!!module);
      assertTrue(
          isVisible(module.shadowRoot.querySelector('ntp-module-header')));

      // The zero-state container should be present and visible.
      const zeroStateContainer =
          module.shadowRoot.querySelector('#zeroTabGroupsContainer');
      assertTrue(!!zeroStateContainer);
      assertTrue(isVisible(zeroStateContainer));

      // Tab group rows should be absent.
      const tabGroupContainers =
          module.shadowRoot.querySelectorAll('.tab-group-container');
      assertEquals(0, tabGroupContainers.length);

      // Verify strings.
      assertEquals(
          'Stay organized with tab groups',
          zeroStateContainer.querySelector(
                                '#zeroTabGroupsTitle')!.textContent.trim());
      assertEquals(
          'You can group tabs to keep related pages together and saved across your devices',
          zeroStateContainer.querySelector(
                                '#zeroTabGroupsText')!.textContent.trim());
    });

    test('create new tab group from the zero state card', async () => {
      // Arrange.
      const module = await createModule([], true);
      assertTrue(!!module);

      const createNewTabGroupButton =
          module.shadowRoot.querySelector<HTMLButtonElement>(
              '#createNewTabGroupButton');
      assertTrue(!!createNewTabGroupButton);
      assertTrue(isVisible(createNewTabGroupButton));

      // Act.
      createNewTabGroupButton.click();
      await microtasksFinished();

      // Assert.
      assertEquals(1, handler.getCallCount('createNewTabGroup'));
      assertEquals(1, metrics.count('NewTabPage.TabGroups.CreateNewTabGroup'));
      assertEquals(
          1, metrics.count('NewTabPage.TabGroups.CreateNewTabGroup.ZeroState'));
    });
  });

  suite('WidgetPlatform', () => {
    class WidgetPluralStringProxy extends TestPluralStringProxy {
      override getPluralString(messageName: string, itemCount: number) {
        this.methodCalled('getPluralString', {messageName, itemCount});
        if (messageName === 'modulesTabGroupsWidgetGroupCount') {
          return Promise.resolve(
              itemCount === 1 ? '1 group' : `${itemCount} groups`);
        }
        if (messageName === 'modulesTabGroupsWidgetTabsMore') {
          return Promise.resolve(
              itemCount === 1 ? '$1 and 1 more' : `$1 and ${itemCount} more`);
        }
        return Promise.resolve(itemCount === 1 ? '1 tab' : `${itemCount} tabs`);
      }
    }

    setup(() => {
      document.body.toggleAttribute('widget-platform-enabled', true);
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        modulesTabGroupsWidgetRowMeta: '$1 · $2',
        modulesTabGroupsWidgetRowAriaLabel: '$1, $2. $3',
      });
      NTPPluralStringProxyImpl.setInstance(new WidgetPluralStringProxy());
    });

    teardown(() => {
      document.body.toggleAttribute('widget-platform-enabled', false);
    });

    test(
        'renders refreshed rows with open dot, closed ring, and columns',
        async () => {
          const module = await createModule([
            createTabGroup({
              id: 'g1',
              color: Color.kRed,
              title: 'NTP',
              updateTime: 'Recently used',
              deviceName: null,
              totalTabCount: 5,
              isSharedTabGroup: true,
              isOpen: true,
              isOpenInCurrentWindow: true,
              tabTitles: ['Spec', 'Bugs', 'Figma'],
            }),
            createTabGroup({
              id: 'g2',
              color: Color.kBlue,
              title: 'Work',
              updateTime: 'Used 1 day ago',
              deviceName: 'Pixel 9',
              totalTabCount: 2,
              isSharedTabGroup: false,
              isOpen: true,
              isOpenInCurrentWindow: false,
              tabTitles: ['Mail', 'Chat'],
            }),
            createTabGroup({
              id: 'g3',
              color: Color.kGreen,
              title: 'Iceland',
              updateTime: 'Used 1 week ago',
              deviceName: null,
              totalTabCount: 1,
              isSharedTabGroup: false,
              isOpen: false,
              isOpenInCurrentWindow: false,
              tabTitles: ['Blue Lagoon'],
            }),
          ]);
          await microtasksFinished();

          assertTrue(!!module);
          assertEquals(
              0, module.shadowRoot.querySelectorAll('.tab-group').length);

          const rows =
              module.shadowRoot.querySelectorAll<HTMLElement>('.widget-row');
          assertEquals(3, rows.length);

          // Open in current window: solid dot, "Open here", "Go to" button.
          const dot0 =
              rows[0]!.querySelector<HTMLElement>('.widget-color-dot')!;
          assertFalse(dot0.classList.contains('closed-ring'));
          assertTrue(dot0.getAttribute('style')!.includes('background-color'));
          assertEquals(
              '5 tabs · Open here',
              rows[0]!.querySelector('.widget-row-meta')!.textContent.trim());
          assertEquals(
              'Spec, Bugs, Figma and 2 more',
              rows[0]!.querySelector('.widget-col-tabs')!.textContent.trim());
          assertEquals(
              'This computer',
              rows[0]!.querySelector('.widget-col-device')!.textContent.trim());
          assertEquals(
              'Go to',
              rows[0]!.querySelector(
                          '.widget-action-button')!.textContent.trim());
          assertTrue(!!rows[0]!.querySelector('.widget-shared-icon'));

          // Open in another window: solid dot, "Open in another window".
          assertEquals(
              '2 tabs · Open in another window',
              rows[1]!.querySelector('.widget-row-meta')!.textContent.trim());
          assertEquals(
              'Mail, Chat',
              rows[1]!.querySelector('.widget-col-tabs')!.textContent.trim());
          assertEquals(
              'Pixel 9',
              rows[1]!.querySelector('.widget-col-device')!.textContent.trim());

          // Closed group: hollow ring, updateTime, "Reopen" button.
          const dot2 =
              rows[2]!.querySelector<HTMLElement>('.widget-color-dot')!;
          assertTrue(dot2.classList.contains('closed-ring'));
          assertTrue(dot2.getAttribute('style')!.includes('border-color'));
          assertEquals(
              '1 tab · Used 1 week ago',
              rows[2]!.querySelector('.widget-row-meta')!.textContent.trim());
          assertEquals(
              'Reopen',
              rows[2]!.querySelector(
                          '.widget-action-button')!.textContent.trim());

          // Footer group count.
          assertEquals(
              '3 groups',
              module.shadowRoot.querySelector(
                                   '#widgetFooterCount')!.textContent.trim());
        });

    test('row button and action pill open group', async () => {
      const module = await createModule([
        createTabGroup({id: 'open-1', title: 'Open', isOpen: true}),
        createTabGroup({id: 'closed-1', title: 'Closed', isOpen: false}),
      ]);

      const rowButtons = module.shadowRoot.querySelectorAll<HTMLButtonElement>(
          '.widget-row-button');
      assertEquals(2, rowButtons.length);
      rowButtons[0]!.click();
      await microtasksFinished();
      assertEquals(1, handler.getCallCount('openTabGroup'));
      assertEquals('open-1', handler.getArgs('openTabGroup')[0]);
      assertEquals(
          1, metrics.count('NewTabPage.TabGroups.ClickTabGroupIndex', 0));

      // Clicking the Reopen pill on a closed row opens it and prepends it to
      // the open section without double-firing the row button handler.
      const rows =
          module.shadowRoot.querySelectorAll<HTMLElement>('.widget-row');
      const reopenButton =
          rows[1]!.querySelector<HTMLButtonElement>('.widget-action-button')!;
      reopenButton.click();
      await microtasksFinished();
      assertEquals(2, handler.getCallCount('openTabGroup'));
      assertEquals('closed-1', handler.getArgs('openTabGroup')[1]);
      assertEquals(
          'Closed',
          module.shadowRoot.querySelector(
                               '.widget-row-title')!.textContent.trim());
    });

    test(
        'renders singular footer count, empty tab titles, creates new group',
        async () => {
          const module = await createModule([createTabGroup({
            id: 'g-single',
            title: 'Archived',
            isOpen: false,
            tabTitles: [],
          })]);
          await microtasksFinished();

          assertEquals(
              '1 group',
              module.shadowRoot.querySelector(
                                   '#widgetFooterCount')!.textContent.trim());
          assertEquals(
              '',
              module.shadowRoot.querySelector(
                                   '.widget-col-tabs')!.textContent.trim());

          module.shadowRoot
              .querySelector<HTMLButtonElement>(
                  '#widgetCreateNewButton')!.click();
          await microtasksFinished();
          assertEquals(1, handler.getCallCount('createNewTabGroup'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.TabGroups.CreateNewTabGroup.SteadyState'));
        });

    test(
        'shows refreshed zero state when empty and creates new group',
        async () => {
          const module = await createModule([], false);
          assertTrue(!!module);

          const zeroState = module.shadowRoot.querySelector('#widgetZeroState');
          assertTrue(!!zeroState);
          assertTrue(isVisible(zeroState));
          assertEquals(
              'No tab groups yet',
              module.shadowRoot.querySelector('#widgetZeroStateTitle')!
                  .textContent.trim());
          assertFalse(!!module.shadowRoot.querySelector('#widgetFooterCount'));

          const createButton =
              module.shadowRoot.querySelector<HTMLButtonElement>(
                  '#widgetCreateNewButton')!;
          createButton.click();
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('createNewTabGroup'));
          assertEquals(
              1, metrics.count('NewTabPage.TabGroups.CreateNewTabGroup'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.TabGroups.CreateNewTabGroup.ZeroState'));
        });

    test(
        'truncates to whole rows in a fixed-height card and expands on resize',
        async () => {
          const wrapper = document.createElement('div');
          wrapper.style.height = '220px';
          wrapper.style.width = '312px';
          document.body.appendChild(wrapper);

          const groups = Array.from(
              {length: 6},
              (_, i) => createTabGroup({id: `g${i}`, title: `Group ${i}`}));
          handler.setPromiseResolveFor(
              'getTabGroups', {tabGroups: groups, showZeroState: false});
          const module =
              await tabGroupsDescriptor.initialize(0) as TabGroupsModuleElement;
          wrapper.appendChild(module);
          await microtasksFinished();
          await new Promise<void>(r => requestAnimationFrame(() => r()));
          await microtasksFinished();

          const initialRows =
              module.shadowRoot.querySelectorAll('.widget-row').length;
          assertTrue(initialRows >= 1 && initialRows < 6);

          // Expanding container height allows all 6 rows to render.
          wrapper.style.height = '480px';
          await new Promise<void>(
              r => requestAnimationFrame(
                  () => requestAnimationFrame(() => r())));
          await microtasksFinished();
          assertEquals(
              6, module.shadowRoot.querySelectorAll('.widget-row').length);
        });

    test('renders singular remaining tab titles summary', async () => {
      const module = await createModule([createTabGroup({
        id: 'g1',
        totalTabCount: 3,
        tabTitles: ['Spec', 'Bugs'],
      })]);
      await microtasksFinished();

      assertEquals(
          'Spec, Bugs and 1 more',
          module.shadowRoot.querySelector('.widget-col-tabs')
              ?.textContent.trim());
    });

    test(
        'reattaches resize observer after DOM disconnect and reconnect',
        async () => {
          const wrapper = document.createElement('div');
          wrapper.style.height = '220px';
          wrapper.style.width = '312px';
          document.body.appendChild(wrapper);

          const groups = Array.from(
              {length: 6},
              (_, i) => createTabGroup({id: `g${i}`, title: `Group ${i}`}));
          handler.setPromiseResolveFor(
              'getTabGroups', {tabGroups: groups, showZeroState: false});
          const module =
              await tabGroupsDescriptor.initialize(0) as TabGroupsModuleElement;
          wrapper.appendChild(module);
          await microtasksFinished();
          await new Promise<void>(r => requestAnimationFrame(() => r()));
          await microtasksFinished();

          const initialRows =
              module.shadowRoot.querySelectorAll('.widget-row').length;
          assertTrue(initialRows >= 1 && initialRows < 6);

          // Move the module out of and back into the DOM without changing
          // any properties, as happens during drag-and-drop reordering.
          module.remove();
          wrapper.appendChild(module);
          await new Promise<void>(r => requestAnimationFrame(() => r()));
          await microtasksFinished();

          // Resizing after reconnect still updates the visible rows.
          wrapper.style.height = '480px';
          await new Promise<void>(
              r => requestAnimationFrame(
                  () => requestAnimationFrame(() => r())));
          await microtasksFinished();
          assertEquals(
              6, module.shadowRoot.querySelectorAll('.widget-row').length);
        });
  });
});
