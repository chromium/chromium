// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {FocusModeToggleElement} from 'chrome://new-tab-page/lazy_load.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageFocusModeToggleTest', () => {
  let focusModeToggle: FocusModeToggleElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    focusModeToggle = document.createElement('ntp-focus-mode-toggle');
    document.body.appendChild(focusModeToggle);
    await microtasksFinished();
  });

  function getModeRail(): HTMLElement {
    const rail =
        focusModeToggle.shadowRoot.querySelector<HTMLElement>('#modeRail');
    assertTrue(!!rail);
    return rail;
  }

  function getFocusButton(): HTMLButtonElement {
    const button = focusModeToggle.shadowRoot.querySelector<HTMLButtonElement>(
        '#focusButton');
    assertTrue(!!button);
    return button;
  }

  function getStartButton(): HTMLButtonElement {
    const button = focusModeToggle.shadowRoot.querySelector<HTMLButtonElement>(
        '#startButton');
    assertTrue(!!button);
    return button;
  }

  test('renders Start mode by default with ARIA attributes', () => {
    assertFalse(focusModeToggle.focusMode);
    assertFalse(focusModeToggle.hasAttribute('focus-mode'));
    assertFalse(focusModeToggle.showBackgroundImage);
    assertFalse(focusModeToggle.hasAttribute('show-background-image'));

    const rail = getModeRail();
    assertEquals('tablist', rail.getAttribute('role'));
    assertEquals('vertical', rail.getAttribute('aria-orientation'));
    assertEquals('New Tab modes', rail.getAttribute('aria-label'));

    const focusButton = getFocusButton();
    assertEquals('tab', focusButton.getAttribute('role'));
    assertEquals('false', focusButton.getAttribute('aria-selected'));
    assertEquals('-1', focusButton.getAttribute('tabindex'));
    assertFalse(focusButton.classList.contains('active'));
    assertEquals('Focus', focusButton.getAttribute('aria-label'));
    const focusIcon = focusButton.querySelector('cr-icon');
    assertTrue(!!focusIcon);
    assertEquals('ntp-focus-mode-toggle:focus', focusIcon.icon);
    assertTrue(!!focusIcon.shadowRoot?.querySelector('svg'));
    const focusTip = focusButton.querySelector('.mode-tip');
    assertTrue(!!focusTip);
    assertEquals('true', focusTip.getAttribute('aria-hidden'));
    assertEquals('Focus', focusTip.textContent.trim());

    const startButton = getStartButton();
    assertEquals('tab', startButton.getAttribute('role'));
    assertEquals('true', startButton.getAttribute('aria-selected'));
    assertEquals('0', startButton.getAttribute('tabindex'));
    assertTrue(startButton.classList.contains('active'));
    assertEquals('Start', startButton.getAttribute('aria-label'));
    const startIcon = startButton.querySelector('cr-icon');
    assertTrue(!!startIcon);
    assertEquals('ntp-focus-mode-toggle:start', startIcon.icon);
    assertTrue(!!startIcon.shadowRoot?.querySelector('svg'));
    const startTip = startButton.querySelector('.mode-tip');
    assertTrue(!!startTip);
    assertEquals('true', startTip.getAttribute('aria-hidden'));
    assertEquals('Start', startTip.textContent.trim());
  });

  test(
      'clicking focusButton fires focus-mode-changed without mutating ' +
          'focusMode',
      async () => {
        let changeCount = 0;
        focusModeToggle.addEventListener('focus-mode-changed', () => {
          changeCount++;
        });

        // Clicking already-active Start button does not fire event.
        getStartButton().click();
        await microtasksFinished();
        assertEquals(0, changeCount);

        const changedPromise =
            eventToPromise('focus-mode-changed', focusModeToggle);
        getFocusButton().click();

        const event = await changedPromise as CustomEvent<{focusMode: boolean}>;
        await microtasksFinished();

        assertEquals(1, changeCount);
        assertDeepEquals({focusMode: true}, event.detail);
        assertFalse(focusModeToggle.focusMode);
        assertFalse(focusModeToggle.hasAttribute('focus-mode'));
      });

  test(
      'updating focusMode from parent updates state and Start button click',
      async () => {
        focusModeToggle.focusMode = true;
        await microtasksFinished();

        assertTrue(focusModeToggle.hasAttribute('focus-mode'));
        const focusButton = getFocusButton();
        const startButton = getStartButton();
        assertEquals('true', focusButton.getAttribute('aria-selected'));
        assertEquals('0', focusButton.getAttribute('tabindex'));
        assertTrue(focusButton.classList.contains('active'));
        assertEquals('false', startButton.getAttribute('aria-selected'));
        assertEquals('-1', startButton.getAttribute('tabindex'));
        assertFalse(startButton.classList.contains('active'));

        let changeCount = 0;
        focusModeToggle.addEventListener('focus-mode-changed', () => {
          changeCount++;
        });

        // Clicking already-active Focus button does not fire event.
        focusButton.click();
        await microtasksFinished();
        assertEquals(0, changeCount);

        const changedPromise =
            eventToPromise('focus-mode-changed', focusModeToggle);
        startButton.click();

        const event = await changedPromise as CustomEvent<{focusMode: boolean}>;
        await microtasksFinished();

        assertEquals(1, changeCount);
        assertDeepEquals({focusMode: false}, event.detail);
        assertTrue(focusModeToggle.focusMode);
      });

  test(
      'keyboard navigation moves focus between Focus and Start buttons',
      async () => {
        const focusButton = getFocusButton();
        const startButton = getStartButton();

        focusButton.focus();
        assertEquals(focusButton, focusModeToggle.shadowRoot.activeElement);

        focusButton.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
        await microtasksFinished();
        assertEquals(startButton, focusModeToggle.shadowRoot.activeElement);

        startButton.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowDown', bubbles: true}));
        await microtasksFinished();
        assertEquals(focusButton, focusModeToggle.shadowRoot.activeElement);

        focusButton.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
        await microtasksFinished();
        assertEquals(startButton, focusModeToggle.shadowRoot.activeElement);

        startButton.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'ArrowUp', bubbles: true}));
        await microtasksFinished();
        assertEquals(focusButton, focusModeToggle.shadowRoot.activeElement);
      });

  test(
      'showBackgroundImage reflects show-background-image attribute',
      async () => {
        assertFalse(focusModeToggle.hasAttribute('show-background-image'));

        focusModeToggle.showBackgroundImage = true;
        await microtasksFinished();
        assertTrue(focusModeToggle.hasAttribute('show-background-image'));

        focusModeToggle.showBackgroundImage = false;
        await microtasksFinished();
        assertFalse(focusModeToggle.hasAttribute('show-background-image'));
      });
});
