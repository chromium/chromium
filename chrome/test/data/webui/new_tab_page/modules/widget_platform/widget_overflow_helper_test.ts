// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {hideOverflowingRows, WidgetOverflowObserver} from 'chrome://new-tab-page/lazy_load.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

suite('NewTabPageModulesWidgetOverflowHelperTest', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  suite('hideOverflowingRows', () => {
    // Attaches a `containerHeight` tall container stacking `rowCount` rows of
    // `rowHeight` each. Rows keep their height, so the ones that do not fit
    // overflow the container.
    function createRows(
        containerHeight: number, rowHeight: number,
        rowCount: number): {container: HTMLElement, rows: HTMLElement[]} {
      const container = document.createElement('div');
      container.style.display = 'flex';
      container.style.flexDirection = 'column';
      container.style.overflow = 'hidden';
      container.style.height = `${containerHeight}px`;
      const rows: HTMLElement[] = [];
      for (let i = 0; i < rowCount; i++) {
        const row = document.createElement('div');
        row.style.flexShrink = '0';
        row.style.height = `${rowHeight}px`;
        container.appendChild(row);
        rows.push(row);
      }
      document.body.appendChild(container);
      return {container, rows};
    }

    function hiddenStates(rows: HTMLElement[]): boolean[] {
      return rows.map(row => row.hidden);
    }

    test('returns 0 without rows', () => {
      const {container} = createRows(100, 40, 0);
      assertEquals(0, hideOverflowingRows(container, []));
    });

    test('unhides all rows in a zero height container', () => {
      const {container, rows} = createRows(0, 40, 3);
      rows[1]!.hidden = true;
      rows[2]!.hidden = true;

      assertEquals(0, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, false], hiddenStates(rows));
    });

    test('hides nothing if all rows fit', () => {
      const {container, rows} = createRows(120, 40, 3);
      assertEquals(0, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, false], hiddenStates(rows));
    });

    test('hides the first overflowing row and all rows after it', () => {
      // The third row ends 20px past the bottom of the container.
      const {container, rows} = createRows(100, 40, 4);
      assertEquals(2, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, true, true], hiddenStates(rows));

      // Running again on the already hidden rows yields the same result.
      assertEquals(2, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, true, true], hiddenStates(rows));
    });

    test('tolerates rows overflowing by up to half a pixel', () => {
      const {container, rows} = createRows(80, 40, 3);
      container.getBoundingClientRect = () => new DOMRect(0, 0, 100, 80);
      rows[0]!.getBoundingClientRect = () => new DOMRect(0, 0, 100, 40);
      rows[1]!.getBoundingClientRect = () => new DOMRect(0, 40, 100, 40.5);
      rows[2]!.getBoundingClientRect = () => new DOMRect(0, 80.5, 100, 40);
      assertEquals(1, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, true], hiddenStates(rows));

      // Exceeding the 0.5px tolerance hides the row and all rows after it.
      rows[1]!.getBoundingClientRect = () => new DOMRect(0, 40, 100, 40.6);
      assertEquals(2, hideOverflowingRows(container, rows));
      assertDeepEquals([false, true, true], hiddenStates(rows));
    });

    test('unhides rows once the container grows', () => {
      const {container, rows} = createRows(50, 40, 3);
      assertEquals(2, hideOverflowingRows(container, rows));
      assertDeepEquals([false, true, true], hiddenStates(rows));

      container.style.height = '90px';
      assertEquals(1, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, true], hiddenStates(rows));

      container.style.height = '120px';
      assertEquals(0, hideOverflowingRows(container, rows));
      assertDeepEquals([false, false, false], hiddenStates(rows));
    });

    test('hides the first row if it overflows', () => {
      const {container, rows} = createRows(30, 40, 3);
      assertEquals(3, hideOverflowingRows(container, rows));
      assertDeepEquals([true, true, true], hiddenStates(rows));

      assertEquals(3, hideOverflowingRows(container, rows, {keepFirst: false}));
      assertDeepEquals([true, true, true], hiddenStates(rows));
    });

    test('keeps an overflowing first row visible with keepFirst', () => {
      const {container, rows} = createRows(30, 40, 3);
      assertEquals(2, hideOverflowingRows(container, rows, {keepFirst: true}));
      assertDeepEquals([false, true, true], hiddenStates(rows));
    });

    test('hides overflowing rows after the first one with keepFirst', () => {
      const {container, rows} = createRows(100, 40, 4);
      assertEquals(2, hideOverflowingRows(container, rows, {keepFirst: true}));
      assertDeepEquals([false, false, true, true], hiddenStates(rows));
    });
  });

  suite('WidgetOverflowObserver', () => {
    function createTarget(): HTMLElement {
      const target = document.createElement('div');
      target.style.width = '100px';
      target.style.height = '100px';
      document.body.appendChild(target);
      return target;
    }

    test('runs the callback when the observed element resizes', async () => {
      const target = createTarget();
      let whenCalled = new PromiseResolver<void>();
      const observer = new WidgetOverflowObserver(() => whenCalled.resolve());

      try {
        // A ResizeObserver reports the initial size of an element with a
        // non-empty box.
        observer.observe(target);
        await whenCalled.promise;

        whenCalled = new PromiseResolver<void>();
        target.style.height = '50px';
        await whenCalled.promise;
      } finally {
        observer.disconnect();
      }
    });

    // Replaces ResizeObserver and animation frames with fakes driven by the
    // tests, so that scheduling is verified without depending on timing.
    suite('Scheduling', () => {
      let resizeObservers: FakeResizeObserver[];

      class FakeResizeObserver implements ResizeObserver {
        targets: Element[] = [];
        disconnected: boolean = false;
        private readonly callback_: ResizeObserverCallback;

        constructor(callback: ResizeObserverCallback) {
          this.callback_ = callback;
          resizeObservers.push(this);
        }

        observe(target: Element) {
          this.targets.push(target);
        }

        unobserve(target: Element) {
          this.targets = this.targets.filter(t => t !== target);
        }

        disconnect() {
          this.targets = [];
          this.disconnected = true;
        }

        // Simulates the browser reporting a size change.
        notifyResize() {
          assertFalse(this.disconnected);
          this.callback_([], this);
        }
      }

      const originalResizeObserver = window.ResizeObserver;
      const originalRequestAnimationFrame = window.requestAnimationFrame;
      const originalCancelAnimationFrame = window.cancelAnimationFrame;

      let frames: Map<number, FrameRequestCallback>;
      let nextFrameId: number;
      let callCount: number;
      let observer: WidgetOverflowObserver;

      function runFrames() {
        const callbacks = [...frames.values()];
        frames.clear();
        for (const callback of callbacks) {
          callback(0);
        }
      }

      setup(() => {
        resizeObservers = [];
        frames = new Map();
        nextFrameId = 1;
        callCount = 0;
        window.ResizeObserver = FakeResizeObserver;
        window.requestAnimationFrame = (callback: FrameRequestCallback) => {
          const id = nextFrameId++;
          frames.set(id, callback);
          return id;
        };
        window.cancelAnimationFrame = (id: number) => {
          frames.delete(id);
        };
        observer = new WidgetOverflowObserver(() => callCount++);
      });

      teardown(() => {
        observer.disconnect();
        window.ResizeObserver = originalResizeObserver;
        window.requestAnimationFrame = originalRequestAnimationFrame;
        window.cancelAnimationFrame = originalCancelAnimationFrame;
      });

      test('runs the callback in the frame after a resize', () => {
        const target = createTarget();
        observer.observe(target);
        assertEquals(1, resizeObservers.length);
        assertDeepEquals([target], resizeObservers[0]!.targets);
        assertEquals(0, frames.size);

        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);
        assertEquals(0, callCount);

        runFrames();
        assertEquals(1, callCount);
        assertEquals(0, frames.size);
      });

      test('runs the callback once per frame', () => {
        observer.observe(createTarget());
        resizeObservers[0]!.notifyResize();
        resizeObservers[0]!.notifyResize();
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);

        runFrames();
        assertEquals(1, callCount);

        // A resize after the frame ran schedules a new one.
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);
        runFrames();
        assertEquals(2, callCount);
      });

      test('observing the observed element again is a no-op', () => {
        const target = createTarget();
        observer.observe(target);
        resizeObservers[0]!.notifyResize();

        observer.observe(target);
        assertEquals(1, resizeObservers.length);
        assertFalse(resizeObservers[0]!.disconnected);
        assertDeepEquals([target], resizeObservers[0]!.targets);

        // The pending frame is kept.
        assertEquals(1, frames.size);
        runFrames();
        assertEquals(1, callCount);
      });

      test('observing another element replaces the observed one', () => {
        const first = createTarget();
        const second = createTarget();
        observer.observe(first);
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);

        observer.observe(second);
        assertEquals(2, resizeObservers.length);
        assertTrue(resizeObservers[0]!.disconnected);
        assertFalse(resizeObservers[1]!.disconnected);
        assertDeepEquals([second], resizeObservers[1]!.targets);

        // The frame pending for the first element is cancelled.
        assertEquals(0, frames.size);

        resizeObservers[1]!.notifyResize();
        runFrames();
        assertEquals(1, callCount);
      });

      test('observing null stops observing', () => {
        observer.observe(createTarget());
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);

        observer.observe(null);
        assertEquals(1, resizeObservers.length);
        assertTrue(resizeObservers[0]!.disconnected);
        assertEquals(0, frames.size);

        runFrames();
        assertEquals(0, callCount);
      });

      test('disconnect stops observing', () => {
        const target = createTarget();
        observer.observe(target);
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);

        observer.disconnect();
        assertTrue(resizeObservers[0]!.disconnected);
        assertEquals(0, frames.size);

        runFrames();
        assertEquals(0, callCount);

        // The same element can be observed again afterwards.
        observer.observe(target);
        assertEquals(2, resizeObservers.length);
        assertDeepEquals([target], resizeObservers[1]!.targets);
        resizeObservers[1]!.notifyResize();
        runFrames();
        assertEquals(1, callCount);
      });

      test('disconnect without an observed element is a no-op', () => {
        observer.disconnect();
        observer.observe(null);
        assertEquals(0, resizeObservers.length);
        assertEquals(0, frames.size);
      });

      test('skips the callback if the element was removed', () => {
        const target = createTarget();
        observer.observe(target);
        resizeObservers[0]!.notifyResize();
        assertEquals(1, frames.size);

        target.remove();
        runFrames();
        assertEquals(0, callCount);

        // The element is still observed, so resizes after it is attached
        // again run the callback.
        document.body.appendChild(target);
        resizeObservers[0]!.notifyResize();
        runFrames();
        assertEquals(1, callCount);
      });
    });
  });
});
