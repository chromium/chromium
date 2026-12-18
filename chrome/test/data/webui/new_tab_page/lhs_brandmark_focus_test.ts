// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/new_tab_page.js';

import type {LhsBrandmarkElement} from 'chrome://new-tab-page/new_tab_page.js';
import {LhsClientAction, LhsItemPlacement, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from './test_support.js';

suite('NewTabPageLhsBrandmarkFocusTest', () => {
  let brandmark: LhsBrandmarkElement;
  let windowProxy: TestMock<WindowProxy>;

  async function createBrandmark(): Promise<LhsBrandmarkElement> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    brandmark = document.createElement('ntp-lhs-brandmark');
    document.body.appendChild(brandmark);
    await microtasksFinished();
    return brandmark;
  }

  async function createHoverBrandmark(): Promise<HTMLButtonElement> {
    loadTimeData.overrideValues({
      lhsRailConfig: {
        items: [{
          iconSvg: '<svg></svg>',
          name: 'Open sidebar',
          clientAction: LhsClientAction.EXPAND_RAIL,
          placement: LhsItemPlacement.BRANDMARK_HOVER,
        }],
      },
    });
    await createBrandmark();
    const hoverButton =
        brandmark.shadowRoot.querySelector<HTMLButtonElement>('#hoverButton');
    assertTrue(!!hoverButton);
    return hoverButton;
  }

  function withAnimationsEnabled(fn: () => void) {
    document.documentElement.style.setProperty('--cr-animations-disabled', '0');
    try {
      fn();
    } finally {
      document.documentElement.style.setProperty(
          '--cr-animations-disabled', '1');
    }
  }

  setup(async () => {
    document.documentElement.style.setProperty('--cr-animations-disabled', '1');
    loadTimeData.overrideValues({
      aimThreadsGoogleSearchLabel: 'Google Search',
      googleBaseUrl: 'https://www.google.com/',
      lhsRailConfig: {items: []},
    });
    fakeMetricsPrivate();
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('matchMedia', {matches: true});
    await createBrandmark();
  });

  teardown(() => {
    document.documentElement.style.removeProperty('--cr-animations-disabled');
  });

  test('toggles hover button and Super G on focus and blur', async () => {
    const hoverButton = await createHoverBrandmark();
    const logoButton = brandmark.$.logoButton;

    assertEquals('0', getComputedStyle(hoverButton).opacity);
    assertEquals('1', getComputedStyle(logoButton).opacity);

    hoverButton.focus();
    await microtasksFinished();
    assertTrue(hoverButton.matches(':focus-visible'));
    assertEquals('1', getComputedStyle(hoverButton).opacity);
    assertEquals('0', getComputedStyle(logoButton).opacity);

    // Window occlusion (document.hidden without losing focus) keeps
    // keyboard-focused #hoverButton visible.
    Object.defineProperty(
        document, 'hidden', {value: true, configurable: true});
    try {
      document.dispatchEvent(new Event('visibilitychange'));
      await microtasksFinished();
      assertTrue(hoverButton.matches(':focus-visible'));
      assertEquals('1', getComputedStyle(hoverButton).opacity);
      assertEquals('0', getComputedStyle(logoButton).opacity);
    } finally {
      Reflect.deleteProperty(document, 'hidden');
    }

    hoverButton.blur();
    await microtasksFinished();
    assertFalse(hoverButton.matches(':focus-visible'));
    assertEquals('0', getComputedStyle(hoverButton).opacity);
    assertEquals('1', getComputedStyle(logoButton).opacity);
  });

  test(
      'restores focus to #hoverButton based on focusVisible across tab switch',
      async () => {
        assertFalse(brandmark.focusHoverItem());
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        brandmark.expanded = true;
        await microtasksFinished();

        // Flipping expanded back to false synchronously flushes inert before
        // focusing #hoverButton; focusVisible=false (pointer close) keeps
        // Super G visible while restoring DOM focus to #hoverButton.
        brandmark.expanded = false;
        assertTrue(brandmark.focusHoverItem());
        await microtasksFinished();
        assertEquals(hoverButton, brandmark.shadowRoot.activeElement);
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Keeps Super G visible across a tab/window switch while #hoverButton
        // holds non-visible restored focus.
        hoverButton.dispatchEvent(
            new FocusEvent('focusout', {bubbles: true, relatedTarget: null}));
        window.dispatchEvent(new FocusEvent('blur'));
        window.dispatchEvent(new FocusEvent('focus'));
        hoverButton.dispatchEvent(
            new FocusEvent('focusin', {bubbles: true, relatedTarget: null}));
        await microtasksFinished();
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // focusVisible=true (keyboard close) reveals #hoverButton and its focus
        // ring even when #hoverButton already holds focus.
        assertTrue(brandmark.focusHoverItem(/*focusVisible=*/ true));
        await microtasksFinished();
        assertEquals(hoverButton, brandmark.shadowRoot.activeElement);
        assertTrue(hoverButton.matches(':focus-visible'));
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);

        // Switching back to focusVisible=false while already focused hides
        // #hoverButton again and restores Super G.
        assertTrue(brandmark.focusHoverItem(/*focusVisible=*/ false));
        await microtasksFinished();
        assertFalse(hoverButton.matches(':focus-visible'));
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Real blur followed by keyboard/script focus reveals #hoverButton.
        hoverButton.blur();
        await microtasksFinished();
        hoverButton.focus();
        await microtasksFinished();
        assertTrue(hoverButton.matches(':focus-visible'));
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
      });

  test(
      'toggles hover button and Super G on pointer, expand, and visibility',
      async () => {
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.028s, 0.18s, 0s',
              getComputedStyle(logoButton).transitionDuration);
          assertEquals(
              '0.052s, 0.052s, 0s',
              getComputedStyle(logoButton).transitionDelay);
        });

        // Touch pointers and non-hover viewports are ignored.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'touch'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);

        windowProxy.setResultFor('matchMedia', {matches: false});
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(logoButton).opacity);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        windowProxy.setResultFor('matchMedia', {matches: true});

        // Mouse hover reveals #hoverButton and hides/scales Super G with
        // hover-out timings; leave restores Super G.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertEquals(
            'matrix(0.64, 0, 0, 0.64, 0, 0)',
            getComputedStyle(logoButton).transform);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.028s', getComputedStyle(hoverButton).transitionDuration);
          assertEquals('0.052s', getComputedStyle(hoverButton).transitionDelay);
          assertEquals(
              '0.025s, 0.13s, 0s',
              getComputedStyle(logoButton).transitionDuration);
          assertEquals(
              '0.04s, 0s, 0s', getComputedStyle(logoButton).transitionDelay);
        });

        hoverButton.dispatchEvent(new PointerEvent('pointerleave'));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        // Window blur and document.hidden reset active hover.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        window.dispatchEvent(new Event('blur'));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);

        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('1', getComputedStyle(hoverButton).opacity);
        assertEquals('0', getComputedStyle(logoButton).opacity);
        Object.defineProperty(
            document, 'hidden', {value: true, configurable: true});
        try {
          document.dispatchEvent(new Event('visibilitychange'));
          await microtasksFinished();
          assertEquals('0', getComputedStyle(hoverButton).opacity);
          assertEquals('1', getComputedStyle(logoButton).opacity);
        } finally {
          Reflect.deleteProperty(document, 'hidden');
        }

        // Expanding while hovered resets hover, cuts out #hoverButton, ignores
        // pointerenter while expanded, and uses expand timings on #logoButton;
        // collapsing restores Super G.
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        brandmark.expanded = true;
        await microtasksFinished();
        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertTrue(hoverButton.inert);
        assertEquals('hidden', getComputedStyle(hoverButton).visibility);
        assertEquals('hidden', getComputedStyle(logoButton).visibility);
        withAnimationsEnabled(() => {
          assertEquals(
              '0.025s, 0s', getComputedStyle(hoverButton).transitionDuration);
          assertEquals(
              '0.05s, 0.14s, 0s',
              getComputedStyle(logoButton).transitionDuration);
        });

        brandmark.expanded = false;
        await microtasksFinished();
        assertFalse(hoverButton.inert);
        assertTrue(logoButton.inert);
        assertEquals('0', getComputedStyle(hoverButton).opacity);
        assertEquals('1', getComputedStyle(logoButton).opacity);
      });

  test(
      'hides Doodle Super G under hover toggle and expands to Doodle wordmark',
      async () => {
        const hoverButton = await createHoverBrandmark();
        const logoButton = brandmark.$.logoButton;

        brandmark.doodle = {
          image: null,
          description: 'Celebrating Earth Day',
          superGUrl: 'https://www.google.com/logos/light_super_g.png',
          darkSuperGUrl: null,
          smallDoodle: {
            imageUrl: 'https://www.google.com/logos/light_small.png',
            width: 120,
            height: 44,
          },
          darkSmallDoodle: null,
        };
        await microtasksFinished();
        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertTrue(logoButton.inert);
        assertEquals('none', getComputedStyle(logoButton).pointerEvents);

        hoverButton.dispatchEvent(
            new PointerEvent('pointerenter', {pointerType: 'mouse'}));
        await microtasksFinished();
        assertEquals('0', getComputedStyle(logoButton).opacity);
        assertEquals(
            'matrix(0.64, 0, 0, 0.64, 0, 0)',
            getComputedStyle(logoButton).transform);

        brandmark.expanded = true;
        await microtasksFinished();
        assertTrue(hoverButton.inert);
        assertTrue(brandmark.$.wordmark.hasAttribute('data-is-doodle'));
        assertEquals('1', getComputedStyle(brandmark.$.wordmark).opacity);

        brandmark.expanded = false;
        await microtasksFinished();
        assertFalse(hoverButton.inert);
        assertTrue(logoButton.hasAttribute('data-is-doodle'));
        assertEquals('1', getComputedStyle(logoButton).opacity);
      });
});
