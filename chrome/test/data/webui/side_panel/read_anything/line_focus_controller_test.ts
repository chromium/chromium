// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {FocusOutlineManager} from '//resources/js/focus_outline_manager.js';
import type {LineFocusListener} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {LineFocus, LineFocusController, LineFocusModel, LineFocusMovement, LineFocusStyle, LineFocusType, ReadAloudNode} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {SpeechController} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertArrayEquals, assertEquals, assertFalse, assertLT, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

import {applyContainerStyles, createShortContainer, setupTestEnvironment} from './common.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestReadAloudModel} from './test_read_aloud_model.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('LineFocusController', () => {
  const defaultHeight = 1000;
  let lineFocusController: LineFocusController;
  let lineFocusListener: LineFocusListener;
  let model: LineFocusModel;
  let lineFocusContentPositionChanged: boolean;
  let lineFocusVisualPositionChanged: boolean;
  let defaultContainer: HTMLElement;
  let speechController: SpeechController;
  let readAloudModel: TestReadAloudModel;
  let metrics: TestMetricsBrowserProxy;
  let lineFocusModesChanged: boolean;
  let visualBrowserProxy: TestVisualBrowserProxy;

  function createLongContainer(): HTMLElement {
    const container = document.createElement('p');
    container.innerText =
        'Bringing something we must learn\nAnd we are lead to those\n' +
        'who help us most to grow\nif we let them and we help them in return\n' +
        'Now I don\'t know if I believe that\'s true\n' +
        'But I know I\'m who I am today because I met you';
    applyContainerStyles(container);
    document.body.appendChild(container);
    return container;
  }

  function keyDown(key: string): KeyboardEvent {
    return new KeyboardEvent('keydown', {key});
  }

  function toggleKey(): KeyboardEvent {
    return new KeyboardEvent('keydown', {key: 'l', altKey: true});
  }

  function downKey(): KeyboardEvent {
    return keyDown('ArrowDown');
  }

  function upKey(): KeyboardEvent {
    return keyDown('ArrowUp');
  }

  setup(() => {
    const result = setupTestEnvironment();
    visualBrowserProxy = result.visualBrowserProxy;
    // Initialize font size so that moving one line exceeds the movement
    // threshold.
    visualBrowserProxy.fontSize = 1.5;
    metrics = result.metrics;
    readAloudModel = result.readAloudModel;
    speechController = result.speechController;
    model = new LineFocusModel();
    lineFocusController = new LineFocusController(model);
    lineFocusContentPositionChanged = false;
    lineFocusVisualPositionChanged = false;
    lineFocusModesChanged = false;
    lineFocusListener = {
      onLineFocusContentPositionChange() {
        lineFocusContentPositionChanged = true;
      },
      onLineFocusVisualPositionChange() {
        lineFocusVisualPositionChanged = true;
      },
      onNeedScrollForLineFocus() {},
      onNeedScrollToTop() {},
      onLineFocusModesChanged() {
        lineFocusModesChanged = true;
      },
      onScrollBufferForLineFocusChange() {},
    };
    lineFocusController.addListener(lineFocusListener);
    defaultContainer = document.createElement('div');
  });

  test('isEnabled is false by default', () => {
    assertFalse(lineFocusController.isEnabled());
  });

  test('isEnabled is true for line', () => {
    lineFocusController.toggle(true, defaultContainer, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);
    assertTrue(lineFocusController.isEnabled());
  });

  test('isEnabled is true for window', () => {
    lineFocusController.toggle(true, defaultContainer, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.LARGE_WINDOW, defaultContainer, defaultHeight);
    assertTrue(lineFocusController.isEnabled());
  });

  test('isEnabled is false for off', () => {
    lineFocusController.toggle(true, defaultContainer, defaultHeight);

    lineFocusController.toggle(false, defaultContainer, defaultHeight);

    assertFalse(lineFocusController.isEnabled());
  });

  test('onStyleChange updates style only', () => {
    lineFocusController.toggle(false, defaultContainer, defaultHeight);
    const isStatic = lineFocusController.getCurrentLineFocusMovement() ===
        LineFocusMovement.STATIC;
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);
    assertEquals(
        LineFocusStyle.UNDERLINE,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        isStatic,
        lineFocusController.getCurrentLineFocusMovement() ===
            LineFocusMovement.STATIC);
    assertFalse(lineFocusController.isEnabled());

    lineFocusController.onStyleChange(
        LineFocusStyle.SMALL_WINDOW, defaultContainer, defaultHeight);
    assertEquals(
        LineFocusStyle.SMALL_WINDOW,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        isStatic,
        lineFocusController.getCurrentLineFocusMovement() ===
            LineFocusMovement.STATIC);
    assertFalse(lineFocusController.isEnabled());
  });

  test('onStyleChange propagates line focus mode', async () => {
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, defaultContainer, defaultHeight);

    visualBrowserProxy.reset();
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);
    assertEquals(
        LineFocus.kLineCursor,
        (await visualBrowserProxy.whenCalled('onLineFocusChanged'))[1]);

    visualBrowserProxy.reset();
    lineFocusController.onStyleChange(
        LineFocusStyle.LARGE_WINDOW, defaultContainer, defaultHeight);
    assertEquals(
        LineFocus.kLargeCursorWindow,
        (await visualBrowserProxy.whenCalled('onLineFocusChanged'))[1]);
  });

  test('onMovementChange propagates line focus mode', async () => {
    lineFocusController.onStyleChange(
        LineFocusStyle.SMALL_WINDOW, defaultContainer, defaultHeight);

    visualBrowserProxy.reset();
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
    assertEquals(
        LineFocus.kSmallCursorWindow,
        (await visualBrowserProxy.whenCalled('onLineFocusChanged'))[1]);

    visualBrowserProxy.reset();
    lineFocusController.onMovementChange(
        LineFocusMovement.STATIC, defaultContainer, defaultHeight);
    assertEquals(
        LineFocus.kSmallStaticWindow,
        (await visualBrowserProxy.whenCalled('onLineFocusChanged'))[1]);
  });

  test('onMovementChange updates movement only', () => {
    lineFocusController.toggle(false, defaultContainer, defaultHeight);
    const startingStyle = lineFocusController.getCurrentLineFocusStyle();
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
    assertEquals(
        LineFocusMovement.CURSOR,
        lineFocusController.getCurrentLineFocusMovement());
    assertEquals(startingStyle, lineFocusController.getCurrentLineFocusStyle());

    lineFocusController.onMovementChange(
        LineFocusMovement.STATIC, defaultContainer, defaultHeight);
    assertEquals(
        LineFocusMovement.STATIC,
        lineFocusController.getCurrentLineFocusMovement());
    assertEquals(startingStyle, lineFocusController.getCurrentLineFocusStyle());
  });

  test('onMovementChange to cursor updates position', () => {
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
    lineFocusController.toggle(true, defaultContainer, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);

    assertEquals(0, model.getTop());
  });

  test('onMovementChange to static sets it in the middle', () => {
    lineFocusController.toggle(true, defaultContainer, defaultHeight);
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);

    lineFocusController.onMovementChange(
        LineFocusMovement.STATIC, defaultContainer, defaultHeight);

    assertEquals(defaultHeight / 2, model.getTop());
  });

  test('onStyleChange window sizes should be different heights', () => {
    const container = createShortContainer();
    lineFocusController.toggle(true, container, defaultHeight);

    lineFocusController.onStyleChange(
        LineFocusStyle.MEDIUM_WINDOW, container, defaultHeight);
    const height1 = model.getWindowHeight();
    lineFocusController.onStyleChange(
        LineFocusStyle.SMALL_WINDOW, container, defaultHeight);
    const height2 = model.getWindowHeight();
    lineFocusController.onStyleChange(
        LineFocusStyle.LARGE_WINDOW, container, defaultHeight);
    const height3 = model.getWindowHeight();

    assertTrue(!!height1);
    assertTrue(!!height2);
    assertTrue(!!height3);
    assertNotEquals(height1, height2);
    assertNotEquals(height2, height3);
  });

  test('restoreFromPrefs extracts style and movement', () => {
    lineFocusController.restoreFromPrefs(
        LineFocus.kMediumCursorWindow, /*isOn=*/ true, defaultContainer,
        defaultHeight);
    assertEquals(
        LineFocusStyle.MEDIUM_WINDOW,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        LineFocusMovement.CURSOR,
        lineFocusController.getCurrentLineFocusMovement());

    lineFocusController.restoreFromPrefs(
        LineFocus.kSmallStaticWindow, /*isOn=*/ true, defaultContainer,
        defaultHeight);
    assertEquals(
        LineFocusStyle.SMALL_WINDOW,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        LineFocusMovement.STATIC,
        lineFocusController.getCurrentLineFocusMovement());

    lineFocusController.restoreFromPrefs(
        LineFocus.kLineCursor, /*isOn=*/ true, defaultContainer, defaultHeight);
    assertEquals(
        LineFocusStyle.UNDERLINE,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        LineFocusMovement.CURSOR,
        lineFocusController.getCurrentLineFocusMovement());
  });

  test('restoreFromPrefs sets enabled', () => {
    lineFocusController.restoreFromPrefs(
        LineFocus.kLineCursor, /*isOn=*/ true, defaultContainer, defaultHeight);
    assertTrue(lineFocusController.isEnabled());
    assertEquals(1, metrics.getCallCount('startLineFocusSession'));

    lineFocusController.restoreFromPrefs(
        LineFocus.kLineCursor, /*isOn=*/ false, defaultContainer,
        defaultHeight);
    assertFalse(lineFocusController.isEnabled());
  });

  test('restoreFromPrefs sets last used line focus mode', () => {
    lineFocusController.restoreFromPrefs(
        LineFocus.kLargeCursorWindow, /*isOn=*/ false, defaultContainer,
        defaultHeight);
    lineFocusController.onKeyDown(toggleKey(), defaultContainer, defaultHeight);

    assertEquals(
        LineFocusStyle.LARGE_WINDOW,
        lineFocusController.getCurrentLineFocusStyle());
    assertEquals(
        LineFocusMovement.CURSOR,
        lineFocusController.getCurrentLineFocusMovement());
  });

  test('restoreFromPrefs notifies of mode change', () => {
    lineFocusController.restoreFromPrefs(
        LineFocus.kLargeCursorWindow, /*isOn=*/ false, defaultContainer,
        defaultHeight);

    assertTrue(lineFocusModesChanged);
  });

  test('restoreFromPrefs does not propagate line focus mode', () => {
    visualBrowserProxy.reset();
    lineFocusController.restoreFromPrefs(
        LineFocus.kLineCursor, /*isOn=*/ true, defaultContainer, defaultHeight);
    assertEquals(0, visualBrowserProxy.getCallCount('onLineFocusChanged'));

    lineFocusController.restoreFromPrefs(
        LineFocus.kLargeCursorWindow, /*isOn=*/ false, defaultContainer,
        defaultHeight);
    assertEquals(0, visualBrowserProxy.getCallCount('onLineFocusChanged'));
  });

  test('onScrollEnd initiated by line focus, recalculates window', () => {
    const height = 50;
    const scroller = document.createElement('div');
    scroller.style.height = `${height}px`;
    scroller.style.overflow = 'auto';
    const header = document.createElement('h1');
    header.innerText = 'Wicked: For Good';
    const container = document.createElement('p');
    container.style.fontSize = '60px';
    container.innerText =
        'Like a siege rocked by a sky bird\nin a distant wood\n' +
        'in a distant wood\nin a distant wood\nin a distant wood\n' +
        'in a distant wood\nin a distant wood\nin a distant wood\n';
    scroller.appendChild(header);
    scroller.appendChild(container);
    document.body.appendChild(scroller);
    lineFocusController.toggle(true, container, height);
    lineFocusController.onMovementChange(
        LineFocusMovement.STATIC, container, height);
    lineFocusController.onStyleChange(
        LineFocusStyle.SMALL_WINDOW, container, height);
    lineFocusContentPositionChanged = false;
    lineFocusVisualPositionChanged = false;
    const startingTop = model.getTop();

    lineFocusController.onKeyDown(downKey(), container, height);
    assertFalse(lineFocusContentPositionChanged);
    assertFalse(lineFocusVisualPositionChanged);
    assertEquals(startingTop, model.getTop());

    lineFocusController.onKeyDown(downKey(), container, height);
    lineFocusController.onKeyDown(downKey(), container, height);
    lineFocusController.onScrollEnd(height);
    assertTrue(lineFocusContentPositionChanged);
    assertFalse(lineFocusVisualPositionChanged);
    assertLT(startingTop, model.getTop());
  });

  test('keyboard toggle is logged', async () => {
    const container = createShortContainer();
    lineFocusController.toggle(false, container, defaultHeight);

    lineFocusController.onKeyDown(toggleKey(), container, defaultHeight);
    assertTrue(await metrics.whenCalled('recordLineFocusToggled'));

    metrics.reset();
    lineFocusController.onKeyDown(toggleKey(), container, defaultHeight);
    assertFalse(await metrics.whenCalled('recordLineFocusToggled'));
  });

  test('repeated toggle key is ignored', () => {
    const container = createShortContainer();
    lineFocusController.toggle(false, container, defaultHeight);
    metrics.reset();

    assertFalse(lineFocusController.onKeyDown(
        new KeyboardEvent('keydown', {key: 'l', altKey: true, repeat: true}),
        container, defaultHeight));
    assertFalse(lineFocusController.isEnabled());
    assertEquals(0, metrics.getCallCount('recordLineFocusToggled'));
  });

  test('onMouseMove does nothing when speech active', () => {
    readAloudModel.setInitialized(false);
    const container = createLongContainer();
    readAloudModel.setCurrentTextSegments(
        [{node: ReadAloudNode.create(container), start: 0, length: 1}]);
    readAloudModel.setCurrentTextContent('a');
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, container, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, container, defaultHeight);
    speechController.onPlayPauseToggle(container);
    lineFocusContentPositionChanged = false;

    lineFocusController.onMouseMove(101);

    assertFalse(lineFocusContentPositionChanged);
  });

  test('onMouseMoveInToolbar does nothing when speech active', () => {
    readAloudModel.setInitialized(false);
    const container = createLongContainer();
    readAloudModel.setCurrentTextSegments(
        [{node: ReadAloudNode.create(container), start: 0, length: 1}]);
    readAloudModel.setCurrentTextContent('a');
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, container, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, container, defaultHeight);
    speechController.onPlayPauseToggle(container);
    const startingTop = model.getTop();

    lineFocusController.onMouseMoveInToolbar(101);

    assertEquals(startingTop, model.getTop());
  });

  test('onAllMenusClose notifies listeners of visual update', () => {
    lineFocusController.toggle(true, defaultContainer, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);
    lineFocusContentPositionChanged = false;
    lineFocusVisualPositionChanged = false;

    lineFocusController.onAllMenusClose();

    assertTrue(lineFocusVisualPositionChanged);
    assertFalse(lineFocusContentPositionChanged);
  });

  test('onKeyDown arrows does nothing when speech active', () => {
    readAloudModel.setInitialized(false);
    const container = createLongContainer();
    readAloudModel.setCurrentTextSegments(
        [{node: ReadAloudNode.create(container), start: 0, length: 1}]);
    readAloudModel.setCurrentTextContent('a');
    lineFocusController.toggle(true, container, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, container, defaultHeight);
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, container, defaultHeight);
    speechController.onPlayPauseToggle(container);
    lineFocusContentPositionChanged = false;

    assertFalse(
        lineFocusController.onKeyDown(downKey(), container, defaultHeight));
    assertFalse(
        lineFocusController.onKeyDown(upKey(), container, defaultHeight));

    assertFalse(lineFocusContentPositionChanged);
  });

  test('onKeyDown arrows consumes event with line focus enabled', () => {
    const container = createLongContainer();
    lineFocusController.toggle(true, container, defaultHeight);
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, container, defaultHeight);
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, container, defaultHeight);
    lineFocusContentPositionChanged = false;

    assertTrue(
        lineFocusController.onKeyDown(downKey(), container, defaultHeight));
    assertTrue(
        lineFocusController.onKeyDown(upKey(), container, defaultHeight));

    assertTrue(lineFocusContentPositionChanged);
  });

  test(
      'onKeyDown arrows does not consume event with line focus disabled',
      () => {
        const container = createLongContainer();
        lineFocusController.toggle(false, container, defaultHeight);
        lineFocusController.onMovementChange(
            LineFocusMovement.CURSOR, container, defaultHeight);
        lineFocusContentPositionChanged = false;

        assertFalse(
            lineFocusController.onKeyDown(downKey(), container, defaultHeight));
        assertFalse(
            lineFocusController.onKeyDown(upKey(), container, defaultHeight));

        assertFalse(lineFocusContentPositionChanged);
      });

  function enableCursorLineFocus(): HTMLElement {
    const container = createLongContainer();
    lineFocusController.onStyleChange(
        LineFocusStyle.UNDERLINE, container, defaultHeight);
    lineFocusController.onMovementChange(
        LineFocusMovement.CURSOR, container, defaultHeight);
    lineFocusController.toggle(true, container, defaultHeight);
    assertEquals(0, model.getCurrentLineIndex());
    lineFocusContentPositionChanged = false;
    return container;
  }

  test(
      'onKeyDown arrows moves down on ArrowDown and up on ArrowUp in rtl',
      () => {
        const container = enableCursorLineFocus();
        const startingTop = model.getTop();

        document.documentElement.dir = 'rtl';
        try {
          assertTrue(lineFocusController.onKeyDown(
              downKey(), container, defaultHeight));
          assertEquals(1, model.getCurrentLineIndex());
          assertLT(startingTop, model.getTop());

          assertTrue(
              lineFocusController.onKeyDown(upKey(), container, defaultHeight));
          assertEquals(0, model.getCurrentLineIndex());
          assertEquals(startingTop, model.getTop());
        } finally {
          document.documentElement.dir = '';
        }
      });

  test('onKeyDown arrows ignores events with modifiers', () => {
    const container = enableCursorLineFocus();

    const modifiers = [
      {shiftKey: true},
      {ctrlKey: true},
      {altKey: true},
      {metaKey: true},
    ];
    for (const modifier of modifiers) {
      assertFalse(lineFocusController.onKeyDown(
          new KeyboardEvent('keydown', {key: 'ArrowDown', ...modifier}),
          container, defaultHeight));
      assertFalse(lineFocusController.onKeyDown(
          new KeyboardEvent('keydown', {key: 'ArrowUp', ...modifier}),
          container, defaultHeight));
    }
    assertFalse(lineFocusContentPositionChanged);
    assertEquals(0, model.getCurrentLineIndex());
  });

  suite('caret browsing', () => {
    // Returns the bounds of a text cursor at the start of the given line.
    function getCaretRectOnLine(container: HTMLElement, line: number): DOMRect {
      const textNodes = Array.from(container.childNodes)
                            .filter(node => node.nodeType === Node.TEXT_NODE);
      assertLT(line, textNodes.length);
      const range = document.createRange();
      range.setStart(textNodes[line]!, 0);
      return range.getBoundingClientRect();
    }

    function moveCaretToLine(container: HTMLElement, line: number) {
      lineFocusController.onCaretChange(getCaretRectOnLine(container, line));
    }

    setup(() => {
      visualBrowserProxy.caretBrowsingEnabled = true;
      FocusOutlineManager.forDocument(document).visible = true;
    });

    test('onKeyDown arrows lets the browser move the text cursor', () => {
      const container = enableCursorLineFocus();

      assertFalse(
          lineFocusController.onKeyDown(downKey(), container, defaultHeight));
      assertFalse(
          lineFocusController.onKeyDown(upKey(), container, defaultHeight));

      assertFalse(lineFocusContentPositionChanged);
      assertEquals(0, model.getCurrentLineIndex());
    });

    test('line focus follows the text cursor', () => {
      const container = enableCursorLineFocus();
      const startingTop = model.getTop();

      moveCaretToLine(container, 1);
      assertEquals(1, model.getCurrentLineIndex());
      assertLT(startingTop, model.getTop());
      assertTrue(lineFocusContentPositionChanged);

      moveCaretToLine(container, 0);
      assertEquals(0, model.getCurrentLineIndex());
      assertEquals(startingTop, model.getTop());
    });

    test('line focus scrolls to the text cursor in static mode', () => {
      const container = createLongContainer();
      lineFocusController.onStyleChange(
          LineFocusStyle.UNDERLINE, container, defaultHeight);
      lineFocusController.onMovementChange(
          LineFocusMovement.STATIC, container, defaultHeight);
      lineFocusController.toggle(true, container, defaultHeight);
      const scrollDiffs: number[] = [];
      lineFocusController.addListener({
        ...lineFocusListener,
        onNeedScrollForLineFocus(scrollDiff: number) {
          scrollDiffs.push(scrollDiff);
        },
      });

      moveCaretToLine(container, 3);

      assertEquals(3, model.getCurrentLineIndex());
      assertEquals(1, scrollDiffs.length);
      assertNotEquals(0, scrollDiffs[0]);
    });

    test('line focus does not follow the text cursor during speech', () => {
      readAloudModel.setInitialized(false);
      const container = enableCursorLineFocus();
      readAloudModel.setCurrentTextSegments(
          [{node: ReadAloudNode.create(container), start: 0, length: 1}]);
      readAloudModel.setCurrentTextContent('a');
      speechController.onPlayPauseToggle(container);
      lineFocusContentPositionChanged = false;

      moveCaretToLine(container, 1);

      assertEquals(0, model.getCurrentLineIndex());
      assertFalse(lineFocusContentPositionChanged);
    });

    test('onKeyDown arrows moves line focus when caret browsing is off', () => {
      visualBrowserProxy.caretBrowsingEnabled = false;
      const container = enableCursorLineFocus();

      assertTrue(
          lineFocusController.onKeyDown(downKey(), container, defaultHeight));
      assertEquals(1, model.getCurrentLineIndex());
    });

    test('arrow key caret move increments keyboard lines', () => {
      const container = enableCursorLineFocus();
      metrics.reset();

      lineFocusController.onKeyDown(downKey(), container, defaultHeight);
      assertEquals(0, metrics.getCallCount('incrementLineFocusKeyboardLines'));
      moveCaretToLine(container, 1);
      assertEquals(1, metrics.getCallCount('incrementLineFocusKeyboardLines'));

      // Staying on the same line does not increment again.
      lineFocusController.onKeyDown(downKey(), container, defaultHeight);
      moveCaretToLine(container, 1);
      assertEquals(1, metrics.getCallCount('incrementLineFocusKeyboardLines'));
    });

    test('caret move after a click does not increment keyboard lines', () => {
      const container = enableCursorLineFocus();
      metrics.reset();

      lineFocusController.onKeyDown(downKey(), container, defaultHeight);
      FocusOutlineManager.forDocument(document).visible = false;
      moveCaretToLine(container, 1);

      assertEquals(0, metrics.getCallCount('incrementLineFocusKeyboardLines'));
    });

    test(
        'caret move after another key does not increment keyboard lines',
        () => {
          const container = enableCursorLineFocus();
          metrics.reset();

          lineFocusController.onKeyDown(
              keyDown('ArrowRight'), container, defaultHeight);
          moveCaretToLine(container, 1);

          assertEquals(
              0, metrics.getCallCount('incrementLineFocusKeyboardLines'));
        });
  });

  suite('toggle', () => {
    test('first (true) enables line focus', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);

      assertTrue(lineFocusController.isEnabled());
      assertTrue(lineFocusModesChanged);
      assertNotEquals(
          LineFocusType.NONE, lineFocusController.getCurrentLineFocusType());
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));
    });

    test('changing style or movement while active preserves session', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));

      lineFocusController.onStyleChange(
          LineFocusStyle.LARGE_WINDOW, defaultContainer, defaultHeight);
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));

      lineFocusController.onMovementChange(
          LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));
    });

    test(
        'changing style or movement while inactive does not start session',
        () => {
          assertFalse(lineFocusController.isEnabled());
          assertEquals(0, metrics.getCallCount('startLineFocusSession'));

          lineFocusController.onStyleChange(
              LineFocusStyle.LARGE_WINDOW, defaultContainer, defaultHeight);
          assertEquals(0, metrics.getCallCount('startLineFocusSession'));

          lineFocusController.onMovementChange(
              LineFocusMovement.CURSOR, defaultContainer, defaultHeight);
          assertEquals(0, metrics.getCallCount('startLineFocusSession'));
        });

    test('second (true) enables previously used line focus', () => {
      const previousMode = LineFocusStyle.LARGE_WINDOW;
      // If the default value changes, this test needs to change in order to
      // test the non-default value.
      assertNotEquals(LineFocusStyle.defaultValue(), previousMode);
      lineFocusController.onStyleChange(
          previousMode, defaultContainer, defaultHeight);
      lineFocusController.toggle(false, defaultContainer, defaultHeight);

      lineFocusController.toggle(true, defaultContainer, defaultHeight);

      assertTrue(lineFocusModesChanged);
      assertEquals(
          previousMode.type, lineFocusController.getCurrentLineFocusType());
    });

    test('toggling off then on again starts and logs multiple sessions', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));
      assertEquals(0, metrics.getCallCount('recordLineFocusSession'));

      lineFocusController.toggle(false, defaultContainer, defaultHeight);
      assertEquals(1, metrics.getCallCount('startLineFocusSession'));
      assertEquals(1, metrics.getCallCount('recordLineFocusSession'));

      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      assertEquals(2, metrics.getCallCount('startLineFocusSession'));
      assertEquals(1, metrics.getCallCount('recordLineFocusSession'));

      lineFocusController.toggle(false, defaultContainer, defaultHeight);
      assertEquals(2, metrics.getCallCount('startLineFocusSession'));
      assertEquals(2, metrics.getCallCount('recordLineFocusSession'));
    });

    test('(false) disables line focus', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      lineFocusModesChanged = false;

      lineFocusController.toggle(false, defaultContainer, defaultHeight);

      assertFalse(lineFocusController.isEnabled());
      assertTrue(lineFocusModesChanged);
      assertEquals(
          LineFocusType.NONE, lineFocusController.getCurrentLineFocusType());
      assertEquals(1, metrics.getCallCount('recordLineFocusSession'));
    });

    test('(false) does nothing if already disabled', () => {
      assertFalse(lineFocusController.isEnabled());
      lineFocusModesChanged = false;

      lineFocusController.toggle(false, defaultContainer, defaultHeight);

      assertFalse(lineFocusController.isEnabled());
      assertFalse(lineFocusModesChanged);
      assertEquals(0, metrics.getCallCount('recordLineFocusSession'));
      assertEquals(0, metrics.getCallCount('startLineFocusSession'));
    });

    test('(false) preserves custom style', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      lineFocusController.onStyleChange(
          LineFocusStyle.UNDERLINE, defaultContainer, defaultHeight);
      assertEquals(
          LineFocusStyle.UNDERLINE,
          lineFocusController.getCurrentLineFocusStyle());

      lineFocusController.toggle(false, defaultContainer, defaultHeight);

      assertFalse(lineFocusController.isEnabled());
      assertEquals(
          LineFocusStyle.UNDERLINE,
          lineFocusController.getCurrentLineFocusStyle());
    });

    test('does nothing if already in target state', () => {
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      lineFocusModesChanged = false;

      lineFocusController.toggle(true, defaultContainer, defaultHeight);

      assertFalse(lineFocusModesChanged);
    });

    test('propagates line focus mode', async () => {
      visualBrowserProxy.reset();
      lineFocusController.toggle(true, defaultContainer, defaultHeight);
      assertArrayEquals(
          [
            LineFocus.kMediumStaticWindow,
            LineFocus.kMediumStaticWindow,
          ],
          await visualBrowserProxy.whenCalled('onLineFocusChanged'));

      visualBrowserProxy.reset();
      lineFocusController.toggle(false, defaultContainer, defaultHeight);
      assertArrayEquals(
          [
            LineFocus.kOff,
            LineFocus.kMediumStaticWindow,
          ],
          await visualBrowserProxy.whenCalled('onLineFocusChanged'));
    });
  });
});
