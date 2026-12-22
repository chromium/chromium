// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {ContextMenuExpander, MENU_BOTTOM_MARGIN_PX} from 'chrome://omnibox-popup.top-chrome/shared/context_menu_expander.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

// Taller than any test window, so unless a test overrides `window.innerHeight`,
// the viewport never reaches the height the expander asks for and its wait
// runs into the timeout.
const MENU_HEIGHT_PX = 5000;

// Short enough to fit the test window, so the expander's wait ends right away.
const SHORT_MENU_HEIGHT_PX = 10;

// Long enough to observe the menu while the expander waits.
const LONG_TIMEOUT_MS = 100000;

// Short enough to let a test wait for the expander to time out.
const SHORT_TIMEOUT_MS = 20;

const originalInnerHeight =
    Object.getOwnPropertyDescriptor(window, 'innerHeight') ??
    Object.getOwnPropertyDescriptor(Window.prototype, 'innerHeight')!;

// Makes the popup appear to have grown (or shrunk) to `height`.
function setInnerHeight(height: number) {
  Object.defineProperty(window, 'innerHeight', {
    value: height,
    configurable: true,
  });
}

function restoreInnerHeight() {
  Object.defineProperty(window, 'innerHeight', originalInnerHeight);
}

// Waits until ResizeObserver callbacks for earlier layout changes have run,
// which happens after the next frame's animation frame callbacks.
async function waitForResizeObservers(): Promise<void> {
  await new Promise(resolve => requestAnimationFrame(resolve));
  await new Promise(resolve => requestAnimationFrame(resolve));
}

// Waits until the update that the expander defers out of its ResizeObserver
// callback has started.
async function waitForDeferredUpdate(): Promise<void> {
  await waitForResizeObservers();
  await new Promise(resolve => setTimeout(resolve, 0));
}

function sleep(ms: number): Promise<void> {
  return new Promise(resolve => setTimeout(resolve, ms));
}

// Stands in for `ContextualEntrypointAndMenuElement`, exposing only what the
// expander uses.
class FakeMenuTarget {
  readonly targetElement: HTMLElement = document.createElement('div');
  readonly anchor: HTMLElement = document.createElement('div');
  readonly dialog: HTMLElement = document.createElement('div');
  readonly menuElement: HTMLElement = document.createElement('div');
  repositionCount: number = 0;
  closeCount: number = 0;
  open: boolean = true;
  connected: boolean = true;
  private target_: ContextualEntrypointAndMenuElement;

  constructor() {
    this.anchor.style.height = '40px';
    this.dialog.style.height = `${MENU_HEIGHT_PX}px`;
    this.targetElement.append(this.anchor, this.dialog, this.menuElement);
    document.body.append(this.targetElement);

    const menu = Object.assign(this.menuElement, {
      getDialog: () => this.dialog,
    });
    Object.defineProperty(menu, 'open', {get: () => this.open});
    const target = Object.assign(this.targetElement, {
      $: {menu},
      getMenuAnchor: () => this.anchor,
      repositionMenu: () => this.repositionCount++,
      closeMenu: () => {
        this.closeCount++;
        this.open = false;
      },
    });
    Object.defineProperty(target, 'isConnected', {get: () => this.connected});
    this.target_ = target as unknown as ContextualEntrypointAndMenuElement;
  }

  asTarget(): ContextualEntrypointAndMenuElement {
    return this.target_;
  }

  requiredHeight(): string {
    return `${
        Math.ceil(
            this.anchor.getBoundingClientRect().bottom +
            this.dialog.scrollHeight + MENU_BOTTOM_MARGIN_PX)}px`;
  }
}

