// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {LineFocusCursorMoveMode, LineFocusLineStyleMode, LineFocusModel, LineFocusMovement, LineFocusNoneMoveMode, LineFocusStaticMoveMode, LineFocusStyle, LineFocusTextBoundsTracker, LineFocusWindowStyleMode, ReadAloudNode} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import type {LineFocusMoveMode, MoveModeDelegate, NodeStore, SpeechController} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGE, assertGT, assertLT, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';

import {applyContainerStyles, createScrolledContainer, createShortContainer, createWordSegment, setupTestEnvironment} from './common.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('LineFocusMoveMode', () => {
  let model: LineFocusModel;
  let styleMode: LineFocusLineStyleMode;
  let windowMode: LineFocusWindowStyleMode;
  let delegate: MoveModeDelegate;
  let textBoundsTracker: LineFocusTextBoundsTracker;
  let notifiedContentPositionChange: boolean;
  let notifiedVisualPositionChange: boolean;
  let scrollCallCount: number;
  let scrollDiffReceived: number;
  let instantScrollReceived: boolean|undefined;
  let bufferValReceived: boolean|undefined;
  let metricsBrowserProxy: TestMetricsBrowserProxy;
  let visualBrowserProxy: TestVisualBrowserProxy;
  let speechController: SpeechController;
  let nodeStore: NodeStore;

  const defaultHeight = 1000;

  function getKeyboardLines(): number {
    return metricsBrowserProxy.getCallCount('incrementLineFocusKeyboardLines');
  }

  function getSpeechLines(): number {
    return metricsBrowserProxy.getCallCount('incrementLineFocusSpeechLines');
  }

  function createSuperscriptContainer(): HTMLElement {
    const container = document.createElement('p');
    applyContainerStyles(container);

    const text1 = document.createTextNode('I\'ve heard it said\n');
    const sup = document.createElement('sup');
    sup.textContent = '1';
    const text2 = document.createTextNode(
        'That people come into our lives\nfor a reason.\n');

    container.appendChild(text1);
    container.appendChild(sup);
    container.appendChild(text2);
    document.body.appendChild(container);
    return container;
  }

  function mockLinesCounters() {
    metricsBrowserProxy.reset();
  }

  function snapForward(mode: LineFocusMoveMode): void {
    mode.snapToNextLine(/*isForward=*/ true);
  }

  function snapBackward(mode: LineFocusMoveMode): void {
    mode.snapToNextLine(/*isForward=*/ false);
  }

  function setDefaultTextBounds(): void {
    const rect1 = new DOMRect(0, 10, 100, 20);
    const rect2 = new DOMRect(0, 30, 100, 20);
    const rect3 = new DOMRect(0, 50, 100, 20);
    model.setTextBounds([rect1, rect2, rect3]);
  }

  function createScrollableContainer(
      heightPx: number = 400, paddingTopPx: number = 500,
      paddingBottomPx: number = 500,
      container: HTMLElement = createShortContainer()):
      {scroller: HTMLElement, container: HTMLElement} {
    const scroller = document.createElement('div');
    scroller.className = 'sp-scroller';
    scroller.style.overflowY = 'auto';
    scroller.style.height = `${heightPx}px`;
    container.style.paddingTop = `${paddingTopPx}px`;
    container.style.paddingBottom = `${paddingBottomPx}px`;
    scroller.appendChild(container);
    document.body.appendChild(scroller);
    return {scroller, container};
  }

  // Adds a styled <p> with one text line per entry in `lines`.
  function createLinesContainer(lines: string[]): HTMLElement {
    const container = document.createElement('p');
    applyContainerStyles(container);
    container.textContent = lines.join('\n');
    document.body.appendChild(container);
    return container;
  }

  function createEmptyContainer(): HTMLElement {
    const container = document.createElement('p');
    document.body.appendChild(container);
    return container;
  }

  function getTextBoundsTops(): number[] {
    return model.getTextBounds().map(rect => rect.top);
  }

  // Swaps in placeholder bounds, which onScrollEnd() keeps if it skips
  // re-measuring the real lines.
  function assertScrollEndSkipsRemeasure(mode: LineFocusMoveMode): void {
    model.setTextBounds([new DOMRect(0, 500, 10, 10)]);
    mode.onScrollEnd(0);
    assertDeepEquals([500], getTextBoundsTops());
  }

  setup(() => {
    const result = setupTestEnvironment();
    nodeStore = result.nodeStore;
    speechController = result.speechController;
    metricsBrowserProxy = result.metrics;
    visualBrowserProxy = result.visualBrowserProxy;
    // Initialize font size so that the threshold for merging text bounds
    // is correctly calculated and not zero.
    visualBrowserProxy.fontSize = 1.5;
    model = new LineFocusModel();
    textBoundsTracker = new LineFocusTextBoundsTracker(model);
    styleMode = new LineFocusLineStyleMode(LineFocusStyle.UNDERLINE, model);
    windowMode =
        new LineFocusWindowStyleMode(LineFocusStyle.MEDIUM_WINDOW, model);
    instantScrollReceived = undefined;
    notifiedContentPositionChange = false;
    notifiedVisualPositionChange = false;
    scrollCallCount = 0;
    scrollDiffReceived = 0;
    bufferValReceived = undefined;
    delegate = {
      notifyMoveWithContentPositionChange() {
        notifiedContentPositionChange = true;
      },
      notifyMoveWithVisualPositionChange() {
        notifiedVisualPositionChange = true;
      },
      notifyScroll(diff, instant) {
        scrollCallCount++;
        scrollDiffReceived = diff;
        instantScrollReceived = instant;
      },
      notifyScrollToTop() {},
      notifyScrollBuffer(buffer) {
        bufferValReceived = buffer;
      },
    };
  });

  suite('static mode', () => {
    let mode: LineFocusStaticMoveMode;

    setup(() => {
      mode = new LineFocusStaticMoveMode(
          model, styleMode, delegate, textBoundsTracker);
    });

    test('getMovement returns STATIC', () => {
      assertEquals(LineFocusMovement.STATIC, mode.getMovement());
    });

    test('onActivated starts session', () => {
      model.setSessionActive(false);
      const container = createShortContainer();

      mode.onActivated(container, defaultHeight);

      assertEquals(
          1, metricsBrowserProxy.getCallCount('startLineFocusSession'));
      assertTrue(model.isSessionActive());
    });

    test('onActivated should not adapt multi-line window', () => {
      const container = document.createElement('div');
      mode.onActivated(container, defaultHeight);
      assertFalse(model.getAdaptMultiLineWindow());
    });

    test('onActivated clamps out-of-range currentLineIndex', () => {
      const container = createShortContainer();
      model.setCurrentLineIndex(10);

      mode.onActivated(container, defaultHeight);

      assertEquals(2, model.getCurrentLineIndex());
    });

    test('onActivated clamps currentLineIndex without adapting window', () => {
      const container = createShortContainer();
      model.setSessionActive(true);
      model.setAdaptMultiLineWindow(true);
      model.setCurrentLineIndex(0);
      const windowMoveMode = new LineFocusStaticMoveMode(
          model, windowMode, delegate, textBoundsTracker);

      windowMoveMode.onActivated(container, defaultHeight);

      assertEquals(0, model.getCurrentLineIndex());
    });

    test('onActivated updates positions', () => {
      const container = createShortContainer();

      mode.onActivated(container, defaultHeight);
      assertEquals(defaultHeight, model.getMaxY());
      assertLT(model.getMinY(), defaultHeight);
      assertEquals(3, model.getTextBounds().length);
    });

    test('onActivated scrolls to first line', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      assertNotEquals(0, scrollDiffReceived);
    });

    test('onActivated sets center focal point', () => {
      const container = createShortContainer();

      mode.onActivated(container, defaultHeight);

      const expectedFocalPoint = styleMode.getCenterY();
      assertEquals(expectedFocalPoint, model.getFocalPoint());
      assertTrue(notifiedContentPositionChange);
    });

    test('onActivated updates scroll buffer before positions', () => {
      const container = createShortContainer();
      const unpaddedTop = container.getBoundingClientRect().top;
      delegate.notifyScrollBuffer = (buffer) => {
        bufferValReceived = buffer;
        container.style.paddingTop = buffer ? '100px' : '0px';
      };

      mode.onActivated(container, defaultHeight);

      // Need to do a direct compare since the starting value is undefined.
      assertTrue(bufferValReceived === true);
      assertGT(model.getTextBounds()[0]!.top, unpaddedTop + 90);
    });

    test('onActivated does not restart active session', () => {
      model.setSessionActive(true);
      const container = document.createElement('div');

      mode.onActivated(container, 100);

      assertEquals(
          0, metricsBrowserProxy.getCallCount('startLineFocusSession'));
      assertTrue(model.isSessionActive());
    });

    test('onWordBoundary scrolls to line', () => {
      const container = createShortContainer();
      model.setMaxY(defaultHeight * 2);
      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 7,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertLT(0, scrollDiffReceived);
      assertFalse(notifiedContentPositionChange);
      assertTrue(model.getInitiatedScroll());
    });

    test('onWordBoundary scrolls to line if it would go off screen', () => {
      const container = createShortContainer();
      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 7,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertLT(0, scrollDiffReceived);
      assertFalse(notifiedContentPositionChange);
      assertTrue(model.getInitiatedScroll());
    });

    test(
        'onWordBoundary scrolls using shifted bounds if scroller scrollTop ' +
            'changed',
        () => {
          const {scroller, container} = createScrolledContainer();
          mode.onTextLocationsChange(container, defaultHeight);
          model.setTextBounds([new DOMRect(0, 50, 200, 20)]);
          model.setFocalPoint(100);

          // Simulate a scroll occurred prior to onWordBoundary.
          scroller.scrollTop = 150;

          nodeStore.setDomNode(container, 1);
          const segments = [{
            node: ReadAloudNode.create(container),
            start: 0,
            length: 5,
          }];

          mode.onWordBoundary(segments);

          assertDeepEquals([50 - 150], getTextBoundsTops());
          assertEquals(
              styleMode.getFocalPointForRect(model.getTextBounds()[0]!) - 100,
              scrollDiffReceived);
        });

    test('onWordBoundary remeasures when container size changed', () => {
      const container = createShortContainer();
      nodeStore.setDomNode(container, 1);
      mode.onTextLocationsChange(container, defaultHeight);
      const topsBefore = getTextBoundsTops();

      // Simulate a reflow without onTextLocationsChange(), e.g. after an image
      // loads.
      container.style.paddingTop = '100px';
      mode.onWordBoundary(
          [{node: ReadAloudNode.create(container), start: 0, length: 5}]);

      assertDeepEquals(topsBefore.map(top => top + 100), getTextBoundsTops());
    });

    test('onWordBoundary updates currentLineIndex after arrow snap', () => {
      const {container} = createScrolledContainer();
      const singleWindow =
          new LineFocusWindowStyleMode(LineFocusStyle.SMALL_WINDOW, model);
      const windowMoveMode = new LineFocusStaticMoveMode(
          model, singleWindow, delegate, textBoundsTracker);
      windowMoveMode.onActivated(container, defaultHeight);
      windowMoveMode.onScrollEnd(0);
      nodeStore.setDomNode(container, 1);

      // Simulate an arrow-key snap to line 0.
      model.setCurrentLineIndex(0);
      const node = ReadAloudNode.create(container);
      windowMoveMode.onWordBoundary(
          createWordSegment(node, 'for a reason.', 'reason'));
      windowMoveMode.onScrollEnd(0);

      assertEquals(2, model.getCurrentLineIndex());
      assertEquals(model.getTextBounds()[2]!.top, model.getTop());
    });

    test(
        'onWordBoundary aligns with line when word starts with superscript',
        () => {
          const container = createSuperscriptContainer();
          mode.onActivated(container, defaultHeight);
          nodeStore.setDomNode(container, 1);
          const bounds = model.getTextBounds();
          assertTrue(bounds.length >= 2);
          const line2 = bounds[1]!;

          const sup = container.querySelector('sup')!;
          const supRect = sup.getBoundingClientRect();
          assertLT(supRect.bottom, line2.bottom);

          const segments = [{
            node: ReadAloudNode.create(sup),
            start: 0,
            length: 1,
          }];

          mode.onWordBoundary(segments);

          const expectedScrollDiff =
              styleMode.getFocalPointForRect(line2) - model.getFocalPoint();
          assertEquals(expectedScrollDiff, scrollDiffReceived);
        });

    test(
        'onWordBoundary aligns with window when word starts with superscript',
        () => {
          const windowMoveMode = new LineFocusStaticMoveMode(
              model, windowMode, delegate, textBoundsTracker);
          const container = createSuperscriptContainer();
          windowMoveMode.onActivated(container, defaultHeight);
          nodeStore.setDomNode(container, 1);
          const bounds = model.getTextBounds();
          assertTrue(bounds.length >= 2);
          const line2 = bounds[1]!;

          const sup = container.querySelector('sup')!;
          const supRect = sup.getBoundingClientRect();
          const supCenter = (supRect.top + supRect.bottom) / 2;
          const line2Center = (line2.top + line2.bottom) / 2;
          assertLT(supCenter, line2Center);

          const segments = [{
            node: ReadAloudNode.create(sup),
            start: 0,
            length: 1,
          }];

          windowMoveMode.onWordBoundary(segments);

          const expectedScrollDiff =
              windowMode.getFocalPointForRect(line2) - model.getFocalPoint();
          assertEquals(expectedScrollDiff, scrollDiffReceived);
        });

    test('onWordBoundary only counts new lines', () => {
      const container = createShortContainer();
      mockLinesCounters();
      nodeStore.setDomNode(container, 1);
      const segments1 = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];
      const segments2 = [{
        node: ReadAloudNode.create(container),
        start: 5,
        length: 3,
      }];

      mode.onWordBoundary(segments1);
      assertLT(0, scrollDiffReceived);
      assertEquals(
          1, metricsBrowserProxy.getCallCount('incrementLineFocusSpeechLines'));

      // Mock the panel scroll so the next segment is on the same line.
      model.setFocalPoint(model.getFocalPoint() + scrollDiffReceived);
      mode.onWordBoundary(segments2);
      assertLT(0, scrollDiffReceived);
      assertEquals(
          1, metricsBrowserProxy.getCallCount('incrementLineFocusSpeechLines'));
    });

    function setupScrollableStaticMode(
        textContainer: HTMLElement = createShortContainer()):
        {scroller: HTMLElement, container: HTMLElement} {
      const {scroller, container} =
          createScrollableContainer(400, 500, 500, textContainer);
      nodeStore.setDomNode(container, 1);
      mode.onActivated(container, 400);
      mode.onScrollEnd(0);
      scrollCallCount = 0;
      mockLinesCounters();
      return {scroller, container};
    }

    test(
        'onWordBoundary deduplicates in-flight smooth scroll on same line',
        () => {
          const {scroller, container} = setupScrollableStaticMode();
          const node = ReadAloudNode.create(container);
          const word1 = createWordSegment(node, 'I\'ve heard it said', 'I\'ve');
          const word2 = createWordSegment(node, 'I\'ve heard it said', 'heard');

          mode.onWordBoundary(word1);
          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());
          assertTrue(model.getInitiatedScroll());

          // Simulate an in-progress smooth scroll before scrollend fires.
          scroller.scrollTop = 100;
          mode.onScroll();
          mode.onWordBoundary(word2);

          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());
        });

    test(
        'onWordBoundary scrolls when speech moves to a new line mid-scroll',
        () => {
          const {scroller, container} = setupScrollableStaticMode();
          const node = ReadAloudNode.create(container);
          const line1Word =
              createWordSegment(node, 'I\'ve heard it said', 'I\'ve');
          const line2Word1 = createWordSegment(
              node, 'That people come into our lives', 'people');
          const line2Word2 = createWordSegment(
              node, 'That people come into our lives', 'come');

          mode.onWordBoundary(line1Word);
          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());

          scroller.scrollTop = 100;
          mode.onScroll();
          mode.onWordBoundary(line2Word1);

          assertEquals(2, scrollCallCount);
          assertEquals(2, getSpeechLines());
          assertTrue(model.getInitiatedScroll());

          // Subsequent words on the new line deduplicate against its target.
          mode.onWordBoundary(line2Word2);
          assertEquals(2, scrollCallCount);
          assertEquals(2, getSpeechLines());
        });

    test('onWordBoundary deduplicates superscript on the same line', () => {
      const container = document.createElement('p');
      applyContainerStyles(container);
      const before = document.createTextNode('I\'ve heard');
      const sup = document.createElement('sup');
      sup.textContent = '12';
      const after = document.createTextNode(
          ' it said\nThat people come into our lives\nfor a reason.\n');
      container.append(before, sup, after);
      document.body.appendChild(container);
      const {scroller} = setupScrollableStaticMode(container);
      // The superscript sits more than the 2px tolerance above the line, but
      // snaps to the same line, so it doesn't restart the scroll.
      const beforeRange = document.createRange();
      beforeRange.selectNodeContents(before);
      assertGT(
          beforeRange.getBoundingClientRect().top -
              sup.getBoundingClientRect().top,
          2);

      mode.onWordBoundary(
          [{node: ReadAloudNode.create(before), start: 0, length: 4}]);
      assertEquals(1, scrollCallCount);
      assertEquals(1, getSpeechLines());

      scroller.scrollTop = 100;
      mode.onScroll();
      mode.onWordBoundary(
          [{node: ReadAloudNode.create(sup.firstChild!), start: 0, length: 2}]);
      mode.onWordBoundary(
          [{node: ReadAloudNode.create(after), start: 4, length: 4}]);
      assertEquals(1, scrollCallCount);
      assertEquals(1, getSpeechLines());
    });

    test('onWordBoundary resets deduplication target on scrollend', () => {
      const {scroller, container} = setupScrollableStaticMode();
      const node = ReadAloudNode.create(container);
      const word1 = createWordSegment(node, 'I\'ve heard it said', 'I\'ve');
      const word2 = createWordSegment(node, 'I\'ve heard it said', 'heard');

      mode.onWordBoundary(word1);
      assertEquals(1, scrollCallCount);
      assertEquals(1, getSpeechLines());

      // Finish scrolling short of the target so the line remains off-center.
      scroller.scrollTop = 100;
      mode.onScroll();
      mode.onScrollEnd(100);

      mode.onWordBoundary(word2);
      assertEquals(2, scrollCallCount);
      assertEquals(2, getSpeechLines());
    });

    test(
        'onWordBoundary resets deduplication target on text locations change',
        () => {
          const {container} = setupScrollableStaticMode();
          const node = ReadAloudNode.create(container);
          const word1 = createWordSegment(node, 'I\'ve heard it said', 'I\'ve');
          const word2 = createWordSegment(node, 'I\'ve heard it said', 'heard');

          mode.onWordBoundary(word1);
          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());
          assertTrue(model.getInitiatedScroll());

          mode.onTextLocationsChange(container, 400);

          mode.onWordBoundary(word2);
          assertEquals(2, scrollCallCount);
          assertEquals(2, getSpeechLines());
        });

    test(
        'onWordBoundary does not deduplicate after snapToNextLine scroll',
        () => {
          const {container} = setupScrollableStaticMode();
          const node = ReadAloudNode.create(container);
          const word1 = createWordSegment(node, 'I\'ve heard it said', 'I\'ve');
          const word2 = createWordSegment(node, 'I\'ve heard it said', 'heard');

          mode.onWordBoundary(word1);
          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());

          assertTrue(mode.snapToNextLine(/*isForward=*/ true));
          assertEquals(2, scrollCallCount);
          assertTrue(model.getInitiatedScroll());

          mode.onWordBoundary(word2);
          assertEquals(3, scrollCallCount);
          assertEquals(2, getSpeechLines());
        });

    test('onMouseMove does nothing', () => {
      mode.onMouseMove(101);
      assertFalse(notifiedContentPositionChange);
    });

    test('onMouseMoveInToolbar does nothing', () => {
      mode.onMouseMoveInToolbar(101);
      assertFalse(notifiedContentPositionChange);
    });

    test('onScrollEnd adds scroll distance', () => {
      const top1 = 43;
      const top2 = 55;
      const top3 = 12;
      // Ensure we test scrolling up and down;
      assertLT(top1, top2);
      assertGT(top2, top3);

      mode.onScrollEnd(top1);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          1, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top1, metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[0]);

      mode.onScrollEnd(top2);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          2, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top2 - top1,
          metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[1]);

      mode.onScrollEnd(top3);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          3, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top2 - top3,
          metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[2]);
    });

    test('onScrollEnd notifies content position change for user scroll', () => {
      model.setInitiatedScroll(false);
      mode.onScrollEnd(100);

      assertTrue(notifiedContentPositionChange);
    });

    test(
        'onScrollEnd notifies content position change for single-line window only on line focus scroll',
        () => {
          const rect1 = new DOMRect(0, 10, 100, 20);
          const rect2 = new DOMRect(0, 30, 100, 20);
          const rect3 = new DOMRect(0, 50, 100, 20);
          model.setTextBounds([rect1, rect2, rect3]);
          model.setCurrentLineIndex(1);
          model.setTop(10);
          model.setWindowHeight(10);

          // Underline style does nothing.
          model.setInitiatedScroll(true);
          mode.onScrollEnd(100);
          assertFalse(notifiedContentPositionChange);

          // Medium window does nothing.
          model.setInitiatedScroll(true);
          mode = new LineFocusStaticMoveMode(
              model, windowMode, delegate, textBoundsTracker);
          mode.onScrollEnd(100);
          assertFalse(notifiedContentPositionChange);

          // Small window notifies of move.
          model.setInitiatedScroll(true);
          const singleWindow =
              new LineFocusWindowStyleMode(LineFocusStyle.SMALL_WINDOW, model);
          mode = new LineFocusStaticMoveMode(
              model, singleWindow, delegate, textBoundsTracker);
          mode.onScrollEnd(100);
          assertTrue(notifiedContentPositionChange);
        });

    test('onTextLocationsChange updates scroll buffer before positions', () => {
      const container = createShortContainer();
      const unpaddedTop = container.getBoundingClientRect().top;
      delegate.notifyScrollBuffer = (buffer) => {
        bufferValReceived = buffer;
        container.style.paddingTop = buffer ? '100px' : '0px';
      };

      mode.onTextLocationsChange(container, defaultHeight);

      assertEquals(true, bufferValReceived);
      assertGT(model.getTextBounds()[0]!.top, unpaddedTop + 90);
    });

    test('onTextLocationsChange updates positions', () => {
      const container = createShortContainer();

      mode.onTextLocationsChange(container, defaultHeight);

      assertEquals(defaultHeight, model.getMaxY());
      assertLT(model.getMinY(), defaultHeight);
      assertEquals(3, model.getTextBounds().length);
    });

    test(
        'onTextLocationsChange clamps or clears currentLineIndex when ' +
            'bounds shrink',
        () => {
          const windowMoveMode = new LineFocusStaticMoveMode(
              model, windowMode, delegate, textBoundsTracker);
          const container = createShortContainer();
          model.setCurrentLineIndex(10);

          windowMoveMode.onTextLocationsChange(container, defaultHeight);
          assertEquals(2, model.getCurrentLineIndex());

          const emptyContainer = createEmptyContainer();
          windowMoveMode.onTextLocationsChange(emptyContainer, defaultHeight);
          assertEquals(null, model.getCurrentLineIndex());
        });

    test('onTextLocationsChange re-centers focal point', () => {
      const container = createShortContainer();

      mode.onTextLocationsChange(container, defaultHeight);

      assertTrue(notifiedVisualPositionChange);
      const center = styleMode.getCenterY();
      assertEquals(center, model.getFocalPoint());
    });

    test('onScroll shifts text bounds by scroll difference', () => {
      const {scroller, container} = createScrolledContainer();
      mode.onTextLocationsChange(container, defaultHeight);
      setDefaultTextBounds();
      const oldBounds = model.getTextBounds();

      scroller.scrollTop = 15;
      mode.onScroll();
      assertDeepEquals([-5, 15, 35], getTextBoundsTops());

      scroller.scrollTop = 5;
      mode.onScroll();
      assertDeepEquals([5, 25, 45], getTextBoundsTops());

      // Previously returned rects are not mutated.
      assertEquals(10, oldBounds[0]!.top);
    });

    test('onScroll does not reset scroll distance', () => {
      const {scroller, container} = createScrolledContainer();
      mode.onTextLocationsChange(container, defaultHeight);
      model.setLastScrollTop(0);

      scroller.scrollTop = 20;
      mode.onScroll();
      scroller.scrollTop = 40;
      mode.onScroll();
      assertEquals(0, model.getLastScrollTop());

      mode.onScrollEnd(40);
      assertEquals(
          40, metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[0]);
    });

    test(
        'onScrollEnd skips remeasurement and shifts bounds when dimensions ' +
            'unchanged',
        () => {
          const {scroller, container} = createScrollableContainer();
          mode.onActivated(container, 400);
          // Swap in placeholder bounds so the test can tell what happened: a
          // re-measure would replace them with the real lines, while shifting
          // only moves them by the scroll.
          model.setTextBounds([new DOMRect(0, 500, 10, 10)]);

          scroller.scrollTop = 50;
          mode.onScrollEnd(50);

          assertDeepEquals([450], getTextBoundsTops());
        });

    test(
        'onScrollEnd remeasures text bounds when container height changes',
        () => {
          const {container} = createScrollableContainer();
          mode.onTextLocationsChange(container, 400);
          assertEquals(3, model.getTextBounds().length);

          container.appendChild(document.createTextNode('Another line\n'));
          mode.onScrollEnd(0);
          assertEquals(4, model.getTextBounds().length);

          // A later scrollend at the new height doesn't re-measure.
          assertScrollEndSkipsRemeasure(mode);
        });

    test(
        'onScrollEnd clamps currentLineIndex when container shrinks during ' +
            'scroll',
        () => {
          const {container} = createScrollableContainer();
          mode.onActivated(container, 400);
          model.setCurrentLineIndex(2);
          model.setInitiatedScroll(true);

          container.innerText = 'Only one line';
          mode.onScrollEnd(0);

          assertEquals(0, model.getCurrentLineIndex());
        });

    test('onScrollEnd ignores pending scroll buffer adjustment', () => {
      const {scroller, container} = createScrolledContainer();
      delegate.notifyScrollBuffer = (buffer) => {
        bufferValReceived = buffer;
        if (buffer) {
          scroller.scrollTop = 200;
        }
      };
      model.setSessionActive(true);
      model.setCurrentLineIndex(1);

      mode.onTextLocationsChange(container, defaultHeight);
      notifiedContentPositionChange = false;

      mode.onScroll();
      mode.onScrollEnd(200);

      assertEquals(1, model.getCurrentLineIndex());
      assertFalse(notifiedContentPositionChange);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
    });

    test('snapToNextLine scrolls by line', () => {
      mockLinesCounters();
      setDefaultTextBounds();
      model.setMaxY(defaultHeight);
      let oldTop = model.getTop();
      let oldScrollDiff = scrollDiffReceived;

      // Snap to the first line.
      snapForward(mode);
      let newTop = model.getTop();
      let newScrollDiff = scrollDiffReceived;
      assertEquals(0, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertLT(oldScrollDiff, newScrollDiff);
      assertEquals(1, getKeyboardLines());

      // Snap to the second line.
      snapForward(mode);
      newTop = model.getTop();
      newScrollDiff = scrollDiffReceived;
      assertEquals(1, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertLT(oldScrollDiff, newScrollDiff);
      assertEquals(2, getKeyboardLines());

      // Snap to the last line.
      oldTop = newTop;
      oldScrollDiff = newScrollDiff;
      snapForward(mode);
      newTop = model.getTop();
      newScrollDiff = scrollDiffReceived;
      assertEquals(2, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertLT(oldScrollDiff, newScrollDiff);
      assertEquals(3, getKeyboardLines());

      // Snap back to the second line.
      oldTop = newTop;
      oldScrollDiff = newScrollDiff;
      snapBackward(mode);
      newTop = model.getTop();
      newScrollDiff = scrollDiffReceived;
      assertEquals(1, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertGT(oldScrollDiff, newScrollDiff);
      assertEquals(4, getKeyboardLines());

      // Snap back to the first line.
      oldTop = newTop;
      oldScrollDiff = newScrollDiff;
      snapBackward(mode);
      newTop = model.getTop();
      newScrollDiff = scrollDiffReceived;
      assertEquals(0, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertGT(oldScrollDiff, newScrollDiff);
      assertEquals(5, getKeyboardLines());
      assertEquals(0, getSpeechLines());
    });

    test('snapToNextLine returns true with text bounds', () => {
      mockLinesCounters();
      model.setMaxY(defaultHeight);

      assertFalse(mode.snapToNextLine(true));
      assertFalse(mode.snapToNextLine(false));

      setDefaultTextBounds();
      assertTrue(mode.snapToNextLine(true));
      assertTrue(mode.snapToNextLine(false));
    });
  });

  suite('cursor mode', () => {
    let mode: LineFocusCursorMoveMode;

    function createWindowMode(): LineFocusCursorMoveMode {
      return new LineFocusCursorMoveMode(
          model, windowMode, delegate, textBoundsTracker);
    }

    setup(() => {
      mode = new LineFocusCursorMoveMode(
          model, styleMode, delegate, textBoundsTracker);
      setDefaultTextBounds();
      model.setAdaptMultiLineWindow(true);
    });

    test('getMovement returns CURSOR', () => {
      assertEquals(LineFocusMovement.CURSOR, mode.getMovement());
    });

    test('onActivated starts session', () => {
      model.setSessionActive(false);
      const container = document.createElement('div');

      mode.onActivated(container, defaultHeight);

      assertEquals(
          1, metricsBrowserProxy.getCallCount('startLineFocusSession'));
      assertTrue(model.isSessionActive());
    });

    test('onActivated should adapt multi-line window', () => {
      model.setAdaptMultiLineWindow(false);
      const container = document.createElement('div');

      mode.onActivated(container, defaultHeight);

      assertTrue(model.getAdaptMultiLineWindow());
    });

    test('onActivated from on clears currentLineIndex when empty', () => {
      const emptyContainer = createEmptyContainer();
      model.setSessionActive(true);
      model.setCurrentLineIndex(1);

      mode.onActivated(emptyContainer, defaultHeight);

      assertEquals(null, model.getCurrentLineIndex());
    });

    test('onActivated updates positions', () => {
      const container = createShortContainer();

      mode.onActivated(container, defaultHeight);

      assertEquals(defaultHeight, model.getMaxY());
      assertLT(model.getMinY(), defaultHeight);
      assertEquals(3, model.getTextBounds().length);
    });

    test('onActivated from off moves to first line', () => {
      const container = createShortContainer();
      model.setSessionActive(false);

      mode.onActivated(container, defaultHeight);

      assertLT(model.getMinY(), model.getFocalPoint());
      assertEquals(0, model.getCurrentLineIndex());
      assertTrue(notifiedContentPositionChange);
    });

    test('onActivated from on does not move to first line', () => {
      const container = createShortContainer();
      textBoundsTracker.measure(container, defaultHeight);
      model.setSessionActive(true);
      const focalPoint = 100;
      model.setFocalPoint(focalPoint);

      mode.onActivated(container, defaultHeight);

      assertEquals(focalPoint, model.getFocalPoint());
      assertEquals(null, model.getCurrentLineIndex());
      assertTrue(notifiedVisualPositionChange);
    });

    test(
        'onActivated from static shifts focal point when buffer removal ' +
            'shifts content',
        () => {
          const container = createShortContainer();
          container.style.paddingTop = '200px';
          const staticMode = new LineFocusStaticMoveMode(
              model, styleMode, delegate, textBoundsTracker);
          staticMode.onTextLocationsChange(container, defaultHeight);
          model.setSessionActive(true);
          model.setCurrentLineIndex(null);
          model.setFocalPoint(
              styleMode.getFocalPointForRect(model.getTextBounds()[1]!));
          notifiedVisualPositionChange = false;

          delegate.notifyScrollBuffer = (buffer) => {
            bufferValReceived = buffer;
            container.style.paddingTop = buffer ? '200px' : '0px';
          };

          mode.onActivated(container, defaultHeight);

          assertEquals(
              styleMode.getFocalPointForRect(model.getTextBounds()[1]!),
              model.getFocalPoint());
          assertTrue(notifiedVisualPositionChange);
        });

    test(
        'onActivated from static keeps focus on same line after content ' +
            'scrolls',
        () => {
          const {scroller, container} = createScrollableContainer();
          const staticMode = new LineFocusStaticMoveMode(
              model, styleMode, delegate, textBoundsTracker);
          staticMode.onTextLocationsChange(container, 400);
          model.setSessionActive(true);
          model.setCurrentLineIndex(null);
          // Place the focal point on line 1 once the content has scrolled.
          const scrollTop = 300;
          model.setFocalPoint(
              styleMode.getFocalPointForRect(model.getTextBounds()[1]!) -
              scrollTop);

          // Scroll without onScroll(), so the cached bounds are stale.
          scroller.scrollTop = scrollTop;
          mode.onActivated(container, 400);

          assertEquals(scrollTop, scroller.scrollTop);
          assertEquals(
              styleMode.getFocalPointForRect(model.getTextBounds()[1]!),
              model.getFocalPoint());
        });

    test(
        'onActivated from static keeps snapped window line focused at top',
        () => {
          const container = createShortContainer();
          container.style.paddingTop = '200px';
          model.setSessionActive(true);
          model.setAdaptMultiLineWindow(false);
          model.setCurrentLineIndex(0);
          model.setFocalPoint(500);
          delegate.notifyScrollBuffer = (buffer) => {
            bufferValReceived = buffer;
            container.style.paddingTop = buffer ? '200px' : '0px';
          };

          const windowMoveMode = createWindowMode();
          windowMoveMode.onActivated(container, defaultHeight);

          assertEquals(1, model.getCurrentLineIndex());
          assertEquals(model.getTextBounds()[0]!.top, model.getTop());
          assertTrue(notifiedVisualPositionChange);
        });

    test('onActivated updates lastScrollTop and resets initiatedScroll', () => {
      const scroller = document.createElement('div');
      scroller.className = 'sp-scroller';
      Object.defineProperty(scroller, 'scrollTop', {
        value: 120,
        writable: true,
      });
      const container = createShortContainer();
      scroller.appendChild(container);
      document.body.appendChild(scroller);
      model.setSessionActive(true);
      model.setInitiatedScroll(true);
      delegate.notifyScrollBuffer = (buffer) => {
        bufferValReceived = buffer;
        scroller.scrollTop = 45;
      };

      mode.onActivated(container, defaultHeight);

      assertFalse(model.getInitiatedScroll());
      assertEquals(45, model.getLastScrollTop());
    });

    test(
        'onActivated from static clamps focal point to single line title',
        () => {
          const container = document.createElement('p');
          container.innerText = 'Single line title';
          applyContainerStyles(container);
          container.style.paddingTop = '200px';
          document.body.appendChild(container);
          model.setSessionActive(true);
          model.setCurrentLineIndex(null);
          model.setFocalPoint(500);
          delegate.notifyScrollBuffer = (buffer) => {
            container.style.paddingTop = buffer ? '200px' : '0px';
          };

          mode.onActivated(container, defaultHeight);

          assertEquals(
              styleMode.getFocalPointForRect(model.getTextBounds()[0]!),
              model.getFocalPoint());
        });

    test('onActivated clamps window focal point to last full window', () => {
      const container = createShortContainer();
      model.setSessionActive(true);
      model.setCurrentLineIndex(null);
      model.setFocalPoint(500);

      createWindowMode().onActivated(container, defaultHeight);

      // The 3-line window covers all 3 lines, so it centers on them.
      const bounds = model.getTextBounds();
      assertEquals(3, bounds.length);
      assertEquals(
          (bounds[0]!.top + bounds[2]!.bottom) / 2, model.getFocalPoint());
    });

    test(
        'onActivated clamps snapped index when switching to underline on ' +
            'single line',
        () => {
          const container = document.createElement('p');
          container.innerText = 'Single line title';
          applyContainerStyles(container);
          document.body.appendChild(container);
          model.setSessionActive(true);
          model.setCurrentLineIndex(1);

          mode.onActivated(container, defaultHeight);

          assertEquals(0, model.getCurrentLineIndex());
          assertEquals(
              styleMode.getFocalPointForRect(model.getTextBounds()[0]!),
              model.getFocalPoint());
        });

    test('onActivated notifies delegate of no scroll buffer', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      // Need to do a direct compare since the starting value is undefined.
      assertTrue(bufferValReceived === false);
    });

    test('onActivated does not restart active session', () => {
      model.setSessionActive(true);
      const container = document.createElement('div');

      mode.onActivated(container, defaultHeight);

      assertEquals(
          0, metricsBrowserProxy.getCallCount('startLineFocusSession'));
      assertTrue(model.isSessionActive());
    });

    test('onWordBoundary updates position', () => {
      const container = createShortContainer();
      model.setMaxY(defaultHeight * 2);
      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertEquals(0, scrollDiffReceived);
      assertTrue(notifiedContentPositionChange);
    });

    test(
        'onWordBoundary aligns with line when word starts with superscript',
        () => {
          const container = createSuperscriptContainer();
          mode.onActivated(container, defaultHeight);
          nodeStore.setDomNode(container, 1);
          const bounds = model.getTextBounds();
          assertTrue(bounds.length >= 2);
          const line2 = bounds[1]!;

          const sup = container.querySelector('sup')!;
          const supRect = sup.getBoundingClientRect();
          assertLT(supRect.bottom, line2.bottom);

          const segments = [{
            node: ReadAloudNode.create(sup),
            start: 0,
            length: 1,
          }];

          mode.onWordBoundary(segments);

          const expectedFocalPoint = styleMode.getFocalPointForRect(line2);
          assertEquals(expectedFocalPoint, model.getFocalPoint());
        });

    test(
        'onWordBoundary aligns with window when word starts with superscript',
        () => {
          const windowMoveMode = createWindowMode();
          const container = createSuperscriptContainer();
          windowMoveMode.onActivated(container, defaultHeight);
          nodeStore.setDomNode(container, 1);
          const bounds = model.getTextBounds();
          assertTrue(bounds.length >= 2);
          const line2 = bounds[1]!;

          const sup = container.querySelector('sup')!;
          const supRect = sup.getBoundingClientRect();
          const supCenter = (supRect.top + supRect.bottom) / 2;
          const line2Center = (line2.top + line2.bottom) / 2;
          assertLT(supCenter, line2Center);

          const segments = [{
            node: ReadAloudNode.create(sup),
            start: 0,
            length: 1,
          }];

          windowMoveMode.onWordBoundary(segments);

          const expectedFocalPoint = windowMode.getFocalPointForRect(line2);
          assertEquals(expectedFocalPoint, model.getFocalPoint());
        });

    test('onWordBoundary scrolls if line would go off screen', () => {
      const container = createShortContainer();
      model.setMaxY(10);
      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertLT(0, scrollDiffReceived);
      assertTrue(notifiedContentPositionChange);
      assertTrue(model.getInitiatedScroll());
    });

    test('onWordBoundary only counts new lines', () => {
      const container = createShortContainer();
      mockLinesCounters();
      nodeStore.setDomNode(container, 1);
      const segments1 = [{
        node: ReadAloudNode.create(container),
        start: 5,
        length: 5,
      }];
      const segments2 = [{
        node: ReadAloudNode.create(container),
        start: 12,
        length: 3,
      }];

      mode.onWordBoundary(segments1);
      assertEquals(
          1, metricsBrowserProxy.getCallCount('incrementLineFocusSpeechLines'));

      mode.onWordBoundary(segments2);
      assertEquals(
          1, metricsBrowserProxy.getCallCount('incrementLineFocusSpeechLines'));
    });

    test('onWordBoundary initializes bounds if empty', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      model.setTextBounds([]);
      assertEquals(0, model.getTextBounds().length);

      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];

      mode.onWordBoundary(segments);
      assertGT(model.getTextBounds().length, 0);
    });

    test('onWordBoundary clamps stale currentLineIndex on remeasure', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      model.setTextBounds([]);
      model.setCurrentLineIndex(10);

      nodeStore.setDomNode(container, 1);
      const node = ReadAloudNode.create(container);
      mode.onWordBoundary(createWordSegment(node, 'for a reason.', 'reason'));

      assertEquals(2, model.getCurrentLineIndex());
    });

    test('onWordBoundary scrolls instantly during active speech', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      model.setMaxY(10);

      speechController.isSpeechActive = () => true;

      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertLT(0, scrollDiffReceived);
      assertTrue(instantScrollReceived === true);
      assertTrue(notifiedContentPositionChange);
    });

    test(
        'onWordBoundary shifts bounds if scroller scrollTop changed', () => {
          const {scroller, container} = createScrolledContainer();
          mode.onActivated(container, defaultHeight);
          const customBounds = [new DOMRect(0, 50, 200, 20)];
          model.setTextBounds(customBounds);
          model.setLastScrollTop(0);

          // Simulate a scroll occurred prior to onWordBoundary.
          scroller.scrollTop = 150;

          nodeStore.setDomNode(container, 1);
          const segments = [{
            node: ReadAloudNode.create(container),
            start: 0,
            length: 5,
          }];

          mode.onWordBoundary(segments);

          // Cached bounds are shifted rather than recomputed, and lastScrollTop
          // is left for scrollend.
          assertDeepEquals([50 - 150], getTextBoundsTops());
          assertEquals(0, model.getLastScrollTop());
        });

    test(
        'onWordBoundary shifts focalPoint when instant recentering scrolls',
        () => {
          const {scroller, container} = createScrolledContainer();
          mode.onActivated(container, defaultHeight);
          model.setMaxY(10);
          speechController.isSpeechActive = () => true;
          delegate.notifyScroll = (diff, instant) => {
            scrollDiffReceived = diff;
            instantScrollReceived = instant;
            if (instant) {
              scroller.scrollTop += diff;
            }
          };

          const preScrollLineBottom = model.getTextBounds()[0]!.bottom;
          nodeStore.setDomNode(container, 1);
          const segments = [{
            node: ReadAloudNode.create(container),
            start: 0,
            length: 5,
          }];

          mode.onWordBoundary(segments);

          assertGT(scrollDiffReceived, 0);
          assertEquals(
              preScrollLineBottom - scrollDiffReceived, model.getFocalPoint());
        });

    test(
        'onWordBoundary deduplicates same-line word before scrollend after ' +
            'instant scroll',
        () => {
          const lines =
              Array.from({length: 10}, (_, i) => `Line ${i} first second`);
          const {scroller, container} = createScrollableContainer(
              100, 0, 200, createLinesContainer(lines));
          nodeStore.setDomNode(container, 1);
          // Simulate a partial instant scroll so line 5 stays off-screen until
          // scrollend, checking the line's position is saved before the
          // instant scroll moves scrollTop.
          delegate.notifyScroll = (diff, instant) => {
            scrollCallCount++;
            if (instant) {
              scroller.scrollTop += Math.trunc(diff / 2);
            }
          };

          mode.onActivated(container, 100);
          mode.onMouseMove(10);
          speechController.isSpeechActive = () => true;
          scrollCallCount = 0;
          mockLinesCounters();

          const node = ReadAloudNode.create(container);
          const line5Word1 = createWordSegment(node, lines[5]!, 'first');
          const line5Word2 = createWordSegment(node, lines[5]!, 'second');

          mode.onWordBoundary(line5Word1);
          assertEquals(1, scrollCallCount);
          assertGT(scroller.scrollTop, 0);
          assertGT(model.getTextBounds()[5]!.bottom, model.getMaxY());
          assertEquals(1, getSpeechLines());

          // Advance scrollTop without scrollend so line 5 moves on screen but
          // stays off-screen.
          scroller.scrollTop += 10;
          notifiedContentPositionChange = false;
          mode.onWordBoundary(line5Word2);
          assertEquals(1, scrollCallCount);
          assertEquals(1, getSpeechLines());
          assertFalse(notifiedContentPositionChange);
        });

    test(
        'onWordBoundary updates currentLineIndex and window without mouse move',
        () => {
          const lines = Array.from({length: 5}, (_, i) => `Line ${i} text`);
          const container = createLinesContainer(lines);
          nodeStore.setDomNode(container, 1);

          const singleWindow =
              new LineFocusWindowStyleMode(LineFocusStyle.SMALL_WINDOW, model);
          const singleWindowMode = new LineFocusCursorMoveMode(
              model, singleWindow, delegate, textBoundsTracker);
          singleWindowMode.onActivated(container, defaultHeight);
          assertEquals(0, model.getCurrentLineIndex());

          const node = ReadAloudNode.create(container);
          singleWindowMode.onWordBoundary(
              createWordSegment(node, lines[2]!, 'text'));
          assertEquals(2, model.getCurrentLineIndex());
          assertEquals(model.getTextBounds()[2]!.top, model.getTop());

          // Switching to a multi-line window stays anchored to the spoken line.
          const multiWindowMode = createWindowMode();
          multiWindowMode.onActivated(container, defaultHeight);
          assertEquals(2, model.getCurrentLineIndex());
          assertEquals(windowMode.getDesiredCenter(2), model.getFocalPoint());
        });

    test('onMouseMove adds mouse distance', () => {
      const y1 = 43;
      const y2 = 55;
      const y3 = 32;
      // Ensure we test moving up and down;
      assertLT(y1, y2);
      assertGT(y2, y3);

      mode.onMouseMove(y1);
      assertEquals(
          1, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          y1, metricsBrowserProxy.getArgs('addLineFocusMouseDistance')[0]);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));

      mode.onMouseMove(y2);
      assertEquals(
          2, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          y2 - y1, metricsBrowserProxy.getArgs('addLineFocusMouseDistance')[1]);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));

      mode.onMouseMove(y3);
      assertEquals(
          3, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          y2 - y3, metricsBrowserProxy.getArgs('addLineFocusMouseDistance')[2]);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
    });

    test('onMouseMove notifies listeners', () => {
      mode.onMouseMove(101);
      assertTrue(notifiedContentPositionChange);
    });

    test('onMouseMove sets new line position', () => {
      const newPos = 102;

      mode.onMouseMove(newPos);

      assertEquals(newPos, model.getFocalPoint());
      assertEquals(newPos, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('onMouseMove honors min y with line', () => {
      const minY = 10;
      model.setMinY(minY);

      mode.onMouseMove(0);

      assertEquals(minY, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('onMouseMove sets new window position and height', () => {
      mode = createWindowMode();
      const minY = 10;
      model.setMinY(minY);
      const newPos = minY + 50;

      mode.onMouseMove(newPos);

      assertEquals(newPos, model.getFocalPoint());
      assertLT(0, model.getWindowHeight());
      // The window should be approximately centered around the mouse position.
      assertGT(newPos, model.getTop());
      assertLT(newPos, model.getTop() + model.getWindowHeight());
    });

    test('onMouseMove honors min y with window', () => {
      mode = createWindowMode();
      const minY = 10;
      model.setMinY(minY);

      mode.onMouseMove(0);

      assertEquals(minY, model.getTop());
      assertLT(0, model.getWindowHeight());
    });

    test('onMouseMoveInToolbar does not notify listeners', () => {
      mode.onMouseMoveInToolbar(101);
      assertFalse(notifiedContentPositionChange);
    });

    test('onMouseMoveInToolbar sets new line position', () => {
      const newPos = 102;

      mode.onMouseMoveInToolbar(newPos);

      assertEquals(newPos, model.getFocalPoint());
      assertEquals(newPos, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('onMouseMoveInToolbar honors min y with line', () => {
      const minY = 10;
      model.setMinY(minY);

      mode.onMouseMoveInToolbar(0);

      // The line should align with the bottom of the first visible line.
      assertEquals(minY, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('onMouseMoveInToolbar sets new window position and height', () => {
      mode = createWindowMode();
      const minY = 10;
      model.setMinY(minY);
      const newPos = minY + 50;

      mode.onMouseMoveInToolbar(newPos);

      assertEquals(newPos, model.getFocalPoint());
      assertLT(0, model.getWindowHeight());
      // The window should be approximately centered around the mouse position.
      assertGT(newPos, model.getTop());
      assertLT(newPos, model.getTop() + model.getWindowHeight());
    });

    test('onMouseMoveInToolbar honors min y with window', () => {
      mode = createWindowMode();
      const minY = 10;
      model.setMinY(minY);

      mode.onMouseMoveInToolbar(0);

      assertEquals(minY, model.getTop());
      assertLT(0, model.getWindowHeight());
    });

    test('onScrollEnd adds scroll distance', () => {
      const top1 = 43;
      const top2 = 55;
      const top3 = 12;
      // Ensure we test scrolling up and down;
      assertLT(top1, top2);
      assertGT(top2, top3);

      mode.onScrollEnd(top1);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          1, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top1, metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[0]);

      mode.onScrollEnd(top2);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          2, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top2 - top1,
          metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[1]);

      mode.onScrollEnd(top3);
      assertEquals(
          0, metricsBrowserProxy.getCallCount('addLineFocusMouseDistance'));
      assertEquals(
          3, metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
      assertEquals(
          top2 - top3,
          metricsBrowserProxy.getArgs('addLineFocusScrollDistance')[2]);
    });

    test('onTextLocationsChange scrolls to re-center line focus', () => {
      const container = createShortContainer();
      model.setCurrentLineIndex(0);
      mode.onTextLocationsChange(container, 10);
      assertNotEquals(0, scrollDiffReceived);
    });

    test('onTextLocationsChange updates scroll buffer', () => {
      const container = createShortContainer();
      mode.onTextLocationsChange(container, defaultHeight);
      assertEquals(false, bufferValReceived);
    });

    test('onTextLocationsChange updates positions', () => {
      const container = createShortContainer();

      mode.onTextLocationsChange(container, defaultHeight);

      assertEquals(defaultHeight, model.getMaxY());
      assertLT(model.getMinY(), defaultHeight);
      assertEquals(3, model.getTextBounds().length);
    });

    test(
        'onTextLocationsChange initializes focal point when current line index is null',
        () => {
          const container = createShortContainer();
          model.setCurrentLineIndex(null);
          model.setFocalPoint(0);

          mode.onTextLocationsChange(container, defaultHeight);

          assertLT(0, model.getFocalPoint());
          assertEquals(null, model.getCurrentLineIndex());
          assertTrue(notifiedVisualPositionChange);
        });

    test(
        'onTextLocationsChange preserves existing focal point when current line index is null',
        () => {
          const container = createShortContainer();
          const existingFocalPoint = 150;
          model.setCurrentLineIndex(null);
          model.setFocalPoint(existingFocalPoint);

          mode.onTextLocationsChange(container, defaultHeight);

          assertEquals(existingFocalPoint, model.getFocalPoint());
          assertEquals(null, model.getCurrentLineIndex());
        });

    test(
        'onTextLocationsChange clamps focal point below minY visually only',
        () => {
          const container = createShortContainer();
          container.style.marginTop = '80px';
          model.setCurrentLineIndex(null);
          model.setFocalPoint(10);

          mode.onTextLocationsChange(container, defaultHeight);

          assertGE(model.getFocalPoint(), model.getMinY());
          assertEquals(null, model.getCurrentLineIndex());
          assertTrue(notifiedVisualPositionChange);
          assertFalse(notifiedContentPositionChange);
        });

    test(
        'onTextLocationsChange updates window bounds when text shifts up',
        () => {
          const container = createShortContainer();
          container.style.marginTop = '80px';
          const cursorWindowMode = createWindowMode();
          cursorWindowMode.onActivated(container, defaultHeight);
          model.setCurrentLineIndex(null);
          cursorWindowMode.onMouseMoveInToolbar(0);
          const previousTop = model.getTop();
          notifiedVisualPositionChange = false;
          notifiedContentPositionChange = false;

          container.style.marginTop = '0px';
          cursorWindowMode.onTextLocationsChange(container, defaultHeight);

          assertLT(model.getTop(), previousTop);
          assertEquals(null, model.getCurrentLineIndex());
          assertTrue(notifiedVisualPositionChange);
          assertFalse(notifiedContentPositionChange);
        });

    test(
        'onTextLocationsChange keeps deferred toolbar move quiet when minY ' +
            'is unchanged',
        () => {
          const container = createShortContainer();
          container.style.marginTop = '80px';
          const cursorWindowMode = createWindowMode();
          cursorWindowMode.onActivated(container, defaultHeight);
          model.setCurrentLineIndex(null);
          cursorWindowMode.onMouseMoveInToolbar(0);
          notifiedVisualPositionChange = false;
          notifiedContentPositionChange = false;

          cursorWindowMode.onTextLocationsChange(container, defaultHeight);

          assertFalse(notifiedVisualPositionChange);
          assertFalse(notifiedContentPositionChange);
        });

    test('onTextLocationsChange moves to new focal point', () => {
      const container = createShortContainer();
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setCurrentLineIndex(0);

      mode.onTextLocationsChange(container, defaultHeight);

      assertLT(0, model.getFocalPoint());
      assertTrue(notifiedVisualPositionChange);
    });

    test('onTextLocationsChange moves to new focal point with window', () => {
      const container = createShortContainer();
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      model.setTextBounds([rect1, rect2, rect3]);
      model.setCurrentLineIndex(1);
      mode = createWindowMode();

      mode.onTextLocationsChange(container, defaultHeight);

      const focalPoint = model.getFocalPoint();
      assertLT(0, focalPoint);
      assertGT(focalPoint, model.getTop());
      assertLT(0, model.getWindowHeight());
      assertLT(focalPoint, model.getTop() + model.getWindowHeight());
      assertTrue(notifiedVisualPositionChange);
    });

    test(
        'onTextLocationsChange clamps out-of-range currentLineIndex when ' +
            'bounds shrink',
        () => {
          const container = createShortContainer();
          model.setCurrentLineIndex(10);

          mode.onTextLocationsChange(container, defaultHeight);
          assertEquals(2, model.getCurrentLineIndex());
          assertEquals(styleMode.getDesiredCenter(2), model.getFocalPoint());

          const windowMoveMode = createWindowMode();
          model.setCurrentLineIndex(10);
          windowMoveMode.onTextLocationsChange(container, defaultHeight);
          assertEquals(1, model.getCurrentLineIndex());
          assertEquals(windowMode.getDesiredCenter(1), model.getFocalPoint());
        });

    test(
        'onTextLocationsChange clears currentLineIndex when bounds become ' +
            'empty',
        () => {
          const emptyContainer = createEmptyContainer();
          model.setCurrentLineIndex(0);

          mode.onTextLocationsChange(emptyContainer, defaultHeight);
          assertEquals(null, model.getCurrentLineIndex());

          const windowMoveMode = createWindowMode();
          model.setCurrentLineIndex(0);
          windowMoveMode.onTextLocationsChange(emptyContainer, defaultHeight);
          assertEquals(null, model.getCurrentLineIndex());
        });

    test(
        'onScroll shifts focalPoint by scrollDiff during initiated scroll',
        () => {
          const {scroller, container} = createScrolledContainer();
          scroller.scrollTop = 100;
          mode.onTextLocationsChange(container, defaultHeight);
          setDefaultTextBounds();
          model.setCurrentLineIndex(null);
          model.setFocalPoint(50);
          model.setInitiatedScroll(true);
          notifiedVisualPositionChange = false;

          scroller.scrollTop = 115;
          mode.onScroll();

          assertEquals(50 - 15, model.getFocalPoint());
          assertTrue(notifiedVisualPositionChange);
        });

    test('onScroll shifts focalPoint by scrollDiff during speech', () => {
      const {scroller, container} = createScrolledContainer();
      scroller.scrollTop = 100;
      mode.onTextLocationsChange(container, defaultHeight);
      setDefaultTextBounds();
      speechController.isSpeechActive = () => true;
      model.setCurrentLineIndex(null);
      model.setFocalPoint(50);
      model.setInitiatedScroll(false);
      notifiedVisualPositionChange = false;

      scroller.scrollTop = 115;
      mode.onScroll();

      assertEquals(50 - 15, model.getFocalPoint());
      assertTrue(notifiedVisualPositionChange);
    });

    test(
        'onScroll does not shift focalPoint and clears snapped line during ' +
            'manual scroll',
        () => {
          const {scroller, container} = createScrolledContainer();
          scroller.scrollTop = 100;
          mode.onTextLocationsChange(container, defaultHeight);
          setDefaultTextBounds();
          speechController.isSpeechActive = () => false;
          model.setCurrentLineIndex(1);
          model.setFocalPoint(50);
          model.setInitiatedScroll(false);
          notifiedVisualPositionChange = false;

          scroller.scrollTop = 115;
          mode.onScroll();

          assertEquals(null, model.getCurrentLineIndex());
          assertEquals(50, model.getFocalPoint());
          assertFalse(notifiedVisualPositionChange);
        });

    test(
        'onScroll keeps focalPoint on current line during initiated scroll',
        () => {
          const {scroller, container} = createScrolledContainer();
          mode.onTextLocationsChange(container, defaultHeight);
          setDefaultTextBounds();
          model.setCurrentLineIndex(1);
          model.setInitiatedScroll(true);
          const initialLineBottom = model.getTextBounds()[1]!.bottom;
          notifiedVisualPositionChange = false;

          scroller.scrollTop = 20;
          mode.onScroll();

          assertEquals(initialLineBottom - 20, model.getFocalPoint());
          assertTrue(notifiedVisualPositionChange);
        });

    test(
        'onScrollEnd notifies content position change without snapping ' +
            'window for user scroll',
        () => {
          mode = createWindowMode();
          setDefaultTextBounds();
          model.setAdaptMultiLineWindow(true);
          model.setFocalPoint(25);
          model.setTop(18);
          model.setWindowHeight(42);
          model.setInitiatedScroll(false);
          speechController.isSpeechActive = () => false;

          mode.onScrollEnd(100);

          assertTrue(notifiedContentPositionChange);
          assertFalse(notifiedVisualPositionChange);
          assertEquals(18, model.getTop());
          assertEquals(42, model.getWindowHeight());
        });

    test(
        'onScroll and onScrollEnd ignore pending scroll buffer adjustment',
        () => {
          const {scroller, container} = createScrolledContainer();
          scroller.scrollTop = 40;
          container.style.paddingTop = '200px';
          model.setSessionActive(true);
          model.setCurrentLineIndex(0);
          delegate.notifyScrollBuffer = (buffer) => {
            bufferValReceived = buffer;
            container.style.paddingTop = buffer ? '200px' : '0px';
            scroller.scrollTop = 0;
          };

          mode.onActivated(container, defaultHeight);
          notifiedContentPositionChange = false;
          notifiedVisualPositionChange = false;

          // The mouse is over the toolbar when switching modes from the menu.
          mode.onMouseMoveInToolbar(300);
          mode.onScroll();
          mode.onScrollEnd(0);
          // A repeated scrollend at the same position is also ignored.
          mode.onScrollEnd(0);

          assertEquals(0, model.getCurrentLineIndex());
          assertFalse(notifiedContentPositionChange);
          assertFalse(notifiedVisualPositionChange);
          assertEquals(
              0,
              metricsBrowserProxy.getCallCount('addLineFocusScrollDistance'));
        });

    test(
        'onScrollEnd notifies visual position change if speech is active',
        () => {
          speechController.isSpeechActive = () => true;
          model.setInitiatedScroll(false);

          mode.onScrollEnd(100);

          assertTrue(notifiedVisualPositionChange);
        });

    test('snapToNextLine moves by line', () => {
      mockLinesCounters();
      model.setMaxY(defaultHeight);
      let oldTop = model.getTop();

      // Snap to the first line.
      snapForward(mode);
      let newTop = model.getTop();
      assertEquals(0, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(1, getKeyboardLines());

      // Snap to the second line.
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(1, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(2, getKeyboardLines());

      // Snap to the last line.
      oldTop = newTop;
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(2, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(3, getKeyboardLines());

      // There's only 3 text lines so moving forward should not change position.
      oldTop = newTop;
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(2, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertEquals(3, getKeyboardLines());

      // Snap back to the second line.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(1, model.getCurrentLineIndex());
      assertGT(oldTop, newTop);
      assertEquals(4, getKeyboardLines());

      // Snap back to the first line.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(0, model.getCurrentLineIndex());
      assertGT(oldTop, newTop);
      assertEquals(5, getKeyboardLines());

      // Moving back again should not change position.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(oldTop, newTop);
      assertEquals(0, model.getCurrentLineIndex());
      assertEquals(5, getKeyboardLines());
      assertEquals(0, getSpeechLines());
    });

    test('snapToNextLine scrolls down to line if out of view', () => {
      mockLinesCounters();
      model.setMaxY(100);
      model.setTextBounds([
        new DOMRect(0, 0, 10, 25),
        new DOMRect(0, 30, 10, 25),
        new DOMRect(0, 60, 10, 25),
        new DOMRect(0, 90, 10, 25),
      ]);

      // The first three lines are in view so no scrolling.
      snapForward(mode);
      assertEquals(0, scrollDiffReceived);

      snapForward(mode);
      assertEquals(0, scrollDiffReceived);

      snapForward(mode);
      assertEquals(0, scrollDiffReceived);

      // The fourth line is partially out of view so scroll to center it.
      snapForward(mode);
      assertLT(0, scrollDiffReceived);
      assertEquals(4, getKeyboardLines());
      assertEquals(0, getSpeechLines());
    });

    test('snapToNextLine scrolls up to line if out of view', () => {
      mockLinesCounters();
      model.setMinY(defaultHeight);
      model.setMaxY(defaultHeight);
      model.setCurrentLineIndex(2);
      let oldTop = model.getTop();

      // Snap to the first line.
      snapBackward(mode);
      let newTop = model.getTop();
      // Continue moving to the previous line until scrolling occurs.
      while (oldTop > newTop) {
        assertEquals(0, scrollDiffReceived);
        oldTop = newTop;
        snapBackward(mode);
        newTop = model.getTop();
      }

      assertGT(0, scrollDiffReceived);
      assertLT(0, getKeyboardLines());
      assertEquals(0, getSpeechLines());
    });

    test('snapToNextLine after user scroll uses current position', () => {
      mockLinesCounters();

      snapForward(mode);
      mode.onScrollEnd(defaultHeight);
      snapForward(mode);

      assertEquals(2, getKeyboardLines());
    });

    test('snapToNextLine with window moves by line', () => {
      mode = createWindowMode();
      mockLinesCounters();
      const rect1 = new DOMRect(0, 10, 100, 20);
      const rect2 = new DOMRect(0, 30, 100, 20);
      const rect3 = new DOMRect(0, 50, 100, 20);
      const rect4 = new DOMRect(0, 70, 100, 20);
      const rect5 = new DOMRect(0, 90, 100, 20);
      model.setTextBounds([rect1, rect2, rect3, rect4, rect5]);
      model.setMaxY(defaultHeight);
      let oldTop = model.getTop();

      // Snap to the second line.
      snapForward(mode);
      let newTop = model.getTop();
      assertEquals(1, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(3, getKeyboardLines());

      // Snap to the third line.
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(2, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(4, getKeyboardLines());

      // Snap to the fourth line.
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(3, model.getCurrentLineIndex());
      assertLT(oldTop, newTop);
      assertEquals(5, getKeyboardLines());

      // Moving forward should not change position.
      oldTop = newTop;
      snapForward(mode);
      newTop = model.getTop();
      assertEquals(3, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertEquals(5, getKeyboardLines());

      // Snap back to the third line.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(2, model.getCurrentLineIndex());
      assertGT(oldTop, newTop);
      assertEquals(6, getKeyboardLines());

      // Snap back to the second line.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(1, model.getCurrentLineIndex());
      assertGT(oldTop, newTop);
      assertEquals(7, getKeyboardLines());

      // Moving back again should not change position since the window is 3
      // lines long and it is already surrounding the second line.
      oldTop = newTop;
      snapBackward(mode);
      newTop = model.getTop();
      assertEquals(1, model.getCurrentLineIndex());
      assertEquals(oldTop, newTop);
      assertEquals(7, getKeyboardLines());
      assertEquals(0, getSpeechLines());
    });

    test('snapToNextLine returns true with text bounds', () => {
      mockLinesCounters();
      model.setTextBounds([]);
      model.setMaxY(defaultHeight);

      assertFalse(mode.snapToNextLine(true));
      assertFalse(mode.snapToNextLine(false));

      setDefaultTextBounds();
      assertTrue(mode.snapToNextLine(true));
      assertTrue(mode.snapToNextLine(false));
    });
  });

  suite('none mode', () => {
    let mode: LineFocusNoneMoveMode;

    setup(() => {
      mode = new LineFocusNoneMoveMode(
          model, styleMode, delegate, textBoundsTracker,
          LineFocusMovement.STATIC);
    });

    test('getMovement returns movement from constructor', () => {
      assertEquals(LineFocusMovement.STATIC, mode.getMovement());

      const cursorMode = new LineFocusNoneMoveMode(
          model, styleMode, delegate, textBoundsTracker,
          LineFocusMovement.CURSOR);
      assertEquals(LineFocusMovement.CURSOR, cursorMode.getMovement());
    });

    test('onActivated resets model', () => {
      model.setSessionActive(true);
      model.setTop(100);
      model.setWindowHeight(100);
      const container = document.createElement('div');

      mode.onActivated(container, 100);

      assertFalse(model.isSessionActive());
      assertEquals(0, model.getTop());
      assertEquals(0, model.getWindowHeight());
    });

    test('onActivated does not update positions', () => {
      const container = createShortContainer();

      mode.onActivated(container, defaultHeight);

      assertEquals(0, model.getMaxY());
      assertEquals(0, model.getMinY());
      assertEquals(0, model.getTextBounds().length);
    });

    test('onActivated notifies delegate of no scroll buffer', () => {
      const container = createShortContainer();
      mode.onActivated(container, defaultHeight);
      // Need to do a direct compare since the starting value is undefined.
      assertTrue(bufferValReceived === false);
    });

    test('onWordBoundary does nothing', () => {
      const container = createShortContainer();
      nodeStore.setDomNode(container, 1);
      const segments = [{
        node: ReadAloudNode.create(container),
        start: 0,
        length: 5,
      }];

      mode.onWordBoundary(segments);

      assertFalse(notifiedContentPositionChange);
      assertFalse(model.getInitiatedScroll());
      assertEquals(0, scrollDiffReceived);
    });

    test('onMouseMove does nothing', () => {
      mode.onMouseMove(101);
      assertFalse(notifiedContentPositionChange);
    });

    test('onScroll does nothing', () => {
      const {scroller, container} = createScrolledContainer();
      mode.onTextLocationsChange(container, defaultHeight);
      setDefaultTextBounds();

      scroller.scrollTop = 15;
      mode.onScroll();

      assertDeepEquals([10, 30, 50], getTextBoundsTops());
      assertFalse(notifiedVisualPositionChange);
      assertFalse(notifiedContentPositionChange);
    });

    test('onScrollEnd does nothing', () => {
      mode.onScrollEnd(101);
      assertFalse(notifiedContentPositionChange);
    });

    test('onTextLocationsChange does nothing', () => {
      const container = createShortContainer();

      mode.onTextLocationsChange(container, defaultHeight);

      assertFalse(!!bufferValReceived);
      assertFalse(notifiedVisualPositionChange);
      assertFalse(notifiedContentPositionChange);
      assertEquals(0, scrollDiffReceived);
      assertEquals(0, model.getMaxY());
      assertEquals(0, model.getMinY());
      assertEquals(0, model.getTextBounds().length);
    });

    test('snapToNextLine does nothing', () => {
      assertFalse(mode.snapToNextLine(true));
      assertFalse(mode.snapToNextLine(false));
      assertEquals(null, model.getCurrentLineIndex());
    });
  });
});
