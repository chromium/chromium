// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {IconContainerElement, TabGroupsModuleElement} from 'chrome://new-tab-page/lazy_load.js';
import {COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_DOT_PREFIX, COLOR_NEW_TAB_PAGE_MODULE_TAB_GROUPS_PREFIX, colorIdToString, NTPPluralStringProxyImpl, tabGroupsDescriptor, TabGroupsProxyImpl} from 'chrome://new-tab-page/lazy_load.js';
import {Color, TabGroupsPageHandlerRemote as PageHandlerRemote} from 'chrome://new-tab-page/new_tab_page.js';
import type {TabGroup} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrDialogElement} from 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import type {CrInputElement} from 'chrome://resources/cr_elements/cr_input/cr_input.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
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

  test('legacy mode renders no widget overflow menu', async () => {
    const module = await createModule([createTabGroup({id: 'g1'})]);

    assertFalse(!!module.shadowRoot.querySelector('.widget-more-button'));
    assertFalse(!!module.shadowRoot.querySelector('#rowActionMenu'));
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

    const GROUP_ID_1 = '00000000-0000-4000-8000-000000000001';
    const GROUP_ID_2 = '00000000-0000-4000-8000-000000000002';

    async function clickRowMenuItem(
        module: TabGroupsModuleElement, action: string, rowIndex: number) {
      module.shadowRoot
          .querySelectorAll<HTMLElement>(
              '.widget-more-button')[rowIndex]!.click();
      await microtasksFinished();
      module.shadowRoot.querySelector<CrActionMenuElement>('#rowActionMenu')!
          .querySelector<HTMLButtonElement>(
              `button[data-action="${action}"]`)!.click();
      await microtasksFinished();
    }

    async function setRenameValue(
        module: TabGroupsModuleElement, value: string) {
      const input =
          module.shadowRoot.querySelector<CrInputElement>('#renameInput')!;
      input.value = value;
      input.dispatchEvent(new CustomEvent('value-changed', {detail: {value}}));
      await microtasksFinished();
    }

    function pressEnterInRenameInput(module: TabGroupsModuleElement) {
      const init: KeyboardEventInit = {
        key: 'Enter',
        bubbles: true,
        cancelable: true,
      };
      module.shadowRoot.querySelector('#renameInput')!.dispatchEvent(
          new KeyboardEvent('keydown', init));
    }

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

    test('overflow menu closes open group and undo reopens it', async () => {
      const module = await createModule([
        createTabGroup({
          id: GROUP_ID_1,
          title: 'Active',
          totalTabCount: 3,
          isOpen: true,
          isOpenInCurrentWindow: true,
        }),
        createTabGroup({
          id: GROUP_ID_2,
          title: 'Saved',
          totalTabCount: 2,
          isOpen: false,
        }),
      ]);
      await microtasksFinished();

      const moreButton =
          module.shadowRoot.querySelector<HTMLElement>('.widget-more-button')!;
      moreButton.click();
      await microtasksFinished();

      const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
          '#rowActionMenu')!;
      assertTrue(menu.open);
      const closeItem =
          menu.querySelector<HTMLButtonElement>('button[data-action="close"]');
      assertTrue(!!closeItem);

      closeItem.click();
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('closeTabGroup'));
      assertDeepEquals(
          {value: GROUP_ID_1}, handler.getArgs('closeTabGroup')[0]);
      const undoBanner = module.shadowRoot.querySelector('#undoBanner');
      assertTrue(!!undoBanner);
      assertFalse(undoBanner.hasAttribute('role'));
      assertEquals(
          'Active closed, 3 tabs',
          module.shadowRoot.querySelector('#undoText')!.textContent.trim());

      // Focus lands on Undo so keyboard users don't land on a shifted row.
      const undoButton = module.shadowRoot.querySelector<HTMLButtonElement>(
          '#undoCloseButton')!;
      assertEquals(undoButton, module.shadowRoot.activeElement);

      // Closed group now renders with a hollow ring.
      const firstRow = module.shadowRoot.querySelector('.widget-row')!;
      assertTrue(
          firstRow.querySelector('.widget-color-dot')!.classList.contains(
              'closed-ring'));

      // Clicking Undo calls openTabGroup and hides the banner.
      undoButton.click();
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('openTabGroup'));
      assertEquals(GROUP_ID_1, handler.getArgs('openTabGroup')[0]);
      assertFalse(!!module.shadowRoot.querySelector('#undoBanner'));
      assertFalse(module.shadowRoot.querySelector('.widget-color-dot')!
                      .classList.contains('closed-ring'));

      // Focus moves from the removed Undo button to the reopened row.
      const activeElement = module.shadowRoot.activeElement;
      assertTrue(activeElement instanceof HTMLElement);
      assertTrue(activeElement.classList.contains('widget-row-button'));
      assertEquals(GROUP_ID_1, activeElement.dataset['id']);
    });

    test(
        'reopening overflow menu immediately after close keeps items',
        async () => {
          const module = await createModule([
            createTabGroup({id: GROUP_ID_1, title: 'Active', isOpen: true}),
          ]);

          const moreButton = module.shadowRoot.querySelector<HTMLElement>(
              '.widget-more-button')!;
          moreButton.click();
          await module.updateComplete;

          const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
              '#rowActionMenu')!;
          assertTrue(menu.open);

          const closeEvent = eventToPromise('close', menu);
          menu.close();
          moreButton.click();
          await module.updateComplete;
          assertTrue(menu.open);

          await closeEvent;
          await microtasksFinished();
          assertTrue(menu.open);
          assertTrue(!!menu.querySelector('button[data-action="close"]'));
        });

    test('overflow menu renames open group via dialog', async () => {
      const module = await createModule([
        createTabGroup({id: GROUP_ID_1, title: 'Old Name', isOpen: true}),
      ]);

      module.shadowRoot.querySelector<HTMLElement>(
                           '.widget-more-button')!.click();
      await microtasksFinished();

      const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
          '#rowActionMenu')!;
      menu.querySelector<HTMLButtonElement>(
              'button[data-action="rename"]')!.click();
      await microtasksFinished();

      const dialog =
          module.shadowRoot.querySelector<CrDialogElement>('#renameDialog');
      assertTrue(!!dialog);
      const input =
          module.shadowRoot.querySelector<CrInputElement>('#renameInput')!;
      assertEquals('Old Name', input.value);

      // Whitespace-only input disables Save.
      input.value = '   ';
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: '   '}}));
      await microtasksFinished();
      const saveButton = module.shadowRoot.querySelector<CrButtonElement>(
          '#renameConfirmButton')!;
      assertTrue(saveButton.disabled);

      // Valid trimmed title submits renameTabGroup and updates row title.
      input.value = '  New Name  ';
      input.dispatchEvent(
          new CustomEvent('value-changed', {detail: {value: '  New Name  '}}));
      await microtasksFinished();
      assertFalse(saveButton.disabled);
      saveButton.click();
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('renameTabGroup'));
      assertDeepEquals(
          [{value: GROUP_ID_1}, 'New Name'],
          handler.getArgs('renameTabGroup')[0]);
      assertEquals(
          'New Name',
          module.shadowRoot.querySelector(
                               '.widget-row-title')!.textContent.trim());
      assertFalse(!!module.shadowRoot.querySelector('#renameDialog'));
    });

    test('rename submits on Enter with collapsed whitespace', async () => {
      const module = await createModule([
        createTabGroup({id: GROUP_ID_1, title: 'Work', isOpen: true}),
      ]);
      await clickRowMenuItem(module, 'rename', 0);

      const input =
          module.shadowRoot.querySelector<CrInputElement>('#renameInput')!;
      assertEquals('256', input.getAttribute('maxlength'));
      const saveButton = module.shadowRoot.querySelector<CrButtonElement>(
          '#renameConfirmButton')!;

      // Whitespace-only keeps Save disabled and Enter is ignored.
      await setRenameValue(module, ' \n  ');
      assertTrue(saveButton.disabled);
      pressEnterInRenameInput(module);
      await microtasksFinished();
      assertEquals(0, handler.getCallCount('renameTabGroup'));
      assertTrue(!!module.shadowRoot.querySelector('#renameDialog'));

      // Over-length titles keep Save disabled.
      await setRenameValue(module, 'a'.repeat(257));
      assertTrue(saveButton.disabled);

      // Enter submits a normalized title.
      await setRenameValue(module, '  Renamed\n  Work  ');
      assertFalse(saveButton.disabled);
      pressEnterInRenameInput(module);
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('renameTabGroup'));
      assertDeepEquals(
          [{value: GROUP_ID_1}, 'Renamed Work'],
          handler.getArgs('renameTabGroup')[0]);
      assertEquals(
          'Renamed Work',
          module.shadowRoot.querySelector(
                               '.widget-row-title')!.textContent.trim());
      assertFalse(!!module.shadowRoot.querySelector('#renameDialog'));
    });

    test('rename ignores Enter while composing', async () => {
      const module = await createModule([
        createTabGroup({id: GROUP_ID_1, title: 'Work', isOpen: true}),
      ]);
      await clickRowMenuItem(module, 'rename', 0);
      await setRenameValue(module, 'Renamed');

      // Enter used to commit an IME composition must not submit the dialog.
      const init: KeyboardEventInit = {
        key: 'Enter',
        isComposing: true,
        bubbles: true,
        cancelable: true,
      };
      module.shadowRoot.querySelector('#renameInput')!.dispatchEvent(
          new KeyboardEvent('keydown', init));
      await microtasksFinished();
      assertEquals(0, handler.getCallCount('renameTabGroup'));
      assertTrue(!!module.shadowRoot.querySelector('#renameDialog'));
    });

    test('does not send non-UUID group ids over Mojo', async () => {
      // "Fake Data" groups use ids that are not valid UUIDs.
      const module = await createModule([
        createTabGroup({id: '0', title: 'Fake', isOpen: true}),
      ]);

      await clickRowMenuItem(module, 'rename', 0);
      await setRenameValue(module, 'Renamed');
      pressEnterInRenameInput(module);
      await microtasksFinished();
      assertEquals(0, handler.getCallCount('renameTabGroup'));
      assertEquals(
          'Renamed',
          module.shadowRoot.querySelector(
                               '.widget-row-title')!.textContent.trim());

      await clickRowMenuItem(module, 'close', 0);
      assertEquals(0, handler.getCallCount('closeTabGroup'));
      assertTrue(!!module.shadowRoot.querySelector('#undoBanner'));

      await clickRowMenuItem(module, 'delete', 0);
      assertEquals(0, handler.getCallCount('deleteTabGroup'));

      // Uppercase canonical UUIDs are normalized to lowercase for Mojo.
      const upperId = 'ABCDEF01-2345-4678-9ABC-DEF012345678';
      const upperModule = await createModule([
        createTabGroup({id: upperId, title: 'Upper', isOpen: true}),
      ]);
      await clickRowMenuItem(upperModule, 'close', 0);
      assertDeepEquals(
          {value: upperId.toLowerCase()}, handler.getArgs('closeTabGroup')[0]);
    });

    test('shows Leave group for non-owned shared groups', async () => {
      const module = await createModule([
        createTabGroup({
          id: GROUP_ID_1,
          title: 'Shared member',
          isSharedTabGroup: true,
          isOwner: false,
        }),
        createTabGroup({
          id: GROUP_ID_2,
          title: 'Shared owner',
          isSharedTabGroup: true,
          isOwner: true,
        }),
        createTabGroup({
          id: '00000000-0000-4000-8000-000000000003',
          title: 'Personal',
          isSharedTabGroup: false,
          isOwner: true,
        }),
      ]);
      const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
          '#rowActionMenu')!;
      const getDeleteItemText = async (rowIndex: number) => {
        module.shadowRoot
            .querySelectorAll<HTMLElement>(
                '.widget-more-button')[rowIndex]!.click();
        await microtasksFinished();
        const text = menu.querySelector('button[data-action="delete"]')
                         ?.textContent.trim();
        menu.close();
        await microtasksFinished();
        return text;
      };

      const leaveText =
          loadTimeData.getString('modulesTabGroupsWidgetLeaveGroup');
      const deleteText =
          loadTimeData.getString('modulesTabGroupsWidgetDeleteGroup');
      assertEquals(leaveText, await getDeleteItemText(0));
      assertEquals(deleteText, await getDeleteItemText(1));
      assertEquals(deleteText, await getDeleteItemText(2));
    });

    test('ignores stale refresh and reconciles undo', async () => {
      const open = createTabGroup({
        id: GROUP_ID_1,
        title: 'Active',
        isOpen: true,
        isOpenInCurrentWindow: true,
      });
      const saved = createTabGroup({id: GROUP_ID_2, title: 'Saved'});
      const module = await createModule([open, saved]);
      await microtasksFinished();
      const freshResponse = {tabGroups: [open, saved], showZeroState: false};

      // Delete starts a refresh that resolves late.
      const stale = new PromiseResolver<typeof freshResponse>();
      handler.setResultFor('getTabGroups', stale.promise);
      await clickRowMenuItem(module, 'delete', 1);
      assertEquals(1, handler.getCallCount('deleteTabGroup'));

      // An optimistic Close supersedes the in-flight refresh.
      await clickRowMenuItem(module, 'close', 0);
      assertTrue(!!module.shadowRoot.querySelector('#undoBanner'));

      stale.resolve({tabGroups: [open], showZeroState: false});
      await microtasksFinished();
      let rows = module.shadowRoot.querySelectorAll<HTMLElement>('.widget-row');
      assertEquals(2, rows.length);
      const isClosedRing = (row: HTMLElement) => {
        return row.querySelector('.widget-color-dot')!.classList.contains(
            'closed-ring');
      };
      assertTrue(isClosedRing(rows[0]!));
      assertTrue(!!module.shadowRoot.querySelector('#undoBanner'));

      // A delete whose group survives (confirmation pending) schedules a
      // refresh on window focus.
      handler.setPromiseResolveFor('getTabGroups', freshResponse);
      await clickRowMenuItem(module, 'delete', 1);
      await clickRowMenuItem(module, 'close', 0);
      assertTrue(!!module.shadowRoot.querySelector('#undoBanner'));

      // A fresh refresh showing the group open again clears Undo and restores
      // focus from the removed Undo banner back to the reopened row.
      module.shadowRoot.querySelector<HTMLElement>('#undoCloseButton')!.focus();
      handler.setPromiseResolveFor('getTabGroups', freshResponse);
      window.dispatchEvent(new Event('focus'));
      await microtasksFinished();
      rows = module.shadowRoot.querySelectorAll<HTMLElement>('.widget-row');
      assertFalse(isClosedRing(rows[0]!));
      assertFalse(!!module.shadowRoot.querySelector('#undoBanner'));
      assertEquals(
          rows[0]!.querySelector('.widget-row-button'),
          module.shadowRoot.activeElement);
    });

    test('overflow menu deletes closed group and refreshes list', async () => {
      const module = await createModule([
        createTabGroup({id: GROUP_ID_1, title: 'Closed Group', isOpen: false}),
      ]);

      handler.setPromiseResolveFor(
          'getTabGroups', {tabGroups: [], showZeroState: true});

      module.shadowRoot.querySelector<HTMLElement>(
                           '.widget-more-button')!.click();
      await microtasksFinished();

      const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
          '#rowActionMenu')!;
      assertFalse(!!menu.querySelector('button[data-action="close"]'));
      assertFalse(!!menu.querySelector('button[data-action="rename"]'));
      assertTrue(!!menu.querySelector('button[data-action="reopen"]'));
      const deleteItem = menu.querySelector<HTMLButtonElement>(
          'button[data-action="delete"]')!;
      deleteItem.click();
      await microtasksFinished();

      assertEquals(1, handler.getCallCount('deleteTabGroup'));
      assertDeepEquals(
          {value: GROUP_ID_1}, handler.getArgs('deleteTabGroup')[0]);
      assertTrue(!!module.shadowRoot.querySelector('#widgetZeroState'));
    });

    test(
        'overflow menu reopens closed group, cancels rename, and handles ' +
            'deferred delete refresh on window focus',
        async () => {
          const closedGroup = createTabGroup({
            id: GROUP_ID_1,
            title: 'Archived',
            isOpen: false,
            tabTitles: [],
          });
          const module = await createModule([closedGroup]);
          await microtasksFinished();

          // Singular footer count and empty tab titles column.
          assertEquals(
              '1 group',
              module.shadowRoot.querySelector(
                                   '#widgetFooterCount')!.textContent.trim());
          assertEquals(
              '',
              module.shadowRoot.querySelector(
                                   '.widget-col-tabs')!.textContent.trim());

          // Steady-state footer button creates a new group with SteadyState
          // metric.
          module.shadowRoot
              .querySelector<HTMLButtonElement>(
                  '#widgetCreateNewButton')!.click();
          await microtasksFinished();
          assertEquals(1, handler.getCallCount('createNewTabGroup'));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.TabGroups.CreateNewTabGroup.SteadyState'));

          // Deferred delete: immediate refresh still includes the group (as if
          // confirmation dialog is open), then focus return triggers a second
          // refresh that reflects deletion.
          handler.setPromiseResolveFor(
              'getTabGroups', {tabGroups: [closedGroup], showZeroState: false});
          module.shadowRoot.querySelector<HTMLElement>(
                               '.widget-more-button')!.click();
          await microtasksFinished();
          const menu = module.shadowRoot.querySelector<CrActionMenuElement>(
              '#rowActionMenu')!;
          menu.querySelector<HTMLButtonElement>(
                  'button[data-action="delete"]')!.click();
          await microtasksFinished();
          assertEquals(1, handler.getCallCount('deleteTabGroup'));
          assertEquals(
              1, module.shadowRoot.querySelectorAll('.widget-row').length);

          // Simulate dialog closed and window regaining focus -> refreshes
          // once.
          const getCallsBeforeFocus = handler.getCallCount('getTabGroups');
          handler.setPromiseResolveFor('getTabGroups', {
            tabGroups: [closedGroup],
            showZeroState: false,
          });
          window.dispatchEvent(new Event('focus'));
          await microtasksFinished();
          assertEquals(
              getCallsBeforeFocus + 1, handler.getCallCount('getTabGroups'));

          // Reopen from overflow menu opens the group and marks it open.
          module.shadowRoot.querySelector<HTMLElement>(
                               '.widget-more-button')!.click();
          await microtasksFinished();
          menu.querySelector<HTMLButtonElement>(
                  'button[data-action="reopen"]')!.click();
          await microtasksFinished();
          assertEquals(1, handler.getCallCount('openTabGroup'));
          assertEquals(GROUP_ID_1, handler.getArgs('openTabGroup')[0]);

          // Cancel inside rename dialog closes it without calling rename RPC.
          module.shadowRoot.querySelector<HTMLElement>(
                               '.widget-more-button')!.click();
          await microtasksFinished();
          menu.querySelector<HTMLButtonElement>(
                  'button[data-action="rename"]')!.click();
          await microtasksFinished();
          const cancelButton = module.shadowRoot.querySelector<CrButtonElement>(
              '#renameDialog .cancel-button')!;
          cancelButton.click();
          await microtasksFinished();
          assertEquals(0, handler.getCallCount('renameTabGroup'));
          assertFalse(!!module.shadowRoot.querySelector('#renameDialog'));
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
          await new Promise<void>(r => {
            requestAnimationFrame(() => requestAnimationFrame(() => r()));
          });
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
          await new Promise<void>(r => {
            requestAnimationFrame(() => requestAnimationFrame(() => r()));
          });
          await microtasksFinished();
          assertEquals(
              6, module.shadowRoot.querySelectorAll('.widget-row').length);
        });
  });
});
