// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {HelpBubbleOptions} from '//resources/cr_components/help_bubble/help_bubble_controller.js';
import {hexColorToSkColor} from '//resources/js/color_utils.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertGT, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, BrowserProxyImpl, IconTable, IconType, PageActionAnimationStyle, PageActionId, PageActionTrigger, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {PageActionIconElement, PageActionState} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

// Computed 2D matrix for scaleX(-1).
const FLIPPED_X_MATRIX = 'matrix(-1, 0, 0, 1, 0, 0)';

interface StartTrackingCall {
  element: HTMLElement;
  nativeId: string;
  options?: HelpBubbleOptions;
}

suite('PageActionIconTest', function() {
  let icon: PageActionIconElement;
  let toolbarUiHandler: TestToolbarUiHandler;
  let browserProxy: TestToolbarBrowserProxy;
  let startTrackingCalls: StartTrackingCall[] = [];
  let stopTrackingCalls: HTMLElement[] = [];

  function createBaseState(): PageActionState {
    return {
      pageActionId: PageActionId.kActionShowTranslate,
      accessibleName: 'Translate',
      tooltipText: 'Translate this page',
      icon: {handleId: 0n},
      text: '',
      shouldShowChip: false,
      shouldAnimateChipIn: false,
      shouldAnimateChipOut: false,
      backgroundColorOverride: null,
      foregroundColorOverride: null,
      identifier: {
        nativeIdentifier: '',
        secondaryIdentifier: '',
      },
      isActive: false,
      tabSwitchToken: 0,
      visibilityToken: 0,
      animationStyle: PageActionAnimationStyle.kStandard,
      trailingIcon: null,
      showTrailingIcon: false,
      isAnchoredMessageVisible: false,
    };
  }

  /**
   * Helper that yields execution to the browser for two animation frames.
   * This is used to ensure that any requestAnimationFrame callbacks scheduled
   * by the implementation (such as triggering SVG SMIL icon animations) have
   * completed and the browser has initialized the icon animation state before
   * the test code queries or interacts with it.
   */
  function nextFrame(): Promise<void> {
    return new Promise(resolve => {
      requestAnimationFrame(() => {
        requestAnimationFrame(() => {
          resolve();
        });
      });
    });
  }

  /**
   * Helper that finds the SMIL animate element in the given icon, dispatches
   * the 'endEvent' to simulate the icon animation finishing, and asserts that
   * the element resets back to the static icon.
   */
  async function triggerAnimationEndAndVerify(animatedIcon: CrIconElement) {
    const animate =
        animatedIcon.shadowRoot?.querySelector('animate, animateTransform');
    assertTrue(!!animate, 'animate element should be found');
    animate.dispatchEvent(new Event('endEvent'));

    await icon.updateComplete;

    assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
    assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    startTrackingCalls = [];
    stopTrackingCalls = [];

    const mockManager: Partial<TrackedElementManager> = {
      startTracking:
          (element: HTMLElement, nativeId: string,
           options?: HelpBubbleOptions) => {
            startTrackingCalls.push({element, nativeId, options});
          },
      stopTracking: (element: HTMLElement) => {
        stopTrackingCalls.push(element);
      },
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(mockManager as TrackedElementManager);

    browserProxy = new TestToolbarBrowserProxy();
    toolbarUiHandler = browserProxy.toolbarUIHandler;
    BrowserProxyImpl.setInstance(browserProxy);

    icon = document.createElement('page-action-icon');
    icon.state = createBaseState();
    document.body.appendChild(icon);
    await microtasksFinished();
  });

  teardown(function() {
    AnimationTracker.resetForTesting();
    document.documentElement.dir = 'ltr';
    document.documentElement.style.removeProperty(
        '--color-omnibox-action-icon-hover');
    document.documentElement.style.removeProperty(
        '--color-omnibox-icon-pressed');
    document.documentElement.style.removeProperty(
        '--color-omnibox-icon-hover');
  });

  test('Render', function() {
    const button = icon.$.button;
    assertEquals('Translate this page', button.tooltip);
    assertEquals('Translate', button.ariaLabel);
  });

  test('Background color', async function() {
    const button = icon.$.button;
    const paintLayer = button.$.background;
    icon.style.setProperty(
        '--color-omnibox-icon-background-tonal', 'rgb(255, 0, 0)');

    // Default: transparent.
    const style = paintLayer.computedStyleMap();
    assertEquals('rgba(0, 0, 0, 0)', style.get('background-color')?.toString());

    // Show a text chip, should now use --color-omnibox-icon-background-tonal
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
    };
    await microtasksFinished();

    assertEquals('rgb(255, 0, 0)', style.get('background-color')?.toString());

    // Custom color, no chip.
    icon.state = {
      ...createBaseState(),
      backgroundColorOverride: hexColorToSkColor('#00ff00'),
    };
    await microtasksFinished();

    assertEquals('rgb(0, 255, 0)', style.get('background-color')?.toString());

    // Custom color, with chip -- still using custom color.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
      backgroundColorOverride: hexColorToSkColor('#0000ff'),
    };
    await microtasksFinished();

    assertEquals('rgb(0, 0, 255)', style.get('background-color')?.toString());

    // And back to no custom color again.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
    };
    await microtasksFinished();

    assertEquals('rgb(255, 0, 0)', style.get('background-color')?.toString());
  });

  test('Foreground color', async function() {
    const button = icon.$.button;
    const actualButton = button.$.button;
    icon.style.setProperty(
        '--color-omnibox-icon-foreground-tonal', 'rgb(255, 0, 0)');
    icon.style.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');

    // Default: toolbar button icon color.
    const style = actualButton.computedStyleMap();
    assertEquals('rgb(1, 2, 3)', style.get('color')?.toString());

    // Show a text chip, should now use --color-omnibox-icon-foreground-tonal.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
    };
    await microtasksFinished();

    assertEquals('rgb(255, 0, 0)', style.get('color')?.toString());

    // Custom color, no chip.
    icon.state = {
      ...createBaseState(),
      foregroundColorOverride: hexColorToSkColor('#00ff00'),
    };
    await microtasksFinished();

    assertEquals('rgb(0, 255, 0)', style.get('color')?.toString());

    // Custom color, with chip -- still using custom color. Also verify that
    // both overrides can be applied at the same time.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
      backgroundColorOverride: hexColorToSkColor('#ff00ff'),
      foregroundColorOverride: hexColorToSkColor('#0000ff'),
    };
    await microtasksFinished();

    assertEquals('rgb(0, 0, 255)', style.get('color')?.toString());
    assertEquals(
        'rgb(255, 0, 255)',
        button.$.background.computedStyleMap()
            .get('background-color')
            ?.toString());

    // And back to no custom color again.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
    };
    await microtasksFinished();

    assertEquals('rgb(255, 0, 0)', style.get('color')?.toString());
  });

  test('Ink drop hover and ripple colors', async function() {
    const kActionHoverColor = 'rgb(11, 22, 33)';
    const kIconPressedColor = 'rgb(44, 55, 66)';
    const kIconHoverColor = 'rgb(77, 88, 99)';

    document.documentElement.style.setProperty(
        '--color-omnibox-action-icon-hover', kActionHoverColor);
    document.documentElement.style.setProperty(
        '--color-omnibox-icon-pressed', kIconPressedColor);
    document.documentElement.style.setProperty(
        '--color-omnibox-icon-hover', kIconHoverColor);

    const paintLayer = icon.$.button.$.background;

    // Default icon-only chip uses kColorOmniboxActionIconHover and
    // kColorOmniboxIconPressed.
    assertEquals(
        kActionHoverColor,
        window.getComputedStyle(paintLayer, '::before').backgroundColor);
    assertEquals(
        kIconPressedColor,
        window.getComputedStyle(paintLayer, '::after').backgroundColor);

    // When label is shown, hover switches to kColorOmniboxIconHover while
    // ripple remains kColorOmniboxIconPressed.
    icon.state = {
      ...createBaseState(),
      text: 'Inexplicably expanded bookmark chip',
      shouldShowChip: true,
    };
    await microtasksFinished();

    assertEquals(
        kIconHoverColor,
        window.getComputedStyle(paintLayer, '::before').backgroundColor);
    assertEquals(
        kIconPressedColor,
        window.getComputedStyle(paintLayer, '::after').backgroundColor);

    // Verify inside a page-action-icons container (capsule vs. non-capsule):
    // native doesn't tie inkdrop colors to the capsule, so they always use
    // omnibox colors.
    const container = document.createElement('page-action-icons');
    document.body.appendChild(container);

    // Non-capsule
    container.pageActionStates = [createBaseState()];
    await microtasksFinished();
    const nonCapsuleIcon =
        container.shadowRoot.querySelector('page-action-icon');
    assertTrue(!!nonCapsuleIcon);
    const nonCapsulePaintLayer = nonCapsuleIcon.$.button.$.background;
    assertEquals(
        kActionHoverColor,
        window.getComputedStyle(nonCapsulePaintLayer, '::before')
            .backgroundColor);
    assertEquals(
        kIconPressedColor,
        window.getComputedStyle(nonCapsulePaintLayer, '::after')
            .backgroundColor);

    // Capsule
    container.toggleAttribute('is-capsule', true);
    await microtasksFinished();
    assertEquals(
        kActionHoverColor,
        window.getComputedStyle(nonCapsulePaintLayer, '::before')
            .backgroundColor);
    assertEquals(
        kIconPressedColor,
        window.getComputedStyle(nonCapsulePaintLayer, '::after')
            .backgroundColor);

    container.remove();
  });

  function setUpAnchoredMessageColors() {
    icon.style.setProperty('--toolbar-chip-height', '28px');
    icon.style.setProperty(
        '--color-omnibox-icon-background-tonal', 'rgb(255, 0, 0)');
    icon.style.setProperty(
        '--color-omnibox-icon-foreground-tonal', 'rgb(0, 128, 255)');
    icon.style.setProperty('--color-toolbar-button-icon', 'rgb(1, 2, 3)');
  }

  test('Tonal styling while anchored message is visible', async function() {
    const button = icon.$.button;
    const actualButton = button.$.button;
    const paintLayer = button.$.background;
    const textEl = icon.shadowRoot.querySelector<HTMLElement>('#text')!;
    const kActionHoverColor = 'rgb(11, 22, 33)';
    const kIconHoverColor = 'rgb(77, 88, 99)';
    setUpAnchoredMessageColors();
    document.documentElement.style.setProperty(
        '--color-omnibox-action-icon-hover', kActionHoverColor);
    document.documentElement.style.setProperty(
        '--color-omnibox-icon-hover', kIconHoverColor);
    toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');

    const style = paintLayer.computedStyleMap();
    assertEquals('rgba(0, 0, 0, 0)', style.get('background-color')?.toString());
    assertEquals('rgb(1, 2, 3)', style.get('color')?.toString());
    assertEquals(
        kActionHoverColor,
        window.getComputedStyle(paintLayer, '::before').backgroundColor);

    // Showing an anchored message applies tonal pill and solid-background hover
    // colors while keeping the button collapsed to icon-only size (no expanded
    // chip label).
    icon.state = {
      ...createBaseState(),
      text: 'Translate',
      shouldShowChip: false,
      isAnchoredMessageVisible: true,
    };
    await microtasksFinished();

    assertTrue(icon.hasAttribute('anchored-message-visible'));
    assertEquals('rgb(255, 0, 0)', style.get('background-color')?.toString());
    assertEquals('rgb(0, 128, 255)', style.get('color')?.toString());
    assertEquals(
        kIconHoverColor,
        window.getComputedStyle(paintLayer, '::before').backgroundColor);
    assertFalse(button.hasAttribute('has-label'));
    assertFalse(textEl.hasAttribute('visible'));
    assertEquals(28, actualButton.offsetHeight);
    assertEquals(actualButton.offsetHeight, actualButton.offsetWidth);
    assertEquals(
        0, toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

    // Hiding the anchored message reverts to transparent background, default
    // toolbar button icon foreground color, and default action hover color
    // without calling onPageActionChipShowingChanged.
    icon.state = {
      ...createBaseState(),
      text: 'Translate',
      shouldShowChip: false,
      isAnchoredMessageVisible: false,
    };
    await microtasksFinished();

    assertFalse(icon.hasAttribute('anchored-message-visible'));
    assertEquals('rgba(0, 0, 0, 0)', style.get('background-color')?.toString());
    assertEquals('rgb(1, 2, 3)', style.get('color')?.toString());
    assertEquals(
        kActionHoverColor,
        window.getComputedStyle(paintLayer, '::before').backgroundColor);
    assertEquals(
        0, toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
  });

  test(
      'Color overrides take precedence over anchored message tonal colors',
      async function() {
        setUpAnchoredMessageColors();
        const style = icon.$.button.$.background.computedStyleMap();

        icon.state = {
          ...createBaseState(),
          text: 'Translate',
          shouldShowChip: false,
          isAnchoredMessageVisible: true,
          backgroundColorOverride: hexColorToSkColor('#00ff00'),
          foregroundColorOverride: hexColorToSkColor('#ff00ff'),
        };
        await microtasksFinished();

        assertEquals(
            'rgb(0, 255, 0)', style.get('background-color')?.toString());
        assertEquals('rgb(255, 0, 255)', style.get('color')?.toString());

        // Clearing overrides while the anchored message remains visible
        // restores tonal colors.
        icon.state = {
          ...createBaseState(),
          text: 'Translate',
          shouldShowChip: false,
          isAnchoredMessageVisible: true,
        };
        await microtasksFinished();

        assertEquals(
            'rgb(255, 0, 0)', style.get('background-color')?.toString());
        assertEquals('rgb(0, 128, 255)', style.get('color')?.toString());
      });

  test('Render without accessible name', async function() {
    icon.state = {
      ...icon.state,
      accessibleName: '',
    };
    await microtasksFinished();
    const button = icon.$.button;
    // Should NOT fallback to tooltipText
    assertEquals('', button.ariaLabel || '');
  });

  test('Mouse click triggers Action with kMouse', async function() {
    const button = icon.$.button;
    button.dispatchEvent(new MouseEvent('click', {
      bubbles: true,
      composed: true,
      detail: 1,
    }));

    const [actionId, trigger] =
        await toolbarUiHandler.whenCalled('onPageActionClick');
    assertEquals(PageActionId.kActionShowTranslate, actionId);
    assertEquals(PageActionTrigger.kMouse, trigger);
  });

  test('Keyboard click triggers Action with kKeyboard', async function() {
    const button = icon.$.button;
    // button.click() triggers click with detail: 0, simulating keyboard.
    button.click();

    const [actionId, trigger] =
        await toolbarUiHandler.whenCalled('onPageActionClick');
    assertEquals(PageActionId.kActionShowTranslate, actionId);
    assertEquals(PageActionTrigger.kKeyboard, trigger);
  });

  test('Touch tap triggers Action with kGesture', async function() {
    const button = icon.$.button;
    button.dispatchEvent(new PointerEvent('click', {
      bubbles: true,
      composed: true,
      pointerType: 'touch',
    }));

    const [actionId, trigger] =
        await toolbarUiHandler.whenCalled('onPageActionClick');
    assertEquals(PageActionId.kActionShowTranslate, actionId);
    assertEquals(PageActionTrigger.kGesture, trigger);
  });

  test('Pen click triggers Action with kGesture', async function() {
    const button = icon.$.button;
    button.dispatchEvent(new PointerEvent('click', {
      bubbles: true,
      composed: true,
      pointerType: 'pen',
    }));

    const [actionId, trigger] =
        await toolbarUiHandler.whenCalled('onPageActionClick');
    assertEquals(PageActionId.kActionShowTranslate, actionId);
    assertEquals(PageActionTrigger.kGesture, trigger);
  });

  test('Pointer events fired', function() {
    const button = icon.$.button;

    let enterFired = false;
    icon.addEventListener('chip-pointerenter', () => {
      enterFired = true;
    });
    button.dispatchEvent(new PointerEvent('pointerenter'));
    assertTrue(enterFired);

    let leaveFired = false;
    icon.addEventListener('chip-pointerleave', () => {
      leaveFired = true;
    });
    button.dispatchEvent(new PointerEvent('pointerleave'));
    assertTrue(leaveFired);

    let cancelFired = false;
    icon.addEventListener('chip-pointercancel', () => {
      cancelFired = true;
    });
    button.dispatchEvent(new PointerEvent('pointercancel'));
    assertTrue(cancelFired);
  });

  test('Does not animate label without text', async function() {
    icon.state = {
      ...createBaseState(),
      text: '',
      shouldShowChip: false,
      shouldAnimateChipOut: true,
    };
    await microtasksFinished();
    assertFalse(icon.$.button.hasAttribute('animates-label'));
    assertFalse(icon.$.button.hasAttribute('has-label'));
  });

  test(
      'Does not animate label on initial mount in collapsed state',
      async function() {
        const newIcon = document.createElement('page-action-icon');
        newIcon.state = {
          ...createBaseState(),
          text: 'Chip text',
          shouldShowChip: false,
          shouldAnimateChipOut: true,
        };
        document.body.appendChild(newIcon);
        await microtasksFinished();
        assertFalse(newIcon.$.button.hasAttribute('animates-label'));
        assertFalse(newIcon.$.button.hasAttribute('has-label'));
      });

  test('Animates label when expanding chip', async function() {
    icon.state = {
      ...createBaseState(),
      text: 'Chip text',
      shouldShowChip: true,
      shouldAnimateChipIn: true,
    };
    await microtasksFinished();
    assertEquals(
        AnimationTracker.showAnimations,
        icon.$.button.hasAttribute('animates-label'));
    assertTrue(icon.$.button.hasAttribute('has-label'));
  });

  test('Animates label when collapsing from active chip', async function() {
    icon.state = {
      ...createBaseState(),
      text: 'Chip text',
      shouldShowChip: true,
      shouldAnimateChipIn: true,
    };
    await microtasksFinished();
    assertEquals(
        AnimationTracker.showAnimations,
        icon.$.button.hasAttribute('animates-label'));
    assertTrue(icon.$.button.hasAttribute('has-label'));

    // Collapse chip
    icon.state = {
      ...icon.state,
      shouldShowChip: false,
      shouldAnimateChipOut: true,
    };
    await microtasksFinished();
    assertEquals(
        AnimationTracker.showAnimations,
        icon.$.button.hasAttribute('animates-label'));
    assertFalse(icon.$.button.hasAttribute('has-label'));
  });

  test(
      'Does not animate label when switching to different action id',
      async function() {
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionAiMode,
          text: 'AI Mode',
          shouldShowChip: true,
          shouldAnimateChipIn: true,
        };
        await microtasksFinished();
        assertEquals(
            AnimationTracker.showAnimations,
            icon.$.button.hasAttribute('animates-label'));
        assertTrue(icon.$.button.hasAttribute('has-label'));

        // Update state to a different action ID that is collapsed (e.g.
        // Bookmark)
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionBookmarkThisTab,
          text: 'Bookmark this tab',
          shouldShowChip: false,
          shouldAnimateChipOut: true,
        };
        await microtasksFinished();
        assertFalse(icon.$.button.hasAttribute('animates-label'));
        assertFalse(icon.$.button.hasAttribute('has-label'));
      });
  test('Start tracking when identifier is set', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();

    assertEquals(1, startTrackingCalls.length);
    assertEquals(icon, startTrackingCalls[0]!.element);
    assertEquals('test-id', startTrackingCalls[0]!.nativeId);
    assertEquals(0, stopTrackingCalls.length);
  });

  test('Stop tracking when identifier is cleared', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: '',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();

    assertEquals(1, startTrackingCalls.length);
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(icon, stopTrackingCalls[0]!);
  });

  test('Stop tracking and start tracking when identifier changes', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id-1',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id-2',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();

    assertEquals(1, stopTrackingCalls.length);
    assertEquals(icon, stopTrackingCalls[0]!);
    assertEquals(2, startTrackingCalls.length);
    assertEquals(icon, startTrackingCalls[1]!.element);
    assertEquals('test-id-2', startTrackingCalls[1]!.nativeId);
  });

  test('Stop tracking on disconnected', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);

    icon.remove();
    assertEquals(1, stopTrackingCalls.length);
    assertEquals(icon, stopTrackingCalls[0]!);
  });

  test('Highlight changed callback updates is-menu-open', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);
    const options = startTrackingCalls[0]!.options;
    assertTrue(!!options?.onHighlightChanged);

    assertFalse(icon.$.button.hasAttribute('is-menu-open'));

    options.onHighlightChanged(true);
    await microtasksFinished();
    assertTrue(icon.$.button.hasAttribute('is-menu-open'));

    options.onHighlightChanged(false);
    await microtasksFinished();
    assertFalse(icon.$.button.hasAttribute('is-menu-open'));
  });

  test('Click suppression when bubble is open or recently closed', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);
    const options = startTrackingCalls[0]!.options;
    assertTrue(!!options?.onHighlightChanged);

    const button = icon.$.button;
    const dispatchMouseClick = () => {
      button.dispatchEvent(new PointerEvent(
          'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
      button.dispatchEvent(new PointerEvent(
          'click', {bubbles: true, button: 0, pointerType: 'mouse'}));
    };

    // 1. Normal click when not highlighted triggers the action.
    dispatchMouseClick();
    assertEquals(1, toolbarUiHandler.getCallCount('onPageActionClick'));

    // 2. Click while highlighted (bubble open) is suppressed.
    options.onHighlightChanged(true);
    dispatchMouseClick();
    assertEquals(1, toolbarUiHandler.getCallCount('onPageActionClick'));

    // 3. Click right after unhighlighting (< 100ms) is suppressed.
    options.onHighlightChanged(false);
    icon.highlightTracker.lastUnhighlightedTime = performance.now() + 10000;
    dispatchMouseClick();
    assertEquals(1, toolbarUiHandler.getCallCount('onPageActionClick'));

    // 4. Keyboard activation (empty pointerType) is not suppressed even after
    // a pointerdown that armed click skipping.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {bubbles: true, button: 0, pointerType: 'mouse'}));
    button.dispatchEvent(
        new PointerEvent('click', {bubbles: true, button: 0, pointerType: ''}));
    assertEquals(2, toolbarUiHandler.getCallCount('onPageActionClick'));

    // 5. Click after >= 100ms since bubble closed triggers the action.
    icon.highlightTracker.lastUnhighlightedTime = performance.now() - 200;
    dispatchMouseClick();
    assertEquals(3, toolbarUiHandler.getCallCount('onPageActionClick'));
  });

  test('Help bubble callbacks update hasHelpBubble and tooltip', async () => {
    icon.state = {
      ...icon.state,
      identifier: {
        nativeIdentifier: 'test-id',
        secondaryIdentifier: '',
      },
    };
    await microtasksFinished();
    assertEquals(1, startTrackingCalls.length);
    const options = startTrackingCalls[0]!.options;
    assertTrue(!!options?.onHelpBubbleShown);
    assertTrue(!!options?.onHelpBubbleHidden);

    assertFalse(icon.hasHelpBubble);
    assertEquals(
        'Translate this page',
        icon.adjustTooltipForHelpBubble('Translate this page'));

    options.onHelpBubbleShown();
    await microtasksFinished();
    assertTrue(icon.hasHelpBubble);
    assertEquals('', icon.adjustTooltipForHelpBubble('Translate this page'));

    options.onHelpBubbleHidden();
    await microtasksFinished();
    assertFalse(icon.hasHelpBubble);
    assertEquals(
        'Translate this page',
        icon.adjustTooltipForHelpBubble('Translate this page'));
  });

  test('isActive in state updates is-menu-open', async () => {
    assertFalse(icon.$.button.hasAttribute('is-menu-open'));

    icon.state = {
      ...icon.state,
      isActive: true,
    };
    await microtasksFinished();
    assertTrue(icon.$.button.hasAttribute('is-menu-open'));

    icon.state = {
      ...icon.state,
      isActive: false,
    };
    await microtasksFinished();
    assertFalse(icon.$.button.hasAttribute('is-menu-open'));
  });

  test('Glow up icon animation on bookmark star', async function() {
    if (!AnimationTracker.showAnimations) {
      this.skip();
    }
    icon.glowUpEnabled = true;

    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 1n,
        iconUrlOrName: 'webui-toolbar:star',
        iconType: IconType.kIconSet,
        color: null,
      },
      {
        handleId: 2n,
        iconUrlOrName: 'webui-toolbar:star_filled',
        iconType: IconType.kIconSet,
        color: null,
      },
    ]);

    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionBookmarkThisTab,
      icon: {handleId: 1n},
    };
    await microtasksFinished();

    assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
    assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));

    // Transition to starred
    icon.state = {
      ...icon.state,
      icon: {handleId: 2n},
    };
    await icon.updateComplete;

    const animatedIcon =
        icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
    assertTrue(!!animatedIcon);
    await animatedIcon.updateComplete;

    // Wait for the requestAnimationFrame in playIconAnimation_ to run and
    // attach the listener.
    await nextFrame();

    assertEquals('webui-toolbar:star_glow_up', animatedIcon.icon);
    assertTrue(
        !icon.shadowRoot.querySelector('icon-from-table'),
        'icon-from-table should not be present');

    await triggerAnimationEndAndVerify(animatedIcon);
  });

  test('Glow up icon animation on bookmark unstar', async function() {
    if (!AnimationTracker.showAnimations) {
      this.skip();
    }
    icon.glowUpEnabled = true;

    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 1n,
        iconUrlOrName: 'webui-toolbar:star',
        iconType: IconType.kIconSet,
        color: null,
      },
      {
        handleId: 2n,
        iconUrlOrName: 'webui-toolbar:star_filled',
        iconType: IconType.kIconSet,
        color: null,
      },
    ]);

    // Initial state: starred
    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionBookmarkThisTab,
      icon: {handleId: 2n},
    };
    await microtasksFinished();

    assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
    assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));

    // Transition to unstarred
    icon.state = {
      ...icon.state,
      icon: {handleId: 1n},
    };
    await icon.updateComplete;

    const animatedIcon =
        icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
    assertTrue(!!animatedIcon);
    await animatedIcon.updateComplete;

    // Wait for the requestAnimationFrame in playIconAnimation_ to run and
    // attach the listener.
    await nextFrame();

    assertEquals('webui-toolbar:star_filled_glow_up', animatedIcon.icon);
    assertTrue(
        !icon.shadowRoot.querySelector('icon-from-table'),
        'icon-from-table should not be present');

    await triggerAnimationEndAndVerify(animatedIcon);
  });

  test(
      'No glow up icon animation on tab switch or navigation',
      async function() {
        icon.glowUpEnabled = true;

        const iconTable = IconTable.getInstance();
        iconTable.applyUpdates([
          {
            handleId: 1n,
            iconUrlOrName: 'webui-toolbar:star',
            iconType: IconType.kIconSet,
            color: null,
          },
          {
            handleId: 2n,
            iconUrlOrName: 'webui-toolbar:star_filled',
            iconType: IconType.kIconSet,
            color: null,
          },
        ]);

        // Initial state: not bookmarked, token 1
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionBookmarkThisTab,
          icon: {handleId: 1n},
          tabSwitchToken: 1,
        };
        await microtasksFinished();

        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));

        // Transition to starred, but with a different tab switch token (tab
        // switch/navigation)
        icon.state = {
          ...icon.state,
          icon: {handleId: 2n},
          tabSwitchToken: 2,
        };
        await icon.updateComplete;

        // Wait a couple of frames to ensure no animation was deferred and
        // triggered
        await nextFrame();

        // Verify it remains on static icon and no animated icon is rendered
        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));

        // Transition back to unstarred with an incremented visibilityToken
        // (coalesced hide -> re-show) must also suppress glow up animation.
        icon.state = {
          ...icon.state,
          icon: {handleId: 1n},
          visibilityToken: 1,
        };
        await icon.updateComplete;
        await nextFrame();
        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertTrue(!icon.shadowRoot.querySelector('#animatedIcon'));
      });

  test(
      'Cancels pending glow up icon animation on tab switch before next frame',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        icon.glowUpEnabled = true;

        const iconTable = IconTable.getInstance();
        iconTable.applyUpdates([
          {
            handleId: 1n,
            iconUrlOrName: 'webui-toolbar:star',
            iconType: IconType.kIconSet,
            color: null,
          },
          {
            handleId: 2n,
            iconUrlOrName: 'webui-toolbar:star_filled',
            iconType: IconType.kIconSet,
            color: null,
          },
        ]);

        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionBookmarkThisTab,
          icon: {handleId: 1n},
          tabSwitchToken: 1,
        };
        await icon.updateComplete;

        // Start star -> star_filled animation and await pure microtasks (not
        // setTimeout-based microtasksFinished()) so requestAnimationFrame is
        // queued deterministically before any vsync frame can fire.
        icon.state = {
          ...icon.state,
          icon: {handleId: 2n},
          tabSwitchToken: 1,
        };
        await icon.updateComplete;
        const animatedIcon =
            icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
        assertTrue(!!animatedIcon);
        await animatedIcon.updateComplete;
        await Promise.resolve();

        // Before the animation frame fires, receive a navigation / tab switch
        // token increment that unmounts #animatedIcon.
        icon.state = {
          ...icon.state,
          tabSwitchToken: 2,
        };
        await icon.updateComplete;
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));

        // Advancing frames must not hit assert(crIcon) in playIconAnimation.
        await nextFrame();
        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));

        // Also verify cancellation mid-await right after icon.updateComplete
        // (before crIcon.updateComplete / requestAnimationFrame scheduling --
        // that is, we *don't* call `await animatedIcon.updateComplete;` or
        // `await Promise.resolve();` this time).
        icon.state = {
          ...icon.state,
          icon: {handleId: 1n},
          tabSwitchToken: 2,
        };
        await icon.updateComplete;
        assertTrue(!!icon.shadowRoot.querySelector('#animatedIcon'));
        icon.state = {
          ...icon.state,
          tabSwitchToken: 3,
        };
        await icon.updateComplete;
        await nextFrame();
        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));

        // Also verify cancellation mid-await when visibilityToken increments.
        icon.state = {
          ...icon.state,
          icon: {handleId: 2n},
        };
        await icon.updateComplete;
        assertTrue(!!icon.shadowRoot.querySelector('#animatedIcon'));
        icon.state = {
          ...icon.state,
          visibilityToken: 1,
        };
        await icon.updateComplete;
        await nextFrame();
        assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));
      });

  test(
      'Cancels pending glow up icon animation on disconnect before next frame',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        icon.glowUpEnabled = true;

        const iconTable = IconTable.getInstance();
        iconTable.applyUpdates([
          {
            handleId: 1n,
            iconUrlOrName: 'webui-toolbar:star',
            iconType: IconType.kIconSet,
            color: null,
          },
          {
            handleId: 2n,
            iconUrlOrName: 'webui-toolbar:star_filled',
            iconType: IconType.kIconSet,
            color: null,
          },
        ]);

        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionBookmarkThisTab,
          icon: {handleId: 2n},
          tabSwitchToken: 1,
        };
        await icon.updateComplete;

        // Start star_filled -> star animation and queue requestAnimationFrame
        // using pure microtask awaits so zero vsync frames elapse.
        icon.state = {
          ...icon.state,
          icon: {handleId: 1n},
          tabSwitchToken: 1,
        };
        await icon.updateComplete;
        const animatedIcon =
            icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
        assertTrue(!!animatedIcon);
        await animatedIcon.updateComplete;
        await Promise.resolve();

        // Disconnect the element before the animation frame runs (e.g. NTP
        // hiding the bookmark action or omnibox suppressing page actions).
        icon.remove();
        await icon.updateComplete;

        // Advancing frames must not throw Assertion failed on detached element.
        await nextFrame();
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));

        // Mutating state while disconnected must not start a new animation.
        icon.state = {
          ...icon.state,
          icon: {handleId: 2n},
          tabSwitchToken: 1,
        };
        await icon.updateComplete;
        await nextFrame();
        assertFalse(!!icon.shadowRoot.querySelector('#animatedIcon'));
      });

  test(
      'SlideAndCrossfade animation attributes and trailing icon',
      async function() {
        const prefersReducedMotion =
            window.matchMedia('(prefers-reduced-motion: reduce)').matches;
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionAiMode,
          text: 'AI Mode',
          shouldShowChip: true,
          animationStyle: PageActionAnimationStyle.kSlideAndCrossfade,
          trailingIcon: {handleId: 123n},
          showTrailingIcon: false,
        };
        await microtasksFinished();

        assertTrue(icon.hasAttribute('is-aim'));
        assertTrue(icon.hasAttribute('slide-and-crossfade'));
        assertFalse(icon.hasAttribute('show-trailing-icon'));
        const trailingIcon = icon.shadowRoot.querySelector('#trailing-icon')!;
        assertTrue(trailingIcon !== null);
        const iconElInitial =
            icon.shadowRoot.querySelector<HTMLElement>('#icon')!;
        assertEquals('1', window.getComputedStyle(iconElInitial).opacity);
        assertEquals('0', window.getComputedStyle(trailingIcon).opacity);

        const textEl = icon.shadowRoot.querySelector<HTMLElement>('#text')!;
        const textStartLeft = textEl.getBoundingClientRect().left;

        // Test expand animation (false -> true).
        const whenExpanded = prefersReducedMotion ? null : Promise.all([
          eventToPromise('transitionend', textEl),
          eventToPromise('transitionend', trailingIcon),
        ]);
        icon.state = {
          ...icon.state,
          showTrailingIcon: true,
        };
        if (whenExpanded) {
          await whenExpanded;
        } else {
          await icon.updateComplete;
          await icon.$.button.updateComplete;
          textEl.getBoundingClientRect();
          assertEquals(0, textEl.getAnimations().length);
          assertEquals(0, trailingIcon.getAnimations().length);
          assertEquals(0, iconElInitial.getAnimations().length);
        }

        assertTrue(icon.hasAttribute('slide-and-crossfade'));
        assertTrue(icon.hasAttribute('show-trailing-icon'));
        assertEquals('1', window.getComputedStyle(trailingIcon).opacity);
        assertEquals('0', window.getComputedStyle(iconElInitial).opacity);
        assertTrue(textEl.getBoundingClientRect().left < textStartLeft);

        // Test collapse animation (true -> false).
        const textExpandedLeft = textEl.getBoundingClientRect().left;
        const whenCollapsed = prefersReducedMotion ? null : Promise.all([
          eventToPromise('transitionend', textEl),
          eventToPromise('transitionend', iconElInitial),
        ]);
        icon.state = {
          ...icon.state,
          showTrailingIcon: false,
        };
        if (whenCollapsed) {
          await whenCollapsed;
        } else {
          await icon.updateComplete;
          await icon.$.button.updateComplete;
          textEl.getBoundingClientRect();
          assertEquals(0, textEl.getAnimations().length);
          assertEquals(0, trailingIcon.getAnimations().length);
          assertEquals(0, iconElInitial.getAnimations().length);
        }

        assertTrue(icon.hasAttribute('slide-and-crossfade'));
        assertFalse(icon.hasAttribute('show-trailing-icon'));
        assertEquals('0', window.getComputedStyle(trailingIcon).opacity);
        assertEquals('1', window.getComputedStyle(iconElInitial).opacity);
        assertTrue(textEl.getBoundingClientRect().left > textExpandedLeft);
        assertEquals(textStartLeft, textEl.getBoundingClientRect().left);
      });

  test(
      'SlideAndCrossfade does not animate on initial render when tracked',
      async function() {
        for (const showTrailingIcon of [false, true]) {
          const prevTrackingCalls = startTrackingCalls.length;
          const newIcon = document.createElement('page-action-icon');
          let layoutNowCalls = 0;
          let allSawAttributes = true;
          newIcon.addEventListener('layout-now', () => {
            ++layoutNowCalls;
            // Mirror ToolbarAppElement's layout-now handler, which forces a
            // synchronous layout read inside super.updated().
            newIcon.getBoundingClientRect();
            allSawAttributes = allSawAttributes &&
                newIcon.hasAttribute('is-aim') &&
                newIcon.hasAttribute('slide-and-crossfade') &&
                newIcon.hasAttribute('show-trailing-icon') === showTrailingIcon;
          });
          newIcon.state = {
            ...createBaseState(),
            pageActionId: PageActionId.kActionAiMode,
            text: 'AI Mode',
            shouldShowChip: true,
            identifier: {
              nativeIdentifier: 'kAiModePageActionElementId',
              secondaryIdentifier: '',
            },
            animationStyle: PageActionAnimationStyle.kSlideAndCrossfade,
            trailingIcon: {handleId: 123n},
            showTrailingIcon,
          };
          document.body.appendChild(newIcon);
          await newIcon.updateComplete;

          assertEquals(1, layoutNowCalls);
          assertTrue(allSawAttributes);
          assertEquals(prevTrackingCalls + 1, startTrackingCalls.length);
          const trackingCall =
              startTrackingCalls[startTrackingCalls.length - 1]!;
          assertEquals(newIcon, trackingCall.element);
          assertEquals('kAiModePageActionElementId', trackingCall.nativeId);

          const leadingIcon =
              newIcon.shadowRoot.querySelector<HTMLElement>('#icon')!;
          const trailingIcon =
              newIcon.shadowRoot.querySelector<HTMLElement>('#trailing-icon');
          const textEl =
              newIcon.shadowRoot.querySelector<HTMLElement>('#text')!;
          assertTrue(!!trailingIcon);

          // Force style recalc before yielding a frame so any spurious
          // initial-render CSS transition (such as a 50ms fade-out) is caught
          // deterministically.
          assertEquals(
              showTrailingIcon ? '0' : '1',
              window.getComputedStyle(leadingIcon).opacity);
          assertEquals(
              showTrailingIcon ? '1' : '0',
              window.getComputedStyle(trailingIcon).opacity);
          if (showTrailingIcon) {
            assertNotEquals('none', window.getComputedStyle(textEl).transform);
          } else {
            assertEquals('none', window.getComputedStyle(textEl).transform);
          }
          assertEquals(0, trailingIcon.getAnimations().length);
          assertEquals(0, leadingIcon.getAnimations().length);
          assertEquals(0, textEl.getAnimations().length);

          newIcon.remove();
        }
      });

  test(
      'Standard animation style does not render trailing icon',
      async function() {
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionAiMode,
          text: 'AI Mode',
          shouldShowChip: true,
          animationStyle: PageActionAnimationStyle.kStandard,
          trailingIcon: {handleId: 123n},
          showTrailingIcon: true,
        };
        await microtasksFinished();

        assertFalse(icon.hasAttribute('slide-and-crossfade'));
        assertFalse(icon.hasAttribute('show-trailing-icon'));
        const trailingIcon = icon.shadowRoot.querySelector('#trailing-icon');
        assertEquals(null, trailingIcon);
      });

  test(
      'SlideAndCrossfade with missing trailing icon does not set show-trailing-icon',
      async function() {
        icon.state = {
          ...createBaseState(),
          pageActionId: PageActionId.kActionAiMode,
          text: 'AI Mode',
          shouldShowChip: true,
          animationStyle: PageActionAnimationStyle.kSlideAndCrossfade,
          trailingIcon: null,
          showTrailingIcon: true,
        };
        await microtasksFinished();

        assertTrue(icon.hasAttribute('slide-and-crossfade'));
        assertFalse(icon.hasAttribute('show-trailing-icon'));
        const trailingIcon = icon.shadowRoot.querySelector('#trailing-icon');
        assertEquals(null, trailingIcon);
        const iconEl = icon.shadowRoot.querySelector<HTMLElement>('#icon')!;
        assertEquals('16px', window.getComputedStyle(iconEl).width);
      });

  test(
      'onPageActionChipShowingChanged reports chip showing state',
      async function() {
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');

        // Show chip with text (no animation)
        icon.state = {
          ...createBaseState(),
          text: 'Chip text',
          shouldShowChip: true,
          shouldAnimateChipIn: false,
        };
        await microtasksFinished();

        let [actionId, isShowing] =
            await toolbarUiHandler.whenCalled('onPageActionChipShowingChanged');
        assertEquals(PageActionId.kActionShowTranslate, actionId);
        assertTrue(isShowing);

        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');

        // Hide chip
        icon.state = {
          ...icon.state,
          shouldShowChip: false,
          shouldAnimateChipOut: false,
        };
        await microtasksFinished();

        [actionId, isShowing] =
            await toolbarUiHandler.whenCalled('onPageActionChipShowingChanged');
        assertEquals(PageActionId.kActionShowTranslate, actionId);
        assertFalse(isShowing);
      });

  const CHIP_TRANSITION_FALLBACK_MS = 50;

  // Verifies transitionend reports chip showing state, clears the fallback
  // timer, and ignores duplicate transitionend events.
  test(
      'Reports chip showing state on animated transitionend', async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
        const mockTimer = new MockTimer();
        mockTimer.install();

        try {
          icon.state = {
            ...createBaseState(),
            text: 'Chip text',
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          await icon.updateComplete;
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          icon.$.button.fire('transitionend');
          const [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);

          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS * 2);
          icon.$.button.fire('transitionend');
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } finally {
          mockTimer.uninstall();
        }
      });

  // Verifies the 50ms fallback timer reports chip showing state and aborts the
  // pending transitionend listener when no transitionend fires.
  test(
      'Reports chip showing state on animated fallback timer',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
        const mockTimer = new MockTimer();
        mockTimer.install();

        try {
          icon.state = {
            ...createBaseState(),
            text: 'Chip text',
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          await icon.updateComplete;
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS);
          const [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          icon.$.button.fire('transitionend');
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } finally {
          mockTimer.uninstall();
        }
      });

  test(
      'Cancels pending chip transition and timer on disconnect',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
        const mockTimer = new MockTimer();
        mockTimer.install();

        try {
          icon.state = {
            ...createBaseState(),
            text: 'Chip text',
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          await icon.updateComplete;
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          // Unmount before transitionend fires.
          const button = icon.$.button;
          icon.remove();
          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS * 2);

          // A late transitionend on the detached button must not report stale
          // chip state.
          button.fire('transitionend');
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } finally {
          mockTimer.uninstall();
        }
      });

  test(
      'Superseding animated chip transition cancels prior listener and timer',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
        const mockTimer = new MockTimer();
        mockTimer.install();

        try {
          icon.state = {
            ...createBaseState(),
            text: 'Chip text',
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          await icon.updateComplete;
          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS / 2);
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          // Supersede with an animated collapse before the expand finishes,
          // then advance past the first timer's deadline to verify it was
          // cancelled.
          icon.state = {
            ...icon.state,
            shouldShowChip: false,
            shouldAnimateChipOut: true,
          };
          await icon.updateComplete;
          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS / 2 + 5);
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          icon.$.button.fire('transitionend');
          let [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertFalse(isShowing);
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          // Also verify incrementing visibilityToken mid-animation cancels
          // the pending timer and flushes immediately.
          toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
          icon.state = {
            ...icon.state,
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          await icon.updateComplete;
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          icon.state = {
            ...icon.state,
            visibilityToken: 1,
          };
          await icon.updateComplete;
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);
          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS * 2);
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } finally {
          mockTimer.uninstall();
        }
      });

  // Verifies a mid-animation icon moved by a DOM reorder flushes its final
  // chip state upon reconnecting.
  test(
      'Reconnecting after DOM reorder flushes aborted chip notification',
      async function() {
        if (!AnimationTracker.showAnimations) {
          this.skip();
        }
        const container = document.createElement('page-action-icons');
        document.body.appendChild(container);
        const mockTimer = new MockTimer();
        mockTimer.install();

        try {
          const translateIconState: PageActionState = {
            ...createBaseState(),
            pageActionId: PageActionId.kActionShowTranslate,
            text: 'Chip text',
            shouldShowChip: false,
          };
          const aiModeState: PageActionState = {
            ...createBaseState(),
            pageActionId: PageActionId.kActionAiMode,
            text: 'AI Mode',
            shouldShowChip: false,
          };
          container.pageActionStates = [translateIconState, aiModeState];
          await container.updateComplete;
          const mountedTranslate =
              container.shadowRoot.querySelector('page-action-icon')!;
          await mountedTranslate.updateComplete;

          // Expand Translate with animation so its chip notification is
          // pending.
          toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
          const translateExpanding: PageActionState = {
            ...translateIconState,
            shouldShowChip: true,
            shouldAnimateChipIn: true,
          };
          container.pageActionStates = [translateExpanding, aiModeState];
          await container.updateComplete;
          await mountedTranslate.updateComplete;
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));

          // Promote AI Mode ahead of Translate in `repeat()`, which moves
          // `mountedTranslate` via `insertBefore()` (disconnect + reconnect
          // synchronously) while keeping its chip state unchanged.
          container.pageActionStates = [aiModeState, translateExpanding];
          await container.updateComplete;
          await mountedTranslate.updateComplete;

          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          const [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);

          // Subsequent fallback timeout or transitionend must not duplicate it.
          mockTimer.tick(CHIP_TRANSITION_FALLBACK_MS * 2);
          mountedTranslate.$.button.fire('transitionend');
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } finally {
          mockTimer.uninstall();
          container.remove();
        }
      });

  test(
      'Re-syncs chip showing when page-action-icons coalesces hide and re-show',
      async function() {
        const container = document.createElement('page-action-icons');
        document.body.appendChild(container);
        try {
          const shownState: PageActionState = {
            ...createBaseState(),
            text: 'Chip text',
            shouldShowChip: true,
            shouldAnimateChipIn: true,
            visibilityToken: 0,
          };
          toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
          container.pageActionStates = [shownState];
          await container.updateComplete;
          const mountedIcon =
              container.shadowRoot.querySelector('page-action-icon');
          assertTrue(!!mountedIcon);
          await mountedIcon.updateComplete;
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          let [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);

          // Simulate two rapid updates coalescing in Lit before repeat()
          // unmounts the element, keeping shouldShowChip: true.
          toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
          container.pageActionStates = [];
          container.pageActionStates = [{
            ...shownState,
            visibilityToken: 1,
          }];
          await container.updateComplete;
          await mountedIcon.updateComplete;

          assertEquals(
              mountedIcon,
              container.shadowRoot.querySelector('page-action-icon'));
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);

          // Coalesced hide -> re-show without chip (shouldAnimateChipOut: true)
          // must suppress collapse animation and immediately report false.
          toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
          container.pageActionStates = [];
          container.pageActionStates = [{
            ...shownState,
            shouldShowChip: false,
            shouldAnimateChipOut: true,
            visibilityToken: 2,
          }];
          await container.updateComplete;
          await mountedIcon.updateComplete;

          assertFalse(mountedIcon.$.button.hasAttribute('animates-label'));
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertFalse(isShowing);
        } finally {
          container.remove();
        }
      });

  [false, true].forEach(glowUpEnabled => {
    test(
        `Flips icon in RTL when glowUpEnabled is ${glowUpEnabled}`,
        async function() {
          if (glowUpEnabled && !AnimationTracker.showAnimations) {
            this.skip();
          }
          icon.glowUpEnabled = glowUpEnabled;
          const iconTable = IconTable.getInstance();
          iconTable.applyUpdates([
            {
              handleId: 1n,
              iconUrlOrName: 'webui-toolbar:star',
              iconType: IconType.kIconSet,
              color: null,
            },
            {
              handleId: 2n,
              iconUrlOrName: 'webui-toolbar:star_filled',
              iconType: IconType.kIconSet,
              color: null,
            },
          ]);

          icon.state = {
            ...createBaseState(),
            pageActionId: PageActionId.kActionBookmarkThisTab,
            icon: {handleId: 1n},
          };
          await microtasksFinished();

          const staticIcon =
              icon.shadowRoot.querySelector<HTMLElement>('#icon');
          assertTrue(!!staticIcon);
          assertEquals('none', window.getComputedStyle(staticIcon).transform);

          document.documentElement.dir = 'rtl';
          assertEquals(
              FLIPPED_X_MATRIX, window.getComputedStyle(staticIcon).transform);

          // Transition to starred; with glowUpEnabled = false, #icon stays
          // mounted and remains flipped. With glowUpEnabled = true,
          // #animatedIcon also flips.
          icon.state = {
            ...icon.state,
            icon: {handleId: 2n},
          };
          await icon.updateComplete;

          if (!glowUpEnabled) {
            assertEquals(null, icon.shadowRoot.querySelector('#animatedIcon'));
            assertEquals(
                FLIPPED_X_MATRIX,
                window.getComputedStyle(staticIcon).transform);
          } else {
            const animatedIcon =
                icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
            assertTrue(!!animatedIcon);
            assertEquals(
                FLIPPED_X_MATRIX,
                window.getComputedStyle(animatedIcon).transform);

            await animatedIcon.updateComplete;
            await nextFrame();
            await triggerAnimationEndAndVerify(animatedIcon);
          }
        });
  });

  test('Does not flip full-color favicon icon in RTL', async function() {
    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 10n,
        iconUrlOrName: 'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAAB',
        iconType: IconType.kFullColorUrl,
        color: null,
      },
    ]);

    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionShowIntentPicker,
      icon: {handleId: 10n},
    };
    await microtasksFinished();

    const staticIcon = icon.shadowRoot.querySelector<HTMLElement>('#icon');
    assertTrue(!!staticIcon);
    assertTrue(staticIcon.hasAttribute('is-full-color'));
    assertEquals('none', window.getComputedStyle(staticIcon).transform);

    document.documentElement.dir = 'rtl';
    assertEquals('none', window.getComputedStyle(staticIcon).transform);
  });

  test('Flips trailing icon in RTL', async function() {
    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 123n,
        iconUrlOrName: 'webui-toolbar:arrow_forward',
        iconType: IconType.kIconSet,
        color: null,
      },
    ]);

    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionAiMode,
      text: 'AI Mode',
      shouldShowChip: true,
      animationStyle: PageActionAnimationStyle.kSlideAndCrossfade,
      trailingIcon: {handleId: 123n},
      showTrailingIcon: true,
    };
    await microtasksFinished();

    const trailingIcon =
        icon.shadowRoot.querySelector<HTMLElement>('#trailing-icon');
    assertTrue(!!trailingIcon);
    assertEquals('none', window.getComputedStyle(trailingIcon).transform);

    document.documentElement.dir = 'rtl';
    assertEquals(
        FLIPPED_X_MATRIX, window.getComputedStyle(trailingIcon).transform);
  });

  test('BookmarkGlowUpRespectsReducedMotion', async function() {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    assertEquals(!prefersReducedMotion, AnimationTracker.showAnimations);

    icon.glowUpEnabled = true;
    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 1n,
        iconUrlOrName: 'webui-toolbar:star',
        iconType: IconType.kIconSet,
        color: null,
      },
      {
        handleId: 2n,
        iconUrlOrName: 'webui-toolbar:star_filled',
        iconType: IconType.kIconSet,
        color: null,
      },
    ]);

    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionBookmarkThisTab,
      icon: {handleId: 1n},
      tabSwitchToken: 1,
    };
    await microtasksFinished();
    icon.state = {
      ...icon.state,
      icon: {handleId: 2n},
    };
    await icon.updateComplete;
    if (prefersReducedMotion) {
      assertEquals(null, icon.shadowRoot.querySelector('#animatedIcon'));
      assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
    } else {
      const animatedIcon =
          icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
      assertTrue(!!animatedIcon);
      await animatedIcon.updateComplete;
      await nextFrame();
      await triggerAnimationEndAndVerify(animatedIcon);
    }
  });

  test('CancelsBookmarkGlowUpWhenAnimationsDisabled', async function() {
    if (!AnimationTracker.showAnimations) {
      this.skip();
    }

    icon.glowUpEnabled = true;
    const iconTable = IconTable.getInstance();
    iconTable.applyUpdates([
      {
        handleId: 1n,
        iconUrlOrName: 'webui-toolbar:star',
        iconType: IconType.kIconSet,
        color: null,
      },
      {
        handleId: 2n,
        iconUrlOrName: 'webui-toolbar:star_filled',
        iconType: IconType.kIconSet,
        color: null,
      },
    ]);

    icon.state = {
      ...createBaseState(),
      pageActionId: PageActionId.kActionBookmarkThisTab,
      icon: {handleId: 2n},
      tabSwitchToken: 1,
    };
    await microtasksFinished();

    // Disabling animations while a glow-up is pending (mid-rAF) cancels and
    // unmounts #animatedIcon on same-tab icon change.
    icon.state = {
      ...icon.state,
      icon: {handleId: 1n},
    };
    await icon.updateComplete;
    const pendingAnimatedIcon =
        icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
    assertTrue(!!pendingAnimatedIcon);
    await pendingAnimatedIcon.updateComplete;
    await Promise.resolve();

    AnimationTracker.showAnimations = false;
    icon.state = {
      ...icon.state,
      icon: {handleId: 2n},
    };
    await icon.updateComplete;
    assertEquals(null, icon.shadowRoot.querySelector('#animatedIcon'));
    assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
    await nextFrame();
    assertEquals(null, icon.shadowRoot.querySelector('#animatedIcon'));

    // Disabling animations while a glow-up is actively playing cancels and
    // unmounts #animatedIcon on same-tab icon change.
    AnimationTracker.showAnimations = true;
    icon.state = {
      ...icon.state,
      icon: {handleId: 1n},
    };
    await icon.updateComplete;
    const playingAnimatedIcon =
        icon.shadowRoot.querySelector<CrIconElement>('#animatedIcon');
    assertTrue(!!playingAnimatedIcon);
    await playingAnimatedIcon.updateComplete;
    await nextFrame();

    AnimationTracker.showAnimations = false;
    icon.state = {
      ...icon.state,
      icon: {handleId: 2n},
    };
    await icon.updateComplete;
    assertEquals(null, icon.shadowRoot.querySelector('#animatedIcon'));
    assertTrue(!!icon.shadowRoot.querySelector('icon-from-table'));
  });

  test(
      'StandardChipExpandCollapseAndShowingIpcRespectReducedMotion',
      async function() {
        const prefersReducedMotion =
            window.matchMedia('(prefers-reduced-motion: reduce)').matches;
        icon.style.setProperty(
            '--color-omnibox-icon-background-tonal', 'rgb(255, 0, 0)');
        const textEl = icon.shadowRoot.querySelector<HTMLElement>('#text')!;
        const innerButton = icon.$.button.$.button;
        const paintLayer = icon.$.button.$.background;

        icon.state = {
          ...createBaseState(),
          text: 'Translate',
          shouldShowChip: false,
          tabSwitchToken: 1,
        };
        await icon.updateComplete;
        await icon.$.button.updateComplete;
        textEl.getBoundingClientRect();
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');

        // Expand on the same tab.
        icon.state = {
          ...icon.state,
          shouldShowChip: true,
          shouldAnimateChipIn: true,
        };
        await icon.updateComplete;
        await icon.$.button.updateComplete;
        textEl.getBoundingClientRect();

        if (prefersReducedMotion) {
          assertFalse(icon.$.button.hasAttribute('animates-label'));
          assertEquals(0, textEl.getAnimations().length);
          assertEquals(0, innerButton.getAnimations().length);
          assertEquals(0, paintLayer.getAnimations().length);
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } else {
          assertTrue(icon.$.button.hasAttribute('animates-label'));
          assertGT(textEl.getAnimations().length, 0);
          assertGT(paintLayer.getAnimations().length, 0);
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          const [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertTrue(isShowing);
          for (const anim
                   of [...textEl.getAnimations(),
                       ...innerButton.getAnimations(),
                       ...paintLayer.getAnimations()]) {
            anim.finish();
          }
        }

        // Collapse on the same tab.
        toolbarUiHandler.resetResolver('onPageActionChipShowingChanged');
        icon.state = {
          ...icon.state,
          shouldShowChip: false,
          shouldAnimateChipOut: true,
        };
        await icon.updateComplete;
        await icon.$.button.updateComplete;
        textEl.getBoundingClientRect();

        if (prefersReducedMotion) {
          assertFalse(icon.$.button.hasAttribute('animates-label'));
          assertEquals(0, textEl.getAnimations().length);
          assertEquals(0, innerButton.getAnimations().length);
          assertEquals(0, paintLayer.getAnimations().length);
          assertEquals(
              1,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
        } else {
          assertTrue(icon.$.button.hasAttribute('animates-label'));
          assertGT(textEl.getAnimations().length, 0);
          assertGT(paintLayer.getAnimations().length, 0);
          assertEquals(
              0,
              toolbarUiHandler.getCallCount('onPageActionChipShowingChanged'));
          const [actionId, isShowing] = await toolbarUiHandler.whenCalled(
              'onPageActionChipShowingChanged');
          assertEquals(PageActionId.kActionShowTranslate, actionId);
          assertFalse(isShowing);
          for (const anim
                   of [...textEl.getAnimations(),
                       ...innerButton.getAnimations(),
                       ...paintLayer.getAnimations()]) {
            anim.finish();
          }
        }
      });
});

