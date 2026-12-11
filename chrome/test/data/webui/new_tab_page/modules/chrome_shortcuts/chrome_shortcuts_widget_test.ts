// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ChromeShortcutsWidgetElement, DisableModuleEvent} from 'chrome://new-tab-page/lazy_load.js';
import {chromeShortcutsDescriptor, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesChromeShortcutsWidgetTest', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  async function createChromeShortcutsWidget():
      Promise<ChromeShortcutsWidgetElement> {
    const module = await chromeShortcutsDescriptor.initialize(0) as
        ChromeShortcutsWidgetElement;
    assertTrue(!!module);
    document.body.append(module);
    await microtasksFinished();
    return module;
  }

  test('renders module header', async () => {
    const module = await createChromeShortcutsWidget();

    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('modulesChromeShortcutsTitle'),
        module.$.moduleHeader.headerText);
  });

  test('clicking the disable button fires a disable module event', async () => {
    const module = await createChromeShortcutsWidget();

    const whenFired = eventToPromise('disable-module', module);
    const disableButton =
        module.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('modulesChromeShortcutsTitle')),
        event.detail.message);
  });

  test('registers descriptor in module registry', async () => {
    const module = await ModuleRegistry.getInstance().initializeModuleById(
        'chrome_shortcuts', 0);
    assertTrue(!!module);
    assertEquals(chromeShortcutsDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });
});