suite('ContextMenuExpanderTest', () => {
  let fake: FakeMenuTarget;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.minHeight = '';
    fake = new FakeMenuTarget();
  });

  teardown(() => {
    restoreInnerHeight();
  });

  test('OpenGrowsDocumentAndHidesMenuWhileWaiting', () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());

    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    assertEquals('0', fake.dialog.style.opacity);
    assertEquals(0, fake.repositionCount);
    expander.onMenuClosed();
  });

  test('RepositionsAndShowsMenuAfterWaiting', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 0);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();

    assertEquals(1, fake.repositionCount);
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    expander.onMenuClosed();
  });

  test('CloseShrinksDocumentAndShowsMenu', () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    expander.onMenuClosed();

    assertEquals('', document.body.style.minHeight);
    assertEquals('', fake.dialog.style.opacity);
  });

  test('CloseWhileWaitingSkipsReposition', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 20);
    expander.onMenuOpened(fake.asTarget());
    expander.onMenuClosed();
    await sleep(60);

    assertEquals(0, fake.repositionCount);
    assertEquals('', document.body.style.minHeight);
  });

  test('ReopenWhileWaitingGrowsDocumentAgain', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 20);
    const target = fake.asTarget();
    expander.onMenuOpened(target);
    expander.onMenuClosed();
    expander.onMenuOpened(target);
    await expander.whenIdleForTesting();

    assertEquals(1, fake.repositionCount);
    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    expander.onMenuClosed();
  });

  test('MenuGrowingWhileWaitingIsNotDropped', async () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    // Simulates tab suggestions arriving while the popup grows.
    fake.dialog.style.height = `${MENU_HEIGHT_PX + 1000}px`;
    await waitForDeferredUpdate();
    // The popup grows to fit the taller menu, which ends both waits.
    setInnerHeight(MENU_HEIGHT_PX * 2);
    await expander.whenIdleForTesting();

    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    assertEquals(2, fake.repositionCount);
    assertEquals('', fake.dialog.style.opacity);
    expander.onMenuClosed();
  });

  test('DisposeClosesOpenMenu', () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    expander.dispose();

    assertEquals(1, fake.closeCount);
    assertEquals('', document.body.style.minHeight);
    assertEquals('', fake.dialog.style.opacity);
  });

  test('DisposeWithoutMenuIsNoOp', () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.dispose();

    assertEquals(0, fake.closeCount);
    assertFalse(!!document.body.style.minHeight);
  });

  test('TimedOutHeightIsNotWaitedForAgain', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 20);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();
    assertEquals(1, fake.repositionCount);

    // A resize that keeps the height after the timeout must not hide the menu
    // again.
    fake.dialog.style.width = '10px';
    await waitForResizeObservers();
    await expander.whenIdleForTesting();
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(1, fake.repositionCount);
    expander.onMenuClosed();
  });

  test('RemovedMenuShrinksDocument', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 0);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();
    assertTrue(!!document.body.style.minHeight);

    // A re-render removes the menu without it reporting that it closed.
    fake.connected = false;
    fake.dialog.style.height = '10px';
    await waitForResizeObservers();
    await expander.whenIdleForTesting();

    assertEquals('', document.body.style.minHeight);
  });

  test('WindowResizePlacesMenuAgain', async () => {
    const expander = new ContextMenuExpander(/*timeoutMs=*/ 0);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();
    assertEquals(1, fake.repositionCount);

    window.dispatchEvent(new Event('resize'));
    await expander.whenIdleForTesting();
    assertEquals(2, fake.repositionCount);

    expander.onMenuClosed();
    window.dispatchEvent(new Event('resize'));
    assertEquals(2, fake.repositionCount);
  });

  test('ShortMenuIsPlacedOnceThePopupHasGrown', async () => {
    fake.dialog.style.height = `${SHORT_MENU_HEIGHT_PX}px`;
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    // The window already fits the menu, so this doesn't wait for the timeout.
    await expander.whenIdleForTesting();
    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    assertEquals(1, fake.repositionCount);
    assertEquals('', fake.dialog.style.opacity);

    // The menu is placed below its anchor, so a resize that keeps its height
    // neither hides it nor places it again.
    fake.dialog.style.width = '10px';
    await waitForDeferredUpdate();
    await expander.whenIdleForTesting();
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(1, fake.repositionCount);
    expander.onMenuClosed();
  });

  test('WindowResizeAfterTimeoutDoesNotHideMenuAgain', async () => {
    const expander = new ContextMenuExpander(SHORT_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();
    assertEquals(1, fake.repositionCount);

    // The popup is still too short, so the menu is only placed again.
    window.dispatchEvent(new Event('resize'));
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(2, fake.repositionCount);
    await expander.whenIdleForTesting();
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(fake.requiredHeight(), document.body.style.minHeight);
    expander.onMenuClosed();
  });

  test('LateWindowResizeClearsTimedOutHeight', async () => {
    const expander = new ContextMenuExpander(SHORT_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();
    assertEquals(1, fake.repositionCount);

    // The popup reaches the height after the wait timed out.
    setInnerHeight(MENU_HEIGHT_PX * 2);
    window.dispatchEvent(new Event('resize'));
    assertEquals(2, fake.repositionCount);

    // If the popup becomes too short again, the expander waits for it to grow
    // again instead of treating that height as one it can't reach, so it
    // places the menu once more after the wait.
    restoreInnerHeight();
    fake.dialog.style.width = '10px';
    await waitForDeferredUpdate();
    await expander.whenIdleForTesting();
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(3, fake.repositionCount);
    expander.onMenuClosed();
  });

  test('MenuRemovedWhileWaitingShrinksDocument', async () => {
    const expander = new ContextMenuExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget());
    assertTrue(!!document.body.style.minHeight);

    // A re-render removes the menu without it reporting that it closed, and
    // without resizing the dialog.
    fake.connected = false;
    setInnerHeight(MENU_HEIGHT_PX * 2);
    await expander.whenIdleForTesting();

    assertEquals('', document.body.style.minHeight);
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(0, fake.repositionCount);
  });
});

