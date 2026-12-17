// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {isMac} from 'chrome://resources/js/platform.js';
import type {TrackedElementVisibilityChangedEvent} from 'chrome://resources/js/tracked_element/tracked_element_manager.js';
import {MenuSourceType} from 'chrome://resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, ContextMenuType, getClickSourceType, getContextMenuSourceType, HighlightTracker, isMacContextClick, isPrimaryClick, PressHandler, ToolbarChipButtonElement, TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT, TrackedElementManager} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {MediaButtonElement, OverflowButtonElement, SplitTabsButtonElement} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';

const BUTTON_LEFT = 0;
const BUTTON_MIDDLE = 1;
const BUTTON_RIGHT = 2;

suite('ToolbarButtonTest', function() {
  test('IsMacContextClick', function() {
    assertFalse(isMacContextClick(
        new PointerEvent('pointerdown', {button: BUTTON_LEFT})));
    assertFalse(isMacContextClick(new PointerEvent(
        'pointerdown', {button: BUTTON_MIDDLE, ctrlKey: true})));
    assertFalse(isMacContextClick(new PointerEvent(
        'pointerdown', {button: BUTTON_RIGHT, ctrlKey: true})));
    assertEquals(
        isMac,
        isMacContextClick(new PointerEvent(
            'pointerdown', {button: BUTTON_LEFT, ctrlKey: true})));
  });

  test('IsPrimaryClick', function() {
    assertTrue(
        isPrimaryClick(new PointerEvent('pointerdown', {button: BUTTON_LEFT})));
    assertFalse(isPrimaryClick(
        new PointerEvent('pointerdown', {button: BUTTON_MIDDLE})));
    assertFalse(isPrimaryClick(
        new PointerEvent('pointerdown', {button: BUTTON_RIGHT})));
    assertEquals(
        !isMac,
        isPrimaryClick(new PointerEvent(
            'pointerdown', {button: BUTTON_LEFT, ctrlKey: true})));
  });

  test('GetClickSourceType', function() {
    // TouchEvent -> kTouch
    if (typeof TouchEvent !== 'undefined') {
      assertEquals(
          MenuSourceType.kTouch,
          getClickSourceType(new TouchEvent('touchstart')));
    }

    // PointerEvent touch -> kTouch (including pointerdown/pointerup detail 0)
    assertEquals(
        MenuSourceType.kTouch,
        getClickSourceType(new PointerEvent(
            'pointerdown', {pointerType: 'touch', detail: 0})));
    assertEquals(
        MenuSourceType.kTouch,
        getClickSourceType(new PointerEvent('click', {pointerType: 'touch'})));

    // PointerEvent pen -> kTouch (including pointerdown/pointerup detail 0)
    assertEquals(
        MenuSourceType.kTouch,
        getClickSourceType(
            new PointerEvent('pointerdown', {pointerType: 'pen', detail: 0})));
    assertEquals(
        MenuSourceType.kTouch,
        getClickSourceType(new PointerEvent('click', {pointerType: 'pen'})));

    // PointerEvent mouse -> kMouse (even when detail == 0 per W3C Pointer
    // Events on pointerdown/pointerup)
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(new PointerEvent(
            'pointerdown', {pointerType: 'mouse', detail: 0})));
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(
            new PointerEvent('pointerup', {pointerType: 'mouse', detail: 0})));
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(
            new PointerEvent('click', {pointerType: 'mouse', detail: 1})));
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(
            new PointerEvent('click', {pointerType: 'mouse', detail: 0})));

    // Keyboard-synthesized click on <cr-icon-button> / <button>: PointerEvent
    // with empty pointerType or plain MouseEvent with detail == 0 -> kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getClickSourceType(
            new PointerEvent('click', {pointerType: '', detail: 0})));
    assertEquals(
        MenuSourceType.kKeyboard,
        getClickSourceType(new MouseEvent('click', {detail: 0})));

    // MouseEvent non-keyboard -> kMouse
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(new MouseEvent('click', {detail: 1})));
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(new MouseEvent('pointerdown', {detail: 0})));

    // Physical pointer events natively have detail == 0 -> kMouse
    for (const type of ['pointerdown', 'pointerup', 'pointermove']) {
      assertEquals(
          MenuSourceType.kMouse,
          getClickSourceType(
              new PointerEvent(type, {pointerType: 'mouse', detail: 0})));
    }

    // Non-activation MouseEvent, detail == 0 -> kMouse
    assertEquals(
        MenuSourceType.kMouse,
        getClickSourceType(new MouseEvent('mousemove', {detail: 0})));

    // KeyboardEvent -> kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getClickSourceType(new KeyboardEvent('keydown', {key: 'ArrowDown'})));
  });

  test('GetContextMenuSourceType', function() {
    // PointerEvent touch -> kTouch
    assertEquals(
        MenuSourceType.kTouch,
        getContextMenuSourceType(
            new PointerEvent('contextmenu', {pointerType: 'touch'})));

    // PointerEvent pen -> kTouch
    assertEquals(
        MenuSourceType.kTouch,
        getContextMenuSourceType(
            new PointerEvent('contextmenu', {pointerType: 'pen'})));

    // PointerEvent mouse right-click (Blink leaves detail == 0) -> kMouse
    assertEquals(
        MenuSourceType.kMouse,
        getContextMenuSourceType(new PointerEvent(
            'contextmenu',
            {pointerType: 'mouse', button: BUTTON_RIGHT, detail: 0})));

    // PointerEvent Mac Ctrl+LeftClick -> kMouse
    assertEquals(
        MenuSourceType.kMouse,
        getContextMenuSourceType(new PointerEvent('contextmenu', {
          pointerType: 'mouse',
          button: BUTTON_LEFT,
          ctrlKey: true,
          detail: 0,
        })));

    // PointerEvent from keyboard (Menu key / Shift+F10), no button ->
    // kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getContextMenuSourceType(new PointerEvent(
            'contextmenu', {pointerType: 'mouse', button: -1, detail: 0})));

    // MouseEvent left button, detail == 0 -> kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getContextMenuSourceType(
            new MouseEvent('contextmenu', {button: BUTTON_LEFT, detail: 0})));

    // MouseEvent left button, detail > 0, not ctrl -> kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getContextMenuSourceType(
            new MouseEvent('contextmenu', {button: BUTTON_LEFT, detail: 1})));

    // MouseEvent left button, detail > 0, ctrl -> kMouse (Mac Ctrl+Click)
    assertEquals(
        MenuSourceType.kMouse,
        getContextMenuSourceType(new MouseEvent(
            'contextmenu', {button: BUTTON_LEFT, detail: 1, ctrlKey: true})));

    // MouseEvent right button -> kMouse
    assertEquals(
        MenuSourceType.kMouse,
        getContextMenuSourceType(
            new MouseEvent('contextmenu', {button: BUTTON_RIGHT})));

    // KeyboardEvent -> kKeyboard
    assertEquals(
        MenuSourceType.kKeyboard,
        getContextMenuSourceType(
            new KeyboardEvent('keydown', {key: 'ArrowDown'})));
  });

  suite('HighlightTracker', function() {
    const leftMouseDown = new PointerEvent(
        'pointerdown', {button: BUTTON_LEFT, pointerType: 'mouse'});
    const mouseClick = new PointerEvent('click', {pointerType: 'mouse'});

    // Returns a tracker whose bubble is open.
    function createHighlightedTracker(): HighlightTracker {
      const tracker = new HighlightTracker();
      tracker.onHighlightChanged(true);
      return tracker;
    }

    // Simulates a click whose pointerdown is `down`, and returns whether the
    // click was skipped.
    function clickSkipped(
        tracker: HighlightTracker, down: PointerEvent,
        click: PointerEvent = mouseClick): boolean {
      tracker.onPointerdown(down);
      return tracker.shouldSkipClick(click);
    }

    test('NonPrimaryButtonNotSkipped', function() {
      assertFalse(clickSkipped(
          createHighlightedTracker(),
          new PointerEvent(
              'pointerdown', {button: BUTTON_MIDDLE, pointerType: 'mouse'})));
      assertFalse(clickSkipped(
          createHighlightedTracker(),
          new PointerEvent(
              'pointerdown', {button: BUTTON_RIGHT, pointerType: 'mouse'})));
      assertEquals(
          !isMac,
          clickSkipped(
              createHighlightedTracker(),
              new PointerEvent(
                  'pointerdown',
                  {button: BUTTON_LEFT, ctrlKey: true, pointerType: 'mouse'})));
    });

    test('KeyboardNotSkipped', function() {
      // Empty pointerType on pointerdown (e.g. keyboard).
      assertFalse(clickSkipped(
          createHighlightedTracker(),
          new PointerEvent(
              'pointerdown', {button: BUTTON_LEFT, pointerType: ''})));
      // Keyboard click, even after a pointerdown that dismissed the bubble.
      assertFalse(clickSkipped(
          createHighlightedTracker(), leftMouseDown,
          new PointerEvent('click', {pointerType: ''})));
    });

    test('SkippedWhenBubbleOpen', function() {
      const tracker = createHighlightedTracker();
      assertTrue(clickSkipped(tracker, leftMouseDown));
      // Only the one click following the pointerdown is skipped.
      assertFalse(tracker.shouldSkipClick(mouseClick));
    });

    test('NotSkippedWhenBubbleClosed', function() {
      assertFalse(clickSkipped(new HighlightTracker(), leftMouseDown));

      // Bubble closed more than 100ms ago.
      const tracker = new HighlightTracker();
      tracker.lastUnhighlightedTime = performance.now() - 200;
      assertFalse(clickSkipped(tracker, leftMouseDown));
    });

    test('SkippedWhenBubbleRecentlyClosed', function() {
      // The highlight may be removed before the pointerdown that dismissed the
      // bubble arrives.
      const tracker = createHighlightedTracker();
      tracker.onHighlightChanged(false);
      assertTrue(clickSkipped(tracker, leftMouseDown));
    });

    test('RightButtonTracker', function() {
      const rightMouseDown = new PointerEvent(
          'pointerdown', {button: BUTTON_RIGHT, pointerType: 'mouse'});
      const mouseContextmenu = new PointerEvent(
          'contextmenu', {button: BUTTON_RIGHT, pointerType: 'mouse'});

      function createHighlightedRightTracker(): HighlightTracker {
        const tracker = new HighlightTracker(BUTTON_RIGHT);
        tracker.onHighlightChanged(true);
        return tracker;
      }

      // Right presses while the menu is open or just closed are skipped.
      assertTrue(clickSkipped(
          createHighlightedRightTracker(), rightMouseDown, mouseContextmenu));
      const recentlyClosed = createHighlightedRightTracker();
      recentlyClosed.onHighlightChanged(false);
      assertTrue(
          clickSkipped(recentlyClosed, rightMouseDown, mouseContextmenu));

      // Left presses are ignored by a right button tracker.
      assertFalse(clickSkipped(
          createHighlightedRightTracker(), leftMouseDown, mouseContextmenu));

      // Not skipped when the menu closed long ago.
      const closedLongAgo = new HighlightTracker(BUTTON_RIGHT);
      closedLongAgo.lastUnhighlightedTime = performance.now() - 200;
      assertFalse(
          clickSkipped(closedLongAgo, rightMouseDown, mouseContextmenu));

      // Keyboard-initiated context menus are never skipped.
      assertFalse(clickSkipped(
          createHighlightedRightTracker(), rightMouseDown,
          new PointerEvent('contextmenu', {pointerType: ''})));
    });
  });

  const TARGET_SIZE = 100;
  const TARGET_MIDDLE = TARGET_SIZE / 2;

  // Creates a mock HTMLElement with a predefined bounding client rect, and adds
  // it to the document, since PressHandler ignores presses on disconnected
  // elements. This is used to test click coordinates and check if they are
  // within bounds.
  function createMockTarget(): HTMLElement {
    const target = document.createElement('div');
    target.getBoundingClientRect = () => {
      return {
        x: 0,
        y: 0,
        width: TARGET_SIZE,
        height: TARGET_SIZE,
        top: 0,
        right: TARGET_SIZE,
        bottom: TARGET_SIZE,
        left: 0,
        toJSON: () => {},
      };
    };
    document.body.appendChild(target);
    return target;
  }

  // Dispatches a PointerEvent (pointerdown or pointerup) targeting the mock
  // element with coordinates pointing to its center, unless `clientY` is
  // specified.
  function dispatchPointerEvent(
      handler: PressHandler, eventType: 'pointerdown'|'pointerup',
      target: HTMLElement, pointerId: number, ctrlKey: boolean = false,
      clientY: number = TARGET_MIDDLE, pointerType: string = '',
      button: number = BUTTON_LEFT) {
    const event = new PointerEvent(eventType, {
      bubbles: true,
      cancelable: true,
      pointerId,
      pointerType,
      button,
      ctrlKey,
      clientX: TARGET_MIDDLE,
      clientY,
    });
    Object.defineProperty(
        event, 'currentTarget', {value: target, writable: false});
    if (eventType === 'pointerdown') {
      handler.onPointerdown(event);
    } else {
      handler.onPointerup(event);
    }
  }

  let shortPressCount: number;
  let longPressCount: number;
  let canLongPress: boolean;
  let handler: PressHandler;
  let target: HTMLElement;

  setup(() => {
    shortPressCount = 0;
    longPressCount = 0;
    canLongPress = true;
    handler = new PressHandler(
        (_source) => {
          longPressCount++;
        },
        (_e) => {
          shortPressCount++;
        },
        () => canLongPress);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    target = createMockTarget();
  });

  function simulateClick(pointerId: number = 1) {
    dispatchPointerEvent(handler, 'pointerdown', target, pointerId);
    dispatchPointerEvent(handler, 'pointerup', target, pointerId);
  }

  // Tests a standard mouse click where pointer capture is successful.
  // The click should successfully trigger the short press callback.
  test('PressHandlerNormalClick', function() {
    let hasCapture = false;
    target.setPointerCapture = (_id) => {
      hasCapture = true;
    };
    target.hasPointerCapture = (_id) => hasCapture;

    simulateClick();

    assertEquals(1, shortPressCount);
    assertEquals(0, longPressCount);
  });

  // Tests synthetic mouse clicks from screen readers where pointer capture
  // fails (e.g. because there's no physical pointer to capture).
  // The press handler should detect the capture failure on pointerdown
  // and still trigger the short press on pointerup.
  test('PressHandlerScreenReaderSyntheticClick', function() {
    target.setPointerCapture = (_id) => {};
    target.hasPointerCapture = (_id) => false;

    simulateClick();

    assertEquals(1, shortPressCount);
    assertEquals(0, longPressCount);
  });

  // Tests the case where pointer capture is successfully acquired but later
  // lost before the pointerup event occurs (e.g. by another element capturing).
  // In this case, the short press callback should NOT trigger.
  test('PressHandlerClickWithoutCapture', function() {
    let hasCapture = false;
    target.setPointerCapture = (_id) => {
      hasCapture = true;
    };
    target.hasPointerCapture = (_id) => hasCapture;

    dispatchPointerEvent(handler, 'pointerdown', target, 1);
    hasCapture = false;  // Lose capture
    dispatchPointerEvent(handler, 'pointerup', target, 1);

    assertEquals(0, shortPressCount);
    assertEquals(0, longPressCount);
  });

  // Tests that on Mac, a Ctrl+LeftClick bypasses pointer capture and standard
  // short press logic, delegating to the native contextmenu event instead.
  test('PressHandlerMacCtrlLeftClick', function() {
    if (!isMac) {
      return;
    }

    let hasCapture = false;
    target.setPointerCapture = (_id) => {
      hasCapture = true;
    };
    target.hasPointerCapture = (_id) => hasCapture;

    dispatchPointerEvent(handler, 'pointerdown', target, 1, /*ctrlKey=*/ true);

    // On Mac, pointer capture should be bypassed.
    assertFalse(hasCapture);

    // Simulate the native contextmenu event that fires immediately after.
    const contextMenuEvent = new PointerEvent('contextmenu', {
      bubbles: true,
      cancelable: true,
      button: BUTTON_LEFT,
      ctrlKey: true,
      clientX: TARGET_MIDDLE,
      clientY: TARGET_MIDDLE,
    });
    Object.defineProperty(
        contextMenuEvent, 'currentTarget', {value: target, writable: false});
    handler.onContextmenu(contextMenuEvent);

    // Long press should be triggered by contextmenu.
    assertEquals(0, shortPressCount);
    assertEquals(1, longPressCount);

    dispatchPointerEvent(handler, 'pointerup', target, 1, /*ctrlKey=*/ true);

    // Short press should NOT be triggered.
    assertEquals(0, shortPressCount);
    assertEquals(1, longPressCount);
  });

  // Tests that on non-Mac platforms, a Ctrl+LeftClick is treated as a normal
  // click that captures the pointer and triggers a short press (e.g., Hard
  // Reload for reload button).
  test('PressHandlerNonMacCtrlLeftClick', function() {
    if (isMac) {
      return;
    }

    let hasCapture = false;
    target.setPointerCapture = (_id) => {
      hasCapture = true;
    };
    target.hasPointerCapture = (_id) => hasCapture;

    dispatchPointerEvent(handler, 'pointerdown', target, 1, /*ctrlKey=*/ true);

    // On non-Mac, it should be captured normally.
    assertTrue(hasCapture);

    dispatchPointerEvent(handler, 'pointerup', target, 1, /*ctrlKey=*/ true);

    // Short press should be triggered.
    assertEquals(1, shortPressCount);
    assertEquals(0, longPressCount);
  });

  // Tests that a right-click that dismisses the context menu doesn't reopen it,
  // as can happen on Windows, where the dismissing press is reposted.
  test('PressHandlerContextMenuNotReopened', function() {
    target.setPointerCapture = (_id) => {};
    target.hasPointerCapture = (_id) => false;

    function rightClick(pointerType: string = 'mouse') {
      const pointerdown = new PointerEvent('pointerdown', {
        bubbles: true,
        cancelable: true,
        pointerId: 1,
        pointerType: 'mouse',
        button: 2,
        clientX: TARGET_MIDDLE,
        clientY: TARGET_MIDDLE,
      });
      Object.defineProperty(
          pointerdown, 'currentTarget', {value: target, writable: false});
      handler.onPointerdown(pointerdown);
      const contextmenu = new PointerEvent('contextmenu', {
        bubbles: true,
        cancelable: true,
        pointerType,
        button: 2,
        clientX: TARGET_MIDDLE,
        clientY: TARGET_MIDDLE,
      });
      handler.onContextmenu(contextmenu);
      // The native context menu should always be suppressed.
      assertTrue(contextmenu.defaultPrevented);
    }

    // When the context menu isn't showing, a right-click opens it.
    rightClick();
    assertEquals(1, longPressCount);

    // A right-click while the context menu is showing doesn't reopen it.
    handler.onContextMenuVisibilityChanged(true);
    rightClick();
    assertEquals(1, longPressCount);

    // Nor does a right-click arriving just after the menu closed, as the
    // closing state may arrive before the dismissing right-click.
    handler.onContextMenuVisibilityChanged(false);
    rightClick();
    assertEquals(1, longPressCount);

    // Keyboard-initiated context menus are never skipped.
    handler.onContextMenuVisibilityChanged(true);
    rightClick(/*pointerType=*/ '');
    assertEquals(2, longPressCount);

    assertEquals(0, shortPressCount);
  });

  test('PressHandlerIgnoresSideButtons', function() {
    let hasCapture = false;
    target.setPointerCapture = (_id) => {
      hasCapture = true;
    };
    target.hasPointerCapture = (_id) => hasCapture;

    for (const sideButton of [3, 4]) {
      dispatchPointerEvent(
          handler, 'pointerdown', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
          'mouse', sideButton);
      assertFalse(hasCapture);
      dispatchPointerEvent(
          handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
          'mouse', sideButton);
      assertEquals(0, shortPressCount);
      assertEquals(0, longPressCount);
    }
  });

  suite('LongPress', function() {
    const LONG_PRESS_MS = PressHandler.LONG_PRESS_TIMER_THRESHOLD_MS;
    const DRAG_DISTANCE_PX = PressHandler.DRAG_THRESHOLD_PX + 1;

    let mockTimer: MockTimer;

    // Mocks pointer capture on `element`. Synthetic events have no active
    // pointer to capture, so the real methods can't be used.
    function mockPointerCapture(element: HTMLElement) {
      let hasCapture = false;
      element.setPointerCapture = (_id) => {
        hasCapture = true;
      };
      element.releasePointerCapture = (_id) => {
        hasCapture = false;
      };
      element.hasPointerCapture = (_id) => hasCapture;
    }

    setup(() => {
      mockTimer = new MockTimer();
      mockTimer.install();
      mockPointerCapture(target);
    });

    teardown(() => {
      mockTimer.uninstall();
    });

    function dragDown(clientY: number = TARGET_MIDDLE + DRAG_DISTANCE_PX) {
      target.dispatchEvent(new PointerEvent('pointermove', {
        pointerId: 1,
        clientX: TARGET_MIDDLE,
        clientY,
      }));
    }

    test('Timer', function() {
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS - 1);
      assertEquals(0, longPressCount);
      mockTimer.tick(1);
      assertEquals(1, longPressCount);

      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(0, shortPressCount);
      assertEquals(1, longPressCount);
    });

    test('Drag', function() {
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      dragDown();
      assertEquals(1, longPressCount);

      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(0, shortPressCount);
      assertEquals(1, longPressCount);

      // The timer should have been stopped.
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(1, longPressCount);
    });

    // If long presses aren't allowed when the timer fires, the press should be
    // treated as a short press on release.
    test('TimerNotAllowed', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(0, longPressCount);

      // Once the timer has fired, dragging should not trigger a long press,
      // even if long presses are now allowed.
      canLongPress = true;
      dragDown();
      assertEquals(0, longPressCount);

      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // If long presses aren't allowed when dragging, the press should be treated
    // as a short press on release.
    test('DragNotAllowed', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      dragDown();
      assertEquals(0, longPressCount);

      // Once a drag has been detected, the timer should not trigger a long
      // press, even if long presses are now allowed.
      canLongPress = true;
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(0, longPressCount);

      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // Whether long presses are allowed should be checked when the timer fires,
    // not when the pointer is pressed.
    test('AllowedChangesDuringPress', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      canLongPress = true;
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(1, longPressCount);
      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(0, shortPressCount);

      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      canLongPress = false;
      mockTimer.tick(LONG_PRESS_MS);
      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
      assertEquals(1, longPressCount);
    });

    // A press that couldn't become a long press should be fully reset on
    // release, so subsequent presses work normally.
    test('NotAllowedThenAllowed', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);

      canLongPress = true;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(1, longPressCount);
      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
    });

    // A press that couldn't become a long press should do nothing if released
    // outside the target.
    test('NotAllowedReleasedOutside', function() {
      canLongPress = false;
      const outsideY = TARGET_SIZE + DRAG_DISTANCE_PX;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      dragDown(outsideY);
      dispatchPointerEvent(
          handler, 'pointerup', target, 1, /*ctrlKey=*/ false, outsideY);
      assertEquals(0, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // A press that couldn't become a long press should do nothing if
    // cancelled, and subsequent presses should work normally.
    test('NotAllowedCancelled', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      handler.onPointercancel(
          new PointerEvent('pointercancel', {pointerId: 1}));
      assertEquals(0, shortPressCount);
      assertEquals(0, longPressCount);

      simulateClick();
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // Matching Views, touch and pen presses that are held long enough to be
    // long presses should never result in short presses, even if long presses
    // aren't allowed.
    for (const pointerType of ['touch', 'pen']) {
      test(`TimerNotAllowed_${pointerType}`, function() {
        canLongPress = false;
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, pointerType);
        mockTimer.tick(LONG_PRESS_MS);
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            pointerType);
        assertEquals(0, shortPressCount);
        assertEquals(0, longPressCount);

        // Subsequent presses should work normally.
        simulateClick();
        assertEquals(1, shortPressCount);
      });

      test(`DragNotAllowed_${pointerType}`, function() {
        canLongPress = false;
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, pointerType);
        dragDown();
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            pointerType);
        assertEquals(0, shortPressCount);
        assertEquals(0, longPressCount);
      });

      test(`TimerAllowed_${pointerType}`, function() {
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, pointerType);
        mockTimer.tick(LONG_PRESS_MS);
        assertEquals(1, longPressCount);
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            pointerType);
        assertEquals(0, shortPressCount);
      });

      // Short touch and pen presses should still work.
      test(`ShortPress_${pointerType}`, function() {
        canLongPress = false;
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, pointerType);
        mockTimer.tick(LONG_PRESS_MS - 1);
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            pointerType);
        assertEquals(1, shortPressCount);
        assertEquals(0, longPressCount);
      });
    }

    test('ContextmenuAllowed', function() {
      const contextMenuEvent = new PointerEvent('contextmenu', {
        bubbles: true,
        cancelable: true,
        button: BUTTON_RIGHT,
        clientX: TARGET_MIDDLE,
        clientY: TARGET_MIDDLE,
      });
      handler.onContextmenu(contextMenuEvent);
      assertTrue(contextMenuEvent.defaultPrevented);
      assertEquals(1, longPressCount);
    });

    test('ContextmenuNotAllowed', function() {
      canLongPress = false;
      const contextMenuEvent = new PointerEvent('contextmenu', {
        bubbles: true,
        cancelable: true,
        button: BUTTON_RIGHT,
        clientX: TARGET_MIDDLE,
        clientY: TARGET_MIDDLE,
      });
      handler.onContextmenu(contextMenuEvent);
      // The native context menu should still be suppressed.
      assertTrue(contextMenuEvent.defaultPrevented);
      assertEquals(0, longPressCount);
    });

    // Replaces `target` with a new element, as happens when a conditionally
    // rendered button is hidden and then shown again.
    function replaceTarget() {
      target.remove();
      target = createMockTarget();
      mockPointerCapture(target);
    }

    // If the target is removed mid-press, the press ends without a pointerup
    // or pointercancel event. The timer firing should not trigger a long
    // press, and subsequent presses should work normally.
    test('RemovedDuringPress', function() {
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      replaceTarget();
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(0, longPressCount);

      simulateClick();
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);

      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      assertEquals(1, shortPressCount);
      assertEquals(1, longPressCount);
    });

    // Same as above, but the target is removed after the long press timer
    // fires, when long presses aren't allowed, so the timer can't clear the
    // stale press.
    test('NotAllowedRemovedAfterTimer', function() {
      canLongPress = false;
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      mockTimer.tick(LONG_PRESS_MS);
      replaceTarget();

      simulateClick();
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // If the target loses pointer capture mid-press, without being removed,
    // neither dragging nor the timer should trigger a long press, and
    // releasing the pointer should not trigger a short press.
    test('CaptureLostDuringPress', function() {
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      target.releasePointerCapture(1);
      dragDown();
      mockTimer.tick(LONG_PRESS_MS);
      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(0, shortPressCount);
      assertEquals(0, longPressCount);

      simulateClick();
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    // Presses by other pointers should be ignored while a press is active.
    test('SecondaryPointerIgnored', function() {
      dispatchPointerEvent(handler, 'pointerdown', target, 1);
      dispatchPointerEvent(handler, 'pointerdown', target, 2);
      dispatchPointerEvent(handler, 'pointerup', target, 2);
      assertEquals(0, shortPressCount);

      dispatchPointerEvent(handler, 'pointerup', target, 1);
      assertEquals(1, shortPressCount);
      assertEquals(0, longPressCount);
    });

    test('SideButtonsDoNotStartLongPressTimer', function() {
      for (const sideButton of [3, 4]) {
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, /*pointerType=*/ '', sideButton);
        mockTimer.tick(LONG_PRESS_MS);
        dragDown();
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            /*pointerType=*/ '', sideButton);
        assertEquals(0, longPressCount);
        assertEquals(0, shortPressCount);
      }
    });

    test('ChordedSideButtonPointerupResetsState', function() {
      for (const sideButton of [3, 4]) {
        dispatchPointerEvent(
            handler, 'pointerdown', target, 1, /*ctrlKey=*/ false,
            TARGET_MIDDLE, 'mouse', BUTTON_LEFT);
        dispatchPointerEvent(
            handler, 'pointerup', target, 1, /*ctrlKey=*/ false, TARGET_MIDDLE,
            'mouse', sideButton);
        assertEquals(0, shortPressCount);
        assertEquals(0, longPressCount);

        // Both the long-press timer and pointermove listener should be cleared.
        mockTimer.tick(LONG_PRESS_MS);
        dragDown();
        assertEquals(0, longPressCount);
      }
    });
  });
});

