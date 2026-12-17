// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {ElementMoveObserver} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

// Waits until the observers have been notified of the changes made so far.
// ResizeObserver notifications are delivered while the next frame is rendered,
// and IntersectionObserver notifications in a task queued after that frame, so
// this waits for the frame after next.
async function waitForPendingNotifications() {
  for (let i = 0; i < 2; ++i) {
    await new Promise<void>(
        resolve => requestAnimationFrame(() => setTimeout(resolve)));
  }
}

// Returns a fake click event made at `timeStamp`. Keyboard-initiated clicks
// have an empty `pointerType`.
function click(timeStamp: number, pointerType: string = 'mouse'): PointerEvent {
  return {timeStamp, pointerType} as PointerEvent;
}

suite('ElementMoveObserver', function() {
  let spacer: HTMLElement;
  let target: HTMLElement;
  let observer: ElementMoveObserver|null;
  let moveCount: number;
  let moveResolver: PromiseResolver<void>;

  // Returns a promise that resolves on the next reported move.
  function whenMoved(): Promise<void> {
    moveResolver = new PromiseResolver();
    return moveResolver.promise;
  }

  // Starts observing `target`. Changes made from then on are compared with its
  // current bounds.
  function startObserving() {
    observer = new ElementMoveObserver(target, () => {
      ++moveCount;
      moveResolver.resolve();
    });
    observer.refresh();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    moveCount = 0;
    moveResolver = new PromiseResolver();
    observer = null;

    const row = document.createElement('div');
    row.style.display = 'flex';
    spacer = document.createElement('div');
    spacer.style.flex = 'none';
    spacer.style.width = '10px';
    spacer.style.height = '20px';
    target = document.createElement('div');
    target.style.flex = 'none';
    target.style.width = '40px';
    target.style.height = '20px';
    row.append(spacer, target);
    document.body.appendChild(row);
  });

  teardown(() => {
    observer?.disconnect();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('Does not report anything while nothing moves', async () => {
    startObserving();
    await waitForPendingNotifications();
    assertEquals(0, moveCount);
  });

  test('Reports moves caused by a sibling', async () => {
    startObserving();
    const moved = whenMoved();
    spacer.style.width = '50px';
    await moved;
    assertEquals(1, moveCount);
  });

  test('Reports moves caused by a sibling disappearing', async () => {
    startObserving();
    const moved = whenMoved();
    spacer.hidden = true;
    await moved;
    assertEquals(1, moveCount);
  });

  test('Reports size changes', async () => {
    startObserving();
    const moved = whenMoved();
    target.style.width = '80px';
    await moved;
    assertEquals(1, moveCount);

    // The change isn't reported again by the other observer.
    await waitForPendingNotifications();
    assertEquals(1, moveCount);
  });

  test('Reports shrinking', async () => {
    startObserving();
    const moved = whenMoved();
    target.style.width = '20px';
    await moved;
    assertEquals(1, moveCount);
  });

  test('Observes elements that start out with empty bounds', async () => {
    target.style.width = '0';
    startObserving();
    target.style.width = '40px';
    await waitForPendingNotifications();
    // Getting non-empty bounds isn't reported as a move.
    assertEquals(0, moveCount);

    const moved = whenMoved();
    spacer.style.width = '50px';
    await moved;
    assertEquals(1, moveCount);
  });

  test('Keeps reporting later moves', async () => {
    startObserving();
    let moved = whenMoved();
    spacer.style.width = '50px';
    await moved;
    moved = whenMoved();
    spacer.style.width = '30px';
    await moved;
    assertEquals(2, moveCount);
  });

  test('Does not report being hidden or shown', async () => {
    startObserving();
    target.hidden = true;
    await waitForPendingNotifications();
    target.hidden = false;
    await waitForPendingNotifications();
    assertEquals(0, moveCount);

    // Moves are reported again once the element is shown.
    const moved = whenMoved();
    spacer.style.width = '50px';
    await moved;
    assertEquals(1, moveCount);
  });

  test('refresh() reports moves right away', async () => {
    startObserving();
    spacer.style.width = '50px';
    observer!.refresh();
    assertEquals(1, moveCount);

    // The move isn't reported again later.
    await waitForPendingNotifications();
    assertEquals(1, moveCount);
  });

  test('Does not report moves after disconnect()', async () => {
    startObserving();
    observer!.disconnect();
    spacer.style.width = '50px';
    await waitForPendingNotifications();
    assertEquals(0, moveCount);
  });

  test('Reports moves after the viewport widens', async () => {
    // Start observing while the viewport is reported as 100px narrower than
    // it is, and then report its real width along with a window resize. This
    // matches the viewport widening by 100px after observing started, which
    // widens the root by 100px unless it's recomputed.
    const root = document.documentElement;
    const width = root.clientWidth;
    Object.defineProperty(
        root, 'clientWidth', {configurable: true, get: () => width - 100});
    try {
      startObserving();
      await waitForPendingNotifications();
    } finally {
      Reflect.deleteProperty(root, 'clientWidth');
    }
    window.dispatchEvent(new Event('resize'));
    await waitForPendingNotifications();

    // A move that stays within the area the root would have gained is
    // reported.
    spacer.style.width = '60px';
    await waitForPendingNotifications();
    assertEquals(1, moveCount);
  });

  test(
      'shouldSkipClick() skips pointer clicks right after a move', async () => {
        startObserving();
        assertFalse(observer!.shouldSkipClick(click(performance.now())));

        const moved = whenMoved();
        spacer.style.width = '50px';
        await moved;
        const movedTime = performance.now();
        assertTrue(observer!.shouldSkipClick(click(movedTime)));
        assertTrue(observer!.shouldSkipClick(click(movedTime, 'touch')));

        // Keyboard-initiated clicks aren't skipped.
        assertFalse(observer!.shouldSkipClick(click(movedTime, '')));

        // Clicks made once the 500ms cooldown has passed aren't skipped.
        assertFalse(observer!.shouldSkipClick(click(movedTime + 500)));

        // Nor are clicks after disconnect().
        observer!.disconnect();
        assertFalse(observer!.shouldSkipClick(click(movedTime)));
      });

  test(
      'shouldSkipClick() skips clicks right after a move not yet observed',
      async () => {
        startObserving();
        await waitForPendingNotifications();

        // A click right after a move, before the observers are notified of it,
        // is skipped, and the move is reported.
        spacer.style.width = '50px';
        assertTrue(observer!.shouldSkipClick(click(performance.now())));
        assertEquals(1, moveCount);

        // The move isn't reported again once the observers are notified.
        await waitForPendingNotifications();
        assertEquals(1, moveCount);
      });
});