suite('PageActionIconsTest', function() {
  function createState(id: PageActionId): PageActionState {
    return {
      pageActionId: id,
      accessibleName: 'Action',
      tooltipText: 'Tooltip',
      icon: {handleId: 0n},
      text: '',
      shouldShowChip: false,
      shouldAnimateChipIn: false,
      shouldAnimateChipOut: false,
      backgroundColorOverride: null,
      foregroundColorOverride: null,
      identifier: {
        nativeIdentifier: '',
        secondaryIdentifier: '',
      },
      isActive: false,
      tabSwitchToken: 0,
      visibilityToken: 0,
      animationStyle: PageActionAnimationStyle.kStandard,
      trailingIcon: null,
      showTrailingIcon: false,
      isAnchoredMessageVisible: false,
    };
  }

  test(
      'is-capsule attribute reflects when pageActionStates has more than 1 ' +
          'item and elevated toolbar is enabled',
      async () => {
        loadTimeData.overrideValues({enablePageActionsElevatedToolbar: false});
        const container = document.createElement('page-action-icons');
        document.body.appendChild(container);

        assertEquals(0, container.pageActionStates.length);
        assertFalse(container.isCapsule);
        assertFalse(container.hasAttribute('is-capsule'));

        // Flag is disabled, so isCapsule remains false even with > 1 items.
        container.pageActionStates = [
          createState(PageActionId.kActionAiMode),
          createState(PageActionId.kActionShowTranslate),
        ];
        await microtasksFinished();
        assertFalse(container.isCapsule);
        assertFalse(container.hasAttribute('is-capsule'));

        // When flag is enabled, isCapsule reflects when > 1 items.
        loadTimeData.overrideValues({enablePageActionsElevatedToolbar: true});
        container.pageActionStates = [createState(PageActionId.kActionAiMode)];
        await microtasksFinished();
        assertFalse(container.isCapsule);
        assertFalse(container.hasAttribute('is-capsule'));

        container.pageActionStates = [
          createState(PageActionId.kActionAiMode),
          createState(PageActionId.kActionShowTranslate),
        ];
        await microtasksFinished();
        assertTrue(container.isCapsule);
        assertTrue(container.hasAttribute('is-capsule'));

        container.pageActionStates = [createState(PageActionId.kActionAiMode)];
        await microtasksFinished();
        assertFalse(container.isCapsule);
        assertFalse(container.hasAttribute('is-capsule'));

        container.remove();
      });
});
