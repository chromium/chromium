// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DragState, WidgetAutoScrollConfig, WidgetDragHost} from 'chrome://new-tab-page/lazy_load.js';
import {computeAutoScrollDelta, computePackWaste, findBestOrder, findScrollContainer, isSameOrder, pickOptimalColumns, placeGridItems, reconcileOrder, simulateSlotDistance, WidgetAutoScroller, WidgetDragController} from 'chrome://new-tab-page/lazy_load.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

const COLUMN_WIDTH = 300;
const GAP_WIDTH = 8;
const ROW_HEIGHT = 200;
// Delay of the timer that processes a drag frame if rAF is stalled.
const FRAME_FALLBACK_MS = 50;

suite('NewTabPageModulesWidgetDragControllerTest', () => {
  suite('SlotMath', () => {
    // 100px columns, 50px rows and 10px gaps. Keys missing from `spans` are
    // 1x1.
    const noSpans = new Map<string, {colSpan: number, rowSpan: number}>();

    function distance(
        order: string[], dragKey: string, cols: number, gx: number, gy: number,
        spans = noSpans, isRtl = false): number {
      return simulateSlotDistance(
          order, dragKey, cols, gx, gy, spans, 50, 100, isRtl, 10);
    }

    function bestOrder(
        order: string[], dragKey: string, gx: number, gy: number,
        isRtl = false): string[]|null {
      return findBestOrder(
          order, dragKey, 2, gx, gy, noSpans, 50, 100, isRtl, 10);
    }

    test('placeGridItems packs 1x1 cards row by row', () => {
      assertDeepEquals(
          [
            ['a', {row: 0, col: 0, colSpan: 1, rowSpan: 1}],
            ['b', {row: 0, col: 1, colSpan: 1, rowSpan: 1}],
            ['c', {row: 1, col: 0, colSpan: 1, rowSpan: 1}],
          ],
          [...placeGridItems(['a', 'b', 'c'], 2, noSpans)]);
    });

    test('placeGridItems mirrors sparse auto-placement of spans', () => {
      // `b` does not fit next to `a` and wraps; `c` does not backfill the
      // hole left in the first row.
      const spans = new Map([['b', {colSpan: 3, rowSpan: 1}]]);
      assertDeepEquals(
          [
            ['a', {row: 0, col: 0, colSpan: 1, rowSpan: 1}],
            ['b', {row: 1, col: 0, colSpan: 3, rowSpan: 1}],
            ['c', {row: 2, col: 0, colSpan: 1, rowSpan: 1}],
          ],
          [...placeGridItems(['a', 'b', 'c'], 3, spans)]);

      // A 1x2 card blocks its column in the next row too, and column spans
      // are clamped to the column count.
      const tall = new Map([
        ['a', {colSpan: 1, rowSpan: 2}],
        ['d', {colSpan: 4, rowSpan: 1}],
      ]);
      assertDeepEquals(
          [
            ['a', {row: 0, col: 0, colSpan: 1, rowSpan: 2}],
            ['b', {row: 0, col: 1, colSpan: 1, rowSpan: 1}],
            ['c', {row: 1, col: 1, colSpan: 1, rowSpan: 1}],
            ['d', {row: 2, col: 0, colSpan: 2, rowSpan: 1}],
          ],
          [...placeGridItems(['a', 'b', 'c', 'd'], 2, tall)]);
    });

    test('computePackWaste counts the holes above the last row', () => {
      // A single row, even a partially filled one, has no holes.
      assertEquals(0, computePackWaste(['a', 'b'], 3, noSpans));
      assertEquals(0, computePackWaste([], 3, noSpans));
      assertEquals(0, computePackWaste(['a', 'b'], 0, noSpans));
      // Neither have full rows followed by a partially filled last row.
      assertEquals(0, computePackWaste(['a', 'b', 'c'], 2, noSpans));
      assertEquals(0, computePackWaste(['a', 'b', 'c', 'd', 'e'], 2, noSpans));

      // `b` wraps below `a` and `c` below `b`, leaving two holes next to `a`.
      const wide = new Map([['b', {colSpan: 3, rowSpan: 1}]]);
      assertEquals(2, computePackWaste(['a', 'b', 'c'], 3, wide));
      // Without `c`, `b` starts the last row, but the holes above it remain.
      assertEquals(2, computePackWaste(['a', 'b'], 3, wide));

      // A 1x2 `a` reaches into the last row, which `c` starts: only its cell
      // above that row is counted, and the first row is full.
      const tall = new Map([['a', {colSpan: 1, rowSpan: 2}]]);
      assertEquals(0, computePackWaste(['a', 'b', 'c'], 2, tall));
      // `c` only fits below `a`, leaving two holes next to the lower half of
      // `a`, which counts as filled.
      const tallAndWide = new Map([
        ['a', {colSpan: 1, rowSpan: 2}],
        ['b', {colSpan: 2, rowSpan: 1}],
        ['c', {colSpan: 3, rowSpan: 1}],
      ]);
      assertEquals(2, computePackWaste(['a', 'b', 'c'], 3, tallAndWide));
    });

    test('pickOptimalColumns fits a single row to its cards', () => {
      assertEquals(0, pickOptimalColumns([], 5, noSpans));
      assertEquals(0, pickOptimalColumns(['a', 'b'], 0, noSpans));
      assertEquals(1, pickOptimalColumns(['a'], 5, noSpans));
      assertEquals(2, pickOptimalColumns(['a', 'b'], 5, noSpans));
      assertEquals(
          5, pickOptimalColumns(['a', 'b', 'c', 'd', 'e'], 5, noSpans));
      const wide = new Map([['a', {colSpan: 3, rowSpan: 2}]]);
      assertEquals(4, pickOptimalColumns(['a', 'b'], 5, wide));
      // Spans are clamped to the available columns.
      assertEquals(2, pickOptimalColumns(['a'], 2, wide));
    });

    test('pickOptimalColumns minimizes holes across rows', () => {
      // Three 2x1 cards leave a hole in a 5-column grid, but none in a
      // 4-column or a 2-column one. The widest of those wins.
      const wide = new Map([
        ['a', {colSpan: 2, rowSpan: 1}],
        ['b', {colSpan: 2, rowSpan: 1}],
        ['c', {colSpan: 2, rowSpan: 1}],
      ]);
      assertEquals(1, computePackWaste(['a', 'b', 'c'], 5, wide));
      assertEquals(0, computePackWaste(['a', 'b', 'c'], 4, wide));
      assertEquals(0, computePackWaste(['a', 'b', 'c'], 2, wide));
      assertEquals(4, pickOptimalColumns(['a', 'b', 'c'], 5, wide));

      // All column counts pack 1x1 cards without holes: the widest wins.
      assertEquals(
          4, pickOptimalColumns(['a', 'b', 'c', 'd', 'e'], 4, noSpans));
    });

    test('pickOptimalColumns fits the widest card', () => {
      // Fewer than 4 columns would not leave holes, but could not fit `b`.
      const wide = new Map([['b', {colSpan: 4, rowSpan: 1}]]);
      assertEquals(3, computePackWaste(['a', 'b', 'c'], 4, wide));
      assertEquals(4, pickOptimalColumns(['a', 'b', 'c'], 4, wide));
      // The widest card is clamped to the available columns.
      assertEquals(3, pickOptimalColumns(['a', 'b', 'c'], 3, wide));
    });

    test('simulateSlotDistance places columns for LTR and RTL', () => {
      // `b` occupies the second column: x = 110 + 50 in LTR, x = 50 in RTL.
      assertEquals(0, distance(['a', 'b'], 'b', 2, 160, 25));
      assertEquals(0, distance(['a', 'b'], 'b', 2, 50, 25, noSpans, true));
      assertEquals(
          Number.POSITIVE_INFINITY, distance(['a', 'b'], 'x', 2, 0, 0));
      assertEquals(
          Number.POSITIVE_INFINITY, distance(['a', 'b'], 'a', 0, 0, 0));
    });

    test('simulateSlotDistance centers multi-span areas', () => {
      // A 2x1 `a` fills the first row, pushing `b` to the second row.
      const wide = new Map([['a', {colSpan: 2, rowSpan: 1}]]);
      assertEquals(0, distance(['a', 'b'], 'a', 2, 105, 25, wide));
      assertEquals(0, distance(['a', 'b'], 'b', 2, 50, 85, wide));
      // In RTL a 2x1 card starting in logical column 0 of 3 covers the two
      // rightmost visual columns.
      assertEquals(0, distance(['a', 'b'], 'a', 3, 215, 25, wide, true));

      // A 1x2 card is centered across both rows and the gap between them.
      const tall = new Map([['a', {colSpan: 1, rowSpan: 2}]]);
      assertEquals(0, distance(['a', 'b'], 'a', 2, 50, 55, tall));
    });

    test('findBestOrder applies hysteresis before switching slots', () => {
      // Slot centers are at x = 50 and x = 160. At x = 110 the second slot is
      // only 10px closer, below the 28px switch threshold.
      assertEquals(null, bestOrder(['a', 'b'], 'a', 110, 25));
      assertDeepEquals(['b', 'a'], bestOrder(['a', 'b'], 'a', 150, 25));
      // RTL mirrors the visual columns.
      assertDeepEquals(['b', 'a'], bestOrder(['a', 'b'], 'a', 50, 25, true));
    });

    test('findBestOrder returns null when already optimal', () => {
      assertEquals(null, bestOrder(['a', 'b'], 'a', 50, 25));
    });

    test('findBestOrder accounts for multi-span neighbors', () => {
      // With a 2x1 `b`, moving `a` after it lands `a` in the second row.
      const wide = new Map([['b', {colSpan: 2, rowSpan: 1}]]);
      assertDeepEquals(
          ['b', 'a'],
          findBestOrder(['a', 'b'], 'a', 2, 50, 85, wide, 50, 100, false, 10));
    });

    test('isSameOrder and reconcileOrder', () => {
      assertTrue(isSameOrder(['a', 'b'], ['a', 'b']));
      assertFalse(isSameOrder(['a', 'b'], ['b', 'a']));
      assertFalse(isSameOrder(['a'], ['a', 'b']));
      assertDeepEquals(
          ['a', 'c', 'd'], reconcileOrder(['a', 'b', 'c'], ['c', 'd', 'a']));
      assertDeepEquals(['b', 'a'], reconcileOrder(['b', 'a'], ['a', 'b']));
    });
  });

  suite('WidgetAutoScroller', () => {
    const config: WidgetAutoScrollConfig = {
      edgePx: 40,
      minStepPx: 4,
      maxStepPx: 16,
    };

    // Delta for a pointer at `clientY` in a container spanning 0px to 500px.
    function delta(
        clientY: number, scrollTop: number = 100, startY: number = 250,
        deltaConfig: WidgetAutoScrollConfig = config): number {
      return computeAutoScrollDelta({
        clientY,
        startY,
        topEdge: 0,
        bottomEdge: 500,
        scrollTop,
        config: deltaConfig,
      });
    }

    function assertNearPx(expected: number, actual: number) {
      assertTrue(
          Math.abs(actual - expected) <= 1,
          `Expected ${actual} to be within 1px of ${expected}`);
    }

    async function flushAnimationFrame() {
      await new Promise(resolve => requestAnimationFrame(resolve));
      await microtasksFinished();
    }

    // Creates a 200px tall scroll container at the top of the viewport that
    // holds 1000px of content.
    function createScrollContainer(): HTMLElement {
      const container = document.createElement('div');
      container.style.position = 'fixed';
      container.style.left = '0';
      container.style.top = '0';
      container.style.width = '100px';
      container.style.height = '200px';
      container.style.overflowY = 'scroll';
      const content = document.createElement('div');
      content.style.height = '1000px';
      container.appendChild(content);
      document.body.appendChild(container);
      return container;
    }

    // Returns a pointer position 1px above the visible bottom edge of
    // `container`, where auto-scroll steps are the largest.
    function getBottomEdgeY(container: HTMLElement): number {
      return Math.min(
                 container.getBoundingClientRect().bottom, window.innerHeight) -
          1;
    }

    setup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
    });

    test('computeAutoScrollDelta scrolls down near the bottom edge', () => {
      // The step grows with the distance into the 40px edge zone, starting at
      // the minimum step and capped at the maximum one.
      assertEquals(0, delta(460));
      assertEquals(4, delta(461));
      assertEquals(8, delta(480));
      assertEquals(16, delta(500));
      assertEquals(16, delta(600));
      // Scrolling down does not depend on the current scroll position.
      assertEquals(8, delta(480, /* scrollTop= */ 0));
    });

    test('computeAutoScrollDelta scrolls up near the top edge', () => {
      assertEquals(0, delta(40));
      assertEquals(-4, delta(39));
      assertEquals(-8, delta(20));
      assertEquals(-16, delta(0));
      assertEquals(-16, delta(-100));
    });

    test('computeAutoScrollDelta does not scroll away from the edges', () => {
      assertEquals(0, delta(250));
      assertEquals(0, delta(41));
      assertEquals(0, delta(459));
      assertEquals(
          0, delta(500, 100, 250, {edgePx: 0, minStepPx: 4, maxStepPx: 16}));
      assertEquals(
          0, delta(0, 100, 250, {edgePx: -10, minStepPx: 4, maxStepPx: 16}));
    });

    test('computeAutoScrollDelta does not scroll up at the top', () => {
      assertEquals(0, delta(20, /* scrollTop= */ 0));
      assertEquals(0, delta(-100, /* scrollTop= */ 0));
    });

    test('computeAutoScrollDelta honors minDragPx and bottomBufferPx', () => {
      const dragConfig: WidgetAutoScrollConfig = {
        ...config,
        minDragPx: 4,
        bottomBufferPx: 8,
      };
      // Downward: the pointer must have moved down by more than 4px...
      assertEquals(0, delta(472, 100, /* startY= */ 470, dragConfig));
      assertEquals(0, delta(474, 100, /* startY= */ 470, dragConfig));
      assertEquals(6, delta(475, 100, /* startY= */ 470, dragConfig));
      // ...unless it is within 8px of the bottom edge.
      assertEquals(0, delta(491, 100, /* startY= */ 491, dragConfig));
      assertEquals(13, delta(492, 100, /* startY= */ 492, dragConfig));
      // Upward: the pointer must have moved up by more than 4px.
      assertEquals(0, delta(20, 100, /* startY= */ 22, dragConfig));
      assertEquals(0, delta(20, 100, /* startY= */ 24, dragConfig));
      assertEquals(-8, delta(20, 100, /* startY= */ 25, dragConfig));
      // Without `minDragPx`, the bottom buffer has no effect.
      const bufferConfig: WidgetAutoScrollConfig = {
        ...config,
        bottomBufferPx: 8,
      };
      assertEquals(8, delta(480, 100, /* startY= */ 480, bufferConfig));
    });

    test('findScrollContainer finds a scroller across shadow roots', () => {
      const scroller = document.createElement('div');
      scroller.style.overflowY = 'auto';
      const shadowHost = document.createElement('div');
      const wrapper = document.createElement('div');
      const element = document.createElement('div');
      wrapper.appendChild(element);
      shadowHost.attachShadow({mode: 'open'}).appendChild(wrapper);
      scroller.appendChild(shadowHost);
      document.body.appendChild(scroller);

      assertEquals(scroller, findScrollContainer(element));
      assertEquals(scroller, findScrollContainer(shadowHost));

      scroller.style.overflowY = 'scroll';
      assertEquals(scroller, findScrollContainer(element));
    });

    test('findScrollContainer falls back to the scrolling element', () => {
      const clipper = document.createElement('div');
      clipper.style.overflowY = 'hidden';
      const element = document.createElement('div');
      clipper.appendChild(element);
      document.body.appendChild(clipper);

      assertTrue(!!document.scrollingElement);
      assertEquals(document.scrollingElement, findScrollContainer(element));
    });

    test('scrolls the container while the pointer is at an edge', async () => {
      const container = createScrollContainer();
      let scrollCount = 0;
      const scroller = new WidgetAutoScroller(config, () => scrollCount++);

      // Nothing scrolls before the interaction starts or away from the edges.
      scroller.update(getBottomEdgeY(container));
      scroller.start(container, 0);
      scroller.update(getBottomEdgeY(container) - 100);
      await flushAnimationFrame();
      assertEquals(0, container.scrollTop);
      assertEquals(0, scrollCount);

      // The container keeps scrolling every frame without further updates.
      scroller.update(getBottomEdgeY(container));
      assertEquals(0, container.scrollTop);
      await flushAnimationFrame();
      assertNearPx(16, container.scrollTop);
      assertEquals(1, scrollCount);
      await flushAnimationFrame();
      assertNearPx(32, container.scrollTop);
      assertEquals(2, scrollCount);

      // Moving to the top edge scrolls back up, until the top is reached.
      scroller.update(0);
      await flushAnimationFrame();
      assertNearPx(16, container.scrollTop);
      assertEquals(3, scrollCount);
      await flushAnimationFrame();
      await flushAnimationFrame();
      assertEquals(0, container.scrollTop);
      const finalScrollCount = scrollCount;
      await flushAnimationFrame();
      assertEquals(0, container.scrollTop);
      assertEquals(finalScrollCount, scrollCount);

      scroller.stop();
    });

    test('stop() ends the scrolling', async () => {
      const container = createScrollContainer();
      let scrollCount = 0;
      const scroller = new WidgetAutoScroller(config, () => scrollCount++);
      scroller.start(container, 0);
      scroller.update(getBottomEdgeY(container));
      await flushAnimationFrame();
      assertEquals(1, scrollCount);
      const scrollTop = container.scrollTop;

      // Stopping cancels the already scheduled frame.
      scroller.stop();
      await flushAnimationFrame();
      assertEquals(scrollTop, container.scrollTop);
      assertEquals(1, scrollCount);

      // Later updates are ignored until the next start().
      scroller.update(getBottomEdgeY(container));
      await flushAnimationFrame();
      assertEquals(scrollTop, container.scrollTop);
      assertEquals(1, scrollCount);

      // Starting without a container does not scroll either.
      scroller.start(null, 0);
      scroller.update(getBottomEdgeY(container));
      await flushAnimationFrame();
      assertEquals(scrollTop, container.scrollTop);
      assertEquals(1, scrollCount);
    });

    test('stop() from onScroll ends the scrolling', async () => {
      const container = createScrollContainer();
      let scrollCount = 0;
      const scroller: WidgetAutoScroller =
          new WidgetAutoScroller(config, () => {
            scrollCount++;
            scroller.stop();
          });
      scroller.start(container, 0);
      scroller.update(getBottomEdgeY(container));
      await flushAnimationFrame();
      assertEquals(1, scrollCount);
      const scrollTop = container.scrollTop;

      await flushAnimationFrame();
      assertEquals(scrollTop, container.scrollTop);
      assertEquals(1, scrollCount);
    });

    test(
        'uses viewport bounds when container is the root scrolling element',
        async () => {
          const root = document.scrollingElement as HTMLElement;
          assertTrue(!!root);
          // Absolutely positioned tall content gives the root scroller overflow
          // while leaving `document.documentElement`'s own border-box height at
          // 0px.
          const tall = document.createElement('div');
          tall.style.position = 'absolute';
          tall.style.top = '0';
          tall.style.height = '3000px';
          tall.style.width = '1px';
          document.body.appendChild(tall);
          root.scrollTop = 0;

          let scrollCount = 0;
          const scroller = new WidgetAutoScroller(config, () => scrollCount++);
          try {
            scroller.start(root, 100);
            // Pointer near the middle of the viewport must NOT trigger downward
            // auto-scroll even though `root.getBoundingClientRect().bottom` is
            // 0.
            scroller.update(Math.floor(window.innerHeight / 2));
            await flushAnimationFrame();
            assertEquals(0, root.scrollTop);
            assertEquals(0, scrollCount);
          } finally {
            scroller.stop();
            root.scrollTop = 0;
          }
        });
  });

  suite('Controller', () => {
    let windowProxy: TestMock<WindowProxy>;
    let reducedMotion: boolean;
    // Whether the host re-renders as soon as the drag state changes.
    let hostUpdates: boolean;
    let grid: HTMLElement;
    let placeholder: HTMLElement;
    let keys: string[];
    let states: DragState[];
    let commits: string[][];
    let spans: Map<string, {colSpan: number, rowSpan: number}>;
    let controller: WidgetDragController;

    setup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      document.body.style.cursor = '';
      document.body.style.userSelect = '';

      reducedMotion = true;
      hostUpdates = true;
      windowProxy = installMock(WindowProxy);
      windowProxy.setResultMapperFor('matchMedia', (query: string) => {
        const mql = new FakeMediaQueryList(query);
        mql.matches =
            query === '(prefers-reduced-motion: reduce)' && reducedMotion;
        return mql;
      });
      windowProxy.setResultMapperFor(
          'setTimeout',
          (callback: () => void, duration: number) =>
              window.setTimeout(callback, duration));
      windowProxy.setResultMapperFor(
          'clearTimeout',
          (id: number|null) => window.clearTimeout(id ?? undefined));

      grid = document.createElement('div');
      grid.id = 'grid';
      grid.style.position = 'absolute';
      grid.style.left = '0';
      grid.style.top = '0';
      grid.style.display = 'grid';
      grid.style.gridTemplateColumns = `repeat(2, ${COLUMN_WIDTH}px)`;
      grid.style.gridAutoRows = `${ROW_HEIGHT}px`;
      grid.style.gap = `${GAP_WIDTH}px`;
      keys = ['a', 'b', 'c', 'd'];
      for (const key of keys) {
        const card = document.createElement('div');
        card.className = 'grid-item';
        card.dataset['moduleId'] = key;
        card.appendChild(document.createElement('button'));
        card.addEventListener(
            'pointerdown', e => controller.onCardPointerdown(e));
        card.addEventListener('dragstart', e => controller.onCardDragstart(e));
        grid.appendChild(card);
      }
      document.body.appendChild(grid);
      placeholder = document.createElement('div');
      document.body.appendChild(placeholder);

      states = [];
      commits = [];
      spans = new Map();
      const host: WidgetDragHost = {
        getGrid: () => grid,
        captureFlipRects: (skip?: HTMLElement) => {
          const rects = new Map<HTMLElement, DOMRect>();
          for (const item of Array.from(grid.children) as HTMLElement[]) {
            if (item !== skip) {
              rects.set(item, item.getBoundingClientRect());
            }
          }
          return rects;
        },
        getPlaceholder: () => placeholder,
        getVisibleKeys: () => keys,
        getActiveColumnCount: () => 2,
        getColumnWidth: () => COLUMN_WIDTH,
        getGapWidth: () => GAP_WIDTH,
        getCardSpans: () => {
          return new Map(keys.map(
              key => [key, spans.get(key) ?? {colSpan: 1, rowSpan: 1}]));
        },
        getRowHeight: () => ROW_HEIGHT,
        getUpdateComplete: () => Promise.resolve(true),
        onDragStateChanged: (state: DragState) => {
          states.push(state);
          for (const card of grid.querySelectorAll<HTMLElement>('.grid-item')) {
            const idx = state.previewOrder?.indexOf(card.dataset['moduleId']!);
            card.style.order = idx !== undefined && idx >= 0 ? `${idx}` : '';
          }
          if (hostUpdates) {
            controller.onHostUpdated();
          }
        },
        onOrderCommitted: (order: string[]) => commits.push(order),
      };
      controller = new WidgetDragController(host);
    });

    teardown(() => {
      controller.destroy();
      window.getSelection()?.removeAllRanges();
      WindowProxy.setInstance(new WindowProxy());
    });

    function getCard(key: string): HTMLElement {
      const card = grid.querySelector<HTMLElement>(`[data-module-id="${key}"]`);
      assertTrue(!!card);
      return card;
    }

    function assertNearPx(expected: number, actual: number) {
      assertTrue(
          Math.abs(actual - expected) <= 1,
          `Expected ${actual} to be within 1px of ${expected}`);
    }

    function pointer(
        target: EventTarget, type: string, clientX: number, clientY: number,
        init: PointerEventInit = {}) {
      target.dispatchEvent(new PointerEvent(type, {
        bubbles: true,
        composed: true,
        button: 0,
        isPrimary: true,
        pointerId: 1,
        clientX,
        clientY,
        ...init,
      }));
    }

    async function flushAnimationFrame() {
      await new Promise(resolve => requestAnimationFrame(resolve));
      await microtasksFinished();
    }

    // Presses card `a` at its center and moves the pointer by (dx, dy).
    async function liftA(dx: number, dy: number) {
      pointer(getCard('a'), 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 150 + dx, 100 + dy);
      await flushAnimationFrame();
    }

    function pressEscape(init: KeyboardEventInit = {}): KeyboardEvent {
      const event = new KeyboardEvent('keydown', {
        key: 'Escape',
        bubbles: true,
        composed: true,
        cancelable: true,
        ...init,
      });
      document.body.dispatchEvent(event);
      return event;
    }

    // Clicks the button of card `b` and returns the click event.
    function clickButton(): MouseEvent {
      const event = new MouseEvent(
          'click', {bubbles: true, composed: true, cancelable: true});
      getCard('b').querySelector('button')!.dispatchEvent(event);
      return event;
    }

    test('ignores sub-threshold moves and filtered pointers', async () => {
      pointer(getCard('a'), 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 153, 103);
      pointer(window, 'pointerup', 153, 103);
      pointer(getCard('a'), 'pointerdown', 150, 100, {button: 2});
      pointer(window, 'pointermove', 250, 100);
      pointer(getCard('a'), 'pointerdown', 150, 100, {isPrimary: false});
      pointer(window, 'pointermove', 250, 100);
      pointer(getCard('a').querySelector('button')!, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 250, 100);
      await flushAnimationFrame();

      assertEquals(null, controller.activeKey);
      assertEquals(0, states.length);
      assertEquals('', document.body.style.cursor);
    });

    test('does not drag from interactive custom elements', async () => {
      const tagNames =
          ['cr-checkbox', 'cr-toggle', 'cr-search-field', 'cr-input'];
      for (const tagName of tagNames) {
        const control = document.createElement(tagName);
        getCard('a').appendChild(control);
        pointer(control, 'pointerdown', 150, 100);
        pointer(window, 'pointermove', 250, 100);
        pointer(window, 'pointerup', 250, 100);
      }
      await flushAnimationFrame();

      assertEquals(null, controller.activeKey);
      assertEquals(0, states.length);
      assertEquals('', document.body.style.cursor);
    });

    test('leaves resizing to the module wrapper', async () => {
      const handle = document.createElement('div');
      handle.id = 'resizeHandle';
      getCard('a').appendChild(handle);
      pointer(handle, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 250, 100);
      pointer(window, 'pointerup', 250, 100);

      getCard('b').setAttribute('resizing', '');
      pointer(getCard('b'), 'pointerdown', 458, 100);
      pointer(window, 'pointermove', 558, 100);
      pointer(window, 'pointerup', 558, 100);
      await flushAnimationFrame();

      assertEquals(null, controller.activeKey);
      assertEquals(0, states.length);
      assertEquals('', document.body.style.cursor);
    });

    test('ignores secondary pointers mid-drag', async () => {
      await liftA(10, 0);
      assertEquals('a', controller.activeKey);
      pointer(window, 'pointermove', 500, 400, {pointerId: 2});
      pointer(window, 'pointerup', 500, 400, {pointerId: 2});
      await flushAnimationFrame();
      assertEquals('a', controller.activeKey);
      assertDeepEquals(['a', 'b', 'c', 'd'], controller.previewOrder);
    });

    test('lifts, previews, and commits a reorder on pointerup', async () => {
      await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
      assertEquals('a', controller.activeKey);
      assertEquals('lifted', states.at(-1)!.dragPhase);
      assertEquals(1, states.at(-1)!.draggedColSpan);
      assertEquals(1, states.at(-1)!.draggedRowSpan);
      assertEquals('grabbing', document.body.style.cursor);
      // The floating card keeps the size of its grid area.
      assertTrue(getCard('a').style.width.endsWith('px'));
      assertTrue(getCard('a').style.height.endsWith('px'));
      assertNearPx(COLUMN_WIDTH, parseFloat(getCard('a').style.width));
      assertNearPx(ROW_HEIGHT, parseFloat(getCard('a').style.height));
      assertTrue(getCard('a').style.transform.startsWith('translate3d'));
      assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

      // Moving one row down lands `a` in the first column of the second row.
      pointer(window, 'pointermove', 150, 100 + ROW_HEIGHT + GAP_WIDTH);
      pointer(window, 'pointerup', 150, 100 + ROW_HEIGHT + GAP_WIDTH);
      await microtasksFinished();

      assertDeepEquals([['b', 'c', 'a', 'd']], commits);
      assertEquals(null, controller.activeKey);
      assertDeepEquals(
          {
            draggedKey: null,
            dragPhase: 'idle',
            draggedColSpan: 1,
            draggedRowSpan: 1,
            previewOrder: null,
          },
          states.at(-1));
      assertEquals('', getCard('a').style.transform);
      assertEquals('', getCard('a').style.width);
      assertEquals('', getCard('a').style.height);
      assertEquals('', document.body.style.cursor);
    });

    test('lifts a multi-span card with its spans', async () => {
      spans.set('a', {colSpan: 2, rowSpan: 1});
      getCard('a').style.gridColumn = 'span 2';
      await liftA(10, 0);

      assertEquals('a', controller.activeKey);
      assertEquals(2, states.at(-1)!.draggedColSpan);
      assertEquals(1, states.at(-1)!.draggedRowSpan);
      assertTrue(getCard('a').style.width.endsWith('px'));
      assertTrue(getCard('a').style.height.endsWith('px'));
      assertNearPx(
          2 * COLUMN_WIDTH + GAP_WIDTH, parseFloat(getCard('a').style.width));
      assertNearPx(ROW_HEIGHT, parseFloat(getCard('a').style.height));

      // `a` fills a whole row, so the 1x1 cards only fill the first two rows
      // once it is dropped two rows down, after all of them.
      const y = 100 + 2 * (ROW_HEIGHT + GAP_WIDTH);
      pointer(window, 'pointermove', 160, y);
      pointer(window, 'pointerup', 160, y);
      await microtasksFinished();
      assertDeepEquals([['b', 'c', 'd', 'a']], commits);
    });

    ['pointercancel', 'blur', 'resize'].forEach(type => {
      test(`reverts without committing on ${type}`, async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

        if (type === 'pointercancel') {
          pointer(window, type, 458, 100);
        } else {
          window.dispatchEvent(new Event(type));
        }
        assertDeepEquals(['a', 'b', 'c', 'd'], controller.previewOrder);
        await microtasksFinished();

        assertDeepEquals([], commits);
        assertEquals(null, controller.activeKey);
        assertEquals('', document.body.style.cursor);
      });
    });

    suite('Escape', () => {
      // Number of Escape presses that reached the bubble phase on the window.
      let bubbledKeydowns: number;
      const onKeydown = () => bubbledKeydowns++;

      setup(() => {
        bubbledKeydowns = 0;
        window.addEventListener('keydown', onKeydown);
      });

      teardown(() => {
        window.removeEventListener('keydown', onKeydown);
      });

      test('cancels a lifted drag until the pointer is released', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
        let clicks = 0;
        getCard('b').querySelector('button')!.addEventListener(
            'click', () => clicks++);

        const escape = pressEscape();
        assertTrue(escape.defaultPrevented);
        assertEquals(0, bubbledKeydowns);
        assertDeepEquals(['a', 'b', 'c', 'd'], controller.previewOrder);
        await microtasksFinished();

        assertDeepEquals([], commits);
        assertEquals(null, controller.activeKey);
        assertEquals('idle', states.at(-1)!.dragPhase);
        assertEquals('', getCard('a').style.transform);
        // The pointer is still down: the cursor is restored, but text cannot
        // be selected yet.
        assertEquals('', document.body.style.cursor);
        assertEquals('none', document.body.style.userSelect);

        // Moving or releasing the pointer does not resume or commit the drag,
        // and releasing another pointer does not end the suppression.
        pointer(window, 'pointermove', 150, 100 + ROW_HEIGHT + GAP_WIDTH);
        pointer(window, 'pointerup', 458, 100, {pointerId: 2});
        assertEquals(null, controller.activeKey);
        assertEquals('none', document.body.style.userSelect);

        // The click that follows the release of the pointer is suppressed.
        pointer(window, 'pointerup', 150, 100 + ROW_HEIGHT + GAP_WIDTH);
        assertEquals('', document.body.style.userSelect);
        assertTrue(clickButton().defaultPrevented);
        assertEquals(0, clicks);
        await microtasksFinished();
        assertDeepEquals([], commits);

        // Later clicks and Escape presses are not affected.
        assertFalse(clickButton().defaultPrevented);
        assertEquals(1, clicks);
        assertFalse(pressEscape().defaultPrevented);
        assertEquals(1, bubbledKeydowns);
      });

      ['blur', 'pointerdown', 'abort'].forEach(type => {
        test(`restores text selection on ${type}`, async () => {
          await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
          assertTrue(pressEscape().defaultPrevented);
          assertEquals('none', document.body.style.userSelect);

          if (type === 'blur') {
            window.dispatchEvent(new Event(type));
          } else if (type === 'pointerdown') {
            pointer(window, 'pointerdown', 10, 10, {pointerId: 2});
          } else {
            controller.abort();
          }
          assertEquals('', document.body.style.userSelect);
          assertEquals('', document.body.style.cursor);

          // The pointer is no longer tracked.
          document.body.style.userSelect = 'text';
          pointer(window, 'pointerup', 458, 100);
          assertEquals('text', document.body.style.userSelect);
          await microtasksFinished();
          assertEquals(null, controller.activeKey);
          assertDeepEquals([], commits);
        });
      });

      test('is ignored with a modifier or while composing', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        const inits: KeyboardEventInit[] = [
          {shiftKey: true},
          {metaKey: true},
          {ctrlKey: true},
          {altKey: true},
          {isComposing: true},
        ];
        inits.forEach((init, i) => {
          assertFalse(pressEscape(init).defaultPrevented);
          assertEquals(i + 1, bubbledKeydowns);
        });
        assertEquals('a', controller.activeKey);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

        // The pointer can still drop the card.
        pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        await microtasksFinished();
        assertDeepEquals([['b', 'a', 'c', 'd']], commits);
      });

      test('is ignored before the drag threshold', async () => {
        pointer(getCard('a'), 'pointerdown', 150, 100);
        pointer(window, 'pointermove', 153, 103);

        assertFalse(pressEscape().defaultPrevented);
        assertEquals(1, bubbledKeydowns);
        assertEquals(0, states.length);

        // The pointer can still lift and drop the card.
        pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        await flushAnimationFrame();
        assertEquals('a', controller.activeKey);
        pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        await microtasksFinished();
        assertDeepEquals([['b', 'a', 'c', 'd']], commits);
      });

      test('is ignored while the card is dropping', async () => {
        reducedMotion = false;
        windowProxy.setResultFor('setTimeout', 42);
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        pointer(window, 'pointerup', 458, 100);
        await microtasksFinished();
        assertEquals('dropping', states.at(-1)!.dragPhase);
        const stateCount = states.length;

        assertFalse(pressEscape().defaultPrevented);
        assertEquals(1, bubbledKeydowns);
        // The drop keeps settling toward the slot it was dropped into.
        assertEquals(stateCount, states.length);
        assertEquals('a', controller.activeKey);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
        assertEquals('', document.body.style.userSelect);
      });
    });

    test('does not commit a no-op drop', async () => {
      await liftA(10, 10);
      assertEquals('a', controller.activeKey);
      pointer(window, 'pointerup', 160, 110);
      await microtasksFinished();
      assertDeepEquals([], commits);
      assertEquals(null, controller.activeKey);
    });

    test('syncVisibleKeys reconciles other key changes', async () => {
      await liftA(10, 0);
      keys = ['a', 'b', 'c', 'e'];
      controller.syncVisibleKeys(keys);
      assertEquals('a', controller.activeKey);
      assertDeepEquals(['a', 'b', 'c', 'e'], controller.previewOrder);
      assertDeepEquals(['a', 'b', 'c', 'e'], states.at(-1)!.previewOrder);
    });

    test('syncVisibleKeys aborts when the dragged key disappears', async () => {
      await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
      keys = ['b', 'c', 'd'];
      controller.syncVisibleKeys(keys);
      await microtasksFinished();

      assertEquals(null, controller.activeKey);
      assertEquals(null, controller.previewOrder);
      assertEquals('idle', states.at(-1)!.dragPhase);
      assertEquals('', getCard('a').style.transform);
      assertEquals('', document.body.style.cursor);
      assertDeepEquals([], commits);
    });

    test('abort cleans up styles and timers without committing', async () => {
      reducedMotion = false;
      windowProxy.setResultFor('setTimeout', 42);
      await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
      pointer(window, 'pointerup', 458, 100);
      await microtasksFinished();
      // The drop is settling toward the placeholder on a timer.
      assertEquals('dropping', states.at(-1)!.dragPhase);
      assertEquals('a', controller.activeKey);

      // Forget the frame fallback timer that was cleared while dragging.
      windowProxy.resetResolver('clearTimeout');
      controller.abort();
      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
      assertEquals(null, controller.activeKey);
      assertEquals('idle', states.at(-1)!.dragPhase);
      const card = getCard('a');
      assertEquals('', card.style.transform);
      assertEquals('', card.style.left);
      assertEquals('', card.style.width);
      assertEquals('', card.style.height);
      assertEquals('', document.body.style.cursor);
      assertEquals('', document.body.style.userSelect);
      await microtasksFinished();
      assertDeepEquals([], commits);
    });

    suite('FlipGlides', () => {
      // Grid item that is not a card, like a trailing slotted element.
      let trailing: HTMLElement;

      setup(() => {
        reducedMotion = false;
        // `a` spans both columns, so the trailing element shares the last row
        // with `d`.
        spans.set('a', {colSpan: 2, rowSpan: 1});
        getCard('a').style.gridColumn = 'span 2';
        trailing = document.createElement('div');
        trailing.style.order = `${keys.length}`;
        grid.appendChild(trailing);
      });

      // Moves `a` one row down, below `b`, which pushes the trailing element
      // onto a row of its own.
      async function liftABelowB() {
        await liftA(0, ROW_HEIGHT + GAP_WIDTH);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
      }

      test('glides every element the host captures on reorder', async () => {
        await liftABelowB();
        assertEquals(1, getCard('b').getAnimations().length);
        assertEquals(1, getCard('c').getAnimations().length);
        assertEquals(1, trailing.getAnimations().length);
        // The lifted card follows the pointer instead.
        assertEquals(0, getCard('a').getAnimations().length);
      });

      test('cancelFlipAnimations() cancels the running glides', async () => {
        await liftABelowB();
        const glides =
            [getCard('b'), trailing].map(item => item.getAnimations()[0]!);

        controller.cancelFlipAnimations();
        for (const glide of glides) {
          assertEquals('idle', glide.playState);
        }
        assertEquals(0, getCard('b').getAnimations().length);
        assertEquals(0, trailing.getAnimations().length);
      });

      test('cancelFlipAnimations() drops the pending glides', async () => {
        hostUpdates = false;
        await liftABelowB();
        assertEquals(0, getCard('b').getAnimations().length);

        controller.cancelFlipAnimations();
        controller.onHostUpdated();
        assertEquals(0, getCard('b').getAnimations().length);
        assertEquals(0, trailing.getAnimations().length);
      });

      test('cancels lingering glides when the next card lifts', async () => {
        await liftABelowB();
        // Pause the glide so that it is still in flight after the drop.
        const glide = trailing.getAnimations()[0]!;
        glide.pause();

        // With reduced motion the drop settles right away. That alone does
        // not cancel the glide.
        reducedMotion = true;
        pointer(window, 'pointerup', 150, 100 + ROW_HEIGHT + GAP_WIDTH);
        await microtasksFinished();
        assertEquals(null, controller.activeKey);
        assertEquals('paused', glide.playState);

        await liftA(10, 0);
        assertEquals('a', controller.activeKey);
        assertEquals('idle', glide.playState);
      });
    });

    suite('PointerCapture', () => {
      // IDs of the pointers captured by the grid.
      let captured: Set<number>;

      setup(() => {
        captured = new Set();
        grid.setPointerCapture = (pointerId: number) => {
          captured.add(pointerId);
        };
        grid.hasPointerCapture = (pointerId: number) => captured.has(pointerId);
        grid.releasePointerCapture = (pointerId: number) => {
          captured.delete(pointerId);
        };
      });

      test('captures the pointer on the grid once the card lifts', async () => {
        pointer(getCard('a'), 'pointerdown', 150, 100);
        assertEquals(0, captured.size);
        pointer(window, 'pointermove', 153, 103);
        assertEquals(0, captured.size);

        pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        assertEquals('a', controller.activeKey);
        assertDeepEquals([1], [...captured]);

        await flushAnimationFrame();
        pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        assertEquals(0, captured.size);
        await microtasksFinished();
        assertDeepEquals([['b', 'a', 'c', 'd']], commits);
      });

      ['pointercancel', 'blur', 'abort'].forEach(type => {
        test(`releases the pointer on ${type}`, async () => {
          await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
          assertDeepEquals([1], [...captured]);

          if (type === 'pointercancel') {
            pointer(window, type, 458, 100);
          } else if (type === 'blur') {
            window.dispatchEvent(new Event(type));
          } else {
            controller.abort();
          }
          assertEquals(0, captured.size);
          await microtasksFinished();
          assertEquals(null, controller.activeKey);
          assertDeepEquals([], commits);
        });
      });

      test('releases the pointer on Escape while it is down', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertDeepEquals([1], [...captured]);

        assertTrue(pressEscape().defaultPrevented);
        assertEquals(0, captured.size);
        assertEquals('none', document.body.style.userSelect);

        pointer(window, 'pointerup', 458, 100);
        await microtasksFinished();
        assertEquals(null, controller.activeKey);
        assertDeepEquals([], commits);
      });

      test('cancels the drag when the grid loses capture', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

        // Losing the capture of another pointer is ignored.
        pointer(grid, 'lostpointercapture', 458, 100, {pointerId: 2});
        assertEquals('a', controller.activeKey);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

        pointer(grid, 'lostpointercapture', 458, 100);
        assertDeepEquals(['a', 'b', 'c', 'd'], controller.previewOrder);
        await microtasksFinished();
        assertEquals(null, controller.activeKey);
        assertEquals('idle', states.at(-1)!.dragPhase);
        assertEquals('', document.body.style.cursor);
        assertDeepEquals([], commits);

        // The released pointer no longer commits anything.
        pointer(window, 'pointerup', 458, 100);
        await microtasksFinished();
        assertDeepEquals([], commits);
      });

      test('ignores a lost capture bubbling from a descendant', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        const stateCount = states.length;

        pointer(getCard('b'), 'lostpointercapture', 458, 100);
        assertEquals(stateCount, states.length);
        assertEquals('a', controller.activeKey);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
        assertTrue(captured.has(1));

        // The pointer can still drop the card.
        pointer(window, 'pointerup', 458, 100);
        await microtasksFinished();
        assertDeepEquals([['b', 'a', 'c', 'd']], commits);
      });

      test('ignores a lost capture once the card is dropped', async () => {
        reducedMotion = false;
        windowProxy.setResultFor('setTimeout', 42);
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        pointer(window, 'pointerup', 458, 100);
        assertEquals(0, captured.size);
        await microtasksFinished();
        assertEquals('dropping', states.at(-1)!.dragPhase);
        const stateCount = states.length;

        pointer(grid, 'lostpointercapture', 458, 100);
        assertEquals(stateCount, states.length);
        assertEquals('a', controller.activeKey);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
      });
    });

    suite('FrameFallback', () => {
      // Callbacks of the pending frame fallback timers, by timer ID. These
      // timers only fire when a test fires them.
      let timers: Map<number, () => void>;

      setup(() => {
        timers = new Map();
        // Negative IDs cannot collide with those of real timers.
        let nextTimerId = -1;
        windowProxy.setResultMapperFor(
            'setTimeout', (callback: () => void, duration: number) => {
              if (duration !== FRAME_FALLBACK_MS) {
                return window.setTimeout(callback, duration);
              }
              timers.set(nextTimerId, callback);
              return nextTimerId--;
            });
        windowProxy.setResultMapperFor('clearTimeout', (id: number|null) => {
          if (id === null || !timers.delete(id)) {
            window.clearTimeout(id ?? undefined);
          }
        });
      });

      function fireTimer() {
        assertEquals(1, timers.size);
        const [id, callback] = [...timers][0]!;
        timers.delete(id);
        callback();
      }

      test('clears the fallback timer once the frame ran', async () => {
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
        assertEquals(1, windowProxy.getCallCount('setTimeout'));
        assertEquals(
            FRAME_FALLBACK_MS, windowProxy.getArgs('setTimeout')[0][1]);
        assertEquals(0, timers.size);
      });

      test('processes drag frames on a timer if rAF is stalled', () => {
        // Stall animation frames: none of the requested callbacks ever runs.
        const originalRequestAnimationFrame = window.requestAnimationFrame;
        const originalCancelAnimationFrame = window.cancelAnimationFrame;
        let nextFrameId = 1;
        const cancelledFrameIds: number[] = [];
        window.requestAnimationFrame = () => nextFrameId++;
        window.cancelAnimationFrame = (id: number) => {
          cancelledFrameIds.push(id);
        };

        try {
          pointer(getCard('a'), 'pointerdown', 150, 100);
          pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
          // The card is lifted, but the frame reordering it did not run yet.
          assertEquals('a', controller.activeKey);
          assertDeepEquals(['a', 'b', 'c', 'd'], controller.previewOrder);
          assertEquals(1, timers.size);

          // Further moves do not schedule another frame or timer.
          pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 101);
          assertEquals(1, timers.size);

          // The timer processes the frame in place of the stalled rAF.
          fireTimer();
          assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
          assertEquals(1, cancelledFrameIds.length);
          assertEquals(0, timers.size);

          // The next move schedules a new frame, whose timer is cleared when
          // the drag is torn down.
          pointer(window, 'pointermove', 150, 100);
          assertEquals(1, timers.size);
          controller.abort();
          assertEquals(0, timers.size);
          assertEquals(null, controller.activeKey);
          assertDeepEquals([], commits);
        } finally {
          controller.destroy();
          window.requestAnimationFrame = originalRequestAnimationFrame;
          window.cancelAnimationFrame = originalCancelAnimationFrame;
        }
      });

      test('clears the fallback timer when the drag ends', async () => {
        await liftA(10, 0);
        pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        assertEquals(1, timers.size);

        // Dropping processes the pending frame right away.
        pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        assertEquals(0, timers.size);
        assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);
      });
    });

    test(
        'applies floating attributes and pointer transform synchronously',
        async () => {
          const cardA = getCard('a');
          pointer(cardA, 'pointerdown', 150, 100);
          pointer(window, 'pointermove', 170, 110);

          // `drag-floating` and the initial transform are set synchronously on
          // lift before any animation frame runs.
          assertTrue(cardA.hasAttribute('drag-floating'));
          assertEquals('translate3d(20px, 10px, 0px)', cardA.style.transform);

          // Subsequent pointer moves update the transform immediately.
          pointer(window, 'pointermove', 200, 130);
          assertEquals('translate3d(50px, 30px, 0px)', cardA.style.transform);

          pointer(window, 'pointerup', 200, 130);
          await microtasksFinished();
          assertFalse(cardA.hasAttribute('drag-floating'));
          assertFalse(cardA.hasAttribute('dropping'));
          assertFalse(cardA.hasAttribute('lifted'));
          assertEquals('', cardA.style.transform);
        });

    test('does not drag from slotted module content', async () => {
      const cardA = getCard('a');

      const emptyRoot = document.createElement('div');
      const whitespaceRoot = document.createElement('div');
      whitespaceRoot.textContent = '  \n\t ';
      const textRoot = document.createElement('div');
      textRoot.textContent = 'Direct text on root';

      const lightRoot = document.createElement('div');
      const lightDiv = document.createElement('div');
      const lightParagraph = document.createElement('p');
      lightParagraph.textContent = 'Task description';
      lightRoot.append(lightDiv, lightParagraph);

      const shadowHost = document.createElement('div');
      const shadowRoot = shadowHost.attachShadow({mode: 'open'});
      const shadowDiv = document.createElement('div');
      const shadowSpan = document.createElement('span');
      shadowSpan.textContent = 'Shadow text';
      shadowDiv.appendChild(shadowSpan);
      shadowRoot.appendChild(shadowDiv);

      const shadowTextHost = document.createElement('div');
      const shadowTextRoot = shadowTextHost.attachShadow({mode: 'open'});
      const shadowTextNode = document.createTextNode('Direct shadow text');
      shadowTextRoot.appendChild(shadowTextNode);

      const fakeHeaderHost = document.createElement('div');
      const fakeHeaderRoot = fakeHeaderHost.attachShadow({mode: 'open'});
      const fakeHeaderTitleContainer = document.createElement('div');
      fakeHeaderTitleContainer.id = 'titleContainer';
      fakeHeaderRoot.appendChild(fakeHeaderTitleContainer);

      cardA.append(
          emptyRoot, whitespaceRoot, textRoot, lightRoot, shadowHost,
          shadowTextHost, fakeHeaderHost);

      const targets: EventTarget[] = [
        emptyRoot,
        whitespaceRoot,
        textRoot,
        lightDiv,
        lightParagraph,
        shadowHost,
        shadowDiv,
        shadowSpan,
        shadowTextHost,
        shadowTextNode,
        fakeHeaderTitleContainer,
      ];
      for (const target of targets) {
        pointer(target, 'pointerdown', 150, 100);
        pointer(window, 'pointermove', 250, 100);
        pointer(window, 'pointerup', 250, 100);
      }
      await flushAnimationFrame();

      assertEquals(null, controller.activeKey);
      assertEquals(0, states.length);
      assertEquals('', document.body.style.cursor);
    });

    test('drags from card shadowRoot frame but not resizeHandle', async () => {
      const cardA = getCard('a');
      const shadow = cardA.attachShadow({mode: 'open'});
      const frame = document.createElement('div');
      frame.id = 'moduleElement';
      frame.appendChild(document.createElement('slot'));
      const dragGrip = document.createElement('div');
      dragGrip.id = 'dragGrip';
      const resizeHandle = document.createElement('div');
      resizeHandle.id = 'resizeHandle';
      const resizeChild = document.createElement('span');
      resizeHandle.appendChild(resizeChild);
      shadow.append(frame, dragGrip, resizeHandle);

      for (const target of [resizeHandle, resizeChild]) {
        pointer(target, 'pointerdown', 150, 100);
        pointer(window, 'pointermove', 250, 100);
        pointer(window, 'pointerup', 250, 100);
      }
      await flushAnimationFrame();
      assertEquals(null, controller.activeKey);
      assertEquals(0, states.length);

      pointer(dragGrip, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
      await flushAnimationFrame();
      assertEquals('a', controller.activeKey);
      pointer(window, 'pointercancel', 150, 100);
      await microtasksFinished();
      assertEquals(null, controller.activeKey);

      pointer(frame, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
      await flushAnimationFrame();
      assertEquals('a', controller.activeKey);
      assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

      pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
      await microtasksFinished();
      assertDeepEquals([['b', 'a', 'c', 'd']], commits);
    });

    test('drags from module header empty bar only', async () => {
      const prevWidgetPlatformEnabled =
          loadTimeData.valueExists('widgetPlatformEnabled') ?
          loadTimeData.getBoolean('widgetPlatformEnabled') :
          false;
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      try {
        const cardA = getCard('a');
        const moduleRoot = document.createElement('div');
        const moduleShadow = moduleRoot.attachShadow({mode: 'open'});
        const header = document.createElement('ntp-module-header');
        header.headerText = 'Calendar';

        const titleIcon = document.createElement('img');
        titleIcon.slot = 'title-icon';
        const headerActions = document.createElement('div');
        headerActions.slot = 'title-actions';
        const updatedSpan = document.createElement('span');
        updatedSpan.textContent = 'Updated';
        const refreshButton = document.createElement('button');
        refreshButton.textContent = 'Refresh';
        headerActions.append(updatedSpan, refreshButton);
        header.append(titleIcon, headerActions);

        moduleShadow.appendChild(header);
        cardA.appendChild(moduleRoot);
        await microtasksFinished();

        const titleContainer =
            header.shadowRoot.querySelector<HTMLElement>('#titleContainer');
        const headerSpacer =
            header.shadowRoot.querySelector<HTMLElement>('#headerSpacer');
        assertTrue(!!titleContainer);
        assertTrue(!!headerSpacer);

        for (const target of [titleContainer, headerSpacer]) {
          pointer(target, 'pointerdown', 150, 100);
          pointer(window, 'pointermove', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
          await flushAnimationFrame();
          assertEquals('a', controller.activeKey);
          pointer(window, 'pointercancel', 150, 100);
          await microtasksFinished();
          assertEquals(null, controller.activeKey);
        }

        const stateCount = states.length;
        const blockedTargets: EventTarget[] = [
          header,
          header.$.title,
          header.$.menuButton,
          header.$.actionMenu,
          titleIcon,
          headerActions,
          updatedSpan,
          refreshButton,
        ];
        for (const target of blockedTargets) {
          pointer(target, 'pointerdown', 150, 100);
          pointer(window, 'pointermove', 250, 100);
          pointer(window, 'pointerup', 250, 100);
        }
        await flushAnimationFrame();
        assertEquals(null, controller.activeKey);
        assertEquals(stateCount, states.length);
      } finally {
        loadTimeData.overrideValues(
            {widgetPlatformEnabled: prevWidgetPlatformEnabled});
      }
    });

    test('prevents native dragstart only on draggable surfaces', async () => {
      const prevWidgetPlatformEnabled =
          loadTimeData.valueExists('widgetPlatformEnabled') ?
          loadTimeData.getBoolean('widgetPlatformEnabled') :
          false;
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      try {
        const cardA = getCard('a');
        const cardB = getCard('b');

        const shadow = cardA.attachShadow({mode: 'open'});
        const frame = document.createElement('div');
        frame.id = 'moduleElement';
        frame.appendChild(document.createElement('slot'));
        shadow.appendChild(frame);

        const moduleRoot = document.createElement('div');
        const header = document.createElement('ntp-module-header');
        header.headerText = 'Calendar';
        const titleIcon = document.createElement('img');
        titleIcon.slot = 'title-icon';
        header.appendChild(titleIcon);
        const contentDiv = document.createElement('div');
        const textNode = document.createTextNode('Draggable text');
        contentDiv.appendChild(textNode);
        const link = document.createElement('a');
        link.href = '#';
        link.textContent = 'Event';
        const input = document.createElement('input');
        const textarea = document.createElement('textarea');
        moduleRoot.append(header, contentDiv, link, input, textarea);
        cardA.appendChild(moduleRoot);
        await microtasksFinished();

        const titleContainer =
            header.shadowRoot.querySelector<HTMLElement>('#titleContainer');
        assertTrue(!!titleContainer);

        const cardBModule = document.createElement('div');
        const cardBContent = document.createElement('div');
        cardBContent.textContent = 'Other card';
        cardBModule.appendChild(cardBContent);
        cardB.appendChild(cardBModule);

        function dispatchDragstart(target: EventTarget): boolean {
          const event = new DragEvent('dragstart', {
            bubbles: true,
            composed: true,
            cancelable: true,
          });
          target.dispatchEvent(event);
          return event.defaultPrevented;
        }

        for (const target of [cardA, frame, titleContainer]) {
          assertTrue(dispatchDragstart(target));
        }
        const nonDraggableTargets: EventTarget[] = [
          moduleRoot,
          contentDiv,
          textNode,
          link,
          input,
          textarea,
          header.$.title,
          titleIcon,
        ];
        for (const target of nonDraggableTargets) {
          assertFalse(dispatchDragstart(target));
        }

        // While a drag session is active (before dropping), dragstart is
        // prevented even on child content.
        reducedMotion = false;
        windowProxy.setResultFor('setTimeout', 42);
        await liftA(COLUMN_WIDTH + GAP_WIDTH, 0);
        assertTrue(dispatchDragstart(contentDiv));

        // Once dropping begins, non-draggable content on either card is not
        // prevented.
        pointer(window, 'pointerup', 150 + COLUMN_WIDTH + GAP_WIDTH, 100);
        await microtasksFinished();
        assertEquals('dropping', states.at(-1)!.dragPhase);
        assertFalse(dispatchDragstart(contentDiv));
        assertFalse(dispatchDragstart(cardBContent));
      } finally {
        loadTimeData.overrideValues(
            {widgetPlatformEnabled: prevWidgetPlatformEnabled});
      }
    });

    test('clears text selection only when drag crosses threshold', async () => {
      const cardA = getCard('a');
      const moduleRoot = document.createElement('div');
      const content = document.createElement('p');
      content.textContent = 'Selectable widget text';
      moduleRoot.appendChild(content);
      cardA.appendChild(moduleRoot);

      const selection = window.getSelection();
      assertTrue(!!selection);
      const range = document.createRange();
      range.selectNodeContents(content);
      selection.removeAllRanges();
      selection.addRange(range);
      assertEquals('Selectable widget text', selection.toString());

      // Ignored pointerdown on content preserves the selection.
      pointer(content, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 250, 100);
      pointer(window, 'pointerup', 250, 100);
      assertEquals(1, selection.rangeCount);
      assertEquals('Selectable widget text', selection.toString());

      // Sub-threshold move on the card preserves the selection.
      pointer(cardA, 'pointerdown', 150, 100);
      pointer(window, 'pointermove', 152, 102);
      assertEquals(1, selection.rangeCount);
      assertEquals('Selectable widget text', selection.toString());

      // Crossing the drag threshold clears the selection.
      pointer(window, 'pointermove', 170, 100);
      assertEquals('a', controller.activeKey);
      assertEquals(0, selection.rangeCount);
      assertEquals('', selection.toString());

      pointer(window, 'pointercancel', 170, 100);
      await microtasksFinished();
    });
  });
});
