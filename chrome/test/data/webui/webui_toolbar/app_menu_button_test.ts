// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {MenuSourceType} from 'chrome://resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {assertArrayEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, AppMenuIconType, AppMenuSeverity, BrowserProxyImpl, ContextMenuType, FocusRequestTarget, HighlightTracker} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {AppMenuButtonElement, BrowserProxy, FocusRequestListener} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

class MockBrowserProxy extends TestBrowserProxy {
  toolbarUIHandler: TestToolbarUiHandler;
  private focusRequestListener_: FocusRequestListener|null = null;

  constructor(toolbarUiHandler: TestToolbarUiHandler) {
    super(['addFocusRequestListener', 'removeFocusRequestListener']);
    this.toolbarUIHandler = toolbarUiHandler;
  }

  addFocusRequestListener(listener: FocusRequestListener): number {
    this.methodCalled('addFocusRequestListener', listener);
    this.focusRequestListener_ = listener;
    return 1;
  }

  removeFocusRequestListener(handle: number) {
    this.methodCalled('removeFocusRequestListener', handle);
    this.focusRequestListener_ = null;
  }

  triggerFocusRequest(target: FocusRequestTarget) {
    if (this.focusRequestListener_) {
      this.focusRequestListener_(target);
    }
  }
}

suite('AppMenuButtonTest', function() {
  let appMenuButton: AppMenuButtonElement;
  let toolbarUiHandler: TestToolbarUiHandler;
  let browserProxy: MockBrowserProxy;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    toolbarUiHandler = new TestToolbarUiHandler();
    browserProxy = new MockBrowserProxy(toolbarUiHandler);
    BrowserProxyImpl.setInstance(browserProxy as unknown as BrowserProxy);
    loadTimeData.overrideValues({
      enableGlowUp: false,
    });

    document.documentElement.style.setProperty(
        '--toolbar-interior-margin-end', '6px');
    document.documentElement.style.setProperty(
        '--toolbar-button-refresh-expanded-margin', '5px');
    document.documentElement.style.setProperty(
        '--toolbar-icon-default-margin', '2px');

    appMenuButton = document.createElement('app-menu-button');
    document.body.appendChild(appMenuButton);
    await microtasksFinished();
  });

  teardown(function() {
    AnimationTracker.resetForTesting();
    HighlightTracker.setClickSuppressionThresholdForTesting(100);
    document.documentElement.style.removeProperty(
        '--toolbar-interior-margin-end');
    document.documentElement.style.removeProperty(
        '--toolbar-button-refresh-expanded-margin');
    document.documentElement.style.removeProperty(
        '--toolbar-icon-default-margin');
  });

  test('Mouse Down Triggers Menu', function() {
    const button = appMenuButton.$.button;

    // Simulate mouse pointerdown. Real pointerdown events have detail 0.
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'mouse',
      detail: 0,
    }));

    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
    const args = toolbarUiHandler.getArgs('showContextMenu')[0];
    assertEquals(ContextMenuType.kAppMenu, args[0]);
    assertEquals(MenuSourceType.kMouse, args[2]);
  });

  test('Touch Down Does Not Trigger Menu', function() {
    const button = appMenuButton.$.button;

    // Simulate touch pointerdown
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'touch',
    }));

    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('Touch Click Triggers Menu', function() {
    const button = appMenuButton.$.button;

    // Simulate touch click (detail > 0, pointerType: touch)
    button.dispatchEvent(new PointerEvent('click', {
      detail: 1,
      pointerType: 'touch',
    }));

    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
    const args = toolbarUiHandler.getArgs('showContextMenu')[0];
    assertEquals(ContextMenuType.kAppMenu, args[0]);
    assertEquals(MenuSourceType.kTouch, args[2]);
  });

  test('Keyboard Click Triggers Menu', function() {
    const button = appMenuButton.$.button;

    // Simulate keyboard click (detail == 0)
    button.dispatchEvent(new PointerEvent('click', {
      detail: 0,
    }));

    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
    const args = toolbarUiHandler.getArgs('showContextMenu')[0];
    assertEquals(ContextMenuType.kAppMenu, args[0]);
    assertEquals(MenuSourceType.kKeyboard, args[2]);
  });

  test('ArrowDown and ArrowUp Keys Trigger Menu', function() {
    const button = appMenuButton.$.button;

    const downEvent =
        new KeyboardEvent('keydown', {key: 'ArrowDown', cancelable: true});
    button.dispatchEvent(downEvent);
    assertTrue(downEvent.defaultPrevented);
    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kAppMenu,
        toolbarUiHandler.getArgs('showContextMenu')[0][0]);
    assertEquals(
        MenuSourceType.kKeyboard,
        toolbarUiHandler.getArgs('showContextMenu')[0][2]);

    const upEvent =
        new KeyboardEvent('keydown', {key: 'ArrowUp', cancelable: true});
    button.dispatchEvent(upEvent);
    assertTrue(upEvent.defaultPrevented);
    assertEquals(2, toolbarUiHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kAppMenu,
        toolbarUiHandler.getArgs('showContextMenu')[1][0]);
    assertEquals(
        MenuSourceType.kKeyboard,
        toolbarUiHandler.getArgs('showContextMenu')[1][2]);

    // Other keys (especially Enter and Space, which rely on native <button>
    // click synthesis) should not trigger the menu in keydown.
    for (const key of ['ArrowLeft', 'Enter', ' ']) {
      const ignoredEvent =
          new KeyboardEvent('keydown', {key, cancelable: true});
      button.dispatchEvent(ignoredEvent);
      assertFalse(ignoredEvent.defaultPrevented);
      assertEquals(2, toolbarUiHandler.getCallCount('showContextMenu'));
    }
  });

  test('Mouse Click Ignored (Handled on Down)', function() {
    const button = appMenuButton.$.button;

    // Simulate mouse click (detail > 0, pointerType: mouse)
    button.dispatchEvent(new PointerEvent('click', {
      detail: 1,
      pointerType: 'mouse',
    }));

    // Also verify a plain MouseEvent('click') with detail > 0 (where
    // pointerType is undefined) is ignored.
    button.dispatchEvent(new MouseEvent('click', {
      detail: 1,
    }));

    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('Non-Left Clicks Ignored on Down', function() {
    const button = appMenuButton.$.button;

    // Simulate middle click pointerdown
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 1,
      pointerType: 'mouse',
    }));

    // Simulate right click pointerdown
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 2,
      pointerType: 'mouse',
    }));

    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('CtrlLeftClickOnDown', function() {
    const button = appMenuButton.$.button;

    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      ctrlKey: true,
      pointerType: 'mouse',
      detail: 1,
    }));

    assertEquals(
        isMac ? 0 : 1, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('LeftClickWhileMenuOpenIsSuppressed', async function() {
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    const button = appMenuButton.$.button;
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'mouse',
    }));
    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('LeftClickShortlyAfterMenuClosedIsSuppressed', async function() {
    // Use a large threshold so slow bots can't fall outside the window.
    HighlightTracker.setClickSuppressionThresholdForTesting(60000);
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    const button = appMenuButton.$.button;
    // Immediately after closing (within the suppression window), a reposted
    // left-click should be suppressed.
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'mouse',
    }));
    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));

    // Once past the suppression window, left-clicking reopens the menu.
    HighlightTracker.setClickSuppressionThresholdForTesting(0);
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'mouse',
    }));
    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kAppMenu,
        toolbarUiHandler.getArgs('showContextMenu')[0][0]);
  });

  test('TouchClickWhileMenuOpenIsSuppressed', async function() {
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    const button = appMenuButton.$.button;
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: 0,
      pointerType: 'touch',
    }));
    button.dispatchEvent(new PointerEvent('click', {
      detail: 1,
      pointerType: 'touch',
    }));
    assertEquals(0, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('KeyboardClickWhileMenuOpenIsNotSuppressed', async function() {
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    const button = appMenuButton.$.button;
    button.dispatchEvent(new PointerEvent('click', {
      detail: 0,
    }));
    assertEquals(1, toolbarUiHandler.getCallCount('showContextMenu'));
  });

  test('Attribute Bindings', async function() {
    const button = appMenuButton.$.button;

    // 1. Verify Default State
    const innerButton = button.$.button;
    assertEquals('', button.ariaLabel);
    assertEquals('', button.tooltip);
    assertEquals('menu', button.ariaHasPopup);
    assertEquals('false', button.ariaExpanded);
    assertEquals('false', innerButton.getAttribute('aria-expanded'));
    assertFalse(button.hasAttribute('is-menu-open'));
    assertFalse(button.hasAttribute('has-label'));
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertFalse(!!button.querySelector('span'));

    // 2. Set Non-Default State 1
    appMenuButton.state = {
      iconType: AppMenuIconType.kNone,
      severity: AppMenuSeverity.kNone,
      labelText: 'Menu',
      accessibilityText: 'App Menu accessibility',
      tooltip: 'App Menu tooltip',
      isContextMenuVisible: true,
      windowIsMaximizedOrFullscreen: false,
    };
    await microtasksFinished();

    assertEquals('App Menu accessibility', button.ariaLabel);
    assertEquals('App Menu tooltip', button.tooltip);
    assertEquals('true', button.ariaExpanded);
    assertEquals('true', innerButton.getAttribute('aria-expanded'));
    assertTrue(button.hasAttribute('is-menu-open'));
    assertTrue(button.hasAttribute('has-label'));
    assertTrue(appMenuButton.hasAttribute('has-label'));

    let labelSpan = button.querySelector('span');
    assertTrue(!!labelSpan);
    assertEquals('Menu', labelSpan.textContent);

    // 3. Set Non-Default State 2 (verify changes)
    appMenuButton.state = {
      ...appMenuButton.state,
      labelText: 'New Label',
      accessibilityText: 'New A11y',
      tooltip: 'New Tooltip',
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    assertEquals('New A11y', button.ariaLabel);
    assertEquals('New Tooltip', button.tooltip);
    assertEquals('false', button.ariaExpanded);
    assertEquals('false', innerButton.getAttribute('aria-expanded'));
    assertFalse(button.hasAttribute('is-menu-open'));
    assertTrue(button.hasAttribute('has-label'));
    assertTrue(appMenuButton.hasAttribute('has-label'));

    labelSpan = button.querySelector('span');
    assertTrue(!!labelSpan);
    assertEquals('New Label', labelSpan.textContent);

    // 4. Clear label to verify has-label attribute and span are removed
    appMenuButton.state = {
      ...appMenuButton.state,
      labelText: null,
    };
    await microtasksFinished();
    assertFalse(button.hasAttribute('has-label'));
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertFalse(!!button.querySelector('span'));
  });

  test('Severity Highlight Class', async function() {
    const button = appMenuButton.$.button;

    // Default: no severity, no class
    assertFalse(button.classList.contains('has-severity'));

    // Set severity
    appMenuButton.state = {
      iconType: AppMenuIconType.kNone,
      severity: AppMenuSeverity.kLow,
      labelText: null,
      accessibilityText: '',
      tooltip: '',
      isContextMenuVisible: false,
      windowIsMaximizedOrFullscreen: false,
    };
    await microtasksFinished();
    assertTrue(button.classList.contains('has-severity'));
  });

  test('Focus Request', function() {
    browserProxy.triggerFocusRequest(FocusRequestTarget.kAppMenu);

    let activeEl = document.activeElement;
    assertEquals('APP-MENU-BUTTON', activeEl?.tagName);

    activeEl = activeEl?.shadowRoot?.activeElement ?? null;
    assertEquals('TOOLBAR-CHIP-BUTTON', activeEl?.tagName);

    activeEl = activeEl?.shadowRoot?.activeElement ?? null;
    assertEquals('BUTTON', activeEl?.tagName);
    assertTrue(activeEl!.matches(':focus-visible'));
  });

  test('Focusin/Focusout Reporting', function() {
    const button = appMenuButton.$.button;

    // Focus the button
    button?.dispatchEvent(new FocusEvent('focusin'));
    assertEquals(1, toolbarUiHandler.getCallCount('onAppMenuFocusChanged'));
    assertArrayEquals(
        [true], toolbarUiHandler.getArgs('onAppMenuFocusChanged'));

    // Blur the button
    button?.dispatchEvent(new FocusEvent('focusout'));
    assertEquals(2, toolbarUiHandler.getCallCount('onAppMenuFocusChanged'));
    assertArrayEquals(
        [true, false], toolbarUiHandler.getArgs('onAppMenuFocusChanged'));
  });

  test('Window State Margin', async function() {
    // Default: not maximized/fullscreen, attribute not present
    assertFalse(
        appMenuButton.hasAttribute('window-is-maximized-or-fullscreen'));
    assertEquals(
        '',
        getComputedStyle(appMenuButton)
            .getPropertyValue('--toolbar-chip-trailing-margin')
            .trim());

    // Set window to maximized/fullscreen
    appMenuButton.state = {
      ...appMenuButton.state,
      windowIsMaximizedOrFullscreen: true,
    };
    await microtasksFinished();
    assertTrue(appMenuButton.hasAttribute('window-is-maximized-or-fullscreen'));
    assertEquals(
        '6px',
        getComputedStyle(appMenuButton)
            .getPropertyValue('--toolbar-chip-trailing-margin')
            .trim());
  });

  test('Anchor Highlight Does Not Pulse', async function() {
    const visualTarget =
        appMenuButton.$.button.shadowRoot.querySelector('.iph-visual-target')!;
    assertTrue(!!visualTarget);

    appMenuButton.classList.add('anchor-highlight');
    await microtasksFinished();

    assertEquals(
        'none',
        window.getComputedStyle(visualTarget, '::before').animationName);
    assertEquals(
        '1',
        getComputedStyle(appMenuButton.$.button)
            .getPropertyValue('--toolbar-chip-highlight-opacity')
            .trim());
  });

  test('Help Bubble Activates Pulse Animation', async function() {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    const visualTarget =
        appMenuButton.$.button.shadowRoot.querySelector('.iph-visual-target')!;
    assertTrue(!!visualTarget);

    appMenuButton.hasHelpBubble = true;
    await microtasksFinished();

    assertTrue(
        appMenuButton.$.button.classList.contains('help-anchor-highlight'));
    assertEquals(
        prefersReducedMotion ? 'none' : 'pulse',
        window.getComputedStyle(visualTarget, '::before').animationName);
    if (!prefersReducedMotion) {
      assertEquals(
          '1.6s',
          window.getComputedStyle(visualTarget, '::before').animationDuration);
    }
    assertEquals(
        '1', window.getComputedStyle(visualTarget, '::before').opacity);

    appMenuButton.hasHelpBubble = false;
    await microtasksFinished();

    assertFalse(
        appMenuButton.$.button.classList.contains('help-anchor-highlight'));
  });

  test('Expanded Trailing Margin', async function() {
    // Collapsed: default 6px margin and 0px leading margin
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertFalse(appMenuButton.$.button.hasAttribute('has-label'));
    assertEquals('6px', window.getComputedStyle(appMenuButton).marginInlineEnd);
    assertEquals(
        '0px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // Expanded with label: 7px trailing margin (6px + 1px) and 3px leading margin
    appMenuButton.state = {
      ...appMenuButton.state,
      labelText: 'Update',
    };
    await microtasksFinished();

    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertTrue(appMenuButton.$.button.hasAttribute('has-label'));
    assertEquals('7px', window.getComputedStyle(appMenuButton).marginInlineEnd);
    assertEquals(
        '3px', window.getComputedStyle(appMenuButton).marginInlineStart);

    // Maximized/fullscreen mode: margin-inline-end is 0 and trailing margin
    // variable is 7px
    appMenuButton.state = {
      ...appMenuButton.state,
      windowIsMaximizedOrFullscreen: true,
    };
    await microtasksFinished();

    assertEquals('0px', window.getComputedStyle(appMenuButton).marginInlineEnd);
    assertEquals(
        '7px',
        window.getComputedStyle(appMenuButton.$.button).paddingInlineEnd);
  });

  test('Glow Up Disabled by Default', async function() {
    assertFalse(appMenuButton.glowUpEnabled);
    assertFalse(appMenuButton.glowUpActive);
    assertFalse(appMenuButton.hasAttribute('glow-up-active'));

    const crIcon = appMenuButton.shadowRoot.querySelector('cr-icon')!;
    assertTrue(!!crIcon);
    assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));

    // Open context menu
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    assertFalse(appMenuButton.glowUpActive);
    assertFalse(appMenuButton.hasAttribute('glow-up-active'));
    assertFalse(appMenuButton.isAnimating);
    assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));

    // Close context menu
    appMenuButton.state = {
      ...appMenuButton.state,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    assertFalse(appMenuButton.glowUpActive);
    assertFalse(appMenuButton.hasAttribute('glow-up-active'));
    assertFalse(appMenuButton.isAnimating);
    assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));
  });

  test('Glow Up Animation Lifecycle and Ripple Suppression', async function() {
    AnimationTracker.showAnimations = true;
    const flushUpdates = async () => {
      while (!(await appMenuButton.updateComplete)) {
      }
    };
    const mockTimer = new MockTimer();
    mockTimer.install();

    try {
      appMenuButton.glowUpEnabled = true;
      assertFalse(appMenuButton.glowUpActive);

      const crIcon = appMenuButton.shadowRoot.querySelector('cr-icon')!;
      assertTrue(!!crIcon);
      assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));

      // 1. Trigger menu open
      appMenuButton.state = {
        ...appMenuButton.state,
        isContextMenuVisible: true,
      };
      await flushUpdates();

      // Glow Up should be active, animating, and forward animation icon set
      assertTrue(appMenuButton.glowUpActive);
      assertTrue(appMenuButton.hasAttribute('glow-up-active'));
      assertTrue(appMenuButton.isAnimating);
      assertEquals(
          'webui-toolbar:app_menu_glow_up', crIcon.getAttribute('icon'));

      // Ripple should be suppressed (transparent)
      assertEquals(
          'transparent',
          getComputedStyle(appMenuButton.$.button)
              .getPropertyValue('--toolbar-chip-ink-drop-ripple-color')
              .trim());

      // 2. Advance timer to complete opening animation (250ms)
      mockTimer.tick(249);
      await flushUpdates();
      assertTrue(appMenuButton.isAnimating);
      mockTimer.tick(1);
      await flushUpdates();

      // Opening animation is complete, but menu is still open:
      // glowUpActive remains true, isAnimating becomes false
      assertFalse(appMenuButton.isAnimating);
      assertTrue(appMenuButton.glowUpActive);
      assertTrue(appMenuButton.hasAttribute('glow-up-active'));
      assertEquals(
          'webui-toolbar:app_menu_glow_up', crIcon.getAttribute('icon'));
      assertEquals(
          'transparent',
          getComputedStyle(appMenuButton.$.button)
              .getPropertyValue('--toolbar-chip-ink-drop-ripple-color')
              .trim());

      // 3. Trigger menu close
      appMenuButton.state = {
        ...appMenuButton.state,
        isContextMenuVisible: false,
      };
      await flushUpdates();

      // During closing animation, end icon is shown, still active and
      // animating
      assertTrue(appMenuButton.glowUpActive);
      assertTrue(appMenuButton.hasAttribute('glow-up-active'));
      assertTrue(appMenuButton.isAnimating);
      assertEquals(
          'webui-toolbar:app_menu_glow_up_end', crIcon.getAttribute('icon'));

      // 4. Advance timer to complete closing animation (250ms)
      mockTimer.tick(249);
      await flushUpdates();
      assertTrue(appMenuButton.isAnimating);
      mockTimer.tick(1);
      await flushUpdates();

      // Closing animation is complete:
      // reverts to inactive, not animating, and static icon restored
      assertFalse(appMenuButton.isAnimating);
      assertFalse(appMenuButton.glowUpActive);
      assertFalse(appMenuButton.hasAttribute('glow-up-active'));
      assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));
    } finally {
      mockTimer.uninstall();
    }
  });

  test('Glow Up Disconnect Cleans Up Timers and State', async function() {
    AnimationTracker.showAnimations = true;
    // Intercept window.clearTimeout to verify that removing the element from
    // the DOM properly cancels any pending animation timers.
    const originalClearTimeout = window.clearTimeout;
    let clearTimeoutCalled = false;
    window.clearTimeout = (id?: number) => {
      clearTimeoutCalled = true;
      originalClearTimeout(id);
    };

    try {
      appMenuButton.glowUpEnabled = true;

      // Open menu to begin animation
      appMenuButton.state = {
        ...appMenuButton.state,
        isContextMenuVisible: true,
      };
      await microtasksFinished();
      assertTrue(appMenuButton.isAnimating);

      // Remove from DOM
      appMenuButton.remove();

      assertFalse(appMenuButton.isAnimating);
      assertTrue(clearTimeoutCalled);
    } finally {
      window.clearTimeout = originalClearTimeout;
    }
  });

  test('ResponsiveControl Collapse and Expand', async function() {
    appMenuButton.state = {
      iconType: AppMenuIconType.kNone,
      severity: AppMenuSeverity.kLow,
      labelText: 'Update',
      accessibilityText: 'App Menu',
      tooltip: 'App Menu',
      isContextMenuVisible: false,
      windowIsMaximizedOrFullscreen: false,
    };
    await microtasksFinished();

    const text = appMenuButton.shadowRoot.querySelector<HTMLElement>('#text');
    assertTrue(!!text);
    assertTrue(appMenuButton.shouldBeShown());
    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertFalse(appMenuButton.hasAttribute('collapsed'));
    assertEquals('block', window.getComputedStyle(text).display);
    const expandedWidth = appMenuButton.$.button.getBoundingClientRect().width;

    // 1. Collapse via setToMinWidth(): label is hidden, button stays visible
    // and never reports items to add to the overflow menu.
    appMenuButton.setToMinWidth();
    await microtasksFinished();

    assertTrue(appMenuButton.hasAttribute('collapsed'));
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertEquals('none', window.getComputedStyle(text).display);
    assertEquals(0, appMenuButton.controlsToAddToOverflowMenu().length);
    const collapsedWidth = appMenuButton.$.button.getBoundingClientRect().width;
    assertTrue(collapsedWidth < expandedWidth);

    // 2. Expand when insufficient space: stays collapsed.
    let availableWidth = -10;
    Object.defineProperty(appMenuButton, 'getRootNode', {
      value: () =>
          ({host: {toolbarWidthFitsInWindow: () => availableWidth >= 0}}),
      configurable: true,
    });
    appMenuButton.expandUpToPreferredWidth();
    await microtasksFinished();

    assertTrue(appMenuButton.hasAttribute('collapsed'));
    assertFalse(appMenuButton.hasAttribute('has-label'));
    assertEquals('none', window.getComputedStyle(text).display);

    // 3. Expand when sufficient space: label returns.
    availableWidth = 1000;
    appMenuButton.expandUpToPreferredWidth();
    await microtasksFinished();

    assertFalse(appMenuButton.hasAttribute('collapsed'));
    assertTrue(appMenuButton.hasAttribute('has-label'));
    assertEquals('block', window.getComputedStyle(text).display);
    assertEquals(
        expandedWidth, appMenuButton.$.button.getBoundingClientRect().width);
  });

  test(
      'Glow Up Respects Reduced Motion and AnimationTracker', async function() {
        const prefersReducedMotion =
            window.matchMedia('(prefers-reduced-motion: reduce)').matches;
        assertEquals(!prefersReducedMotion, AnimationTracker.showAnimations);

        appMenuButton.glowUpEnabled = true;
        const crIcon = appMenuButton.shadowRoot.querySelector('cr-icon')!;

        // Default behavior follows @media (prefers-reduced-motion).
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: true,
        };
        await microtasksFinished();
        assertEquals(
            prefersReducedMotion ? '0s' : '0.25s',
            window
                .getComputedStyle(
                    appMenuButton.$.button.$.background, '::before')
                .transitionDuration);
        if (prefersReducedMotion) {
          assertFalse(appMenuButton.glowUpActive);
          assertFalse(appMenuButton.isAnimating);
          assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));
        } else {
          assertTrue(appMenuButton.glowUpActive);
          assertTrue(appMenuButton.isAnimating);
          assertEquals(
              'webui-toolbar:app_menu_glow_up', crIcon.getAttribute('icon'));
        }

        // Disabling animations via AnimationTracker suppresses the JS-gated
        // glow-up animation.
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: false,
        };
        await microtasksFinished();
        AnimationTracker.showAnimations = false;
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: true,
        };
        await microtasksFinished();

        assertFalse(appMenuButton.glowUpActive);
        assertFalse(appMenuButton.hasAttribute('glow-up-active'));
        assertFalse(appMenuButton.isAnimating);
        assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));

        // Closing menu after opening without glow-up does not play closing
        // glow-up even if AnimationTracker is re-enabled first.
        AnimationTracker.showAnimations = true;
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: false,
        };
        await microtasksFinished();
        assertFalse(appMenuButton.glowUpActive);
        assertFalse(appMenuButton.isAnimating);
        assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));

        // Enabling animations via AnimationTracker forces the JS-gated glow-up
        // on even when prefers-reduced-motion: reduce is active.
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: true,
        };
        await microtasksFinished();
        assertTrue(appMenuButton.glowUpActive);
        assertTrue(appMenuButton.isAnimating);
        assertEquals(
            'webui-toolbar:app_menu_glow_up', crIcon.getAttribute('icon'));

        // Disabling animations mid-animation and closing the menu immediately
        // cancels the running glow-up timer and resets state.
        AnimationTracker.showAnimations = false;
        appMenuButton.state = {
          ...appMenuButton.state,
          isContextMenuVisible: false,
        };
        await microtasksFinished();
        assertFalse(appMenuButton.glowUpActive);
        assertFalse(appMenuButton.isAnimating);
        assertEquals('webui-toolbar:more_vert', crIcon.getAttribute('icon'));
      });
});
