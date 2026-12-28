// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {isMac} from 'chrome://resources/js/platform.js';
import {DragEventSource} from 'chrome://resources/mojo/ui/base/dragdrop/mojom/drag_drop_types.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {hasStyle, microtasksFinished} from 'chrome://webui-test/test_util.js';
import {AnimationTracker, BrowserProxyImpl, IconTable, IconType, LhsChipIdentifier, PointerProxyImpl, SecurityChipRole, SecurityLevel} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {IconFromTableElement, LocationIconElement, PointerProxy} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';
import type {TestToolbarUiHandler} from './test_toolbar_browser_proxy.js';

class TestPointerProxy extends TestBrowserProxy implements PointerProxy {
  constructor() {
    super(['setPointerCapture', 'releasePointerCapture']);
  }

  setPointerCapture(el: Element, pointerId: number) {
    this.methodCalled('setPointerCapture', [el, pointerId]);
  }

  releasePointerCapture(el: Element, pointerId: number) {
    this.methodCalled('releasePointerCapture', [el, pointerId]);
  }
}

suite('LocationIconTest', function() {
  let locationIcon: LocationIconElement;
  let toolbarUiHandler: TestToolbarUiHandler;
  let pointerProxy: TestPointerProxy;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const browserProxy = new TestToolbarBrowserProxy();
    toolbarUiHandler = browserProxy.toolbarUIHandler;
    BrowserProxyImpl.setInstance(browserProxy);

    pointerProxy = new TestPointerProxy();
    PointerProxyImpl.setInstance(pointerProxy);

    locationIcon = document.createElement('location-icon');
    document.body.appendChild(locationIcon);
  });

  teardown(function() {
    AnimationTracker.resetForTesting();
    // Fake colors set by the IPH pulse test.
    const rootStyle = document.documentElement.style;
    rootStyle.removeProperty('--color-omnibox-icon-pressed');
    rootStyle.removeProperty('--color-omnibox-security-chip-ink-drop-ripple');
    rootStyle.removeProperty('--color-button-feature-attention-highlight');
  });

  test('Render text', async function() {
    locationIcon.state = {
      icon: {handleId: 10n},
      securityLevel: 0,
      text: 'Not secure',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const textEl = locationIcon.shadowRoot.querySelector('#text');
    assertTrue(!!textEl);
    assertEquals('Not secure', textEl.textContent);
    assertTrue(locationIcon.hasAttribute('clickable'));
    assertFalse(locationIcon.hasAttribute('is-text-dangerous'));

    const iconContainer =
        locationIcon.shadowRoot.querySelector<IconFromTableElement>(
            'icon-from-table');
    assertTrue(!!iconContainer);
    assertEquals(10n, iconContainer.iconHandle.handleId);
  });

  test('Tooltip rendering', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: 'View site information',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const innerButton = locationIcon.$.button.$.button;
    assertEquals('View site information', innerButton.title);
  });

  test('Dangerous text', async function() {
    locationIcon.style.setProperty(
        '--color-omnibox-security-chip-dangerous-background', 'rgb(0, 0, 255)');
    locationIcon.style.setProperty(
        '--color-omnibox-security-chip-text', 'rgb(0, 255, 0)');

    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 3,  // DANGEROUS
      text: 'Dangerous',
      tooltip: '',
      isClickable: true,
      isTextDangerous: true,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    assertTrue(locationIcon.hasAttribute('is-text-dangerous'));
    assertTrue(locationIcon.hasAttribute('is-dangerous'));

    const chip = locationIcon.$.button;
    assertTrue(
        hasStyle(chip.$.background, 'background-color', 'rgb(0, 0, 255)'));
    assertTrue(hasStyle(chip.$.button, 'color', 'rgb(0, 255, 0)'));
  });

  test('Dangerous level, Not secure text', async function() {
    locationIcon.style.setProperty(
        '--color-omnibox-security-chip-dangerous', 'rgb(255, 0, 0)');

    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 3,  // DANGEROUS
      text: 'Not secure',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    assertFalse(locationIcon.hasAttribute('is-text-dangerous'));
    assertTrue(locationIcon.hasAttribute('is-dangerous'));

    const innerButton = locationIcon.$.button.$.button;
    assertTrue(hasStyle(innerButton, 'color', 'rgb(255, 0, 0)'));
  });

  test('Warning text', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 4,  // WARNING
      text: 'Not secure',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    assertFalse(locationIcon.hasAttribute('is-text-dangerous'));
    assertFalse(locationIcon.hasAttribute('is-dangerous'));
  });

  test('Super G background', async function() {
    locationIcon.style.setProperty(
        '--color-omnibox-icon-background', 'rgb(0, 0, 255)');
    locationIcon.style.setProperty(
        '--color-omnibox-super-g-icon-background', 'rgb(255, 255, 255)');
    const superG20Handle = 20n;
    const superG16Handle = 21n;
    IconTable.getInstance().applyUpdates([
      {
        handleId: superG20Handle,
        iconUrlOrName: 'chrome://theme/IDR_GOOGLE_G_GRADIENT_20',
        iconType: IconType.kFullColorUrl,
        color: null,
      },
      {
        handleId: superG16Handle,
        iconUrlOrName: 'chrome://theme/IDR_GOOGLE_G_GRADIENT_16_ALT',
        iconType: IconType.kFullColorUrl,
        color: null,
      },
    ]);

    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: false,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kImage,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const background = locationIcon.$.button.$.background;
    assertFalse(locationIcon.hasAttribute('is-super-g'));
    assertTrue(hasStyle(background, 'background-color', 'rgb(0, 0, 255)'));

    for (const handleId of [superG20Handle, superG16Handle]) {
      locationIcon.state = {...locationIcon.state, icon: {handleId}};
      await microtasksFinished();

      assertTrue(locationIcon.hasAttribute('is-super-g'));
      assertTrue(
          hasStyle(background, 'background-color', 'rgb(255, 255, 255)'));
    }
  });

  test('Unclickable state', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: false,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    assertFalse(locationIcon.hasAttribute('clickable'));

    const container = locationIcon.$.button;
    assertTrue(container.hasAttribute('disable-hover-highlight'));
    assertTrue(container.hasAttribute('disable-pressed-highlight'));
    assertEquals(-1, container.$.button.tabIndex);
    // Like native Views, every press is still reported (e.g. for middle-click
    // paste-and-go), but the click is blocked.
    container.dispatchEvent(new PointerEvent('pointerdown', {button: 0}));
    container.dispatchEvent(new PointerEvent('pointerup'));
    container.dispatchEvent(new PointerEvent('pointerdown', {button: 2}));
    container.dispatchEvent(new PointerEvent('pointerup'));
    container.dispatchEvent(
        new PointerEvent('pointerdown', {button: 1, buttons: 4}));
    container.dispatchEvent(new PointerEvent('pointerup'));
    assertDeepEquals(
        [
          {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: false},
          {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: false},
          {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: true},
        ],
        toolbarUiHandler.getArgs('onLhsChipMousePressed'));

    container.click();
    assertEquals(0, toolbarUiHandler.getCallCount('onLhsChipClicked'));

    container.dispatchEvent(
        new PointerEvent('auxclick', {button: 2, pointerType: 'mouse'}));
    assertEquals(0, toolbarUiHandler.getCallCount('onLhsChipClicked'));
  });

  test('Click events', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const container = locationIcon.$.button;
    assertEquals('TOOLBAR-CHIP-BUTTON', container.tagName);
    assertFalse(container.hasAttribute('disable-hover-highlight'));
    assertFalse(container.hasAttribute('disable-pressed-highlight'));
    assertEquals(0, container.$.button.tabIndex);

    // Simulate normal click pointerdown
    container.dispatchEvent(new PointerEvent('pointerdown', {button: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));
    assertDeepEquals(
        {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: false},
        toolbarUiHandler.getArgs('onLhsChipMousePressed').at(-1));
    container.dispatchEvent(new PointerEvent('pointerup'));

    // Simulate right click pointerdown
    container.dispatchEvent(new PointerEvent('pointerdown', {button: 2}));
    assertEquals(2, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));
    assertDeepEquals(
        {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: false},
        toolbarUiHandler.getArgs('onLhsChipMousePressed').at(-1));
    container.dispatchEvent(new PointerEvent('pointerup'));

    // Simulate middle click pointerdown with e.buttons = 4
    container.dispatchEvent(
        new PointerEvent('pointerdown', {button: 1, buttons: 4}));
    assertEquals(3, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));
    assertDeepEquals(
        {identifier: LhsChipIdentifier.kLocationIcon, isMiddleClick: true},
        toolbarUiHandler.getArgs('onLhsChipMousePressed').at(-1));
    container.dispatchEvent(new PointerEvent('pointerup'));

    container.click();
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kLocationIcon,
          isMouseInteraction: false,
          stateToken: 0,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));

    // Simulate mouse interaction
    const clickEvent = new PointerEvent('click', {pointerType: 'mouse'});
    container.dispatchEvent(clickEvent);
    assertEquals(2, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kLocationIcon,
          isMouseInteraction: true,
          stateToken: 0,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));

    // Middle click shouldn't trigger click action
    container.dispatchEvent(
        new PointerEvent('auxclick', {button: 1, pointerType: 'mouse'}));
    assertEquals(2, toolbarUiHandler.getCallCount('onLhsChipClicked'));

    // Right click should trigger click action for Page Info parity
    container.dispatchEvent(
        new PointerEvent('auxclick', {button: 2, pointerType: 'mouse'}));
    assertEquals(3, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertDeepEquals(
        {
          identifier: LhsChipIdentifier.kLocationIcon,
          isMouseInteraction: true,
          stateToken: 0,
        },
        toolbarUiHandler.getArgs('onLhsChipClicked').at(-1));

    // Contextmenu events from touch long-press or the keyboard context-menu
    // key (Shift+F10) should just be prevented without opening Page Info.
    for (const pointerType of ['touch', '']) {
      const contextMenuEvent =
          new PointerEvent('contextmenu', {pointerType, cancelable: true});
      container.dispatchEvent(contextMenuEvent);
      assertTrue(contextMenuEvent.defaultPrevented);
      assertEquals(3, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    }
  });

  test('Right click after drag', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const container = locationIcon.$.button;

    // Left press and drag past the threshold, which hands off to a native drag
    // session. No click event follows.
    container.dispatchEvent(new PointerEvent(
        'pointerdown', {pointerId: 1, button: 0, clientX: 0, clientY: 0}));
    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 20, clientY: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipDrag'));
    container.dispatchEvent(
        new PointerEvent('lostpointercapture', {pointerId: 1}));

    // A subsequent right click should still open Page Info.
    container.dispatchEvent(new PointerEvent(
        'pointerdown', {pointerId: 1, button: 2, pointerType: 'mouse'}));
    container.dispatchEvent(
        new PointerEvent('auxclick', {button: 2, pointerType: 'mouse'}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipClicked'));
  });

  async function setClickable(isClickable: boolean) {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();
  }

  test('Dragging past the threshold notifies the browser', async function() {
    await setClickable(true);
    const container = locationIcon.$.button;

    container.dispatchEvent(new PointerEvent(
        'pointerdown', {pointerId: 1, button: 0, clientX: 0, clientY: 0}));
    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 5, clientY: 0}));
    assertEquals(0, toolbarUiHandler.getCallCount('onLhsChipDrag'));

    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 20, clientY: 0}));
    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 40, clientY: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipDrag'));
    assertDeepEquals(
        [LhsChipIdentifier.kLocationIcon, DragEventSource.kMouse],
        toolbarUiHandler.getArgs('onLhsChipDrag')[0]);
  });

  test('Dragging with touch reports a touch source', async function() {
    await setClickable(true);
    const container = locationIcon.$.button;

    container.dispatchEvent(new PointerEvent('pointerdown', {
      pointerId: 1,
      button: 0,
      pointerType: 'touch',
      clientX: 0,
      clientY: 0,
    }));
    container.dispatchEvent(new PointerEvent('pointermove', {
      pointerId: 1,
      pointerType: 'touch',
      clientX: 20,
      clientY: 0,
    }));
    assertDeepEquals(
        [LhsChipIdentifier.kLocationIcon, DragEventSource.kTouch],
        toolbarUiHandler.getArgs('onLhsChipDrag')[0]);
  });

  // Like native Views, pressing the icon does not take the focus away from the
  // omnibox when the icon cannot be clicked, e.g. while the omnibox is being
  // edited, so that the omnibox keeps its suggestions popup. Synthetic events
  // do not move the focus, so this only checks that the default action of the
  // press is prevented. LocationIcon_PressWhileEditing covers the focus.
  test('Pressing an unclickable icon prevents the default', async function() {
    await setClickable(false);
    const mousedown = new MouseEvent(
        'mousedown', {bubbles: true, cancelable: true, composed: true});
    locationIcon.$.button.$.button.dispatchEvent(mousedown);
    assertTrue(mousedown.defaultPrevented);
  });

  // Like native Views, which closes the omnibox suggestions popup on a drag of
  // the icon even when there is nothing to drag, the browser is notified of
  // the drag.
  test('Dragging an unclickable icon notifies the browser', async function() {
    await setClickable(false);
    const container = locationIcon.$.button;

    container.dispatchEvent(new PointerEvent(
        'pointerdown', {pointerId: 1, button: 0, clientX: 0, clientY: 0}));
    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 20, clientY: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipDrag'));
  });

  // Only the pointer click that may follow a drag is suppressed. Keyboard
  // activations, which have an empty pointerType and no preceding press, still
  // open Page Info, like native Views.
  test('Keyboard activation works after a drag', async function() {
    await setClickable(true);
    const container = locationIcon.$.button;

    container.dispatchEvent(new PointerEvent(
        'pointerdown', {pointerId: 1, button: 0, clientX: 0, clientY: 0}));
    container.dispatchEvent(new PointerEvent(
        'pointermove', {pointerId: 1, clientX: 20, clientY: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipDrag'));
    container.dispatchEvent(
        new PointerEvent('lostpointercapture', {pointerId: 1}));
    container.dispatchEvent(new PointerEvent('click', {pointerType: 'mouse'}));
    assertEquals(0, toolbarUiHandler.getCallCount('onLhsChipClicked'));

    container.click();
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    assertFalse(
        toolbarUiHandler.getArgs('onLhsChipClicked')[0].isMouseInteraction);
  });

  test('Ctrl+click', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
    };
    await microtasksFinished();

    const container = locationIcon.$.button;
    const ctrlMouse = {
      pointerId: 1,
      button: 0,
      ctrlKey: true,
      pointerType: 'mouse',
    };

    // On Mac, Blink dispatches neither 'click' nor 'auxclick' for Ctrl+click,
    // but native views treats it as a right click, so Page Info opens on
    // release. On other platforms, the regular 'click' event handles it.
    container.dispatchEvent(new PointerEvent('pointerdown', ctrlMouse));
    container.dispatchEvent(new PointerEvent('pointerup', ctrlMouse));
    assertEquals(
        isMac ? 1 : 0, toolbarUiHandler.getCallCount('onLhsChipClicked'));
    if (isMac) {
      assertTrue(
          toolbarUiHandler.getArgs('onLhsChipClicked')[0].isMouseInteraction);
    }
  });

  test('Multi-touch scenario', async function() {
    locationIcon.state = {
      icon: {handleId: 0n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: '',
        description: '',
      },
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    const container = locationIcon.$.button;

    // Initial touch
    container.dispatchEvent(
        new PointerEvent('pointerdown', {pointerId: 1, button: 0}));
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));

    // Second touch while first is still active
    container.dispatchEvent(
        new PointerEvent('pointerdown', {pointerId: 2, button: 0}));
    // Should NOT trigger another mouse pressed event
    assertEquals(1, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));

    // Release first touch
    container.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));

    // Now a new touch should work
    container.dispatchEvent(
        new PointerEvent('pointerdown', {pointerId: 3, button: 0}));
    assertEquals(2, toolbarUiHandler.getCallCount('onLhsChipMousePressed'));
  });

  test('GlowUp animation', async function() {
    AnimationTracker.showAnimations = true;
    IconTable.getInstance().applyUpdates([{
      handleId: 10n,
      iconUrlOrName: 'webui-toolbar:page_info_custom',
      iconType: IconType.kIconSet,
      color: null,
    }]);
    locationIcon.state = {
      icon: {handleId: 10n},
      securityLevel: 2,  // kSecure
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState:
          {role: SecurityChipRole.kButton, label: '', description: ''},
    };
    await microtasksFinished();

    // Should use icon-from-table
    assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));
    assertFalse(!!locationIcon.shadowRoot.querySelector('cr-icon'));
    assertFalse(locationIcon.hasAttribute('glow-up-active'));

    const flushUpdates = async () => {
      while (!(await locationIcon.updateComplete)) {
      }
    };
    const mockTimer = new MockTimer();
    mockTimer.install();

    try {
      // Simulate bubble opening
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: true,
      };
      await flushUpdates();

      // Should now use cr-icon with the animated forward icon
      assertFalse(!!locationIcon.shadowRoot.querySelector('icon-from-table'));
      let crIcon = locationIcon.shadowRoot.querySelector('cr-icon');
      assertTrue(!!crIcon);
      assertEquals(
          'webui-toolbar:info_glow_up_forward', crIcon.getAttribute('icon'));
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      // The pressed ripple is suppressed while GlowUp animates the icon, but
      // the hover highlight is still allowed.
      assertTrue(
          locationIcon.$.button.hasAttribute('disable-pressed-highlight'));
      assertFalse(
          locationIcon.$.button.hasAttribute('disable-hover-highlight'));

      // Trigger the timeout to finish opening animation
      mockTimer.tick(150);
      await flushUpdates();

      // After animation finishes, it should still be active because bubble is
      // showing
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      crIcon = locationIcon.shadowRoot.querySelector('cr-icon');
      assertTrue(!!crIcon);
      assertEquals(
          'webui-toolbar:info_glow_up_forward', crIcon.getAttribute('icon'));

      // Simulate bubble closing
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: false,
      };
      await flushUpdates();

      // During closing animation, it should still be active but use reverse
      // icon
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      crIcon = locationIcon.shadowRoot.querySelector('cr-icon');
      assertTrue(!!crIcon);
      assertEquals(
          'webui-toolbar:info_glow_up_reverse', crIcon.getAttribute('icon'));

      // Trigger the timeout to finish closing animation
      mockTimer.tick(149);
      await flushUpdates();
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      mockTimer.tick(1);
      await flushUpdates();

      // After closing animation finishes, it should go back to static icon
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));
      assertFalse(!!locationIcon.shadowRoot.querySelector('cr-icon'));
    } finally {
      mockTimer.uninstall();
    }
  });

  test('Clear timer on disconnect', async function() {
    AnimationTracker.showAnimations = true;
    IconTable.getInstance().applyUpdates([{
      handleId: 10n,
      iconUrlOrName: 'webui-toolbar:page_info_custom',
      iconType: IconType.kIconSet,
      color: null,
    }]);
    locationIcon.state = {
      icon: {handleId: 10n},
      securityLevel: 2,  // kSecure
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState:
          {role: SecurityChipRole.kButton, label: '', description: ''},
    };
    await microtasksFinished();

    const originalClearTimeout = window.clearTimeout;
    let clearTimeoutCalled = false;
    window.clearTimeout = (id?: number) => {
      clearTimeoutCalled = true;
      originalClearTimeout(id);
    };

    try {
      // Simulate bubble opening to start timer
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: true,
      };
      await microtasksFinished();

      // Remove from DOM to trigger disconnectedCallback
      locationIcon.remove();

      assertTrue(clearTimeoutCalled);
    } finally {
      window.clearTimeout = originalClearTimeout;
    }
  });

  test(
      'Enforces 10-character minimum label width floor when constrained',
      async function() {
        const wrapper = document.createElement('div');
        wrapper.style.display = 'flex';
        wrapper.style.width = '60px';
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-padding-start', '4px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-padding-end', '4px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-padding-top', '4px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-padding-bottom', '4px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-dangerous-leading-padding', '6px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-dangerous-trailing-padding', '10px');
        wrapper.style.setProperty('--location-bar-leading-icon-size', '16px');
        wrapper.style.setProperty(
            '--location-bar-child-internal-spacing', '4px');
        wrapper.style.setProperty(
            '--location-bar-page-info-icon-label-extra-trailing-padding',
            '4px');
        wrapper.style.setProperty('--location-icon-min-label-width', '70px');
        wrapper.style.setProperty('--ease-out-cubic-bezier', 'linear');
        wrapper.appendChild(locationIcon);
        const filler = document.createElement('div');
        filler.style.flex = '1 0 200px';
        wrapper.appendChild(filler);
        document.body.appendChild(wrapper);

        locationIcon.state = {
          icon: {handleId: 0n},
          securityLevel: SecurityLevel.kSecure,
          text: 'Long Organization Certificate Name Inc.',
          tooltip: '',
          isClickable: true,
          isTextDangerous: false,
          isVisible: true,
          isContextMenuVisible: false,
          accessibilityState:
              {role: SecurityChipRole.kButton, label: '', description: ''},
        };
        await microtasksFinished();
        const textEl =
            locationIcon.shadowRoot.querySelector<HTMLElement>('#text');
        assertTrue(!!textEl);
        textEl.getAnimations().forEach(animation => animation.finish());

        // Expected floor: 4 + 16 + 4 + 70 + 4 + 4 = 102px.
        assertEquals(
            102, Math.round(locationIcon.getBoundingClientRect().width));
        assertEquals(
            102,
            Math.round(locationIcon.$.button.getBoundingClientRect().width));

        // Dangerous state uses its leading/trailing padding instead of the
        // standard padding + extra trailing padding:
        // 6 + 16 + 4 + 70 + 10 = 106px.
        locationIcon.state = {
          ...locationIcon.state,
          securityLevel: SecurityLevel.kDangerous,
        };
        await microtasksFinished();
        textEl.getAnimations().forEach(animation => animation.finish());
        assertEquals(
            106, Math.round(locationIcon.getBoundingClientRect().width));
        assertEquals(
            106,
            Math.round(locationIcon.$.button.getBoundingClientRect().width));

        // Short labels (< 10 chars) stay at their natural unconstrained width
        // rather than collapsing to icon-only width (4 + 16 + 4 = 24px) or
        // being padded up to 102px.
        locationIcon.state = {
          ...locationIcon.state,
          securityLevel: SecurityLevel.kSecure,
          text: 'File',
        };
        await microtasksFinished();
        textEl.getAnimations().forEach(animation => animation.finish());
        const constrainedShortWidth =
            Math.round(locationIcon.getBoundingClientRect().width);
        assertTrue(constrainedShortWidth > 24);
        assertTrue(constrainedShortWidth < 102);
        assertEquals(
            constrainedShortWidth,
            Math.round(locationIcon.$.button.getBoundingClientRect().width));

        filler.remove();
        wrapper.style.width = '400px';
        assertEquals(
            Math.round(locationIcon.getBoundingClientRect().width),
            constrainedShortWidth);
        wrapper.remove();
      });

  test('Accessibility state properties', async function() {
    locationIcon.state = {
      icon: {handleId: 10n},
      securityLevel: 0,
      text: '',
      tooltip: '',
      isClickable: true,
      isTextDangerous: false,
      isVisible: true,
      isContextMenuVisible: false,
      accessibilityState: {
        role: SecurityChipRole.kImage,
        label: 'Search icon',
        description: 'Context description',
      },
    };
    await microtasksFinished();

    const innerButton = locationIcon.$.button.$.button;
    assertEquals('img', innerButton.getAttribute('role'));
    assertEquals('Search icon', innerButton.getAttribute('aria-label'));
    assertEquals(
        'Context description', innerButton.getAttribute('aria-description'));

    // Verify the default button role updates correctly.
    locationIcon.state = Object.assign({}, locationIcon.state, {
      accessibilityState: {
        role: SecurityChipRole.kButton,
        label: 'A label',
        description: 'A description',
      },
    });
    await microtasksFinished();
    assertEquals('button', innerButton.getAttribute('role'));
  });

  test('Help bubble highlight is forwarded to the chip', async function() {
    const chip = locationIcon.$.button;
    assertFalse(chip.classList.contains('help-anchor-highlight'));

    locationIcon.hasHelpBubble = true;
    await microtasksFinished();
    assertTrue(chip.classList.contains('help-anchor-highlight'));

    locationIcon.hasHelpBubble = false;
    await microtasksFinished();
    assertFalse(chip.classList.contains('help-anchor-highlight'));
  });

  test(
      'IPH pulse paints the pressed color over the attention color',
      async function() {
        const PRESSED_COLOR = 'rgb(1, 2, 3)';
        const DANGEROUS_PRESSED_COLOR = 'rgb(4, 5, 6)';
        const ATTENTION_COLOR = 'rgb(7, 8, 9)';
        const rootStyle = document.documentElement.style;
        rootStyle.setProperty('--color-omnibox-icon-pressed', PRESSED_COLOR);
        rootStyle.setProperty(
            '--color-omnibox-security-chip-ink-drop-ripple',
            DANGEROUS_PRESSED_COLOR);
        rootStyle.setProperty(
            '--color-button-feature-attention-highlight', ATTENTION_COLOR);

        const setState =
            async (isClickable: boolean, isTextDangerous: boolean) => {
          locationIcon.state = {
            icon: {handleId: 0n},
            securityLevel: 0,
            text: isTextDangerous ? 'Dangerous' : '',
            tooltip: '',
            isClickable,
            isTextDangerous,
            isVisible: true,
            isContextMenuVisible: false,
            accessibilityState: {
              role: SecurityChipRole.kButton,
              label: '',
              description: '',
            },
          };
          await microtasksFinished();
        };
        const visualTarget = locationIcon.$.button.$.background;
        const getPulseStyle = () =>
            window.getComputedStyle(visualTarget, '::before');

        locationIcon.hasHelpBubble = true;
        const pressedGradient = (color: string) => `linear-gradient(${color})`;

        const prefersReducedMotion =
            window.matchMedia('(prefers-reduced-motion: reduce)').matches;
        await setState(/*isClickable=*/ true, /*isTextDangerous=*/ false);
        assertEquals(
            prefersReducedMotion ? 'none' : 'pulse',
            getPulseStyle().animationName);
        assertEquals(ATTENTION_COLOR, getPulseStyle().backgroundColor);
        assertEquals(
            pressedGradient(PRESSED_COLOR), getPulseStyle().backgroundImage);

        // The pulse already paints the pressed color, so the chip's own pressed
        // layer stays hidden during the IPH (e.g. while the anchor is
        // highlighted).
        locationIcon.$.button.toggleAttribute('is-menu-open', true);
        assertEquals(
            '0', window.getComputedStyle(visualTarget, '::after').opacity);
        locationIcon.$.button.toggleAttribute('is-menu-open', false);

        await setState(/*isClickable=*/ true, /*isTextDangerous=*/ true);
        assertEquals(
            pressedGradient(DANGEROUS_PRESSED_COLOR),
            getPulseStyle().backgroundImage);

        // Like the pressed layer, there is no pressed color when the icon is
        // not clickable.
        await setState(/*isClickable=*/ false, /*isTextDangerous=*/ false);
        assertEquals(
            pressedGradient('rgba(0, 0, 0, 0)'),
            getPulseStyle().backgroundImage);
      });

  test('RespectsReducedMotionAndAnimationTracker', async function() {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    assertEquals(!prefersReducedMotion, AnimationTracker.showAnimations);

    IconTable.getInstance().applyUpdates([{
      handleId: 10n,
      iconUrlOrName: 'webui-toolbar:page_info_custom',
      iconType: IconType.kIconSet,
      color: null,
    }]);

    const flushUpdates = async () => {
      while (!(await locationIcon.updateComplete)) {
      }
    };

    const mockTimer = new MockTimer();
    mockTimer.install();
    try {
      locationIcon.state = {
        icon: {handleId: 10n},
        securityLevel: 2,  // kSecure
        text: 'Secure',
        tooltip: '',
        isClickable: true,
        isTextDangerous: false,
        isVisible: true,
        isContextMenuVisible: true,
        accessibilityState:
            {role: SecurityChipRole.kButton, label: '', description: ''},
      };
      await flushUpdates();

      // `#text` relies on `toolbar-chip-button`'s `::slotted(*)`
      // reduced-motion rule (`toolbar_chip_button.css`) to suppress its 150ms
      // transition.
      const textEl =
          locationIcon.shadowRoot.querySelector<HTMLElement>('#text')!;
      const textStyle = window.getComputedStyle(textEl);
      if (prefersReducedMotion) {
        assertEquals('none', textStyle.transitionProperty);
        assertEquals('0s', textStyle.transitionDuration);
        assertFalse(locationIcon.hasAttribute('glow-up-active'));
        assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));
        assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));
      } else {
        assertEquals(
            'width, opacity, margin-inline-start, padding-inline-end',
            textStyle.transitionProperty);
        assertEquals(
            '0.15s, 0.15s, 0.15s, 0.15s', textStyle.transitionDuration);
        assertTrue(locationIcon.hasAttribute('glow-up-active'));
        const crIcon =
            locationIcon.shadowRoot.querySelector<CrIconElement>('cr-icon');
        assertTrue(!!crIcon);
        assertEquals('webui-toolbar:info_glow_up_forward', crIcon.icon);
      }

      // Closing after disabling AnimationTracker clears any active glow-up
      // immediately without playing a reverse animation.
      AnimationTracker.showAnimations = false;
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: false,
      };
      await flushUpdates();
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));
      assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));

      // Disabling animations via AnimationTracker suppresses SMIL glow-up on
      // open.
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: true,
      };
      await flushUpdates();
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));
      assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));

      // Re-enabling showAnimations while an un-animated menu is already open
      // must neither trigger a mid-open glow-up on unrelated updates nor play a
      // closing glow-up when that menu closes.
      AnimationTracker.showAnimations = true;
      locationIcon.trackedHighlighted = true;
      locationIcon.state = {
        ...locationIcon.state,
        tooltip: 'Updated while open',
      };
      await flushUpdates();
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));

      locationIcon.trackedHighlighted = false;
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: false,
      };
      await flushUpdates();
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));

      // Opening and closing with showAnimations = true plays both forward and
      // reverse glow-up even when prefers-reduced-motion: reduce is active.
      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: true,
      };
      await flushUpdates();
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      let crIcon =
          locationIcon.shadowRoot.querySelector<CrIconElement>('cr-icon');
      assertTrue(!!crIcon);
      assertEquals('webui-toolbar:info_glow_up_forward', crIcon.icon);

      // Advance past the 150ms open timer so isAnimating_ clears while the
      // menu remains open, isolating the closing glow-up path.
      mockTimer.tick(150);
      await flushUpdates();
      assertTrue(locationIcon.hasAttribute('glow-up-active'));

      locationIcon.state = {
        ...locationIcon.state,
        isContextMenuVisible: false,
      };
      await flushUpdates();
      assertTrue(locationIcon.hasAttribute('glow-up-active'));
      crIcon = locationIcon.shadowRoot.querySelector<CrIconElement>('cr-icon');
      assertTrue(!!crIcon);
      assertEquals('webui-toolbar:info_glow_up_reverse', crIcon.icon);

      mockTimer.tick(150);
      await flushUpdates();
      assertFalse(locationIcon.hasAttribute('glow-up-active'));
      assertEquals(null, locationIcon.shadowRoot.querySelector('cr-icon'));
      assertTrue(!!locationIcon.shadowRoot.querySelector('icon-from-table'));
    } finally {
      mockTimer.uninstall();
    }
  });
});
