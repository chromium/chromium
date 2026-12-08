// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ModuleInstance, WidgetOrderChangedEvent, WidgetPlatformElement} from 'chrome://new-tab-page/lazy_load.js';
import {ModuleDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import {newTabPageProxyFactory, PageHandlerRemote, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createElement, initNullModule, installMock} from '../../test_support.js';

suite('NewTabPageModulesWidgetPlatformTest', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    installMock(
        PageHandlerRemote,
        (mock: PageHandlerRemote) => newTabPageProxyFactory.setInstance(
            newTabPageProxyFactory.createForTest(mock).instance));

    // Use reduced motion by default so drops settle deterministically without
    // timing-sensitive sleeps and FLIP transforms do not skew geometry checks.
    const windowProxy = installMock(WindowProxy);
    windowProxy.setResultMapperFor('matchMedia', (query: string) => {
      const mql = new FakeMediaQueryList(query);
      if (query === '(prefers-reduced-motion: reduce)') {
        mql.matches = true;
      }
      return mql;
    });
    windowProxy.setResultMapperFor(
        'setTimeout',
        (callback: () => void, duration: number) =>
            window.setTimeout(callback, duration));
    windowProxy.setResultMapperFor(
        'clearTimeout',
        (id: number|null) => window.clearTimeout(id ?? undefined));
  });

  teardown(() => {
    WindowProxy.setInstance(new WindowProxy());
  });

  function createInstance(id: string, heightPx: number = 200): ModuleInstance {
    const element = createElement();
    element.style.height = `${heightPx}px`;
    return {
      descriptor: new ModuleDescriptor(id, initNullModule),
      element,
      initialized: true,
      impressed: true,
    };
  }

  async function createGrid(
      ids: string[], width: number = 1280): Promise<WidgetPlatformElement> {
    const grid = document.createElement('ntp-widget-platform');
    grid.containerWidth = width;
    grid.disabledModules = {all: false, ids: []};
    grid.moduleInstances = ids.map(id => createInstance(id));
    document.body.appendChild(grid);
    await microtasksFinished();
    return grid;
  }

  function getCard(grid: WidgetPlatformElement, id: string): HTMLElement {
    const card = grid.shadowRoot.querySelector<HTMLElement>(
        `.grid-item[data-module-id="${id}"]`);
    assertTrue(!!card, `Expected card for ${id}`);
    return card;
  }

  // Returns the module keys in their visual grid order: by CSS `order` (set
  // only while a drag preview is active), then by DOM position.
  function getVisualOrder(grid: WidgetPlatformElement): string[] {
    const cards =
        Array.from(grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'));
    return cards
        .map((card, index) => ({
               key: card.dataset['moduleId'] ?? '',
               order: Number(getComputedStyle(card).order),
               index,
             }))
        .sort((a, b) => a.order - b.order || a.index - b.index)
        .map(item => item.key);
  }

  // Records every `widget-order-changed` event. Unless `apply` is false, also
  // applies the new order to `moduleInstances`, like `<ntp-modules>` does.
  function trackOrderChanges(
      grid: WidgetPlatformElement, apply: boolean = true): string[][] {
    const emitted: string[][] = [];
    grid.addEventListener(
        'widget-order-changed', (e: WidgetOrderChangedEvent) => {
          emitted.push(e.detail.moduleIds);
          if (apply) {
            const order = e.detail.moduleIds;
            grid.moduleInstances = [...grid.moduleInstances].sort(
                (a, b) => order.indexOf(a.descriptor.id) -
                    order.indexOf(b.descriptor.id));
          }
        });
    return emitted;
  }

  function getDistinctRowTops(grid: WidgetPlatformElement): number[] {
    const tops: number[] = [];
    const cards = grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item');
    for (const card of cards) {
      const top = Math.round(card.getBoundingClientRect().top);
      if (!tops.some(existing => Math.abs(existing - top) <= 1)) {
        tops.push(top);
      }
    }
    return tops;
  }

  async function flushAnimationFrame() {
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();
  }

  // Waits for a finished or cancelled drag to settle the card into its slot.
  async function waitForDrop(grid: WidgetPlatformElement) {
    await microtasksFinished();
    await grid.updateComplete;
    await microtasksFinished();
  }

  async function finishPointerDrag(
      grid: WidgetPlatformElement, clientX: number, clientY: number,
      eventType: 'pointerup'|'pointercancel' = 'pointerup',
      pointerId: number = 0) {
    window.dispatchEvent(new PointerEvent(eventType, {
      button: 0,
      clientX,
      clientY,
      pointerId,
    }));
    await waitForDrop(grid);
  }

  // Presses the center of card `fromId` and moves the pointer to the center
  // of card `toId`, lifting `fromId` into that slot. Returns where the pointer
  // ended up.
  async function liftCardOver(
      grid: WidgetPlatformElement, fromId: string, toId: string,
      pointerId: number = 0): Promise<{x: number, y: number}> {
    const fromRect = getCard(grid, fromId).getBoundingClientRect();
    const toRect = getCard(grid, toId).getBoundingClientRect();
    const x = toRect.left + toRect.width / 2;
    const y = toRect.top + toRect.height / 2;
    getCard(grid, fromId).dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      bubbles: true,
      composed: true,
      clientX: fromRect.left + fromRect.width / 2,
      clientY: fromRect.top + fromRect.height / 2,
      pointerId,
    }));
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: x,
      clientY: y,
      pointerId,
    }));
    await flushAnimationFrame();
    return {x, y};
  }

  test('expands and shrinks columns with the available width', async () => {
    const grid = await createGrid(['a', 'b', 'c', 'd', 'e'], 1720);

    // 1720px - 96px margins = 1624px -> floor(1632 / 320) = 5 columns.
    assertEquals(5, grid.breakpointCols);
    assertDeepEquals([['a'], ['b'], ['c'], ['d'], ['e']], grid.renderedColumns);
    assertEquals(
        '312px', grid.style.getPropertyValue('--ntp-grid-column-width'));
    assertEquals(
        'narrow', grid.moduleInstances[0]!.element.getAttribute('format'));
    assertEquals('100%', grid.moduleInstances[0]!.element.style.width);

    // 1400px -> 1304px -> 4 columns.
    grid.containerWidth = 1400;
    await microtasksFinished();
    assertEquals(4, grid.breakpointCols);
    assertDeepEquals([['a', 'e'], ['b'], ['c'], ['d']], grid.renderedColumns);

    // 1280px -> 1184px -> 3 columns.
    grid.containerWidth = 1280;
    await microtasksFinished();
    assertEquals(3, grid.breakpointCols);
    assertDeepEquals([['a', 'd'], ['b', 'e'], ['c']], grid.renderedColumns);
    assertEquals(
        'narrow', grid.moduleInstances[0]!.element.getAttribute('format'));

    // 880px -> 784px -> 2 medium columns (2 * 360 + 8 = 728px fits).
    grid.containerWidth = 880;
    await microtasksFinished();
    assertEquals(2, grid.breakpointCols);
    assertEquals(2, grid.renderedColumns.length);
    assertEquals(
        '360px', grid.style.getPropertyValue('--ntp-grid-column-width'));
    assertEquals(
        'medium', grid.moduleInstances[0]!.element.getAttribute('format'));

    // 740px -> 644px -> 2 narrow columns (2 medium columns would overflow).
    grid.containerWidth = 740;
    await microtasksFinished();
    assertEquals(2, grid.breakpointCols);
    assertEquals(2, grid.renderedColumns.length);
    assertEquals(
        '312px', grid.style.getPropertyValue('--ntp-grid-column-width'));
    assertEquals(
        'narrow', grid.moduleInstances[0]!.element.getAttribute('format'));

    // 700px -> 604px -> 1 column.
    grid.containerWidth = 700;
    await microtasksFinished();
    assertEquals(1, grid.breakpointCols);
    assertDeepEquals([['a', 'b', 'c', 'd', 'e']], grid.renderedColumns);
    assertEquals(
        'wide', grid.moduleInstances[0]!.element.getAttribute('format'));
  });

  test('widens 2 modules to fill 3-column total width', async () => {
    const grid = await createGrid(['a', 'b'], 1280);
    // floor((952 - 8) / 2) = 472px.
    assertEquals(
        '472px', grid.style.getPropertyValue('--ntp-grid-column-width'));
  });

  test(
      'renders modules in provided order and hides disabled modules',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        function renderedIds(): Array<string|undefined> {
          return Array
              .from(grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'))
              .map(item => item.dataset['moduleId']);
        }
        assertDeepEquals(['a', 'b', 'c'], renderedIds());

        // The parent (browser) owns the order; the platform renders it as is.
        const [a, b, c] = grid.moduleInstances;
        grid.moduleInstances = [c!, a!, b!];
        await microtasksFinished();
        assertDeepEquals(['c', 'a', 'b'], renderedIds());

        grid.disabledModules = {all: false, ids: ['a']};
        await microtasksFinished();
        assertDeepEquals(['c', 'b'], renderedIds());
      });

  test('lifts the live module card and reorders on drop', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const cardB = getCard(grid, 'b');
    const rectA = cardA.getBoundingClientRect();
    const rectB = cardB.getBoundingClientRect();

    // Press on the base card edge (not an interactive control).
    cardA.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      bubbles: true,
      composed: true,
      clientX: rectA.left + 8,
      clientY: rectA.bottom - 8,
    }));

    // Move past the 5px threshold into `b`'s slot.
    const targetX = rectB.left + rectB.width / 2;
    const targetY = rectB.top + rectB.height / 2;
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: targetX,
      clientY: targetY,
    }));
    await flushAnimationFrame();

    // The actual live card is lifted and floating while a dashed
    // placeholder holds the target slot.
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertTrue(!!grid.shadowRoot.querySelector('.drag-placeholder'));
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    assertDeepEquals([['b'], ['a'], ['c']], grid.renderedColumns);
    // The order is only a preview until the drop.
    assertDeepEquals([], emitted);
    assertDeepEquals(
        ['a', 'b', 'c'],
        grid.moduleInstances.map(instance => instance.descriptor.id));

    // Release to drop.
    await finishPointerDrag(grid, targetX, targetY);

    assertFalse(cardA.hasAttribute('drag-floating'));
    assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
    assertEquals('', cardA.style.left);
    assertEquals('', cardA.style.top);
    assertEquals('', cardA.style.transform);
    assertEquals(cardA, getCard(grid, 'a'));
    assertDeepEquals([['b', 'a', 'c']], emitted);
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    assertEquals('', cardA.style.order);
  });

  test('renders the parent order if a drop is not applied', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid, /* apply= */ false);

    const {x, y} = await liftCardOver(grid, 'a', 'b');
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    await finishPointerDrag(grid, x, y);

    assertDeepEquals([['b', 'a', 'c']], emitted);
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
  });

  test('dropping back into the same slot does not change order', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const rectA = cardA.getBoundingClientRect();
    const x = rectA.left + rectA.width / 2;
    const y = rectA.top + rectA.height / 2;

    cardA.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      bubbles: true,
      composed: true,
      clientX: x,
      clientY: y,
    }));
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: x + 20,
      clientY: y + 20,
    }));
    await flushAnimationFrame();
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));

    await finishPointerDrag(grid, x + 20, y + 20);

    assertFalse(cardA.hasAttribute('drag-floating'));
    assertDeepEquals([], emitted);
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
  });

  test(
      'only module elements can be dragged, not grid gaps or frame',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        const cardA = getCard(grid, 'a');
        const cardB = getCard(grid, 'b');
        const rectA = cardA.getBoundingClientRect();
        const rectB = cardB.getBoundingClientRect();

        // Press on the gap between card A and card B directly on #grid.
        const gapX = rectA.right + (rectB.left - rectA.right) / 2;
        const gapY = rectA.top + rectA.height / 2;
        grid.$.grid.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: gapX,
          clientY: gapY,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: rectB.right,
          clientY: gapY,
        }));
        await flushAnimationFrame();

        assertFalse(
            !!grid.shadowRoot.querySelector('.grid-item[drag-floating]'));
        assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
        assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
        await finishPointerDrag(grid, rectB.right, gapY);

        // Press on #frame outside all module cards.
        grid.$.frame.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rectA.left - 12,
          clientY: rectA.top,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: rectB.left + rectB.width / 2,
          clientY: rectB.top + rectB.height / 2,
        }));
        await flushAnimationFrame();

        assertFalse(
            !!grid.shadowRoot.querySelector('.grid-item[drag-floating]'));
        assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
        assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
        await finishPointerDrag(
            grid, rectB.left + rectB.width / 2, rectB.top + rectB.height / 2);
      });

  test(
      'pointerdown on interactive child inside module does not start drag',
      async () => {
        const grid = await createGrid(['a', 'b'], 1280);
        const button = document.createElement('button');
        grid.moduleInstances[0]!.element.appendChild(button);

        const shadowHost = document.createElement('div');
        const shadowRoot = shadowHost.attachShadow({mode: 'open'});
        const shadowLink = document.createElement('a');
        shadowLink.href = '#';
        shadowRoot.appendChild(shadowLink);
        grid.moduleInstances[0]!.element.appendChild(shadowHost);
        await microtasksFinished();

        const cardA = getCard(grid, 'a');
        const rectA = cardA.getBoundingClientRect();

        for (const target of [button, shadowLink]) {
          target.dispatchEvent(new PointerEvent('pointerdown', {
            isPrimary: true,
            button: 0,
            bubbles: true,
            composed: true,
            clientX: rectA.left + 20,
            clientY: rectA.top + 20,
          }));
          window.dispatchEvent(new PointerEvent('pointermove', {
            button: 0,
            clientX: rectA.left + 250,
            clientY: rectA.top + 20,
          }));
          await flushAnimationFrame();

          assertFalse(cardA.hasAttribute('drag-floating'));
          assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
          assertDeepEquals(['a', 'b'], getVisualOrder(grid));
          await finishPointerDrag(grid, rectA.left + 250, rectA.top + 20);
        }
      });

  test(
      'dragging above or below another module reorders without creating a ' +
          'new row',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        trackOrderChanges(grid);
        assertEquals(3, grid.breakpointCols);
        assertDeepEquals([['a'], ['b'], ['c']], grid.renderedColumns);
        assertEquals(1, getDistinctRowTops(grid).length);

        // Drag `a` directly below `b`: must reorder within the single row,
        // never stacking `a` underneath `b` on a second row.
        const cardA = getCard(grid, 'a');
        const cardB = getCard(grid, 'b');
        const rectA = cardA.getBoundingClientRect();
        const rectB = cardB.getBoundingClientRect();
        const belowBX = rectB.left + rectB.width / 2;
        const belowBY = rectB.bottom + 120;

        cardA.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rectA.left + rectA.width / 2,
          clientY: rectA.top + rectA.height / 2,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: belowBX,
          clientY: belowBY,
        }));
        await flushAnimationFrame();
        await finishPointerDrag(grid, belowBX, belowBY);

        assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
        assertDeepEquals([['b'], ['a'], ['c']], grid.renderedColumns);
        assertEquals(1, getDistinctRowTops(grid).length);

        // Drag `c` directly above `a`: must still stay on a single row.
        const cardC = getCard(grid, 'c');
        const updatedRectA = cardA.getBoundingClientRect();
        const rectC = cardC.getBoundingClientRect();
        const aboveAX = updatedRectA.left + updatedRectA.width / 2;
        const aboveAY = updatedRectA.top - 80;

        cardC.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rectC.left + rectC.width / 2,
          clientY: rectC.top + rectC.height / 2,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: aboveAX,
          clientY: aboveAY,
        }));
        await flushAnimationFrame();
        await finishPointerDrag(grid, aboveAX, aboveAY);

        assertDeepEquals(['b', 'c', 'a'], getVisualOrder(grid));
        assertDeepEquals([['b'], ['c'], ['a']], grid.renderedColumns);
        assertEquals(1, getDistinctRowTops(grid).length);

        // Two modules in a wide viewport also stay side-by-side on one row
        // when dragged vertically below the neighbor.
        const twoModuleGrid = await createGrid(['x', 'y'], 1280);
        trackOrderChanges(twoModuleGrid);
        assertEquals(1, getDistinctRowTops(twoModuleGrid).length);
        const cardX = getCard(twoModuleGrid, 'x');
        const cardY = getCard(twoModuleGrid, 'y');
        const rectX = cardX.getBoundingClientRect();
        const rectY = cardY.getBoundingClientRect();
        const belowYX = rectY.left + rectY.width / 2;
        const belowYY = rectY.bottom + 120;

        cardX.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rectX.left + rectX.width / 2,
          clientY: rectX.top + rectX.height / 2,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: belowYX,
          clientY: belowYY,
        }));
        await flushAnimationFrame();
        await finishPointerDrag(twoModuleGrid, belowYX, belowYY);

        assertDeepEquals(['y', 'x'], getVisualOrder(twoModuleGrid));
        assertDeepEquals([['y'], ['x']], twoModuleGrid.renderedColumns);
        assertEquals(1, getDistinctRowTops(twoModuleGrid).length);
      });

  test('pointercancel cleanly ends an active drag', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const cardB = getCard(grid, 'b');
    const rectA = cardA.getBoundingClientRect();
    const rectB = cardB.getBoundingClientRect();

    cardA.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      bubbles: true,
      composed: true,
      clientX: rectA.left + rectA.width / 2,
      clientY: rectA.top + rectA.height / 2,
    }));
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: rectB.left + rectB.width / 2,
      clientY: rectB.top + rectB.height / 2,
    }));
    await flushAnimationFrame();
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));

    await finishPointerDrag(
        grid, rectB.left + rectB.width / 2, rectB.top + rectB.height / 2,
        'pointercancel');

    assertFalse(cardA.hasAttribute('drag-floating'));
    assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
    assertEquals('', cardA.style.transform);
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
    assertDeepEquals([], emitted);
  });

  test('ignores other pointers during an active drag', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const rectA = cardA.getBoundingClientRect();
    const rectC = getCard(grid, 'c').getBoundingClientRect();
    const otherX = rectC.left + rectC.width / 2;
    const otherY = rectC.top + rectC.height / 2;

    // A non-primary pointer cannot start a drag.
    cardA.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: false,
      button: 0,
      bubbles: true,
      composed: true,
      clientX: rectA.left + rectA.width / 2,
      clientY: rectA.top + rectA.height / 2,
      pointerId: 2,
    }));
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: otherX,
      clientY: otherY,
      pointerId: 2,
    }));
    await flushAnimationFrame();
    assertFalse(cardA.hasAttribute('drag-floating'));
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));

    const {x, y} = await liftCardOver(grid, 'a', 'b', /* pointerId= */ 1);
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));

    // A second pointer moving over `c` must not drag the card there.
    window.dispatchEvent(new PointerEvent('pointermove', {
      button: 0,
      clientX: otherX,
      clientY: otherY,
      pointerId: 2,
    }));
    await flushAnimationFrame();
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));

    // Nor can it drop or cancel the drag.
    await finishPointerDrag(grid, otherX, otherY, 'pointerup', 2);
    assertTrue(cardA.hasAttribute('drag-floating'));
    await finishPointerDrag(grid, otherX, otherY, 'pointercancel', 2);
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    assertDeepEquals([], emitted);

    await finishPointerDrag(grid, x, y, 'pointerup', 1);
    assertFalse(cardA.hasAttribute('drag-floating'));
    assertDeepEquals([['b', 'a', 'c']], emitted);
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
  });

  test('disconnecting during a drag restores all styles', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const {x, y} = await liftCardOver(grid, 'a', 'b');
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertNotEquals('', cardA.style.transform);
    assertEquals('grabbing', document.body.style.cursor);
    assertEquals('none', document.body.style.userSelect);

    grid.remove();

    assertEquals('', cardA.style.left);
    assertEquals('', cardA.style.top);
    assertEquals('', cardA.style.width);
    assertEquals('', cardA.style.height);
    assertEquals('', cardA.style.transform);
    assertEquals('', document.body.style.cursor);
    assertEquals('', document.body.style.userSelect);

    // The window listeners are gone, so a later release is ignored.
    await finishPointerDrag(grid, x, y);
    assertEquals('', cardA.style.transform);
    assertEquals('', cardA.style.order);
    assertDeepEquals([], emitted);
  });
});
