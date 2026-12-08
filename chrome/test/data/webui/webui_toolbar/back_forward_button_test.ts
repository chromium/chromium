// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, BrowserProxyImpl} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {BackForwardButtonElement, BrowserProxy} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';
import {simulatePointerPress} from './test_util.js';

class TestBrowserControlsHandler extends TestBrowserProxy {
  constructor() {
    super(['back', 'forward', 'backButtonHovered']);
  }

  back(flags: any) {
    this.methodCalled('back', flags);
  }

  forward(flags: any) {
    this.methodCalled('forward', flags);
  }

  backButtonHovered() {
    this.methodCalled('backButtonHovered');
  }
}

suite('BackForwardButtonTest', function() {
  let backForwardButton: BackForwardButtonElement;
  let toolbarUiHandler: TestToolbarUiHandler;
  let browserControlsHandler: TestBrowserControlsHandler;
  let originalSetPointerCapture: any;
  let originalReleasePointerCapture: any;
  let originalBeginElement: any;

  suiteSetup(function() {
    originalSetPointerCapture = HTMLElement.prototype.setPointerCapture;
    originalReleasePointerCapture = HTMLElement.prototype.releasePointerCapture;
    HTMLElement.prototype.setPointerCapture = () => {};
    HTMLElement.prototype.releasePointerCapture = () => {};

    // Prevent real SVG animations from playing to avoid timing flakes
    originalBeginElement = SVGAnimationElement.prototype.beginElement;
    SVGAnimationElement.prototype.beginElement = () => {};
  });

  suiteTeardown(function() {
    HTMLElement.prototype.setPointerCapture = originalSetPointerCapture;
    HTMLElement.prototype.releasePointerCapture = originalReleasePointerCapture;
    SVGAnimationElement.prototype.beginElement = originalBeginElement;
  });

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    toolbarUiHandler = new TestToolbarUiHandler();
    browserControlsHandler = new TestBrowserControlsHandler();
    BrowserProxyImpl.setInstance({
      toolbarUIHandler: toolbarUiHandler,
      browserControlsHandler: browserControlsHandler,
    } as unknown as BrowserProxy);
    loadTimeData.overrideValues({
      roundedIconsEnabled: true,
    });

    backForwardButton = document.createElement('back-forward-button');
    backForwardButton.id = 'back';
    document.body.appendChild(backForwardButton);
    await microtasksFinished();
  });

  teardown(function() {
    AnimationTracker.resetForTesting();
  });

  function getIcon(): string {
    return backForwardButton.$.icon.icon;
  }

  test('Window State Margin', async function() {
    // Explicitly set --toolbar-interior-margin-start so the test assumption
    // holds across platforms regardless of touch UI mode (where interior margin
    // defaults to 0px on ChromeOS Ash).
    backForwardButton.style.setProperty(
        '--toolbar-interior-margin-start', '6px');
    const button = backForwardButton.$.button;

    // Default: not maximized/fullscreen, attribute not present. The margin is
    // outside the button, like native TOOLBAR_INTERIOR_MARGIN.
    assertFalse(
        backForwardButton.hasAttribute('window-is-maximized-or-fullscreen'));
    assertEquals('6px', window.getComputedStyle(backForwardButton).marginLeft);
    assertEquals('0px', window.getComputedStyle(button).paddingLeft);
    // The space before the visible button isn't part of the back button.
    const visibleRect = button.$.button.getBoundingClientRect();
    assertNotEquals(
        backForwardButton,
        document.elementFromPoint(
            visibleRect.left - 3, visibleRect.top + visibleRect.height / 2));

    // Set to maximized/fullscreen
    backForwardButton.windowIsMaximizedOrFullscreen = true;
    await microtasksFinished();

    assertTrue(
        backForwardButton.hasAttribute('window-is-maximized-or-fullscreen'));
    assertEquals('0px', window.getComputedStyle(backForwardButton).marginLeft);
    // The leading margin is part of the button, so that hovering or pressing
    // it shows the button's highlights.
    assertEquals('6px', window.getComputedStyle(button).paddingLeft);
  });

  test('Click Leading Margin Triggers Action', async function() {
    // Enable the button so it can be clicked
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    backForwardButton.windowIsMaximizedOrFullscreen = true;
    await microtasksFinished();

    const button = backForwardButton.$.button;
    const rect = backForwardButton.getBoundingClientRect();
    // Click in the leading margin (left 4px of the expanded width)
    const clientX = rect.left + 4;
    const clientY = rect.top + rect.height / 2;

    // The leading margin hits the button, so it gets the button's hover and
    // pressed highlights.
    assertEquals(
        button,
        backForwardButton.shadowRoot.elementFromPoint(clientX, clientY));

    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'mouse',
      detail: 1,
      clientX: clientX,
      clientY: clientY,
      bubbles: true,
      composed: true,
    }));
    button.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      pointerType: 'mouse',
      detail: 1,
      clientX: clientX,
      clientY: clientY,
      bubbles: true,
      composed: true,
    }));

    // Verify the back action was triggered
    assertEquals(1, browserControlsHandler.getCallCount('back'));
  });

  test('Click Button Directly Triggers Action', async function() {
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await microtasksFinished();

    const button = backForwardButton.$.button;

    // Click on the internal button
    simulatePointerPress(button, {detail: 1});

    // Verify the back action was triggered
    assertEquals(1, browserControlsHandler.getCallCount('back'));
  });

  // Verify that non-back buttons (like Forward) have no Fitts' law edge
  // margins or padding.
  test('Forward Button Has No Leading Margin', async function() {
    const forwardButton = document.createElement('back-forward-button');
    forwardButton.id = 'forward';
    // Set --toolbar-interior-margin-start explicitly, like 'Window State
    // Margin' does, so a margin leaking to the forward button would show.
    forwardButton.style.setProperty('--toolbar-interior-margin-start', '6px');
    document.body.appendChild(forwardButton);
    await microtasksFinished();

    const button = forwardButton.$.button;

    // The window-edge margin (or, when maximized, the leading margin) only
    // applies to the back button.
    for (const maximized of [false, true]) {
      forwardButton.windowIsMaximizedOrFullscreen = maximized;
      await microtasksFinished();
      assertEquals(
          maximized,
          forwardButton.hasAttribute('window-is-maximized-or-fullscreen'));
      assertEquals('0px', window.getComputedStyle(forwardButton).marginLeft);
      assertEquals('0px', window.getComputedStyle(button).paddingLeft);
    }
  });

  test('Disabled Button Does Not Trigger Action On Click', async function() {
    backForwardButton.state = {
      enabled: false,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await microtasksFinished();

    simulatePointerPress(
        backForwardButton.$.button, {detail: 1, clientX: 5, clientY: 5});

    assertEquals(0, browserControlsHandler.getCallCount('back'));
  });

  // The inner button has the chip's title, but the host also needs the
  // tooltip as its title, for the leading margin and the disabled button.
  test('Host Title Matches Tooltip', async function() {
    for (const direction of ['back', 'forward'] as const) {
      backForwardButton.direction = direction;
      backForwardButton.hasHelpBubble = false;
      await microtasksFinished();
      const tooltip = backForwardButton.$.button.tooltip;
      assertTrue(tooltip.length > 0);
      assertEquals(tooltip, backForwardButton.title);

      // During an IPH, the tooltip is hidden, and the empty title keeps
      // browsers from showing an ancestor's title instead.
      backForwardButton.hasHelpBubble = true;
      await microtasksFinished();
      assertEquals('', backForwardButton.$.button.tooltip);
      assertTrue(backForwardButton.hasAttribute('title'));
      assertEquals('', backForwardButton.title);
    }
  });

  test(
      'Disabled Button Uses Inactive Icon Color Without Extra Opacity',
      async function() {
        const rootStyle = document.documentElement.style;
        rootStyle.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');
        rootStyle.setProperty(
            '--color-toolbar-button-icon-inactive', 'rgb(4, 5, 6)');
        try {
          for (const direction of ['back', 'forward'] as const) {
            backForwardButton.direction = direction;
            backForwardButton.state = {
              enabled: false,
              shouldBeShown: true,
              isContextMenuVisible: false,
            };
            await microtasksFinished();

            let style = getComputedStyle(backForwardButton.$.button);
            assertEquals('rgb(4, 5, 6)', style.color);
            assertEquals('none', style.forcedColorAdjust);
            assertEquals('1', style.opacity);

            backForwardButton.state = {
              enabled: true,
              shouldBeShown: true,
              isContextMenuVisible: false,
            };
            await microtasksFinished();

            style = getComputedStyle(backForwardButton.$.button);
            assertEquals('rgb(1, 2, 3)', style.color);
            // toolbar-chip-button opts out of forced colors in every state.
            assertEquals('none', style.forcedColorAdjust);
            assertEquals('1', style.opacity);
          }
        } finally {
          rootStyle.removeProperty('--color-toolbar-button-icon');
          rootStyle.removeProperty('--color-toolbar-button-icon-inactive');
        }
      });

  // Tests that the pressed highlight is suppressed when Glow Up is enabled, so
  // it doesn't clash with the icon animation.
  test('GlowUp Disables Pressed Highlight', async function() {
    backForwardButton.glowUpEnabled = false;
    await backForwardButton.updateComplete;
    assertFalse(
        backForwardButton.$.button.hasAttribute('disable-pressed-highlight'));

    backForwardButton.glowUpEnabled = true;
    await backForwardButton.updateComplete;
    assertTrue(
        backForwardButton.$.button.hasAttribute('disable-pressed-highlight'));
  });

  // Tests the Glow Up animation lifecycle for back/forward buttons:
  // 1. Initially shows the static fallback icon.
  // 2. On click, transitions to the animated "glow up" icon.
  // 3. Once the animation finishes (simulated by dispatching 'endEvent'),
  //    reverts back to the static fallback icon.
  test('GlowUp Animation Flow', async function() {
    AnimationTracker.showAnimations = true;
    backForwardButton.glowUpEnabled = true;
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await backForwardButton.updateComplete;

    const button = backForwardButton.$.button;
    // Default fallback icon when not animating.
    assertEquals('webui-toolbar:arrow_back', getIcon());

    // Trigger click
    simulatePointerPress(button);

    await browserControlsHandler.whenCalled('back');
    // We need to wait for:
    // 1. backForwardButton to update and set the icon on the cr-icon.
    // 2. The cr-icon to update.
    // Awaiting crIcon.updateComplete is crucial because playAnimation_ is async
    // and awaits it internally. We must ensure playAnimation_ has resumed and
    // registered the 'endEvent' listener before we dispatch it in the test.
    await backForwardButton.updateComplete;
    const crIcon = backForwardButton.$.icon;
    await crIcon.updateComplete;

    // Should be animating now.
    assertTrue((backForwardButton as any).animating_);
    assertEquals('webui-toolbar:back_arrow_glow_up', getIcon());

    // Simulate animation end
    const animate = crIcon.shadowRoot.querySelector(
        'animate[begin="indefinite"], animateTransform[begin="indefinite"]')!;

    animate.dispatchEvent(new CustomEvent('endEvent'));
    await backForwardButton.updateComplete;

    // Should return to fallback icon.
    assertFalse((backForwardButton as any).animating_);
    assertEquals('webui-toolbar:arrow_back', getIcon());
  });

  test('GlowUp Animation Flow - Disabled for Touch UI', async function() {
    backForwardButton.glowUpEnabled = true;
    backForwardButton.touchUi = true;
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await backForwardButton.updateComplete;

    const button = backForwardButton.$.button;
    assertEquals('webui-toolbar:arrow_back', getIcon());

    // Trigger click (pointerup with mouse left click)
    simulatePointerPress(button);

    await browserControlsHandler.whenCalled('back');
    await backForwardButton.updateComplete;

    // Should NOT be animating.
    assertFalse((backForwardButton as any).animating_);
    assertEquals('webui-toolbar:arrow_back', getIcon());
  });

  test('GlowUp Animation Flow - Disabled for Non-Left Click', async function() {
    backForwardButton.glowUpEnabled = true;
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await backForwardButton.updateComplete;

    const button = backForwardButton.$.button;
    assertEquals('webui-toolbar:arrow_back', getIcon());

    // Trigger middle click (pointerup with button 1)
    simulatePointerPress(button, {button: 1});

    await browserControlsHandler.whenCalled('back');
    await backForwardButton.updateComplete;

    // Should NOT be animating.
    assertFalse((backForwardButton as any).animating_);
    assertEquals('webui-toolbar:arrow_back', getIcon());
  });

  test('GlowUp Animation Flow - Disabled for Keyboard Click', async function() {
    backForwardButton.glowUpEnabled = true;
    backForwardButton.state = {
      enabled: true,
      shouldBeShown: true,
      isContextMenuVisible: false,
    };
    backForwardButton.direction = 'back';
    await backForwardButton.updateComplete;

    const button = backForwardButton.$.button;
    assertEquals('webui-toolbar:arrow_back', getIcon());

    // Trigger keyboard click (click event with detail 0)
    button.dispatchEvent(new MouseEvent('click', {
      detail: 0,
      bubbles: true,
      composed: true,
    }));

    await browserControlsHandler.whenCalled('back');
    await backForwardButton.updateComplete;

    // Should NOT be animating.
    assertFalse((backForwardButton as any).animating_);
    assertEquals('webui-toolbar:arrow_back', getIcon());
  });

  test('GlowUp Respects Reduced Motion and AnimationTracker', async function() {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    assertEquals(!prefersReducedMotion, AnimationTracker.showAnimations);

    let beginElementCalls = 0;
    const prevBeginElement = SVGAnimationElement.prototype.beginElement;
    SVGAnimationElement.prototype.beginElement = () => {
      ++beginElementCalls;
    };
    try {
      backForwardButton.glowUpEnabled = true;
      backForwardButton.state = {
        enabled: true,
        shouldBeShown: true,
        isContextMenuVisible: false,
      };
      backForwardButton.direction = 'back';
      await backForwardButton.updateComplete;

      const button = backForwardButton.$.button;
      const crIcon = backForwardButton.$.icon;

      // Default behavior follows @media (prefers-reduced-motion).
      simulatePointerPress(button);
      await browserControlsHandler.whenCalled('back');
      await backForwardButton.updateComplete;
      await crIcon.updateComplete;
      if (prefersReducedMotion) {
        assertFalse((backForwardButton as any).animating_);
        assertEquals('webui-toolbar:arrow_back', getIcon());
        assertEquals(0, beginElementCalls);
      } else {
        assertTrue((backForwardButton as any).animating_);
        assertEquals('webui-toolbar:back_arrow_glow_up', getIcon());
        assertTrue(beginElementCalls > 0);
        const animate = crIcon.shadowRoot.querySelector(
            'animate[begin="indefinite"], ' +
            'animateTransform[begin="indefinite"]')!;
        animate.dispatchEvent(new CustomEvent('endEvent'));
        await backForwardButton.updateComplete;
        assertFalse((backForwardButton as any).animating_);
      }

      // Disabling animations via AnimationTracker suppresses glow-up.
      AnimationTracker.showAnimations = false;
      beginElementCalls = 0;
      browserControlsHandler.resetResolver('back');
      simulatePointerPress(button);
      await browserControlsHandler.whenCalled('back');
      await backForwardButton.updateComplete;
      await crIcon.updateComplete;
      assertFalse((backForwardButton as any).animating_);
      assertEquals('webui-toolbar:arrow_back', getIcon());
      assertEquals(0, beginElementCalls);

      // Enabling animations via AnimationTracker forces glow-up on even
      // when prefers-reduced-motion: reduce is active.
      AnimationTracker.showAnimations = true;
      browserControlsHandler.resetResolver('back');
      simulatePointerPress(button);
      await browserControlsHandler.whenCalled('back');
      await backForwardButton.updateComplete;
      await crIcon.updateComplete;

      assertTrue((backForwardButton as any).animating_);
      assertEquals('webui-toolbar:back_arrow_glow_up', getIcon());
      assertTrue(beginElementCalls > 0);
    } finally {
      SVGAnimationElement.prototype.beginElement = prevBeginElement;
    }
  });
});
