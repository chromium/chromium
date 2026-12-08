// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {HelpBubbleClientRemote, HelpBubbleHandlerInterface} from 'chrome://resources/cr_components/help_bubble/help_bubble.mojom-webui.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {isMac} from 'chrome://resources/js/platform.js';
import type {TrackedElementIdentifier} from 'chrome://resources/mojo/ui/webui/resources/js/tracked_element/tracked_element.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, helpBubbleBrowserProxyFactory, LhsChipIdentifier, PermissionAction, PermissionChipTheme, PermissionPromptStyle, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {PermissionChipElement, PermissionChipState} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

class TestHelpBubbleHandler extends TestBrowserProxy implements
    HelpBubbleHandlerInterface {
  constructor() {
    super([
      'bindTrackedElementHandler',
      'helpBubbleButtonPressed',
      'helpBubbleClosed',
    ]);
  }

  bindTrackedElementHandler() {
    this.methodCalled('bindTrackedElementHandler');
  }

  helpBubbleButtonPressed(id: TrackedElementIdentifier, button: number) {
    this.methodCalled('helpBubbleButtonPressed', id, button);
  }

  helpBubbleClosed(id: TrackedElementIdentifier, reason: number) {
    this.methodCalled('helpBubbleClosed', id, reason);
  }
}