suite('MediaButton', function() {
  let mediaButton: MediaButtonElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    mediaButton = document.createElement('media-button');
    document.body.appendChild(mediaButton);
    await microtasksFinished();
  });

  test('AriaHasPopupIsDialog', () => {
    assertTrue(!!mediaButton.shadowRoot);
    assertEquals(
        'dialog', mediaButton.$.button.$.button.getAttribute('aria-haspopup'));
  });

  // Like native MediaToolbarButtonView, the accessible name comes from the
  // tooltip, with no description repeating it. Like native
  // Button::OnTooltipTextChanged(), the name stays while an IPH clears the
  // tooltip.
  test('NameFromTooltipWithoutDescription', async () => {
    const innerButton = mediaButton.$.button.$.button;
    const tooltip = innerButton.title;
    assertTrue(tooltip.length > 0);
    assertEquals(tooltip, innerButton.getAttribute('aria-label'));
    assertEquals('', innerButton.getAttribute('aria-description'));

    mediaButton.hasHelpBubble = true;
    await microtasksFinished();
    assertEquals('', innerButton.title);
    assertEquals(tooltip, innerButton.getAttribute('aria-label'));
    assertFalse(innerButton.hasAttribute('aria-description'));
  });

  test('RespectsReducedMotion', async () => {
    const prefersReducedMotion =
        window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    const backForward = document.createElement('back-forward-button');
    const reloadButton = document.createElement('reload-button');
    const overflowButton = document.createElement('overflow-button');
    const batterySaver = document.createElement('battery-saver-button');
    const homeButton = document.createElement('home-button');
    const splitTabs = document.createElement('split-tabs-button');
    const perfButton =
        document.createElement('performance-intervention-button');
    const extraButtons = [
      backForward,
      reloadButton,
      overflowButton,
      batterySaver,
      homeButton,
      splitTabs,
      perfButton,
    ];
    const buttons = [mediaButton, ...extraButtons];
    for (const el of extraButtons) {
      document.body.appendChild(el);
    }
    try {
      await microtasksFinished();

      for (const host of buttons) {
        // toolbar-chip-button turns off its highlight fades under reduced
        // motion.
        const chip = host.shadowRoot.querySelector('toolbar-chip-button')!;
        assertEquals(
            prefersReducedMotion ? '0s' : '0.25s',
            window.getComputedStyle(chip.$.background, '::before')
                .transitionDuration);
        assertEquals(
            prefersReducedMotion ? '0s' : '0.3s',
            window.getComputedStyle(chip.$.background, '::after')
                .transitionDuration);
      }
    } finally {
      for (const el of extraButtons) {
        el.remove();
      }
    }
  });
});

