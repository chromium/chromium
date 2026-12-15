// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/presets.js';

import type {ButtonLabelElement} from 'chrome://customize-chrome-side-panel.top-chrome/button_label.js';
import type {PresetsElement} from 'chrome://customize-chrome-side-panel.top-chrome/presets.js';
import type {PageRemote, PresetDetails, WidgetPlatformState} from 'chrome://customize-chrome-side-panel.top-chrome/widget_platform.mojom-webui.js';
import {browserProxyFactory, PageHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/widget_platform.mojom-webui.js';
import type {CrRadioButtonElement} from 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import {assertDeepEquals, assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from './test_support.js';

suite('PresetsTest', () => {
  let presetsElement: PresetsElement;
  let handler: TestMock<PageHandlerRemote>;
  let callbackRouterRemote: PageRemote;

  const DEFAULT_PRESETS: PresetDetails[] = [
    {
      id: 'classic',
      label: 'Classic',
      description: 'Search and shortcuts',
      onboardingThumbnailUrl:
          'chrome://new-tab-page/modules/widget_platform/icons/' +
          'preset_classic.png',
      edited: false,
      sidePanelDescription: 'The search box and your shortcuts',
    },
    {
      id: 'productivity',
      label: 'Productivity',
      description: 'Your day in cards',
      onboardingThumbnailUrl:
          'chrome://new-tab-page/modules/widget_platform/icons/' +
          'preset_productivity.png',
      edited: false,
      sidePanelDescription: 'Google Calendar and Google Drive',
    },
  ];

  function createState(activePresetId: string|null): WidgetPlatformState {
    return {
      activePresetId,
      layout: [],
      previewing: false,
      browseWidgetsDismissed: false,
    };
  }

  function getOptionRow(presetId: string): HTMLElement {
    const row = presetsElement.shadowRoot.querySelector<HTMLElement>(
        `.option[data-preset-id="${presetId}"]`);
    assertTrue(!!row);
    return row;
  }

  function getRadioButton(presetId: string): CrRadioButtonElement {
    const button =
        presetsElement.shadowRoot.querySelector<CrRadioButtonElement>(
            `cr-radio-button[name="${presetId}"]`);
    assertTrue(!!button);
    return button;
  }

  function assertSelectedPreset(expectedId: string|null) {
    for (const preset of DEFAULT_PRESETS) {
      assertEquals(expectedId === preset.id, getRadioButton(preset.id).checked);
    }
  }

  async function mountElement(): Promise<void> {
    presetsElement = document.createElement('customize-chrome-presets');
    document.body.appendChild(presetsElement);
    await Promise.all([
      handler.whenCalled('updateWidgetPlatformState'),
      handler.whenCalled('updatePresetDetails'),
    ]);
  }

  async function setInitialPresets(activePresetId: string|null): Promise<void> {
    await mountElement();
    callbackRouterRemote.setWidgetPresetDetails(DEFAULT_PRESETS);
    callbackRouterRemote.setWidgetPlatformState(createState(activePresetId));
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(PageHandlerRemote, (mock: PageHandlerRemote) => {
      const {instance, remote} = browserProxyFactory.createForTest(mock);
      browserProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
  });

  test(
      'renders presets and selects active preset when state arrives before ' +
          'details',
      async () => {
        await mountElement();

        callbackRouterRemote.setWidgetPlatformState(
            createState('productivity'));
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            0, presetsElement.shadowRoot.querySelectorAll('.option').length);

        callbackRouterRemote.setWidgetPresetDetails(DEFAULT_PRESETS);
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(
            'Presets',
            presetsElement.shadowRoot.querySelector('cr-radio-group')!
                .getAttribute('aria-label'));

        const rows = presetsElement.shadowRoot.querySelectorAll('.option');
        assertEquals(DEFAULT_PRESETS.length, rows.length);
        for (const preset of DEFAULT_PRESETS) {
          const buttonLabel =
              getOptionRow(preset.id).querySelector<ButtonLabelElement>(
                  'customize-chrome-button-label')!;
          assertEquals(preset.label, buttonLabel.label);
          assertEquals(
              preset.sidePanelDescription, buttonLabel.labelDescription);

          const radio = getRadioButton(preset.id);
          assertTrue(radio.hideLabelText);
          assertEquals(preset.label, radio.label);
          assertEquals(
              preset.sidePanelDescription,
              radio.querySelector('.button-aria-describedby')
                  ?.textContent?.trim());
        }

        assertSelectedPreset('productivity');
        assertEquals(0, handler.getCallCount('setActiveWidgetPreset'));
      });

  test('clicking option row selects preset once', async () => {
    await setInitialPresets('classic');

    getOptionRow('productivity').click();
    await microtasksFinished();

    assertSelectedPreset('productivity');
    assertEquals(1, handler.getCallCount('setActiveWidgetPreset'));
    assertDeepEquals(
        ['productivity', false], handler.getArgs('setActiveWidgetPreset')[0]);

    // Clicking the already-selected preset is a no-op.
    getOptionRow('productivity').click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setActiveWidgetPreset'));
  });

  test('clicking radio button selects preset once', async () => {
    await setInitialPresets('classic');

    getRadioButton('productivity').click();
    await microtasksFinished();

    assertSelectedPreset('productivity');
    assertEquals(1, handler.getCallCount('setActiveWidgetPreset'));
    assertDeepEquals(
        ['productivity', false], handler.getArgs('setActiveWidgetPreset')[0]);
  });

  test('keyboard navigation selects preset once', async () => {
    await setInitialPresets('classic');

    getRadioButton('classic').dispatchEvent(new KeyboardEvent('keydown', {
      key: 'ArrowDown',
      bubbles: true,
      composed: true,
    }));
    await microtasksFinished();

    assertSelectedPreset('productivity');
    assertEquals(1, handler.getCallCount('setActiveWidgetPreset'));
    assertDeepEquals(
        ['productivity', false], handler.getArgs('setActiveWidgetPreset')[0]);
  });

  test(
      'syncs selection from external state updates without calling handler',
      async () => {
        await setInitialPresets('classic');

        callbackRouterRemote.setWidgetPlatformState(
            createState('productivity'));
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertSelectedPreset('productivity');
        assertEquals(0, handler.getCallCount('setActiveWidgetPreset'));
      });

  test(
      'clears selection without calling handler when active preset becomes ' +
          'null',
      async () => {
        await setInitialPresets('classic');
        assertSelectedPreset('classic');

        callbackRouterRemote.setWidgetPlatformState(createState(null));
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertSelectedPreset(null);
        assertEquals(0, handler.getCallCount('setActiveWidgetPreset'));
      });

  test('removes Mojo listeners on disconnect', async () => {
    await setInitialPresets('classic');
    assertSelectedPreset('classic');

    presetsElement.remove();
    callbackRouterRemote.setWidgetPlatformState(createState('productivity'));
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertSelectedPreset('classic');
  });
});
