// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {PresetChipElement} from 'chrome://new-tab-page/lazy_load.js';
import {WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import type {PresetDetails, WidgetPlatformPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {WIDGET_PRESETS_CHIP_ELEMENT_ID, WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {TrackedElementManager} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {TrackedElementProxyImpl} from 'chrome://resources/js/tracked_element/tracked_element_proxy.js';
import {TrackedElementHandlerRemote, TrackedElementManagerCallbackRouter} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import type {TrackedElementIdentifier} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../test_support.js';

function createPresetDetails(
    id: string, label: string, edited = false): PresetDetails {
  return {
    id,
    label,
    description: `${label} description`,
    onboardingThumbnailUrl: `chrome://new-tab-page/${id}.png`,
    edited,
    sidePanelDescription: `${label} side panel description`,
  };
}

const TEST_PRESET_DETAILS: PresetDetails[] = [
  createPresetDetails('classic', 'Classic'),
  createPresetDetails('productivity', 'Productivity'),
  createPresetDetails('zen', 'Zen'),
];

suite('NewTabPagePresetChipTest', () => {
  let presetChip: PresetChipElement;
  let widgetPlatformHandler: TestMock<WidgetPlatformPageHandlerRemote>;
  let widgetPlatformCallbackRouterRemote: WidgetPlatformPageRemote;
  let trackedElementHandler: TestMock<TrackedElementHandlerRemote>&
      TrackedElementHandlerRemote;

  async function pushState(activePresetId: string|null, previewing = false) {
    widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
      activePresetId,
      layout: [],
      previewing,
      browseWidgetsDismissed: false,
    });
    await widgetPlatformCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function pushPresetDetails(presets: PresetDetails[]) {
    widgetPlatformCallbackRouterRemote.setWidgetPresetDetails(presets);
    await widgetPlatformCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    trackedElementHandler = TestMock.fromClass(TrackedElementHandlerRemote);
    TrackedElementProxyImpl.setInstance({
      callbackRouter: new TrackedElementManagerCallbackRouter(),
      getHandler: () => trackedElementHandler,
    });
    widgetPlatformHandler =
        installMock(WidgetPlatformPageHandlerRemote, mock => {
          const {instance, remote} =
              widgetPlatformProxyFactory.createForTest(mock);
          widgetPlatformProxyFactory.setInstance(instance);
          widgetPlatformCallbackRouterRemote = remote;
        });
    WidgetPlatformProxy.resetInstanceForTesting();
    presetChip = document.createElement('ntp-preset-chip');
    document.body.appendChild(presetChip);
    await pushState('classic');
    await pushPresetDetails(TEST_PRESET_DETAILS);
  });

  function getPresetButton(): HTMLButtonElement|null {
    return presetChip.shadowRoot.querySelector<HTMLButtonElement>(
        '#presetButton');
  }

  function getPresetsMenu(): CrActionMenuElement|null {
    return presetChip.shadowRoot.querySelector<CrActionMenuElement>(
        '#presetsMenu');
  }

  function getManagePresetsButton(): HTMLButtonElement|null {
    return presetChip.shadowRoot.querySelector<HTMLButtonElement>(
        '#managePresetsButton');
  }

  function getPresetRows(): HTMLButtonElement[] {
    return Array.from(presetChip.shadowRoot.querySelectorAll<HTMLButtonElement>(
        '.preset-row'));
  }

  test(
      'requests preset details and widget platform state on connect',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        WidgetPlatformProxy.resetInstanceForTesting();
        widgetPlatformHandler.reset();
        presetChip = document.createElement('ntp-preset-chip');
        document.body.appendChild(presetChip);
        await microtasksFinished();

        assertEquals(
            1, widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
        assertEquals(
            1, widgetPlatformHandler.getCallCount('updatePresetDetails'));
        assertTrue(getPresetButton()!.hidden);

        // State arrives before details, so the chip stays hidden until details
        // arrive.
        await pushState('classic');
        assertEquals('classic', presetChip.activePresetId);
        assertDeepEquals([], presetChip.presets);
        assertTrue(getPresetButton()!.hidden);

        await pushPresetDetails([
          createPresetDetails('classic', 'Classic preset'),
          createPresetDetails(
              'productivity', 'Productivity preset', /*edited=*/ true),
        ]);
        assertEquals('classic', presetChip.activePresetId);
        assertDeepEquals(
            [
              {id: 'classic', label: 'Classic preset', edited: false},
              {id: 'productivity', label: 'Productivity preset', edited: true},
            ],
            presetChip.presets);

        // Later state updates keep the latest pushed preset details.
        await pushState('productivity');
        assertEquals('productivity', presetChip.activePresetId);
        assertEquals(
            1, widgetPlatformHandler.getCallCount('updatePresetDetails'));

        // Later preset detail pushes update the chip live.
        await pushPresetDetails([
          createPresetDetails('classic', 'Classic preset'),
          createPresetDetails('productivity', 'Productivity preset'),
          createPresetDetails('custom', 'Custom preset'),
        ]);
        assertDeepEquals(
            [
              {id: 'classic', label: 'Classic preset', edited: false},
              {id: 'productivity', label: 'Productivity preset', edited: false},
              {id: 'custom', label: 'Custom preset', edited: false},
            ],
            presetChip.presets);

        // Null activePresetId resets activePresetId to empty string.
        await pushState(null);
        assertEquals('', presetChip.activePresetId);
      });

  test(
      'hides button and does not render menu when presets list is empty',
      async () => {
        await pushPresetDetails([]);
        await pushState(null);

        assertTrue(getPresetButton()!.hidden);
        assertEquals(null, getPresetsMenu());

        // Restoring presets shows the button again with closed state.
        await pushPresetDetails(TEST_PRESET_DETAILS);
        await pushState('classic');

        const button = getPresetButton()!;
        assertFalse(button.hidden);
        assertEquals('false', button.getAttribute('aria-expanded'));
      });

  test('renders active chip with icons and ARIA attributes', () => {
    const button = getPresetButton();
    assertTrue(!!button);
    assertEquals('false', button.getAttribute('aria-expanded'));
    assertEquals('menu', button.getAttribute('aria-haspopup'));
    assertEquals('presetsMenu', button.getAttribute('aria-controls'));
    assertEquals('Preset: Classic', button.getAttribute('aria-label'));
    assertEquals(
        'Classic', button.querySelector('.preset-label')!.textContent.trim());

    const leadingIcon = button.querySelector('.leading-icon');
    assertTrue(!!leadingIcon);
    assertEquals('ntp-preset-chip:grid-view', leadingIcon.getAttribute('icon'));

    const dropdownIcon = button.querySelector('.dropdown-icon');
    assertTrue(!!dropdownIcon);
    assertEquals('cr:arrow-drop-down', dropdownIcon.getAttribute('icon'));
  });

  test('clicking chip opens menu with presets and manage action', async () => {
    const button = getPresetButton()!;
    const menu = getPresetsMenu()!;
    assertFalse(menu.open);

    button.click();
    await microtasksFinished();

    assertTrue(menu.open);
    assertEquals('true', button.getAttribute('aria-expanded'));
    assertEquals(0, menu.querySelectorAll('.section-header').length);
    assertEquals(1, menu.querySelectorAll('.menu-divider').length);
    assertEquals(0, menu.querySelectorAll('.preset-edited').length);

    const rows = getPresetRows();
    assertEquals(3, rows.length);
    assertDeepEquals(
        ['classic', 'productivity', 'zen'],
        rows.map(row => row.dataset['presetId']));
    assertDeepEquals(
        ['Classic', 'Productivity', 'Zen'],
        rows.map(row => row.querySelector('.preset-name')!.textContent.trim()));

    assertEquals('true', rows[0]!.getAttribute('aria-checked'));
    assertEquals('false', rows[1]!.getAttribute('aria-checked'));
    assertEquals('false', rows[2]!.getAttribute('aria-checked'));

    const manageButton = getManagePresetsButton()!;
    assertEquals('Manage presets…', manageButton.textContent.trim());
    assertEquals(0, manageButton.querySelectorAll('cr-icon').length);
  });

  test(
      'falls back to first preset when activePresetId is not set', async () => {
        presetChip.activePresetId = '';
        await microtasksFinished();

        const button = getPresetButton()!;
        assertEquals(
            'Classic',
            button.querySelector('.preset-label')!.textContent.trim());
        assertEquals('Preset: Classic', button.getAttribute('aria-label'));

        button.click();
        await microtasksFinished();

        const rows = getPresetRows();
        assertEquals(3, rows.length);
        assertEquals('true', rows[0]!.getAttribute('aria-checked'));
        assertEquals('false', rows[1]!.getAttribute('aria-checked'));
        assertEquals('false', rows[2]!.getAttribute('aria-checked'));

        presetChip.activePresetId = 'unknown';
        await microtasksFinished();

        assertEquals(
            'Classic',
            button.querySelector('.preset-label')!.textContent.trim());
        assertEquals('Preset: Classic', button.getAttribute('aria-label'));
        const updatedRows = getPresetRows();
        assertEquals('true', updatedRows[0]!.getAttribute('aria-checked'));
        assertEquals('false', updatedRows[1]!.getAttribute('aria-checked'));
        assertEquals('false', updatedRows[2]!.getAttribute('aria-checked'));
      });

  test(
      'clicking preset closes menu and calls setActiveWidgetPreset without ' +
          'mutating activePresetId',
      async () => {
        const button = getPresetButton()!;
        button.click();
        await microtasksFinished();

        const rows = getPresetRows();
        const productivityRow = rows[1]!;
        assertEquals('productivity', productivityRow.dataset['presetId']);
        productivityRow.click();
        await microtasksFinished();

        assertDeepEquals(
            ['productivity', false],
            await widgetPlatformHandler.whenCalled('setActiveWidgetPreset'));
        assertEquals('classic', presetChip.activePresetId);
        assertEquals(
            'Classic',
            button.querySelector('.preset-label')!.textContent.trim());
        assertEquals('Preset: Classic', button.getAttribute('aria-label'));
        assertFalse(getPresetsMenu()!.open);
        assertEquals('false', button.getAttribute('aria-expanded'));
      });

  test(
      'updating state from browser updates chip and menu state', async () => {
        const button = getPresetButton()!;

        button.click();
        await microtasksFinished();

        const productivityRow = getPresetRows()[1]!;
        assertEquals('productivity', productivityRow.dataset['presetId']);
        productivityRow.click();
        await microtasksFinished();

        assertDeepEquals(
            ['productivity', false],
            await widgetPlatformHandler.whenCalled('setActiveWidgetPreset'));
        await pushState('productivity');

        assertEquals('productivity', presetChip.activePresetId);
        assertEquals(
            'Productivity',
            button.querySelector('.preset-label')!.textContent.trim());
        assertEquals('Preset: Productivity', button.getAttribute('aria-label'));

        // Reopen menu and verify active state moved to Productivity.
        button.click();
        await microtasksFinished();

        const updatedRows = getPresetRows();
        assertEquals('false', updatedRows[0]!.getAttribute('aria-checked'));
        assertEquals('true', updatedRows[1]!.getAttribute('aria-checked'));
        assertEquals('false', updatedRows[2]!.getAttribute('aria-checked'));

        // Select Zen and verify browser update propagates.
        const zenRow = updatedRows[2]!;
        assertEquals('zen', zenRow.dataset['presetId']);
        zenRow.click();
        await microtasksFinished();

        assertDeepEquals(
            ['zen', false],
            widgetPlatformHandler.getArgs('setActiveWidgetPreset')[1]);
        await pushState('zen');

        assertEquals('zen', presetChip.activePresetId);
        assertEquals(
            'Zen', button.querySelector('.preset-label')!.textContent.trim());
        assertEquals('Preset: Zen', button.getAttribute('aria-label'));
      });

  test(
      'clicking manage presets closes menu and fires manage-presets-click',
      async () => {
        getPresetButton()!.click();
        await microtasksFinished();

        const managePromise =
            eventToPromise('manage-presets-click', presetChip);
        getManagePresetsButton()!.click();

        await managePromise;
        await microtasksFinished();

        assertFalse(getPresetsMenu()!.open);
        assertEquals('false', getPresetButton()!.getAttribute('aria-expanded'));
      });

  test('closing menu via close() resets aria-expanded', async () => {
    const button = getPresetButton()!;
    const menu = getPresetsMenu()!;
    button.click();
    await microtasksFinished();
    assertEquals('true', button.getAttribute('aria-expanded'));

    const closePromise = eventToPromise('close', menu);
    menu.close();
    await closePromise;
    await microtasksFinished();

    assertFalse(menu.open);
    assertEquals('false', button.getAttribute('aria-expanded'));
  });

  test(
      'showBackgroundImage reflects show-background-image attribute',
      async () => {
        assertFalse(presetChip.hasAttribute('show-background-image'));

        presetChip.showBackgroundImage = true;
        await microtasksFinished();
        assertTrue(presetChip.hasAttribute('show-background-image'));

        presetChip.showBackgroundImage = false;
        await microtasksFinished();
        assertFalse(presetChip.hasAttribute('show-background-image'));
      });

  test('renders Edited label only for edited presets in menu', async () => {
    presetChip.presets = [
      {id: 'classic', label: 'Classic', edited: false},
      {id: 'productivity', label: 'Productivity', edited: true},
      {id: 'zen', label: 'Zen'},
    ];
    presetChip.activePresetId = 'productivity';
    await microtasksFinished();

    const button = getPresetButton()!;
    assertEquals(
        'Productivity',
        button.querySelector('.preset-label')!.textContent.trim());
    assertEquals('Preset: Productivity', button.getAttribute('aria-label'));

    button.click();
    await microtasksFinished();

    const menu = getPresetsMenu()!;
    assertTrue(menu.open);
    const rows = getPresetRows();
    assertEquals(3, rows.length);
    assertEquals(null, rows[0]!.querySelector('.preset-edited'));
    assertEquals('true', rows[1]!.getAttribute('aria-checked'));
    assertEquals(
        'Productivity',
        rows[1]!.querySelector('.preset-name')!.textContent.trim());
    const editedLabel = rows[1]!.querySelector('.preset-edited');
    assertTrue(!!editedLabel);
    assertEquals('Edited', editedLabel.textContent.trim());
    assertEquals(null, rows[2]!.querySelector('.preset-edited'));

    presetChip.presets = [
      {id: 'classic', label: 'Classic', edited: false},
      {id: 'productivity', label: 'Productivity', edited: false},
      {id: 'zen', label: 'Zen'},
    ];
    await microtasksFinished();

    assertEquals(0, menu.querySelectorAll('.preset-edited').length);
  });

  test('clicking chip notifies tracked-element activation', async () => {
    const button = getPresetButton()!;
    TrackedElementManager.getInstance().startTracking(
        button, WIDGET_PRESETS_CHIP_ELEMENT_ID);

    button.click();
    await microtasksFinished();

    const activatedId: TrackedElementIdentifier =
        await trackedElementHandler.whenCalled('trackedElementActivated');
    assertEquals(WIDGET_PRESETS_CHIP_ELEMENT_ID, activatedId.nativeIdentifier);
  });
});