suite('SplitTabsButton', function() {
  let splitTabsButton: SplitTabsButtonElement;
  let browserProxy: TestToolbarBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestToolbarBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);

    splitTabsButton = document.createElement('split-tabs-button');
    splitTabsButton.state = {
      ...splitTabsButton.state,
      shouldBeShown: true,
    };
    document.body.appendChild(splitTabsButton);
    await microtasksFinished();
  });

  teardown(() => {
    HighlightTracker.setClickSuppressionThresholdForTesting(100);
  });

  test('CtrlLeftClickUnsplit', () => {
    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: BUTTON_LEFT,
      ctrlKey: true,
      pointerType: 'mouse',
      detail: 1,
    }));

    if (isMac) {
      assertEquals(
          0,
          browserProxy.browserControlsHandler.getCallCount('splitActiveTab'));
      button.dispatchEvent(new PointerEvent('contextmenu', {
        button: BUTTON_LEFT,
        ctrlKey: true,
        pointerType: 'mouse',
        detail: 1,
      }));
      assertEquals(
          1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
      assertEquals(
          ContextMenuType.kSplitTabsContext,
          browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
    } else {
      assertEquals(
          1,
          browserProxy.browserControlsHandler.getCallCount('splitActiveTab'));
    }
  });

  test('CtrlLeftClickWhileSplit', async () => {
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: BUTTON_LEFT,
      ctrlKey: true,
      pointerType: 'mouse',
      detail: 1,
    }));

    if (isMac) {
      assertEquals(
          0, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
      button.dispatchEvent(new PointerEvent('contextmenu', {
        button: BUTTON_LEFT,
        ctrlKey: true,
        pointerType: 'mouse',
        detail: 1,
      }));
      assertEquals(
          1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
      assertEquals(
          ContextMenuType.kSplitTabsContext,
          browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
    } else {
      assertEquals(
          1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
      assertEquals(
          ContextMenuType.kSplitTabsAction,
          browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
    }
  });

  test('RightClickWhileActionMenuOpenShowsContextMenu', async () => {
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
      isActionMenuVisible: true,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    assertTrue(button.hasAttribute('is-menu-open'));
    assertTrue(splitTabsButton.shouldPreventOverflow());

    // A right-click while the action menu is open should NOT be suppressed by
    // contextMenuTracker, so on Windows (where MenuController reposts the
    // dismissing press) the context menu opens.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_RIGHT, pointerType: 'mouse'}));
    button.dispatchEvent(new PointerEvent(
        'contextmenu', {button: BUTTON_RIGHT, pointerType: 'mouse'}));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kSplitTabsContext,
        browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
  });

  test('RightClickWhileContextMenuOpenIsSuppressed', async () => {
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
      isActionMenuVisible: false,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    assertTrue(button.hasAttribute('is-menu-open'));

    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_RIGHT, pointerType: 'mouse'}));
    button.dispatchEvent(new PointerEvent(
        'contextmenu', {button: BUTTON_RIGHT, pointerType: 'mouse'}));
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
  });

  test('LeftClickWhileActionMenuOpenIsSuppressed', async () => {
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
      isActionMenuVisible: true,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_LEFT, pointerType: 'mouse'}));
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
  });

  test('LeftClickShortlyAfterActionMenuClosedIsSuppressed', async () => {
    // Use a large threshold so slow bots can't fall outside the window.
    HighlightTracker.setClickSuppressionThresholdForTesting(60000);
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
      isActionMenuVisible: true,
      isContextMenuVisible: false,
    };
    await microtasksFinished();

    splitTabsButton.state = {
      ...splitTabsButton.state,
      isActionMenuVisible: false,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    // Immediately after closing (within the suppression window), a reposted
    // left-click should be suppressed.
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_LEFT, pointerType: 'mouse'}));
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));

    // Once past the suppression window, left-clicking reopens the action menu.
    HighlightTracker.setClickSuppressionThresholdForTesting(0);
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_LEFT, pointerType: 'mouse'}));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kSplitTabsAction,
        browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
  });

  test('LeftClickWhileContextMenuOpenShowsActionMenu', async () => {
    splitTabsButton.state = {
      ...splitTabsButton.state,
      isCurrentTabSplit: true,
      shouldBeShown: true,
      isActionMenuVisible: false,
      isContextMenuVisible: true,
    };
    await microtasksFinished();

    const button =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new PointerEvent(
        'pointerdown', {button: BUTTON_LEFT, pointerType: 'mouse'}));
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
    assertEquals(
        ContextMenuType.kSplitTabsAction,
        browserProxy.toolbarUIHandler.getArgs('showContextMenu')[0][0]);
  });

  // Like native SplitTabsToolbarButton, whose tooltip is its accessible name,
  // the button has no accessible description, so screen readers don't read
  // the name twice. The empty aria-description also keeps Blink from falling
  // back to the title for the description.
  test('HasNoAccessibleDescription', () => {
    const chip =
        splitTabsButton.shadowRoot.querySelector('toolbar-chip-button')!;
    const button = chip.$.button;
    assertTrue(!!button.getAttribute('aria-label'));
    assertEquals(button.getAttribute('aria-label'), button.title);
    assertEquals('', button.getAttribute('aria-description'));
  });
});

