// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {LineFocusModel, LineFocusTextBoundsTracker} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertNotEquals, assertNull} from 'chrome-untrusted://webui-test/chai_assert.js';

import {createScrolledContainer, createShortContainer, setupTestEnvironment} from './common.js';

suite('LineFocusTextBoundsTracker', () => {
  const defaultHeight = 400;
  let model: LineFocusModel;
  let tracker: LineFocusTextBoundsTracker;

  function getTextBoundsTops(): number[] {
    return model.getTextBounds().map(rect => rect.top);
  }

  // Swaps in placeholder bounds, which syncOrRemeasure() keeps if it skips
  // re-measuring the real lines.
  function assertSyncSkipsRemeasure(): void {
    model.setTextBounds([new DOMRect(0, 500, 10, 10)]);
    tracker.syncOrRemeasure();
    assertDeepEquals([500], getTextBoundsTops());
  }

  setup(() => {
    const {visualBrowserProxy} = setupTestEnvironment();
    // Initialize font size so the threshold for merging text bounds is not
    // zero.
    visualBrowserProxy.fontSize = 1.5;
    model = new LineFocusModel();
    tracker = new LineFocusTextBoundsTracker(model);
  });

  test('getScrollTop returns 0 before measure', () => {
    assertEquals(0, tracker.getScrollTop());
  });

  test('getScrollTop returns 0 when container has no scroller', () => {
    tracker.measure(createShortContainer(), defaultHeight);
    assertEquals(0, tracker.getScrollTop());
  });

  test('getScrollTop returns live scrollTop of scroller ancestor', () => {
    const {scroller, container} = createScrolledContainer();
    scroller.scrollTop = 25;
    tracker.measure(container, defaultHeight);
    assertEquals(25, tracker.getScrollTop());

    scroller.scrollTop = 90;
    assertEquals(90, tracker.getScrollTop());
  });

  test(
      'measure updates model bounds, minY, maxY, and clears scrollingLineY',
      () => {
        const container = createShortContainer();
        model.setScrollingLineY(120);

        tracker.measure(container, defaultHeight);

        assertEquals(container.offsetTop, model.getMinY());
        assertEquals(defaultHeight, model.getMaxY());
        assertEquals(3, model.getTextBounds().length);
        assertNull(model.getScrollingLineY());
      });

  test('measure sets scroll baseline to current scrollTop', () => {
    const {scroller, container} = createScrolledContainer();
    scroller.scrollTop = 100;
    tracker.measure(container, defaultHeight);
    model.setTextBounds([new DOMRect(0, 50, 100, 20)]);

    assertEquals(0, tracker.syncWithScroll());
    assertDeepEquals([50], getTextBoundsTops());

    scroller.scrollTop = 120;
    assertEquals(20, tracker.syncWithScroll());
    assertDeepEquals([30], getTextBoundsTops());
  });

  test('measure clears cached scroller when measured without one', () => {
    const {scroller, container} = createScrolledContainer();
    scroller.scrollTop = 50;
    tracker.measure(container, defaultHeight);

    tracker.measure(createShortContainer(), defaultHeight);
    assertEquals(0, tracker.getScrollTop());
    assertEquals(0, tracker.syncWithScroll());
  });

  test('measure handles empty container', () => {
    const container = document.createElement('p');
    document.body.appendChild(container);
    model.setTextBounds([new DOMRect(0, 10, 100, 20)]);
    model.setScrollingLineY(40);

    tracker.measure(container, defaultHeight);

    assertEquals(container.offsetTop, model.getMinY());
    assertEquals(defaultHeight, model.getMaxY());
    assertDeepEquals([], model.getTextBounds());
    assertNull(model.getScrollingLineY());
  });

  test('measure replaces cached container, height, and dimensions', () => {
    const first = createShortContainer();
    tracker.measure(first, defaultHeight);

    const second = createShortContainer();
    second.appendChild(document.createTextNode('Fourth line\n'));
    tracker.measure(second, 600);

    // Cached dimensions match the second container, so syncOrRemeasure()
    // does not re-measure for the size difference from the first.
    assertSyncSkipsRemeasure();

    // Re-measuring after clearing bounds uses the second container and
    // updated height.
    model.setTextBounds([]);
    tracker.syncOrRemeasure();
    assertEquals(4, model.getTextBounds().length);
    assertEquals(600, model.getMaxY());
  });

  test(
      'syncWithScroll returns 0 before measure without changing bounds', () => {
        model.setTextBounds([new DOMRect(0, 10, 100, 20)]);

        assertEquals(0, tracker.syncWithScroll());
        assertDeepEquals([10], getTextBoundsTops());
      });

  test('syncWithScroll returns 0 when container has no scroller', () => {
    tracker.measure(createShortContainer(), defaultHeight);
    model.setTextBounds([new DOMRect(0, 10, 100, 20)]);

    assertEquals(0, tracker.syncWithScroll());
    assertDeepEquals([10], getTextBoundsTops());
  });

  test('syncWithScroll returns 0 when scrollTop is unchanged', () => {
    const {container} = createScrolledContainer();
    tracker.measure(container, defaultHeight);
    const initialBounds = [new DOMRect(0, 10, 100, 20)];
    model.setTextBounds(initialBounds);

    assertEquals(0, tracker.syncWithScroll());
    assertEquals(initialBounds, model.getTextBounds());
  });

  test(
      'syncWithScroll shifts bounds by scroll delta without mutating prior ' +
          'rects',
      () => {
        const {scroller, container} = createScrolledContainer();
        tracker.measure(container, defaultHeight);
        model.setLastScrollTop(0);
        model.setTextBounds([
          new DOMRect(4, 10, 100, 20),
          new DOMRect(4, 30, 100, 20),
          new DOMRect(4, 50, 100, 20),
        ]);
        const oldBounds = model.getTextBounds();

        scroller.scrollTop = 15;
        assertEquals(15, tracker.syncWithScroll());
        assertDeepEquals([-5, 15, 35], getTextBoundsTops());

        scroller.scrollTop = 5;
        assertEquals(-10, tracker.syncWithScroll());
        assertDeepEquals([5, 25, 45], getTextBoundsTops());

        const shifted = model.getTextBounds()[0]!;
        assertEquals(4, shifted.x);
        assertEquals(100, shifted.width);
        assertEquals(20, shifted.height);
        assertEquals(10, oldBounds[0]!.top);
        assertEquals(0, model.getLastScrollTop());
      });

  test(
      'syncWithScroll returns delta and updates baseline when bounds are empty',
      () => {
        const {scroller, container} = createScrolledContainer();
        tracker.measure(container, defaultHeight);
        model.setTextBounds([]);

        scroller.scrollTop = 30;
        assertEquals(30, tracker.syncWithScroll());
        assertDeepEquals([], model.getTextBounds());
        assertEquals(0, tracker.syncWithScroll());
      });

  test('syncOrRemeasure does nothing before measure', () => {
    tracker.syncOrRemeasure();
    assertDeepEquals([], model.getTextBounds());

    model.setTextBounds([new DOMRect(0, 10, 100, 20)]);
    tracker.syncOrRemeasure();
    assertDeepEquals([10], getTextBoundsTops());
  });

  test(
      'syncOrRemeasure remeasures using cached container and height when empty',
      () => {
        const container = createShortContainer();
        tracker.measure(container, defaultHeight);
        model.setTextBounds([]);
        model.setMaxY(0);
        model.setScrollingLineY(10);

        tracker.syncOrRemeasure();

        assertEquals(3, model.getTextBounds().length);
        assertEquals(defaultHeight, model.getMaxY());
        assertNull(model.getScrollingLineY());
      });

  test('syncOrRemeasure remeasures when container height changes', () => {
    const container = createShortContainer();
    tracker.measure(container, defaultHeight);
    assertEquals(3, model.getTextBounds().length);

    container.appendChild(document.createTextNode('Another line\n'));
    tracker.syncOrRemeasure();
    assertEquals(4, model.getTextBounds().length);

    // A later call at the new height does not re-measure.
    assertSyncSkipsRemeasure();
  });

  test('syncOrRemeasure remeasures when container width changes', () => {
    const container = createShortContainer();
    tracker.measure(container, defaultHeight);
    const initialHeight = container.offsetHeight;
    model.setTextBounds([new DOMRect(0, 500, 10, 10)]);

    container.style.width = `${container.offsetWidth + 100}px`;
    assertEquals(initialHeight, container.offsetHeight);
    tracker.syncOrRemeasure();
    assertEquals(3, model.getTextBounds().length);
    assertNotEquals(500, model.getTextBounds()[0]!.top);

    // A later call at the new width does not re-measure.
    assertSyncSkipsRemeasure();
  });

  test(
      'syncOrRemeasure skips remeasurement and shifts bounds when dimensions ' +
          'are unchanged',
      () => {
        const {scroller, container} = createScrolledContainer();
        tracker.measure(container, defaultHeight);
        model.setTextBounds([new DOMRect(0, 500, 10, 10)]);

        scroller.scrollTop = 50;
        tracker.syncOrRemeasure();
        assertDeepEquals([450], getTextBoundsTops());

        tracker.syncOrRemeasure();
        assertDeepEquals([450], getTextBoundsTops());
      });

  test(
      'syncOrRemeasure resets scroll baseline when remeasuring after resize',
      () => {
        const {scroller, container} = createScrolledContainer();
        tracker.measure(container, defaultHeight);
        model.setScrollingLineY(10);

        scroller.scrollTop = 40;
        container.appendChild(document.createTextNode('Another line\n'));
        tracker.syncOrRemeasure();

        assertEquals(4, model.getTextBounds().length);
        assertNull(model.getScrollingLineY());
        assertEquals(0, tracker.syncWithScroll());
      });
});
