// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DragState, WidgetDragHost} from 'chrome://new-tab-page/lazy_load.js';
import {findBestOrder, isSameOrder, reconcileOrder, simulateSlotDistance, WidgetDragController} from 'chrome://new-tab-page/lazy_load.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

const COLUMN_WIDTH = 300;
const GAP_WIDTH = 8;
const CARD_HEIGHT = 200;

suite('NewTabPageModulesWidgetDragControllerTest', () => {
  suite('SlotMath', () => {
    const heights = new Map([['a', 50], ['b', 50]]);

    test('simulateSlotDistance places columns for LTR and RTL', () => {
      // `b` occupies the second column: x = 110 + 50 in LTR, x = 50 in RTL.
      assertEquals(
          0,
          simulateSlotDistance(
              ['a', 'b'], 'b', 2, 160, 25, heights, 100, false, 10));
      assertEquals(
          0,
          simulateSlotDistance(
              ['a', 'b'], 'b', 2, 50, 25, heights, 100, true, 10));
      assertEquals(
          Number.POSITIVE_INFINITY,
          simulateSlotDistance(
              ['a', 'b'], 'x', 2, 0, 0, heights, 100, false, 10));
    });

    test('simulateSlotDistance offsets rows by the tallest card', () => {
      const mixed = new Map([['a', 100], ['b', 200], ['c', 60]]);
      // Row 0 is 200px tall plus a 10px gap; `c` is centered 30px below that.
      assertEquals(
          0,
          simulateSlotDistance(
              ['a', 'b', 'c'], 'c', 2, 50, 240, mixed, 100, false, 10));
    });

    test('findBestOrder applies hysteresis before switching slots', () => {
      // Slot centers are at x = 50 and x = 160. At x = 110 the second slot is
      // only 10px closer, below the 28px switch threshold.
      assertEquals(
          null,
          findBestOrder(['a', 'b'], 'a', 2, 110, 25, heights, 100, false, 10));
      assertDeepEquals(
          ['b', 'a'],
          findBestOrder(['a', 'b'], 'a', 2, 150, 25, heights, 100, false, 10));
      // RTL mirrors the visual columns.
      assertDeepEquals(
          ['b', 'a'],
          findBestOrder(['a', 'b'], 'a', 2, 50, 25, heights, 100, true, 10));
    });

    test('findBestOrder returns null when already optimal', () => {
      assertEquals(
          null,
          findBestOrder(['a', 'b'], 'a', 2, 50, 25, heights, 100, false, 10));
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

  suite('Controller', () => {
    let windowProxy: TestMock<WindowProxy>;
    let reducedMotion: boolean;
    let grid: HTMLElement;
    let placeholder: HTMLElement;
    let keys: string[];
    let states: DragState[];
    let commits: string[][];
    let controller: WidgetDragController;

    setup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      document.body.style.cursor = '';
      document.body.style.userSelect = '';

      reducedMotion = true;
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
      grid.style.gap = `${GAP_WIDTH}px`;
      keys = ['a', 'b', 'c', 'd'];
      for (const key of keys) {
        const card = document.createElement('div');
        card.className = 'grid-item';
        card.dataset['moduleId'] = key;
        card.style.height = `${CARD_HEIGHT}px`;
        card.appendChild(document.createElement('button'));
        card.addEventListener(
            'pointerdown', e => controller.onCardPointerdown(e));
        grid.appendChild(card);
      }
      document.body.appendChild(grid);
      placeholder = document.createElement('div');
      document.body.appendChild(placeholder);

      states = [];
      commits = [];
      const host: WidgetDragHost = {
        getGrid: () => grid,
        getCards: () => grid.querySelectorAll<HTMLElement>('.grid-item'),
        getPlaceholder: () => placeholder,
        getVisibleKeys: () => keys,
        getActiveColumnCount: () => 2,
        getColumnWidth: () => COLUMN_WIDTH,
        getGapWidth: () => GAP_WIDTH,
        getUpdateComplete: () => Promise.resolve(true),
        onDragStateChanged: (state: DragState) => {
          states.push(state);
          for (const card of host.getCards()) {
            const idx = state.previewOrder?.indexOf(card.dataset['moduleId']!);
            card.style.order = idx !== undefined && idx >= 0 ? `${idx}` : '';
          }
          controller.onHostUpdated();
        },
        onOrderCommitted: (order: string[]) => commits.push(order),
      };
      controller = new WidgetDragController(host);
    });

    teardown(() => {
      controller.destroy();
      WindowProxy.setInstance(new WindowProxy());
    });

    function getCard(key: string): HTMLElement {
      const card = grid.querySelector<HTMLElement>(`[data-module-id="${key}"]`);
      assertTrue(!!card);
      return card;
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
      assertEquals(CARD_HEIGHT, states.at(-1)!.draggedCardHeight);
      assertEquals('grabbing', document.body.style.cursor);
      assertTrue(getCard('a').style.transform.startsWith('translate3d'));
      assertDeepEquals(['b', 'a', 'c', 'd'], controller.previewOrder);

      // Moving one row down lands `a` in the first column of the second row.
      pointer(window, 'pointermove', 150, 100 + CARD_HEIGHT + GAP_WIDTH);
      pointer(window, 'pointerup', 150, 100 + CARD_HEIGHT + GAP_WIDTH);
      await microtasksFinished();

      assertDeepEquals([['b', 'c', 'a', 'd']], commits);
      assertEquals(null, controller.activeKey);
      assertDeepEquals(
          {
            draggedKey: null,
            dragPhase: 'idle',
            draggedCardHeight: 0,
            previewOrder: null,
          },
          states.at(-1));
      assertEquals('', getCard('a').style.transform);
      assertEquals('', document.body.style.cursor);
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

      controller.abort();
      assertEquals(1, windowProxy.getCallCount('clearTimeout'));
      assertEquals(42, windowProxy.getArgs('clearTimeout')[0]);
      assertEquals(null, controller.activeKey);
      assertEquals('idle', states.at(-1)!.dragPhase);
      const card = getCard('a');
      assertEquals('', card.style.transform);
      assertEquals('', card.style.left);
      assertEquals('', card.style.width);
      assertEquals('', document.body.style.cursor);
      assertEquals('', document.body.style.userSelect);
      await microtasksFinished();
      assertDeepEquals([], commits);
    });
  });
});