// The icon-only toolbar buttons (class="icon-button"), whose native
// counterparts are ToolbarButtons: they paint their ink drop in
// kColorToolbarInkDropHover/Ripple (see ToolbarButton::ConfigureInkDrop()),
// highlight while a bubble is anchored, and mirror their icon in RTL.
suite('IconButtons', function() {
  const HOVER_COLOR = 'rgb(1, 2, 3)';
  const RIPPLE_COLOR = 'rgb(4, 5, 6)';

  const TAG_NAMES = [
    'back-forward-button',
    'reload-button',
    'home-button',
    'split-tabs-button',
    'battery-saver-button',
    'performance-intervention-button',
    'media-button',
    'overflow-button',
  ];

  // Buttons whose native counterparts don't flip their icon in RTL
  // (SetFlipCanvasOnPaintForRTLUI(false)).
  const NO_RTL_FLIP_TAG_NAMES = [
    'battery-saver-button',
    'performance-intervention-button',
    'media-button',
  ];

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    BrowserProxyImpl.setInstance(new TestToolbarBrowserProxy());
    const rootStyle = document.documentElement.style;
    rootStyle.setProperty('--color-toolbar-ink-drop-hover', HOVER_COLOR);
    rootStyle.setProperty('--color-toolbar-ink-drop-ripple', RIPPLE_COLOR);
  });

  teardown(() => {
    const rootStyle = document.documentElement.style;
    rootStyle.removeProperty('--color-toolbar-ink-drop-hover');
    rootStyle.removeProperty('--color-toolbar-ink-drop-ripple');
    document.documentElement.removeAttribute('dir');
  });

  for (const tagName of TAG_NAMES) {
    test(`MirrorsIconOnlyInRtlLikeNative_${tagName}`, async () => {
      const el = document.createElement(tagName);
      document.body.appendChild(el);
      await microtasksFinished();

      const icon = el.shadowRoot!.querySelector('cr-icon');
      assertTrue(!!icon);
      const chip = el.shadowRoot!.querySelector('toolbar-chip-button');
      assertTrue(!!chip);
      assertEquals('none', getComputedStyle(icon).transform);

      // Only the icon is mirrored, not the chip itself.
      document.documentElement.dir = 'rtl';
      assertEquals(
          NO_RTL_FLIP_TAG_NAMES.includes(tagName) ? 'none' :
                                                    'matrix(-1, 0, 0, 1, 0, 0)',
          getComputedStyle(icon).transform);
      assertEquals('none', getComputedStyle(chip).transform);
    });

    test(`UsesToolbarInkDropColors_${tagName}`, async () => {
      const el = document.createElement(tagName);
      document.body.appendChild(el);
      await microtasksFinished();

      const chip = el.shadowRoot!.querySelector('#button');
      assertTrue(
          chip instanceof ToolbarChipButtonElement,
          `${tagName} should use toolbar-chip-button`);
      assertEquals(
          HOVER_COLOR,
          getComputedStyle(chip.$.background, '::before').backgroundColor);
      assertEquals(
          RIPPLE_COLOR,
          getComputedStyle(chip.$.background, '::after').backgroundColor);

      // While a bubble is anchored to the button, both highlight layers show,
      // like an open menu. Skip the fades so the final opacity can be read.
      chip.style.setProperty('--toolbar-chip-highlight-fade-duration', '0s');
      chip.style.setProperty('--toolbar-chip-pressed-fade-duration', '0s');
      const getOpacity = (pseudo: string) =>
          getComputedStyle(chip.$.background, pseudo).opacity;
      assertEquals('0', getOpacity('::before'));
      assertEquals('0', getOpacity('::after'));
      el.classList.add('anchor-highlight');
      await microtasksFinished();
      assertEquals('1', getOpacity('::before'));
      assertEquals('1', getOpacity('::after'));
    });
  }
});

