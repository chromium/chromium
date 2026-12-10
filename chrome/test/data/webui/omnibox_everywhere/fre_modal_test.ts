// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://omnibox-everywhere.top-chrome/fre_modal.js';

import type {FreModalElement} from 'chrome://omnibox-everywhere.top-chrome/fre_modal.js';
import type {ShowHotkeyDropdownDetail} from 'chrome://omnibox-everywhere.top-chrome/fre_shortcut_shared.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible} from 'chrome://webui-test/test_util.js';

suite('FreModalTest', () => {
  let freModal: FreModalElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.resetForTesting({
      loomniboxFreTitle: 'Search with Chrome from anywhere',
      loomniboxFreLensPrimary:
          'Ask about what’s on your screen with Google Lens',
      loomniboxFreLensSecondary:
          'Share a screenshot of content outside of Chrome, like other apps or files',
      loomniboxFreWhereToFindPrimary: 'Open from the Mac menu bar',
      loomniboxFreCloseButtonAria: 'Close',
      loomniboxFreSelectKeyboardShortcut: 'Select keyboard shortcut',
      loomniboxFreSelectShortcut: 'Select shortcut',
      loomniboxFreToSearchOrCustomize:
          'to search with Chrome or customize in ' +
          '<a href="#" class="settings-link">Settings</a>',
    });
    freModal = document.createElement('fre-modal');
    freModal.isFuseboxEnabled = true;
    document.body.appendChild(freModal);
    await freModal.updateComplete;
  });

  test('renders all content correctly', () => {
    assertTrue(isVisible(freModal));
    const title = freModal.shadowRoot.querySelector('.title');
    assertTrue(!!title);
    assertEquals('Search with Chrome from anywhere', title.textContent.trim());

    const logo = freModal.shadowRoot.querySelector('.chrome-logo');
    assertTrue(!!logo);

    const closeBtn =
        freModal.shadowRoot.querySelector<HTMLElement>('.close-button');
    assertTrue(!!closeBtn);

    const listItems =
        freModal.shadowRoot.querySelectorAll<HTMLElement>('.list-item');
    assertEquals(2, listItems.length);

    const lensPrimary = listItems[0]!.querySelector('.primary-text');
    assertTrue(!!lensPrimary);
    assertEquals(
        'Ask about what’s on your screen with Google Lens',
        lensPrimary.textContent.trim());

    const whereToFindPrimary = listItems[1]!.querySelector('.primary-text');
    assertTrue(!!whereToFindPrimary);
    assertEquals(
        'Open from the Mac menu bar', whereToFindPrimary.textContent.trim());

    const openInNewIcon = listItems[1]!.querySelector('.open-in-new-icon');
    assertTrue(!!openInNewIcon);

    const img = listItems[1]!.querySelector('img');
    assertTrue(!!img);
    if (isMac) {
      assertEquals('images/mac_menu_bar.png', img.getAttribute('src'));
    }
  });

  test('clicking close button fires close event', async () => {
    const closeBtn =
        freModal.shadowRoot.querySelector<HTMLElement>('.close-button')!;
    const closePromise = eventToPromise('close', freModal);
    closeBtn.click();
    await closePromise;
  });

  test('toggles lens value prop row with isFuseboxEnabled', async () => {
    freModal.isFuseboxEnabled = false;
    await freModal.updateComplete;

    let listItems =
        freModal.shadowRoot.querySelectorAll<HTMLElement>('.list-item');
    assertEquals(1, listItems.length);

    const whereToFindPrimary = listItems[0]!.querySelector('.primary-text');
    assertTrue(!!whereToFindPrimary);
    assertEquals(
        'Open from the Mac menu bar', whereToFindPrimary.textContent.trim());

    freModal.isFuseboxEnabled = true;
    await freModal.updateComplete;

    listItems = freModal.shadowRoot.querySelectorAll<HTMLElement>('.list-item');
    assertEquals(2, listItems.length);
  });

  test(
      'renders small illustration when small loomnibox is enabled',
      async () => {
        freModal.smallLoomnibox = true;
        await freModal.updateComplete;

        assertTrue(freModal.hasAttribute('small-loomnibox'));
        if (isMac) {
          const img = freModal.shadowRoot.querySelector<HTMLImageElement>(
              '.mac-menubar-img');
          assertTrue(!!img);
          assertEquals(
              'images/mac_menu_bar_small.png', img.getAttribute('src'));
        } else {
          const imgs = freModal.shadowRoot.querySelectorAll<HTMLImageElement>(
              '.windows-taskbar-img');
          assertEquals(2, imgs.length);
        }
      });

  test('resolves dark mode surface and text tokens', () => {
    const rootStyle = document.documentElement.style;
    const darkTokens: Array<[string, string]> = [
      ['--color-new-tab-page-background', 'rgb(60, 60, 60)'],
      ['--color-sys-omnibox-container', 'rgb(34, 36, 42)'],
      ['--color-sys-outline', 'rgb(142, 145, 143)'],
      ['--color-sys-surface', 'rgb(31, 31, 31)'],
      ['--color-sys-surface-container-high', 'rgb(42, 42, 42)'],
      ['--color-sys-on-surface', 'rgb(227, 227, 227)'],
    ];
    darkTokens.forEach(([k, v]) => rootStyle.setProperty(k, v));

    try {
      const q = (sel: string) =>
          window.getComputedStyle(freModal.shadowRoot.querySelector(sel)!);
      const cardStyle = q('.fre-card');
      if (window.matchMedia('(prefers-color-scheme: dark)').matches) {
        assertEquals('rgb(34, 36, 42)', cardStyle.backgroundColor);
        assertEquals('solid', cardStyle.borderTopStyle);
        assertEquals('1px', cardStyle.borderTopWidth);
        assertNotEquals('rgba(0, 0, 0, 0)', cardStyle.borderTopColor);
      } else {
        assertEquals('rgb(60, 60, 60)', cardStyle.backgroundColor);
      }
      assertEquals('rgb(31, 31, 31)', q('.second-container').backgroundColor);
      assertEquals('rgb(42, 42, 42)', q('.list-item').backgroundColor);
      assertEquals('rgb(227, 227, 227)', q('.title').color);
    } finally {
      darkTokens.forEach(([k]) => rootStyle.removeProperty(k));
    }
  });

  test(
      'renders non-Google DSE layout with loupe image and shortcut row',
      async () => {
        freModal.isGoogleDse = false;
        await freModal.updateComplete;

        assertFalse(freModal.hasAttribute('is-google-dse'));
        const freCard =
            freModal.shadowRoot.querySelector<HTMLElement>('.fre-card')!;
        assertEquals(480, Math.round(freCard.getBoundingClientRect().width));

        // Lens row is omitted even when Fusebox is eligible; OS row and
        // embedded shortcut row are rendered instead.
        assertEquals(null, freModal.shadowRoot.querySelector('.lens-icon'));
        const listItems =
            freModal.shadowRoot.querySelectorAll<HTMLElement>('.list-item');
        assertEquals(2, listItems.length);
        assertTrue(listItems[1]!.classList.contains('shortcut-row'));

        if (isMac) {
          const img = freModal.shadowRoot.querySelector<HTMLImageElement>(
              '.mac-menubar-img');
          assertTrue(!!img);
          assertEquals(
              'images/mac_menu_bar_loupe.png', img.getAttribute('src'));
        } else {
          const imgs = freModal.shadowRoot.querySelectorAll<HTMLImageElement>(
              '.windows-taskbar-img');
          assertEquals(2, imgs.length);
          assertEquals(
              'images/windows_taskbar_collapsed.png',
              imgs[0]!.getAttribute('src'));
          assertEquals(
              'images/windows_taskbar_expanded_loupe.png',
              imgs[1]!.getAttribute('src'));
        }

        // Embedded shortcut dropdown and Settings link fire shared events.
        const dropdownTrigger =
            freModal.shadowRoot.querySelector<HTMLButtonElement>(
                '.dropdown-trigger')!;
        assertTrue(!!dropdownTrigger);
        assertEquals(
            'Select keyboard shortcut',
            dropdownTrigger.getAttribute('aria-label'));
        assertEquals('false', dropdownTrigger.getAttribute('aria-expanded'));

        freModal.dropdownOpen = true;
        await freModal.updateComplete;
        assertEquals('true', dropdownTrigger.getAttribute('aria-expanded'));

        const showDropdownPromise =
            eventToPromise<CustomEvent<ShowHotkeyDropdownDetail>>(
                'show-hotkey-dropdown', freModal);
        dropdownTrigger.click();
        const dropdownEvent = await showDropdownPromise;
        assertEquals('number', typeof dropdownEvent.detail.x);

        const settingsLink =
            freModal.shadowRoot.querySelector<HTMLAnchorElement>(
                '.settings-link')!;
        const settingsPromise = eventToPromise('open-settings', freModal);
        settingsLink.click();
        await settingsPromise;

        // Bound hotkey tokens render as key badges inside Stage 1.
        freModal.hotkeyTokens = ['Alt', 'Space'];
        await freModal.updateComplete;
        const keyBadges =
            freModal.shadowRoot.querySelectorAll<HTMLElement>('.key-badge');
        assertEquals(2, keyBadges.length);
        assertEquals('Alt', keyBadges[0]!.textContent.trim());
        assertEquals('Space', keyBadges[1]!.textContent.trim());
        assertEquals(
            'Select keyboard shortcut: Alt Space',
            dropdownTrigger.getAttribute('aria-label'));
      });
});
