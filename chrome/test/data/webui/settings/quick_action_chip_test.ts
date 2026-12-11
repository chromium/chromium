// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {QuickActionChipElement} from 'chrome://settings/settings.js';
import {loadTimeData, OpenWindowProxyImpl, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('QuickActionChip', function() {
  let chip: QuickActionChipElement;
  let openWindowProxy: TestOpenWindowProxy;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    resetRouterForTesting();
    Router.getInstance().navigateTo(routes.BASIC);

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    chip = document.createElement('quick-action-chip');
    chip.icon = 'settings:palette';
    chip.label = 'Customize appearance';
    chip.url = 'chrome://settings/appearance';
    document.body.appendChild(chip);
    await microtasksFinished();
  });

  teardown(function() {
    chip.remove();
    resetRouterForTesting();
  });

  test('RendersProperties', async function() {
    const button = chip.$.button;
    assertTrue(button.classList.contains('tonal-button'));
    assertEquals('link', button.getAttribute('role'));
    assertFalse(button.hasAttribute('aria-description'));
    assertEquals('Customize appearance', button.textContent.trim());

    const icon = button.querySelector('cr-icon');
    assertTrue(!!icon);
    assertEquals('settings:palette', icon.icon);
    assertEquals('prefix-icon', icon.getAttribute('slot'));
    assertEquals('true', icon.getAttribute('aria-hidden'));

    chip.icon = 'cr20:password-manager';
    chip.label = 'Manage passwords';
    await microtasksFinished();
    assertEquals('cr20:password-manager', icon.icon);
    assertEquals('Manage passwords', button.textContent.trim());
  });

  test('AccessibilityAttributes', async function() {
    const button = chip.$.button;
    assertEquals('link', button.getAttribute('role'));
    assertFalse(button.hasAttribute('aria-description'));

    chip.url = 'chrome://whats-new';
    await microtasksFinished();
    assertEquals('link', button.getAttribute('role'));
    assertEquals(
        loadTimeData.getString('opensInNewTab'),
        button.getAttribute('aria-description'));

    chip.url = 'chrome://password-manager/passwords';
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('opensInNewTab'),
        button.getAttribute('aria-description'));

    chip.url = 'https://chromewebstore.google.com/category/extensions';
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('opensInNewTab'),
        button.getAttribute('aria-description'));

    chip.url = 'chrome://settings';
    await microtasksFinished();
    assertFalse(button.hasAttribute('aria-description'));

    chip.url = '';
    await microtasksFinished();
    assertFalse(button.hasAttribute('aria-description'));

    const emptyChip = document.createElement('quick-action-chip');
    document.body.appendChild(emptyChip);
    await microtasksFinished();
    assertEquals('link', emptyChip.$.button.getAttribute('role'));
    assertFalse(emptyChip.$.button.hasAttribute('aria-description'));
    emptyChip.remove();
  });

  test('NavigatesToUrlOnClick', async function() {
    chip.$.button.click();
    assertEquals(routes.APPEARANCE, Router.getInstance().getCurrentRoute());
    assertEquals(0, openWindowProxy.getCallCount('openUrl'));

    chip.url = 'https://chromewebstore.google.com/category/extensions';
    await microtasksFinished();
    chip.$.button.click();
    assertEquals(
        'https://chromewebstore.google.com/category/extensions',
        await openWindowProxy.whenCalled('openUrl'));
    assertEquals(routes.APPEARANCE, Router.getInstance().getCurrentRoute());
  });
});