suite('PermissionChipTest', function() {
  let chip: PermissionChipElement;
  let toolbarUiHandler: TestToolbarUiHandler;
  let browserProxy: TestToolbarBrowserProxy;
  let helpBubbleRemote: HelpBubbleClientRemote;
  let startTrackingCalls: Array<[HTMLElement, string]>;
  let stopTrackingCalls: HTMLElement[];
  let highlightCallbacks: Map<string, (highlighted: boolean) => void>;

  function createBaseState(): PermissionChipState {
    return {
      isFullyCollapsed: false,
      accessibilityName: 'Camera',
      tooltip: 'Camera in use',
      isVisible: true,
      iconName: 'webui-toolbar-shared:videocam',
      theme: PermissionChipTheme.kNormalVisibility,
      promptStyle: PermissionPromptStyle.kChip,
      userDecision: PermissionAction.kGranted,
      shouldShowBlockedIcon: false,
      message: 'Camera',
      stateToken: 1,
    };
  }

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    startTrackingCalls = [];
    stopTrackingCalls = [];
    highlightCallbacks = new Map();
    TrackedElementManager.setInstance({
      startTracking:
          (element: HTMLElement, nativeId: string,
           options?: {onHighlightChanged?: (highlighted: boolean) => void}) => {
            startTrackingCalls.push([element, nativeId]);
            if (options?.onHighlightChanged) {
              highlightCallbacks.set(nativeId, options.onHighlightChanged);
            }
          },
      stopTracking: (element: HTMLElement) => {
        stopTrackingCalls.push(element);
      },
      notifyElementActivated: () => {},
    } as unknown as TrackedElementManager);

    const {instance, remote} = helpBubbleBrowserProxyFactory.createForTest(
        new TestHelpBubbleHandler());
    helpBubbleBrowserProxyFactory.setInstance(instance);
    helpBubbleRemote = remote;

    browserProxy = new TestToolbarBrowserProxy();
    toolbarUiHandler = browserProxy.toolbarUIHandler;
    BrowserProxyImpl.setInstance(browserProxy);

    chip = document.createElement('permission-chip');
    chip.id = 'request-chip';
    chip.delegate = browserProxy;
    document.body.appendChild(chip);
  });

  teardown(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    TrackedElementManager.setInstance(undefined);
  });

  test('Render invisible state', async function() {
    const state = createBaseState();
    state.isVisible = false;
    chip.chipState = state;
    await microtasksFinished();

    const chipEl = chip.$.chip;
    assertTrue(!!chipEl);
    const style = window.getComputedStyle(chipEl);
    assertEquals('hidden', style.visibility);
    assertEquals('0', style.opacity);
  });

  test('Render visible state', async function() {
    chip.setAttribute('visible', '');
    chip.chipState = createBaseState();
    await microtasksFinished();

    const chipEl = chip.$.chip;
    assertTrue(!!chipEl);
    const style = window.getComputedStyle(chipEl);
    assertEquals('visible', style.visibility);
    assertFalse(chipEl.hasAttribute('collapsed'));

    const iconEl = chip.shadowRoot.querySelector<CrIconElement>('#icon');
    assertTrue(!!iconEl);
    assertEquals('webui-toolbar-shared:videocam', iconEl.icon);

    const messageEl = chip.$.message;
    assertEquals('Camera', messageEl.textContent);

    // Verify it is a button for accessibility
    assertEquals('BUTTON', chipEl.tagName);
    assertEquals('Camera', chipEl.getAttribute('aria-label'));
  });

  // The browser sends the iconset id, so any permission icon renders, not only
  // the camera, microphone, location and notifications icons.
  test('Render icon from iconset id', async function() {
    const state = createBaseState();
    state.iconName = 'webui-toolbar-shared:content_paste';
    state.message = 'Clipboard';
    chip.chipState = state;
    await microtasksFinished();

    const iconEl = chip.shadowRoot.querySelector<CrIconElement>('#icon');
    assertTrue(!!iconEl);
    assertEquals('webui-toolbar-shared:content_paste', iconEl.icon);
    assertTrue(!!iconEl.shadowRoot.querySelector('svg'));
  });

  test('Render no icon for empty icon name', async function() {
    const state = createBaseState();
    state.iconName = '';
    chip.chipState = state;
    await microtasksFinished();

    assertFalse(!!chip.shadowRoot.querySelector('#icon'));
  });

  test('Click events', async function() {
    chip.chipState = createBaseState();
    await microtasksFinished();

    const chipEl = chip.$.chip;
    assertTrue(!!chipEl);

    // Left press (pointerdown)
    chipEl.dispatchEvent(new PointerEvent('pointerdown', {button: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kPermissionRequest,
          isMiddleClick: false,
        },
        toolbarUiHandler.getArgs('onLhsChipMousePressed').at(-1));

    // Right press should not trigger pressed
    chipEl.dispatchEvent(new PointerEvent('pointerdown', {button: 2}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));

    // Ctrl+Left press is ignored on Mac (context click) and triggers pressed on
    // other platforms.
    chipEl.dispatchEvent(
        new PointerEvent('pointerdown', {button: 0, ctrlKey: true}));
    assertEquals(
        isMac ? 1 : 2, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));

    // Programmatic click (e.g. keyboard)
    chipEl.click();
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kPermissionRequest,
          isMouseInteraction: false,
          stateToken: 1,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));

    // Mouse click
    chipEl.dispatchEvent(new PointerEvent('click', {pointerType: 'mouse'}));
    assertEquals(2, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kPermissionRequest,
          isMouseInteraction: true,
          stateToken: 1,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));

    // Click with non-zero stateToken forwards the token correctly.
    const stateWithToken = createBaseState();
    stateWithToken.stateToken = 42;
    chip.chipState = stateWithToken;
    await microtasksFinished();

    chipEl.click();
    assertEquals(3, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kPermissionRequest,
          isMouseInteraction: false,
          stateToken: 42,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));
  });

  test('Pointer hover events', async function() {
    chip.chipState = createBaseState();
    await microtasksFinished();

    const chipEl = chip.$.chip;
    assertTrue(!!chipEl);

    chipEl.dispatchEvent(new PointerEvent('pointerenter'));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipPointerEntered'));
    assertEquals(
        LhsChipIdentifier.kPermissionRequest,
        toolbarUiHandler.getArgs('onLhsChipPointerEntered')[0]);

    chipEl.dispatchEvent(new PointerEvent('pointerleave'));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipPointerExited'));
    assertEquals(
        LhsChipIdentifier.kPermissionRequest,
        toolbarUiHandler.getArgs('onLhsChipPointerExited')[0]);
  });

  test('Theme colors', async function() {
    const state = createBaseState();

    // Test Activity Indicator
    state.theme = PermissionChipTheme.kActivityIndicator;
    chip.chipState = {...state};
    await microtasksFinished();

    let bgColor = chip.style.getPropertyValue('--chip-bg-color').trim();
    let fgColor = chip.style.getPropertyValue('--chip-fg-color').trim();
    assertEquals(
        'var(--color-omnibox-chip-in-use-activity-indicator-background)',
        bgColor);
    assertEquals(
        'var(--color-omnibox-chip-in-use-activity-indicator-foreground)',
        fgColor);

    // Test Blocked Activity Indicator
    state.theme = PermissionChipTheme.kBlockedActivityIndicator;
    chip.chipState = {...state};
    await microtasksFinished();

    bgColor = chip.style.getPropertyValue('--chip-bg-color').trim();
    fgColor = chip.style.getPropertyValue('--chip-fg-color').trim();
    assertEquals(
        'var(--color-omnibox-chip-blocked-activity-indicator-background)',
        bgColor);
    assertEquals(
        'var(--color-omnibox-chip-blocked-activity-indicator-foreground)',
        fgColor);

    // Test Normal Visibility with Granted
    state.theme = PermissionChipTheme.kNormalVisibility;
    state.userDecision = PermissionAction.kGranted;
    chip.chipState = {...state};
    await microtasksFinished();

    bgColor = chip.style.getPropertyValue('--chip-bg-color').trim();
    fgColor = chip.style.getPropertyValue('--chip-fg-color').trim();
    assertEquals('var(--color-omnibox-chip-background)', bgColor);
    assertEquals(
        'var(--color-omnibox-chip-foreground-normal-visibility)', fgColor);

    // Test Normal Visibility with Denied
    state.userDecision = PermissionAction.kDenied;
    chip.chipState = {...state};
    await microtasksFinished();

    bgColor = chip.style.getPropertyValue('--chip-bg-color').trim();
    fgColor = chip.style.getPropertyValue('--chip-fg-color').trim();
    assertEquals('var(--color-omnibox-chip-background)', bgColor);
    assertEquals(
        'var(--color-omnibox-chip-foreground-low-visibility)', fgColor);
  });

  test(
      'RetracksAndResetsHighlightAndTabIndexOnHideAndReconnect',
      async function() {
        chip.permissionBubblesKeyboardNavigable = true;
        chip.chipState = createBaseState();
        await chip.updateComplete;

        const id = 'PermissionChipView::kPermissionRequestChipElementId';
        assertEquals(1, startTrackingCalls.length);
        assertEquals(chip, startTrackingCalls[0]![0]);
        assertEquals(id, startTrackingCalls[0]![1]);
        assertTrue(chip.canShowHelpBubble(id));
        assertEquals(0, stopTrackingCalls.length);
        assertEquals(0, chip.$.chip.tabIndex);

        highlightCallbacks.get(id)!(true);
        assertTrue(chip.hasAttribute('anchor-highlighted'));
        assertEquals(-1, chip.$.chip.tabIndex);

        // Hiding while highlighted clears highlight and restores tabIndex = 0.
        chip.chipState = {...createBaseState(), isVisible: false};
        await chip.updateComplete;

        assertEquals(1, stopTrackingCalls.length);
        assertEquals(chip, stopTrackingCalls[0]);
        assertFalse(chip.canShowHelpBubble(id));
        assertFalse(chip.hasAttribute('anchor-highlighted'));
        assertEquals(0, chip.$.chip.tabIndex);

        // Reconnecting while hidden stays untracked.
        chip.remove();
        document.body.appendChild(chip);
        await chip.updateComplete;
        assertEquals(1, startTrackingCalls.length);

        // Showing again re-tracks; disconnecting while highlighted also resets
        // anchor-highlighted and tabIndex = 0, and reconnecting re-tracks.
        chip.chipState = createBaseState();
        await chip.updateComplete;

        assertEquals(2, startTrackingCalls.length);
        assertEquals(id, startTrackingCalls[1]![1]);
        highlightCallbacks.get(id)!(true);
        assertTrue(chip.hasAttribute('anchor-highlighted'));
        assertEquals(-1, chip.$.chip.tabIndex);

        chip.remove();
        assertEquals(2, stopTrackingCalls.length);
        assertFalse(chip.hasAttribute('anchor-highlighted'));
        assertEquals(0, chip.$.chip.tabIndex);

        document.body.appendChild(chip);
        await chip.updateComplete;

        assertEquals(3, startTrackingCalls.length);
        assertEquals(chip, startTrackingCalls[2]![0]);
        assertEquals(id, startTrackingCalls[2]![1]);
      });

  test(
      'ClearsExternalHelpBubbleHighlightOnHideAndDisconnect', async function() {
        chip.chipState = createBaseState();
        await chip.updateComplete;

        const id = 'PermissionChipView::kPermissionRequestChipElementId';
        helpBubbleRemote.externalHelpBubbleUpdated(
            {nativeIdentifier: id, secondaryIdentifier: ''}, true);
        await microtasksFinished();
        assertTrue(chip.classList.contains('help-anchor-highlight'));

        chip.chipState = {...createBaseState(), isVisible: false};
        await chip.updateComplete;
        assertFalse(chip.classList.contains('help-anchor-highlight'));

        chip.chipState = createBaseState();
        await chip.updateComplete;
        helpBubbleRemote.externalHelpBubbleUpdated(
            {nativeIdentifier: id, secondaryIdentifier: ''}, true);
        await microtasksFinished();
        assertTrue(chip.classList.contains('help-anchor-highlight'));

        chip.remove();
        assertFalse(chip.classList.contains('help-anchor-highlight'));

        document.body.appendChild(chip);
        await chip.updateComplete;
        assertFalse(chip.classList.contains('help-anchor-highlight'));
      });

  test('RespectsReducedMotion', async function() {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    chip.setAttribute('visible', '');
    chip.chipState = createBaseState();
    // Await Lit microtasks rather than microtasksFinished() (setTimeout) so
    // ensureTransitionEndEvent's fallback timer cannot fire before assertions.
    while (!(await chip.updateComplete)) {
    }

    const chipEl = chip.$.chip;
    const iconEl = chip.shadowRoot.querySelector<HTMLElement>('#icon')!;
    const messageEl = chip.$.message;

    const chipStyle = window.getComputedStyle(chipEl);
    const chipBeforeStyle = window.getComputedStyle(chipEl, '::before');
    const chipAfterStyle = window.getComputedStyle(chipEl, '::after');
    const iconStyle = window.getComputedStyle(iconEl);
    const messageStyle = window.getComputedStyle(messageEl);

    if (prefersReducedMotion) {
      assertEquals('none', chipStyle.transitionProperty);
      assertEquals('0s', chipStyle.transitionDuration);
      assertEquals('none', chipBeforeStyle.transitionProperty);
      assertEquals('0s', chipBeforeStyle.transitionDuration);
      assertEquals('none', chipAfterStyle.transitionProperty);
      assertEquals('0s', chipAfterStyle.transitionDuration);
      assertEquals('none', iconStyle.transitionProperty);
      assertEquals('0s', iconStyle.transitionDuration);
      assertEquals('none', messageStyle.transitionProperty);
      assertEquals('0s', messageStyle.transitionDuration);
      assertEquals(
          1, toolbarUiHandler.getCallCount('onLhsChipExpandAnimationEnded'));
    } else {
      assertEquals('padding-inline-end, opacity', chipStyle.transitionProperty);
      assertEquals('0.35s, 0.35s', chipStyle.transitionDuration);
      assertEquals('opacity', chipBeforeStyle.transitionProperty);
      assertEquals('0.25s', chipBeforeStyle.transitionDuration);
      assertEquals('opacity', chipAfterStyle.transitionProperty);
      assertEquals('0.3s', chipAfterStyle.transitionDuration);
      assertEquals('margin-inline-end', iconStyle.transitionProperty);
      assertEquals('0.35s', iconStyle.transitionDuration);
      assertEquals('max-width', messageStyle.transitionProperty);
      assertEquals('0.35s', messageStyle.transitionDuration);
      assertEquals(
          0, toolbarUiHandler.getCallCount('onLhsChipExpandAnimationEnded'));
      messageEl.dispatchEvent(new TransitionEvent('transitionend'));
      assertEquals(
          1, toolbarUiHandler.getCallCount('onLhsChipExpandAnimationEnded'));
    }
    assertEquals(
        LhsChipIdentifier.kPermissionRequest,
        toolbarUiHandler.getArgs('onLhsChipExpandAnimationEnded')[0]);

    chip.classList.add('help-anchor-highlight');
    assertEquals(
        prefersReducedMotion ? 'none' : 'pulse',
        window.getComputedStyle(chipEl, '::before').animationName);
    chip.classList.remove('help-anchor-highlight');

    chip.chipState = {
      ...createBaseState(),
      isFullyCollapsed: true,
      message: '',
    };
    while (!(await chip.updateComplete)) {
    }

    const collapsedChipStyle = window.getComputedStyle(chipEl);
    const collapsedIconStyle = window.getComputedStyle(iconEl);
    const collapsedMessageStyle = window.getComputedStyle(messageEl);
    if (prefersReducedMotion) {
      assertEquals('none', collapsedChipStyle.transitionProperty);
      assertEquals('0s', collapsedChipStyle.transitionDuration);
      assertEquals('none', collapsedIconStyle.transitionProperty);
      assertEquals('0s', collapsedIconStyle.transitionDuration);
      assertEquals('none', collapsedMessageStyle.transitionProperty);
      assertEquals('0s', collapsedMessageStyle.transitionDuration);
      assertEquals(
          1, toolbarUiHandler.getCallCount('onLhsChipCollapseAnimationEnded'));
    } else {
      assertEquals('0.25s', collapsedChipStyle.transitionDuration);
      assertEquals('0.25s', collapsedIconStyle.transitionDuration);
      assertEquals('0.25s', collapsedMessageStyle.transitionDuration);
      assertEquals(
          0, toolbarUiHandler.getCallCount('onLhsChipCollapseAnimationEnded'));
      messageEl.dispatchEvent(new TransitionEvent('transitionend'));
      assertEquals(
          1, toolbarUiHandler.getCallCount('onLhsChipCollapseAnimationEnded'));
    }
    assertEquals(
        LhsChipIdentifier.kPermissionRequest,
        toolbarUiHandler.getArgs('onLhsChipCollapseAnimationEnded')[0]);
  });

  // The browser uses chip focus for pane traversal (F6).
  test('Report focus changes', async function() {
    chip.chipState = createBaseState();
    await microtasksFinished();

    // Dispatch the events, since the test page may not have window focus, so
    // focus() wouldn't fire them.
    chip.$.chip.dispatchEvent(new FocusEvent('focus'));
    chip.$.chip.dispatchEvent(new FocusEvent('blur'));
    assertDeepEquals(
        [
          {identifier: LhsChipIdentifier.kPermissionRequest, focused: true},
          {identifier: LhsChipIdentifier.kPermissionRequest, focused: false},
        ],
        toolbarUiHandler.getArgs('onLhsChipFocusChanged'));
  });
});
