// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://omnibox-everywhere.top-chrome/fre_chin.js';

import {FreChinMode} from 'chrome://omnibox-everywhere.top-chrome/fre_chin.js';
import type {FreChinElement} from 'chrome://omnibox-everywhere.top-chrome/fre_chin.js';
import type {ShowHotkeyDropdownDetail} from 'chrome://omnibox-everywhere.top-chrome/fre_shortcut_shared.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible} from 'chrome://webui-test/test_util.js';

suite('FreChinTest', () => {
  let freChin: FreChinElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.resetForTesting({
      loomniboxFreSelectKeyboardShortcut: 'Select keyboard shortcut',
      loomniboxFreSelectShortcut: 'Select shortcut',
      loomniboxFreToSearchOrCustomize:
          'to search with Chrome or customize in ' +
          '<a href="#" class="settings-link">Settings</a>',
      loomniboxFreReminderToSearch: 'to search with Chrome.',
      loomniboxFreChangeShortcutIn:
          'Change shortcut in <a href="#" class="settings-link">Settings</a>',
      loomniboxFreCloseButtonAria: 'Close',
    });
    freChin = document.createElement('fre-chin');
    freChin.hotkeyTokens = ['Cmd', 'Shift', 'Space'];
    freChin.mode = FreChinMode.SHORTCUT_SETUP;
    document.body.appendChild(freChin);
    await freChin.updateComplete;
  });

  test('renders shortcut setup mode correctly with hotkey tokens', () => {
    assertTrue(isVisible(freChin));
    const dropdownTrigger = freChin.shadowRoot.querySelector<HTMLButtonElement>(
        '.dropdown-trigger');
    assertTrue(!!dropdownTrigger);
    assertEquals(
        'Select keyboard shortcut: Cmd Shift Space',
        dropdownTrigger.getAttribute('aria-label'));
    assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

    const keyBadges =
        freChin.shadowRoot.querySelectorAll<HTMLElement>('.key-badge');
    assertEquals(3, keyBadges.length);
    assertEquals('Cmd', keyBadges[0]!.textContent.trim());
    assertEquals('Shift', keyBadges[1]!.textContent.trim());
    assertEquals('Space', keyBadges[2]!.textContent.trim());

    const caret = freChin.shadowRoot.querySelector('.dropdown-caret');
    assertTrue(!!caret);

    const settingsLink =
        freChin.shadowRoot.querySelector<HTMLAnchorElement>('.settings-link');
    assertTrue(!!settingsLink);
    assertEquals('Settings', settingsLink.textContent.trim());

    const label =
        freChin.shadowRoot.querySelector<HTMLElement>('.to-search-label');
    assertTrue(!!label);
    assertTrue(
        label.textContent.includes('to search with Chrome or customize in'));
  });

  test(
      'renders select shortcut placeholder when hotkey tokens are empty',
      async () => {
        freChin.hotkeyTokens = [];
        await freChin.updateComplete;

        const dropdownTrigger =
            freChin.shadowRoot.querySelector<HTMLButtonElement>(
                '.dropdown-trigger');
        assertTrue(!!dropdownTrigger);
        assertEquals(
            'Select keyboard shortcut',
            dropdownTrigger.getAttribute('aria-label'));
        assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

        const selectLabel = freChin.shadowRoot.querySelector<HTMLElement>(
            '.select-shortcut-label');
        assertTrue(!!selectLabel);
        assertEquals('Select shortcut', selectLabel.textContent.trim());

        const keyBadges =
            freChin.shadowRoot.querySelectorAll<HTMLElement>('.key-badge');
        assertEquals(0, keyBadges.length);
      });

  test(
      'clicking dropdown trigger fires show-hotkey-dropdown event with bounds',
      async () => {
        const dropdownTrigger =
            freChin.shadowRoot.querySelector<HTMLButtonElement>(
                '.dropdown-trigger')!;
        const showDropdownPromise =
            eventToPromise<CustomEvent<ShowHotkeyDropdownDetail>>(
                'show-hotkey-dropdown', freChin);
        dropdownTrigger.click();
        const event = await showDropdownPromise;
        assertTrue(!!event.detail);
        assertEquals('number', typeof event.detail.x);
        assertEquals('number', typeof event.detail.y);
        assertEquals('number', typeof event.detail.width);
        assertEquals('number', typeof event.detail.height);
      });

  test(
      'dropdown trigger aria-expanded reflects dropdownOpen property',
      async () => {
        const dropdownTrigger =
            freChin.shadowRoot.querySelector<HTMLButtonElement>(
                '.dropdown-trigger');
        assertTrue(!!dropdownTrigger);
        assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

        freChin.dropdownOpen = true;
        await freChin.updateComplete;
        assertEquals('true', dropdownTrigger.getAttribute('aria-expanded'));

        freChin.dropdownOpen = false;
        await freChin.updateComplete;
        assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));
      });

  test('clicking settings link fires open-settings event', async () => {
    const settingsLink =
        freChin.shadowRoot.querySelector<HTMLAnchorElement>('.settings-link')!;
    const settingsPromise = eventToPromise('open-settings', freChin);
    settingsLink.click();
    await settingsPromise;
  });

  test('clicking inside settings link fires open-settings event', async () => {
    const settingsLink =
        freChin.shadowRoot.querySelector<HTMLAnchorElement>('.settings-link')!;
    const innerSpan = document.createElement('span');
    innerSpan.textContent = 'Settings';
    settingsLink.textContent = '';
    settingsLink.appendChild(innerSpan);

    const settingsPromise = eventToPromise('open-settings', freChin);
    innerSpan.click();
    await settingsPromise;
  });

  test('renders shortcut reminder mode correctly', async () => {
    freChin.mode = FreChinMode.SHORTCUT_REMINDER;
    await freChin.updateComplete;

    // Dropdown trigger should not be present in reminder mode.
    const dropdownTrigger =
        freChin.shadowRoot.querySelector('.dropdown-trigger');
    assertEquals(null, dropdownTrigger);

    // White hotkey container, key badges, and reminder settings link
    // should be present.
    const hotkeyContainer =
        freChin.shadowRoot.querySelector('.hotkey-container');
    assertTrue(!!hotkeyContainer);

    const keyBadges =
        freChin.shadowRoot.querySelectorAll<HTMLElement>('.key-badge');
    assertEquals(3, keyBadges.length);

    const toSearchLabel =
        freChin.shadowRoot.querySelector<HTMLElement>('.to-search-label');
    assertTrue(!!toSearchLabel);
    assertEquals(
        'to search with Chrome. Change shortcut in Settings',
        toSearchLabel.textContent.replace(/\s+/g, ' ').trim());

    const changeShortcutLabel =
        freChin.shadowRoot.querySelector('.change-shortcut-label');
    assertTrue(!!changeShortcutLabel);
    assertEquals(
        'Change shortcut in Settings',
        changeShortcutLabel.textContent.replace(/\s+/g, ' ').trim());

    const settingsLink =
        freChin.shadowRoot.querySelector<HTMLAnchorElement>('.settings-link');
    assertTrue(!!settingsLink);
    assertEquals('Settings', settingsLink.textContent.trim());

    const settingsPromise = eventToPromise('open-settings', freChin);
    settingsLink.click();
    await settingsPromise;
  });

  test('clicking close button fires close event', async () => {
    const closeBtn =
        freChin.shadowRoot.querySelector<HTMLElement>('.close-button')!;
    const closePromise = eventToPromise('close', freChin);
    closeBtn.click();
    await closePromise;
  });

  test(
      'reflects small-loomnibox attribute when small loomnibox is enabled',
      async () => {
        assertFalse(freChin.hasAttribute('small-loomnibox'));

        freChin.smallLoomnibox = true;
        await freChin.updateComplete;
        assertTrue(freChin.hasAttribute('small-loomnibox'));

        freChin.mode = FreChinMode.SHORTCUT_REMINDER;
        await freChin.updateComplete;
        assertTrue(freChin.hasAttribute('small-loomnibox'));

        freChin.smallLoomnibox = false;
        await freChin.updateComplete;
        assertFalse(freChin.hasAttribute('small-loomnibox'));
      });

  test('resolves dark mode surface and text tokens', async () => {
    const rootStyle = document.documentElement.style;
    const darkTokens: Array<[string, string]> = [
      ['--color-new-tab-page-background', 'rgb(60, 60, 60)'],
      ['--color-sys-omnibox-container', 'rgb(34, 36, 42)'],
      ['--color-sys-outline', 'rgb(142, 145, 143)'],
      ['--color-sys-surface-container-high', 'rgb(42, 42, 42)'],
      ['--color-sys-on-surface', 'rgb(227, 227, 227)'],
    ];
    darkTokens.forEach(([k, v]) => rootStyle.setProperty(k, v));

    try {
      const q = (sel: string) =>
          window.getComputedStyle(freChin.shadowRoot.querySelector(sel)!);
      const chinStyle = q('.chin-container');
      if (window.matchMedia('(prefers-color-scheme: dark)').matches) {
        assertEquals('rgb(34, 36, 42)', chinStyle.backgroundColor);
        assertEquals('solid', chinStyle.borderTopStyle);
        assertEquals('1px', chinStyle.borderTopWidth);
        assertNotEquals('rgba(0, 0, 0, 0)', chinStyle.borderTopColor);
      } else {
        assertEquals('rgb(60, 60, 60)', chinStyle.backgroundColor);
      }
      assertEquals('rgb(42, 42, 42)', q('.dropdown-trigger').backgroundColor);
      assertEquals('rgb(227, 227, 227)', q('.to-search-label').color);

      freChin.mode = FreChinMode.SHORTCUT_REMINDER;
      await freChin.updateComplete;
      assertEquals('rgb(42, 42, 42)', q('.hotkey-container').backgroundColor);
    } finally {
      darkTokens.forEach(([k]) => rootStyle.removeProperty(k));
    }
  });

  test('applies non-Google DSE width in shortcut setup mode only', async () => {
    freChin.isGoogleDse = false;
    freChin.mode = FreChinMode.SHORTCUT_SETUP;
    await freChin.updateComplete;

    assertFalse(freChin.hasAttribute('is-google-dse'));
    assertEquals(FreChinMode.SHORTCUT_SETUP, freChin.getAttribute('mode'));
    const chinContainer =
        freChin.shadowRoot.querySelector<HTMLElement>('.chin-container')!;
    const expectedSetupWidth = isMac ? 516 : 490;
    assertEquals(
        expectedSetupWidth,
        Math.round(chinContainer.getBoundingClientRect().width));

    // Stage 3 (reminder) keeps full container width.
    freChin.mode = FreChinMode.SHORTCUT_REMINDER;
    await freChin.updateComplete;
    assertEquals(FreChinMode.SHORTCUT_REMINDER, freChin.getAttribute('mode'));
    assertNotEquals(
        expectedSetupWidth,
        Math.round(chinContainer.getBoundingClientRect().width));
  });
});