suite('OverflowButton', function() {
  let overflowButton: OverflowButtonElement;
  let browserProxy: TestToolbarBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestToolbarBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);

    overflowButton = document.createElement('overflow-button');
    document.body.appendChild(overflowButton);
    await microtasksFinished();
  });

  test('CtrlLeftClickOnDown', () => {
    const button =
        overflowButton.shadowRoot.querySelector('toolbar-chip-button')!;
    button.dispatchEvent(new PointerEvent('pointerdown', {
      button: BUTTON_LEFT,
      ctrlKey: true,
      pointerType: 'mouse',
      detail: 1,
    }));

    assertEquals(
        isMac ? 0 : 1,
        browserProxy.toolbarUIHandler.getCallCount('showOverflowMenu'));
  });

  // Waits until every ID in `nativeIds` is reported visible by
  // `TrackedElementManager` (resolving immediately if already visible).
  function waitForVisibleIds(
      manager: TrackedElementManager, nativeIds: string[]): Promise<void> {
    return Promise
        .all(nativeIds.map(id => {
          if (manager.getAllElementsWithNativeId(id, /*visibleOnly=*/ true)
                  .length > 0) {
            return Promise.resolve();
          }
          return new Promise<void>(resolve => {
            const target = manager.getVisibilityEventTarget(id);
            const onVisibilityChanged = (e: Event) => {
              const detail = (e as TrackedElementVisibilityChangedEvent).detail;
              if (detail.visible) {
                target.removeEventListener(
                    TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT,
                    onVisibilityChanged);
                resolve();
              }
            };
            target.addEventListener(
                TRACKED_ELEMENT_VISIBILITY_CHANGED_EVENT, onVisibilityChanged);
          });
        }))
        .then(() => {});
  }

  test('TracksMultipleOverflowedElementIds', async () => {
    const manager = TrackedElementManager.getInstance();
    overflowButton.style.width = '34px';
    overflowButton.style.height = '34px';

    overflowButton.setOverflowedElementIds(['kOverflowId1', 'kOverflowId2']);
    await waitForVisibleIds(manager, ['kOverflowId1', 'kOverflowId2']);

    const buttonRect = overflowButton.getBoundingClientRect();
    const tracked1 = manager.getAllElementsWithNativeId('kOverflowId1', true);
    const tracked2 = manager.getAllElementsWithNativeId('kOverflowId2', true);
    assertEquals(1, tracked1.length);
    assertEquals(1, tracked2.length);
    assertEquals(buttonRect.x, tracked1[0]!.bounds.x);
    assertEquals(buttonRect.y, tracked1[0]!.bounds.y);
    assertEquals(buttonRect.width, tracked1[0]!.bounds.width);
    assertEquals(buttonRect.height, tracked1[0]!.bounds.height);
    assertEquals(buttonRect.width, tracked2[0]!.bounds.width);
    assertEquals(buttonRect.height, tracked2[0]!.bounds.height);

    // Updating the list removes old IDs, adds new ones, and preserves existing
    // anchor elements in place.
    overflowButton.setOverflowedElementIds(['kOverflowId2', 'kOverflowId3']);
    await waitForVisibleIds(manager, ['kOverflowId3']);
    assertEquals(0, manager.getAllElementsWithNativeId('kOverflowId1').length);
    const tracked2After =
        manager.getAllElementsWithNativeId('kOverflowId2', true);
    assertEquals(1, tracked2After.length);
    assertEquals(tracked2[0]!.element, tracked2After[0]!.element);
    assertEquals(
        1, manager.getAllElementsWithNativeId('kOverflowId3', true).length);

    // Disconnecting stops tracking all overflowed IDs; reconnecting restores
    // them.
    overflowButton.remove();
    assertEquals(0, manager.getAllElementsWithNativeId('kOverflowId2').length);
    assertEquals(0, manager.getAllElementsWithNativeId('kOverflowId3').length);

    document.body.appendChild(overflowButton);
    await waitForVisibleIds(manager, ['kOverflowId2', 'kOverflowId3']);
    assertEquals(
        1, manager.getAllElementsWithNativeId('kOverflowId2', true).length);
    assertEquals(
        1, manager.getAllElementsWithNativeId('kOverflowId3', true).length);

    // Clearing the list stops tracking all overflowed IDs.
    overflowButton.setOverflowedElementIds([]);
    assertEquals(0, manager.getAllElementsWithNativeId('kOverflowId2').length);
    assertEquals(0, manager.getAllElementsWithNativeId('kOverflowId3').length);
  });

  test('HighlightsWhenOverflowAnchorHighlighted', async () => {
    const highlightCallbacks =
        new Map<string, (highlighted: boolean) => void>();
    const mockManager: Partial<TrackedElementManager> = {
      startTracking:
          (_el: HTMLElement, nativeId: string,
           options?: {onHighlightChanged?: (highlighted: boolean) => void}) => {
            if (options?.onHighlightChanged) {
              highlightCallbacks.set(nativeId, options.onHighlightChanged);
            }
          },
      stopTracking: () => {},
      notifyElementActivated: () => {},
    };
    TrackedElementManager.setInstance(mockManager as TrackedElementManager);

    try {
      const button =
          overflowButton.shadowRoot.querySelector('toolbar-chip-button')!;
      overflowButton.setOverflowedElementIds(['kOverflowId1', 'kOverflowId2']);
      await microtasksFinished();
      assertFalse(button.hasAttribute('is-menu-open'));

      // Highlighting an overflow anchor highlights the overflow button.
      highlightCallbacks.get('kOverflowId1')!(true);
      await microtasksFinished();
      assertTrue(button.hasAttribute('is-menu-open'));

      // Highlight remains while another overflow anchor is still highlighted.
      highlightCallbacks.get('kOverflowId2')!(true);
      await microtasksFinished();
      highlightCallbacks.get('kOverflowId1')!(false);
      await microtasksFinished();
      assertTrue(button.hasAttribute('is-menu-open'));

      // Removing the highlighted overflowed ID clears the highlight.
      overflowButton.setOverflowedElementIds(['kOverflowId1']);
      await microtasksFinished();
      assertFalse(button.hasAttribute('is-menu-open'));

      // Disconnecting clears the highlight.
      highlightCallbacks.get('kOverflowId1')!(true);
      await microtasksFinished();
      assertTrue(button.hasAttribute('is-menu-open'));
      overflowButton.remove();
      await microtasksFinished();
      assertFalse(button.hasAttribute('is-menu-open'));
    } finally {
      TrackedElementManager.setInstance(undefined);
    }
  });
});