// The omnibox hosted in an unbounded element: the expander pins the container
// instead of growing the document.
suite('ContextMenuExpanderContainerTest', () => {
  let fake: FakeMenuTarget;
  let container: HTMLElement;
  let expanders: ContextMenuExpander[];

  // Creates an expander that is disposed after the test, so that its document
  // listeners don't outlive it.
  function createExpander(timeoutMs: number): ContextMenuExpander {
    const expander = new ContextMenuExpander(timeoutMs);
    expanders.push(expander);
    return expander;
  }

  setup(() => {
    expanders = [];
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.minHeight = '';
    fake = new FakeMenuTarget();
    container = document.createElement('div');
    container.style.height = '20px';
    document.body.prepend(container);
  });

  teardown(() => {
    expanders.forEach(expander => expander.dispose());
  });

  test('PinsContainerWithoutGrowingIt', async () => {
    const expander = createExpander(LONG_TIMEOUT_MS);
    const top = container.getBoundingClientRect().top;
    expander.onMenuOpened(fake.asTarget(), container);
    await expander.whenIdleForTesting();

    assertEquals('fixed', container.style.position);
    assertEquals(`${top}px`, container.style.top);
    // The container's surface covers the menu, so neither the container nor
    // the document grows, and the menu isn't hidden or placed again.
    assertEquals('', container.style.minHeight);
    assertEquals('', document.body.style.minHeight);
    assertEquals('', fake.dialog.style.opacity);
    assertEquals(0, fake.repositionCount);

    // Nor when the menu grows, e.g. when tab suggestions load.
    fake.dialog.style.height = `${MENU_HEIGHT_PX * 2}px`;
    await sleep(0);
    await expander.whenIdleForTesting();
    assertEquals('', container.style.minHeight);
    assertEquals(0, fake.repositionCount);
  });

  test('CloseRestoresContainerStyle', async () => {
    const expander = createExpander(LONG_TIMEOUT_MS);
    const style = container.getAttribute('style');
    const target = fake.asTarget();
    expander.onMenuOpened(target, container);
    await expander.whenIdleForTesting();

    expander.onMenuClosed();
    assertEquals(style, container.getAttribute('style'));

    container.removeAttribute('style');
    expander.onMenuOpened(target, container);
    await expander.whenIdleForTesting();
    expander.dispose();
    // No inline styles are left behind.
    assertEquals('', container.getAttribute('style') ?? '');
  });

  test('UnscrollsAncestorsScrolledByOpening', async () => {
    const scroller = document.createElement('div');
    scroller.style.height = '50px';
    scroller.style.overflow = 'auto';
    const spacer = document.createElement('div');
    spacer.style.height = '100px';
    document.body.prepend(scroller);
    scroller.append(spacer, container);
    const unscrolledTop = container.getBoundingClientRect().top;
    // Focusing the menu scrolls the host before the menu reports that it
    // opened.
    scroller.scrollTop = 80;

    const expander = createExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget(), container);
    await expander.whenIdleForTesting();

    assertEquals(0, scroller.scrollTop);
    assertTrue(
        Math.abs(container.getBoundingClientRect().top - unscrolledTop) <= 1);
  });

  test('PinsContainerInRtl', async () => {
    const prevDir = document.dir;
    document.dir = 'rtl';
    try {
      container.style.position = 'relative';
      container.style.insetInlineStart = '-16px';
      container.style.width = '200px';
      const left = container.getBoundingClientRect().left;

      const expander = createExpander(LONG_TIMEOUT_MS);
      expander.onMenuOpened(fake.asTarget(), container);
      await expander.whenIdleForTesting();

      assertEquals('auto', container.style.right);
      assertTrue(Math.abs(container.getBoundingClientRect().left - left) <= 1);
    } finally {
      document.dir = prevDir;
    }
  });

  test('PointerDownOutsideClosesMenu', async () => {
    const expander = createExpander(LONG_TIMEOUT_MS);
    expander.onMenuOpened(fake.asTarget(), container);
    await expander.whenIdleForTesting();

    fake.dialog.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertEquals(0, fake.closeCount);

    fake.anchor.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertEquals(0, fake.closeCount);

    container.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertEquals(1, fake.closeCount);
  });

  test('PointerDownOutsideWithoutContainerIsIgnored', async () => {
    // A modal menu closes itself on outside clicks.
    const expander = createExpander(/*timeoutMs=*/ 0);
    expander.onMenuOpened(fake.asTarget());
    await expander.whenIdleForTesting();

    container.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertEquals(0, fake.closeCount);
  });
});
