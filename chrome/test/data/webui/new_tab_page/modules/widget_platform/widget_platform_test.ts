// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ModuleInstance, ModuleWrapperElement, WidgetOrderChangedEvent, WidgetPlatformElement} from 'chrome://new-tab-page/lazy_load.js';
import {ModuleDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://new-tab-page/new_tab_page.js';
import {getAnnouncerInstance, newTabPageProxyFactory, PageHandlerRemote, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createElement, initNullModule, installMock} from '../../test_support.js';

suite('NewTabPageModulesWidgetPlatformTest', () => {
  let reducedMotion: boolean;
  let origRowHeight: number;

  suiteSetup(() => {
    origRowHeight = loadTimeData.valueExists('widgetPlatformRowHeight') ?
        loadTimeData.getInteger('widgetPlatformRowHeight') :
        360;
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    installMock(PageHandlerRemote, (mock: PageHandlerRemote) => {
      newTabPageProxyFactory.setInstance(
          newTabPageProxyFactory.createForTest(mock).instance);
    });

    // Use reduced motion by default so drops settle deterministically without
    // timing-sensitive sleeps and FLIP transforms do not skew geometry checks.
    reducedMotion = true;
    const windowProxy = installMock(WindowProxy);
    windowProxy.setResultMapperFor('matchMedia', (query: string) => {
      const mql = new FakeMediaQueryList(query);
      if (query === '(prefers-reduced-motion: reduce)') {
        mql.matches = reducedMotion;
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

    // TODO(crbug.com/592754522): Stub ariaNotify() so force-accessibility
    // Linux builds (ATK < 2.50) do not hit a DCHECK in AXTree when layout
    // changes occur between announcements.
    getAnnouncerInstance().$.messages.ariaNotify = () => {};
  });

  teardown(() => {
    loadTimeData.overrideValues({widgetPlatformRowHeight: origRowHeight});
    window.getSelection()?.removeAllRanges();
    WindowProxy.setInstance(new WindowProxy());
  });

  function createInstance(id: string): ModuleInstance {
    return {
      descriptor: new ModuleDescriptor(id, initNullModule),
      element: createElement(),
      initialized: true,
      impressed: true,
    };
  }

  // Creates a grid of modules `ids`, each spanning 1x1 cells unless `spans`
  // provides another span for it.
  async function createGrid(
      ids: string[], width: number = 1280,
      spans: {[id: string]: {colSpan: number, rowSpan: number}} = {}):
      Promise<WidgetPlatformElement> {
    const grid = document.createElement('ntp-widget-platform');
    grid.containerWidth = width;
    grid.disabledModules = {all: false, ids: []};
    grid.moduleInstances =
        ids.map(id => ({...createInstance(id), ...spans[id]}));
    document.body.appendChild(grid);
    await microtasksFinished();
    return grid;
  }

  function getCard(
      grid: WidgetPlatformElement, id: string): ModuleWrapperElement {
    const card = grid.shadowRoot.querySelector<ModuleWrapperElement>(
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
        .map((card, index) => {
          return {
            key: card.dataset['moduleId'] ?? '',
            order: Number(getComputedStyle(card).order),
            index,
          };
        })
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
            grid.moduleInstances = [...grid.moduleInstances].sort((a, b) => {
              return order.indexOf(a.descriptor.id) -
                  order.indexOf(b.descriptor.id);
            });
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

  // Presses the resize handle of card `id`. Returns the handle and where the
  // pointer went down.
  async function pressResizeHandle(grid: WidgetPlatformElement, id: string):
      Promise<{handle: HTMLElement, x: number, y: number}> {
    const card = getCard(grid, id);
    const handle = card.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
    assertTrue(!!handle);
    const rect = card.getBoundingClientRect();
    const x = rect.right - 4;
    const y = rect.bottom - 4;
    handle.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX: x,
      clientY: y,
      pointerId: 1,
    }));
    await microtasksFinished();
    return {handle, x, y};
  }

  async function moveResizeHandle(
      handle: HTMLElement, clientX: number, clientY: number) {
    handle.dispatchEvent(new PointerEvent('pointermove', {
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX,
      clientY,
      pointerId: 1,
    }));
    await microtasksFinished();
  }

  // Asserts that the grid consists of `count` column tracks of the same cell
  // width, i.e. that no card overflows into implicit tracks.
  function assertColumnTracks(grid: WidgetPlatformElement, count: number) {
    assertEquals(`${count}`, grid.style.getPropertyValue('--ntp-grid-cols'));
    const tracks = getComputedStyle(grid.$.grid).gridTemplateColumns.split(' ');
    assertEquals(count, tracks.length);
    for (const track of tracks) {
      assertNearPx(312, parseFloat(track));
    }
  }

  function assertNearPx(expected: number, actual: number) {
    assertTrue(
        Math.abs(actual - expected) <= 1,
        `Expected ${actual} to be within 1px of ${expected}`);
  }

  // Asserts that `slotted` wraps onto a row below the card of module
  // `aboveId`, starting in the first column (the column of module `a`).
  function assertWrapsBelow(
      grid: WidgetPlatformElement, slotted: HTMLElement, aboveId: string) {
    const slottedRect = slotted.getBoundingClientRect();
    assertNearPx(
        getCard(grid, 'a').getBoundingClientRect().left, slottedRect.left);
    assertTrue(
        slottedRect.top >=
            getCard(grid, aboveId).getBoundingClientRect().bottom,
        `Expected the slotted element below ${aboveId}`);
  }

  // Asserts that `slotted` sits on the same row as the card of module
  // `besideId`, after it.
  function assertSharesRowWith(
      grid: WidgetPlatformElement, slotted: HTMLElement, besideId: string) {
    const slottedRect = slotted.getBoundingClientRect();
    const cardRect = getCard(grid, besideId).getBoundingClientRect();
    assertNearPx(cardRect.top, slottedRect.top);
    assertTrue(
        slottedRect.left >= cardRect.right,
        `Expected the slotted element after ${besideId}`);
  }

  test('expands and shrinks columns with the available width', async () => {
    const grid = await createGrid(['a', 'b', 'c', 'd', 'e'], 1720);

    function assertColumns(count: number) {
      assertEquals(count, grid.breakpointCols);
      // All column tracks share the same cell width (tolerating fractional
      // device-pixel-ratio rounding on platforms like Android).
      const tracks =
          getComputedStyle(grid.$.grid).gridTemplateColumns.split(' ');
      assertEquals(count, tracks.length);
      for (const track of tracks) {
        assertNearPx(312, parseFloat(track));
      }
      const wrappers = grid.shadowRoot.querySelectorAll('ntp-module-wrapper');
      assertEquals(5, wrappers.length);
      for (const wrapper of wrappers) {
        assertTrue(wrapper.widgetPlatformEnabled);
        assertEquals(grid.breakpointCols, wrapper.maxColSpan);
        // The wrapper sizes the module and sets its format from its span.
        assertEquals('narrow', wrapper.module!.element.getAttribute('format'));
        assertEquals('', wrapper.module!.element.style.width);
      }
    }

    // 1720px - 96px margins = 1624px -> floor(1632 / 320) = 5 columns.
    assertColumns(5);
    assertDeepEquals([['a'], ['b'], ['c'], ['d'], ['e']], grid.renderedColumns);

    // 1400px -> 1304px -> 4 columns.
    grid.containerWidth = 1400;
    await microtasksFinished();
    assertColumns(4);
    assertDeepEquals([['a', 'e'], ['b'], ['c'], ['d']], grid.renderedColumns);

    // 1280px -> 1184px -> 3 columns.
    grid.containerWidth = 1280;
    await microtasksFinished();
    assertColumns(3);
    assertDeepEquals([['a', 'd'], ['b', 'e'], ['c']], grid.renderedColumns);

    // 740px -> 644px -> 2 columns.
    grid.containerWidth = 740;
    await microtasksFinished();
    assertColumns(2);
    assertDeepEquals([['a', 'c', 'e'], ['b', 'd']], grid.renderedColumns);

    // 700px -> 604px -> 1 column.
    grid.containerWidth = 700;
    await microtasksFinished();
    assertColumns(1);
    assertDeepEquals([['a', 'b', 'c', 'd', 'e']], grid.renderedColumns);
  });

  test('fits the columns of a single row to its modules', async () => {
    // 1720px fits 5 columns, but the 2 modules only need 2 of them.
    const grid = await createGrid(['a', 'b'], 1720);
    assertEquals(5, grid.breakpointCols);
    assertColumnTracks(grid, 2);
    assertDeepEquals([['a'], ['b']], grid.renderedColumns);
    assertEquals(1, getDistinctRowTops(grid).length);
    // The modules can still be resized across all columns that fit.
    assertEquals(5, getCard(grid, 'a').maxColSpan);
    assertEquals(5, getCard(grid, 'b').maxColSpan);

    // More modules use more of the columns.
    grid.moduleInstances = [...grid.moduleInstances, createInstance('c')];
    await microtasksFinished();
    assertColumnTracks(grid, 3);
    assertDeepEquals([['a'], ['b'], ['c']], grid.renderedColumns);

    grid.disabledModules = {all: false, ids: ['a', 'b']};
    await microtasksFinished();
    assertColumnTracks(grid, 1);
  });

  test('picks the columns that leave the fewest holes', async () => {
    // 5 columns fit, but three 2x1 modules would leave a hole in the first
    // row. 4 columns pack them without holes.
    const span = {colSpan: 2, rowSpan: 1};
    const grid =
        await createGrid(['a', 'b', 'c'], 1720, {a: span, b: span, c: span});
    assertEquals(5, grid.breakpointCols);
    assertColumnTracks(grid, 4);
    assertDeepEquals([['a', 'c'], [], ['b'], []], grid.renderedColumns);
    assertEquals(2, getDistinctRowTops(grid).length);
  });

  test('adapts the columns while a module is resized', async () => {
    const grid = await createGrid(['a', 'b'], 1720);
    const cardA = getCard(grid, 'a');
    assertColumnTracks(grid, 2);

    // Growing `a` to 2x1 expands the single centered row to 3 columns live so
    // `b` glides right on row 1 instead of wrapping down.
    const {handle, x, y} = await pressResizeHandle(grid, 'a');
    await moveResizeHandle(handle, x + 320, y);
    assertEquals(2, cardA.colSpan);
    assertEquals(1, cardA.rowSpan);
    assertColumnTracks(grid, 3);
    assertDeepEquals([['a'], [], ['b']], grid.renderedColumns);
    assertEquals(1, getDistinctRowTops(grid).length);

    // Growing `a` to 3x1 expands the row to 4 columns live.
    await moveResizeHandle(handle, x + 640, y);
    assertEquals(3, cardA.colSpan);
    assertColumnTracks(grid, 4);
    assertNearPx(3 * 312 + 2 * 8, cardA.getBoundingClientRect().width);
    assertDeepEquals([['a'], [], [], ['b']], grid.renderedColumns);
    assertEquals(1, getDistinctRowTops(grid).length);

    // Shrinking back to 1x1 narrows the grid back to 2 columns live.
    await moveResizeHandle(handle, x, y);
    assertEquals(1, cardA.colSpan);
    assertColumnTracks(grid, 2);

    handle.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      bubbles: true,
      composed: true,
      clientX: x,
      clientY: y,
      pointerId: 1,
    }));
    await waitForDrop(grid);
    assertFalse(cardA.hasAttribute('resizing'));
    assertColumnTracks(grid, 2);
  });

  test(
      'adapts the columns when a module is resized from its menu', async () => {
        const prevWidgetPlatformEnabled =
            loadTimeData.valueExists('widgetPlatformEnabled') ?
            loadTimeData.getBoolean('widgetPlatformEnabled') :
            false;
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        try {
          const grid = await createGrid(['a', 'b'], 1720);
          const cardA = getCard(grid, 'a');
          assertColumnTracks(grid, 2);

          const header = document.createElement('ntp-module-header');
          header.headerText = 'Module A';
          cardA.module!.element.appendChild(header);
          await microtasksFinished();

          header.$.menuButton.click();
          await microtasksFinished();
          const button2x1 = header.shadowRoot.querySelector<HTMLButtonElement>(
              'button.size-option[data-col-span="2"][data-row-span="1"]');
          assertTrue(!!button2x1);
          button2x1.click();
          await microtasksFinished();

          assertEquals(2, cardA.colSpan);
          assertEquals(1, cardA.rowSpan);
          assertColumnTracks(grid, 3);
          assertDeepEquals([['a'], [], ['b']], grid.renderedColumns);
          assertEquals(1, getDistinctRowTops(grid).length);
        } finally {
          loadTimeData.overrideValues(
              {widgetPlatformEnabled: prevWidgetPlatformEnabled});
        }
      });

  test('cancels in-flight resize glides when a drag lifts', async () => {
    reducedMotion = false;
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const cardB = getCard(grid, 'b');

    const {handle, x, y} = await pressResizeHandle(grid, 'a');
    await moveResizeHandle(handle, x + 320, y);
    handle.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      bubbles: true,
      composed: true,
      clientX: x + 320,
      clientY: y,
      pointerId: 1,
    }));
    await microtasksFinished();
    assertEquals(1, cardB.getAnimations().length);
    const glide = cardB.getAnimations()[0]!;

    await liftCardOver(grid, 'b', 'c');
    assertEquals('idle', glide.playState);
  });

  test('glides the neighbors of a module that is resized', async () => {
    reducedMotion = false;
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const cardA = getCard(grid, 'a');
    const cardB = getCard(grid, 'b');
    const cardC = getCard(grid, 'c');
    // Measure relative to the grid container so a classic scrollbar appearing
    // when the second row wraps does not shift the expected coordinate.
    const offsetB = cardB.getBoundingClientRect().left -
        grid.$.grid.getBoundingClientRect().left;

    // Growing `a` to 2x1 pushes `b` over and `c` onto a second row.
    const {handle, x, y} = await pressResizeHandle(grid, 'a');
    await moveResizeHandle(handle, x + 320, y);
    assertEquals(2, cardA.colSpan);
    assertDeepEquals([['a', 'c'], [], ['b']], grid.renderedColumns);

    // The neighbors glide from where they were; the resized module does not.
    assertEquals(0, cardA.getAnimations().length);
    assertEquals(1, cardB.getAnimations().length);
    assertEquals(1, cardC.getAnimations().length);
    // The glides do not affect where the neighbors end up.
    cardB.getAnimations()[0]!.finish();
    cardC.getAnimations()[0]!.finish();
    assertNearPx(
        offsetB + 320,
        cardB.getBoundingClientRect().left -
            grid.$.grid.getBoundingClientRect().left);
    assertEquals(2, getDistinctRowTops(grid).length);

    // A further change glides them again, and removing the grid stops that.
    await moveResizeHandle(handle, x, y);
    assertEquals(1, cardA.colSpan);
    assertEquals(0, cardA.getAnimations().length);
    assertEquals(1, cardB.getAnimations().length);
    assertEquals(1, cardC.getAnimations().length);
    const glide = cardB.getAnimations()[0]!;
    grid.remove();
    assertEquals('idle', glide.playState);
  });

  test('does not glide neighbors with reduced motion', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const offsetB = getCard(grid, 'b').getBoundingClientRect().left -
        grid.$.grid.getBoundingClientRect().left;

    const {handle, x, y} = await pressResizeHandle(grid, 'a');
    await moveResizeHandle(handle, x + 320, y);
    assertEquals(2, getCard(grid, 'a').colSpan);

    for (const id of ['a', 'b', 'c']) {
      assertEquals(0, getCard(grid, id).getAnimations().length);
    }
    assertNearPx(
        offsetB + 320,
        getCard(grid, 'b').getBoundingClientRect().left -
            grid.$.grid.getBoundingClientRect().left);
    assertEquals(2, getDistinctRowTops(grid).length);
  });

  test(
      'glides cards from settled positions when a drop changes column count',
      async () => {
        reducedMotion = false;
        const grid = await createGrid(
            ['a', 'b', 'c', 'd'], 1400, {d: {colSpan: 2, rowSpan: 1}});
        assertColumnTracks(grid, 3);
        trackOrderChanges(grid);
        const settled = eventToPromise('widget-order-changed', grid);

        // Moving 2x1 `d` to the front lets `[d, a, b, c]` pack 4 columns
        // without the 1-cell hole that `[a, b, c, d]` would leave in 4 columns.
        const {x, y} = await liftCardOver(grid, 'd', 'a');
        assertDeepEquals(['d', 'a', 'b', 'c'], getVisualOrder(grid));
        for (const id of ['a', 'b', 'c', 'd']) {
          for (const anim of getCard(grid, id).getAnimations()) {
            anim.finish();
          }
        }
        const cardC = getCard(grid, 'c');
        const beforeC = cardC.getBoundingClientRect();

        window.dispatchEvent(new PointerEvent('pointerup', {
          button: 0,
          clientX: x,
          clientY: y,
          pointerId: 0,
        }));
        await settled;
        await grid.updateComplete;
        await Promise.resolve();
        assertColumnTracks(grid, 4);

        // `c` must glide from its true settled rect, not from a rect displaced
        // onto a third row by a stale `.drag-placeholder` still in grid flow.
        const animations = cardC.getAnimations();
        assertEquals(1, animations.length);
        const effect = animations[0]!.effect as KeyframeEffect;
        const startMatrix =
            new DOMMatrix(String(effect.getKeyframes()[0]!['transform']));
        animations[0]!.finish();
        const afterC = cardC.getBoundingClientRect();
        assertNearPx(beforeC.left - afterC.left, startMatrix.m41);
        assertNearPx(beforeC.top - afterC.top, startMatrix.m42);
      });

  test('glides cards when the container crosses a breakpoint', async () => {
    reducedMotion = false;
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const cardC = getCard(grid, 'c');
    // The initial layout does not glide.
    for (const id of ['a', 'b', 'c']) {
      assertEquals(0, getCard(grid, id).getAnimations().length);
    }

    // 1270px -> 1174px still fits 3 columns, so nothing moves.
    grid.containerWidth = 1270;
    await microtasksFinished();
    assertColumnTracks(grid, 3);
    for (const id of ['a', 'b', 'c']) {
      assertEquals(0, getCard(grid, id).getAnimations().length);
    }

    // 740px -> 644px fits 2 columns, wrapping `c` onto a second row.
    const beforeC = cardC.getBoundingClientRect();
    grid.containerWidth = 740;
    await microtasksFinished();
    assertColumnTracks(grid, 2);
    assertDeepEquals([['a', 'c'], ['b']], grid.renderedColumns);

    // `c` glides from where it was painted into its new row.
    const animations = cardC.getAnimations();
    assertEquals(1, animations.length);
    const effect = animations[0]!.effect as KeyframeEffect;
    const startMatrix =
        new DOMMatrix(String(effect.getKeyframes()[0]!['transform']));
    animations[0]!.finish();
    const afterC = cardC.getBoundingClientRect();
    assertNearPx(beforeC.left - afterC.left, startMatrix.m41);
    assertNearPx(beforeC.top - afterC.top, startMatrix.m42);
    assertEquals(2, getDistinctRowTops(grid).length);
  });

  // Returns the first and last keyframes of the only animation on `element`.
  function getOnlyGlideKeyframes(element: HTMLElement):
      {animation: Animation, from: ComputedKeyframe, to: ComputedKeyframe} {
    const animations = element.getAnimations();
    assertEquals(1, animations.length);
    const animation = animations[0]!;
    const keyframes = (animation.effect as KeyframeEffect).getKeyframes();
    assertEquals(2, keyframes.length);
    return {animation, from: keyframes[0]!, to: keyframes[1]!};
  }

  test(
      'glides cards and resizes trailing slotted elements on window resize',
      async () => {
        reducedMotion = false;
        document.body.style.width = '1400px';
        try {
          const grid = document.createElement('ntp-widget-platform');
          grid.containerWidth = null;
          grid.disabledModules = {all: false, ids: []};
          grid.moduleInstances =
              ['a', 'b', 'c', 'd'].map(id => createInstance(id));
          const slotted = createElement();
          grid.appendChild(slotted);
          document.body.appendChild(grid);
          await microtasksFinished();
          // The 4 modules fill row 1; the slotted element wraps onto row 2 and
          // spans all 4 columns: 4 * 312 + 3 * 8 = 1272px.
          assertEquals('4', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals('span 4', slotted.style.gridColumn);
          assertEquals(0, slotted.getAnimations().length);

          // 1390px -> 1294px still fits 4 columns, so nothing moves.
          document.body.style.width = '1390px';
          window.dispatchEvent(new Event('resize'));
          await microtasksFinished();
          assertEquals('4', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals(0, getCard(grid, 'c').getAnimations().length);
          assertEquals(0, slotted.getAnimations().length);

          // 1280px fits 3 columns: `d` wraps onto row 2 and the slotted element
          // moves next to it, shrinking to the 2 remaining columns
          // (`1272px` -> `632px`).
          document.body.style.width = '1280px';
          window.dispatchEvent(new Event('resize'));
          await microtasksFinished();
          assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals('span 2', slotted.style.gridColumn);
          let glide = getOnlyGlideKeyframes(slotted);
          assertNearPx(1272, parseFloat(String(glide.from['width'])));
          assertNearPx(632, parseFloat(String(glide.to['width'])));
          assertTrue(!!glide.from['transform']);
          glide.animation.finish();
          assertNearPx(632, slotted.getBoundingClientRect().width);

          // 740px fits 2 columns: `c` wraps onto row 2 and the slotted element
          // wraps onto a row of its own, spanning both columns. Its width
          // holds (`632px`), so it only glides to its new position.
          document.body.style.width = '740px';
          window.dispatchEvent(new Event('resize'));
          await microtasksFinished();
          assertEquals('2', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals('span 2', slotted.style.gridColumn);
          assertEquals(1, getCard(grid, 'c').getAnimations().length);
          glide = getOnlyGlideKeyframes(slotted);
          assertTrue(!!glide.from['transform']);
          assertEquals(undefined, glide.from['width']);
          glide.animation.finish();
          assertNearPx(632, slotted.getBoundingClientRect().width);
        } finally {
          document.body.style.width = '';
        }
      });

  test('does not glide on container resize with reduced motion', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    grid.containerWidth = 740;
    await microtasksFinished();
    assertColumnTracks(grid, 2);
    for (const id of ['a', 'b', 'c']) {
      assertEquals(0, getCard(grid, id).getAnimations().length);
    }

    document.body.style.width = '740px';
    try {
      grid.containerWidth = null;
      await microtasksFinished();
      assertColumnTracks(grid, 2);

      document.body.style.width = '1280px';
      window.dispatchEvent(new Event('resize'));
      await microtasksFinished();
      assertColumnTracks(grid, 3);
      for (const id of ['a', 'b', 'c']) {
        assertEquals(0, getCard(grid, id).getAnimations().length);
      }
    } finally {
      document.body.style.width = '';
    }
  });

  ['ltr', 'rtl'].forEach(dir => {
    test(
        `animates the width of cards clamped at a breakpoint (${dir})`,
        async () => {
          reducedMotion = false;
          document.documentElement.dir = dir;
          try {
            const grid =
                await createGrid(['a'], 1280, {a: {colSpan: 2, rowSpan: 1}});
            const cardA = getCard(grid, 'a');
            assertColumnTracks(grid, 2);
            assertNearPx(632, cardA.getBoundingClientRect().width);

            // 600px fits 1 column, clamping 2x1 `a` to 1x1.
            let before = cardA.getBoundingClientRect();
            grid.containerWidth = 600;
            await microtasksFinished();
            assertColumnTracks(grid, 1);
            let glide = getOnlyGlideKeyframes(cardA);
            assertNearPx(632, parseFloat(String(glide.from['width'])));
            assertNearPx(312, parseFloat(String(glide.to['width'])));
            assertEquals(undefined, glide.from['height']);
            // `a` stays aligned to the inline-start edge of its grid area
            // while it shrinks.
            let startMatrix = new DOMMatrix(String(glide.from['transform']));
            glide.animation.finish();
            let after = cardA.getBoundingClientRect();
            assertNearPx(312, after.width);
            assertNearPx(
                dir === 'rtl' ? before.right - after.right :
                                before.left - after.left,
                startMatrix.m41);

            // Crossing back to 2 columns expands `a` again.
            before = after;
            grid.containerWidth = 1280;
            await microtasksFinished();
            assertColumnTracks(grid, 2);
            glide = getOnlyGlideKeyframes(cardA);
            assertNearPx(312, parseFloat(String(glide.from['width'])));
            assertNearPx(632, parseFloat(String(glide.to['width'])));
            startMatrix = new DOMMatrix(String(glide.from['transform']));
            glide.animation.finish();
            after = cardA.getBoundingClientRect();
            assertNearPx(632, after.width);
            assertNearPx(
                dir === 'rtl' ? before.right - after.right :
                                before.left - after.left,
                startMatrix.m41);
          } finally {
            document.documentElement.dir = '';
          }
        });
  });

  test('redirects resize glides across rapid breakpoints', async () => {
    reducedMotion = false;
    const grid = await createGrid(['a', 'b', 'c', 'd', 'e'], 1720);
    const cardE = getCard(grid, 'e');

    // 5 -> 3 columns wraps `e` onto a second row.
    grid.containerWidth = 1280;
    await microtasksFinished();
    assertEquals(1, cardE.getAnimations().length);
    const firstGlide = cardE.getAnimations()[0]!;

    // 3 -> 2 columns mid-glide replaces it with a single new glide.
    grid.containerWidth = 740;
    await microtasksFinished();
    assertColumnTracks(grid, 2);
    assertEquals('idle', firstGlide.playState);
    assertEquals(1, cardE.getAnimations().length);
    const secondGlide = cardE.getAnimations()[0]!;
    assertNotEquals(firstGlide, secondGlide);
  });

  test('cancels width glide before locking floating card on lift', async () => {
    reducedMotion = false;
    const grid =
        await createGrid(['a', 'b'], 1280, {a: {colSpan: 2, rowSpan: 1}});
    const cardA = getCard(grid, 'a');
    assertColumnTracks(grid, 3);
    assertNearPx(632, cardA.getBoundingClientRect().width);

    // 600px fits 1 column, starting a 632px -> 312px width glide on `a`.
    grid.containerWidth = 600;
    await microtasksFinished();
    assertColumnTracks(grid, 1);
    const glide = getOnlyGlideKeyframes(cardA).animation;

    // Lifting `a` mid-glide must cancel the glide before measuring `a` so the
    // floating card locks to its settled 312px width, not an intermediate one.
    const {x, y} = await liftCardOver(grid, 'a', 'b');
    assertEquals('idle', glide.playState);
    assertNearPx(312, parseFloat(cardA.style.width));
    reducedMotion = true;
    await finishPointerDrag(grid, x, y, 'pointercancel');
  });

  // Creates a 3-column grid of `a` (1x1), `b` (2x1) and `c` (2x1) followed by
  // a trailing slotted element in the last cell of row 2, then lifts `a` into
  // that cell. In the resulting preview order `b`, `c`, `a`, the slotted
  // element wraps onto a row of its own. Returns where the pointer ended up.
  async function liftCardIntoTrailingCell(): Promise<{
    grid: WidgetPlatformElement,
    slotted: HTMLElement,
    x: number,
    y: number,
  }> {
    const grid = await createGrid(['a', 'b', 'c'], 1280, {
      b: {colSpan: 2, rowSpan: 1},
      c: {colSpan: 2, rowSpan: 1},
    });
    const slotted = createElement();
    grid.appendChild(slotted);
    await microtasksFinished();
    assertColumnTracks(grid, 3);
    assertEquals('', slotted.style.gridColumn);
    assertSharesRowWith(grid, slotted, 'c');

    const cardA = getCard(grid, 'a');
    const rectA = cardA.getBoundingClientRect();
    const slottedRect = slotted.getBoundingClientRect();
    const x = slottedRect.left + slottedRect.width / 2;
    const y = slottedRect.top + slottedRect.height / 2;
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
      clientX: x,
      clientY: y,
    }));
    await flushAnimationFrame();
    assertDeepEquals(['b', 'c', 'a'], getVisualOrder(grid));
    return {grid, slotted, x, y};
  }

  test('glides trailing slotted elements on drag reorder', async () => {
    reducedMotion = false;
    const {grid, slotted, x, y} = await liftCardIntoTrailingCell();

    // `b` glides to the start of row 1, while the slotted element glides onto
    // row 3 and expands across all 3 columns (`312px` -> `952px`).
    assertEquals(1, getCard(grid, 'b').getAnimations().length);
    assertEquals('span 3', slotted.style.gridColumn);
    const glide = getOnlyGlideKeyframes(slotted);
    assertNearPx(312, parseFloat(String(glide.from['width'])));
    assertNearPx(952, parseFloat(String(glide.to['width'])));
    assertTrue(!!glide.from['transform']);

    reducedMotion = true;
    await finishPointerDrag(grid, x, y, 'pointercancel');
  });

  test('cancels drag glides before a post-drop repack glides', async () => {
    reducedMotion = false;
    const {grid, slotted, x, y} = await liftCardIntoTrailingCell();
    trackOrderChanges(grid);
    const cardB = getCard(grid, 'b');
    const dragGlides = [cardB, slotted].map(
        element => getOnlyGlideKeyframes(element).animation);
    // Pause the drag glides so that they are still in flight once the drop
    // has settled.
    for (const glide of dragGlides) {
      glide.pause();
    }

    // `b`, `c`, `a` pack best into 2 columns, so applying the dropped order
    // repacks the grid and glides every card and the slotted element again.
    const orderChanged = eventToPromise('widget-order-changed', grid);
    window.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      clientX: x,
      clientY: y,
    }));
    await orderChanged;
    await waitForDrop(grid);
    assertColumnTracks(grid, 2);

    // The repack glides replace the drag glides instead of stacking on them.
    for (const glide of dragGlides) {
      assertEquals('idle', glide.playState);
    }
    const cardBGlides = cardB.getAnimations();
    const slottedGlides = slotted.getAnimations();
    assertTrue(cardBGlides.length <= 1);
    assertTrue(slottedGlides.length <= 1);
    assertTrue(cardBGlides.every(a => !dragGlides.includes(a)));
    assertTrue(slottedGlides.every(a => !dragGlides.includes(a)));
  });

  test('skips FLIP animations for hidden zero-sized elements', async () => {
    reducedMotion = false;
    document.body.style.width = '1280px';
    try {
      const grid = await createGrid(['a', 'b', 'c'], 1280);
      grid.containerWidth = null;
      await microtasksFinished();
      // Capture 0x0 rects while hidden, then unhide before `updateComplete`
      // settles so `newRect` is non-zero. Cards must not glide from `(0, 0)`
      // and `width: 0px`.
      grid.style.display = 'none';
      document.body.style.width = '740px';
      window.dispatchEvent(new Event('resize'));
      grid.style.display = '';
      await microtasksFinished();
      assertColumnTracks(grid, 2);
      for (const id of ['a', 'b', 'c']) {
        assertEquals(0, getCard(grid, id).getAnimations().length);
      }
    } finally {
      document.body.style.width = '';
    }
  });

  test('resizes module wrappers without starting a drag', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    assertTrue(cardA.hasAttribute('widget-platform-enabled'));
    assertEquals(1, cardA.colSpan);
    assertEquals(1, cardA.rowSpan);
    assertEquals(3, cardA.maxColSpan);
    const handle = cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
    assertTrue(!!handle);

    // Drag the resize handle 2 columns right and 1/3 of a row down (cells are
    // 312x360px with 8px gaps).
    const rect = cardA.getBoundingClientRect();
    const startX = rect.right - 4;
    const startY = rect.bottom - 4;
    handle.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX: startX,
      clientY: startY,
      pointerId: 1,
    }));
    await microtasksFinished();
    assertTrue(cardA.hasAttribute('resizing'));

    handle.dispatchEvent(new PointerEvent('pointermove', {
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX: startX + 640,
      clientY: startY + 130,
      pointerId: 1,
    }));
    await flushAnimationFrame();

    assertEquals(3, cardA.colSpan);
    assertEquals(2, cardA.rowSpan);
    assertEquals(3, grid.moduleInstances[0]!.colSpan);
    assertEquals(2, grid.moduleInstances[0]!.rowSpan);
    assertNearPx(3 * 312 + 2 * 8, cardA.getBoundingClientRect().width);
    assertNearPx(2 * 360 + 8, cardA.getBoundingClientRect().height);
    assertFalse(cardA.hasAttribute('drag-floating'));
    assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));

    handle.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      bubbles: true,
      composed: true,
      clientX: startX + 640,
      clientY: startY + 130,
      pointerId: 1,
    }));
    await waitForDrop(grid);

    assertFalse(cardA.hasAttribute('resizing'));
    assertDeepEquals([], emitted);
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));

    // Fewer available columns clamp the rendered span, not the stored one.
    grid.containerWidth = 740;
    await microtasksFinished();
    assertEquals(2, cardA.maxColSpan);
    assertEquals(3, cardA.colSpan);
    assertEquals('2', cardA.style.getPropertyValue('--widget-col-span'));
    assertNearPx(2 * 312 + 8, cardA.getBoundingClientRect().width);
  });

  test('drags a multi-column module into a matching slot', async () => {
    const grid =
        await createGrid(['a', 'b', 'c'], 1280, {a: {colSpan: 2, rowSpan: 1}});
    const emitted = trackOrderChanges(grid);
    const cardA = getCard(grid, 'a');
    const rectA = cardA.getBoundingClientRect();
    assertNearPx(2 * 312 + 8, rectA.width);
    assertNearPx(360, rectA.height);
    // `a` and `b` fill the first row, so `c` wraps onto a second one.
    assertDeepEquals([['a', 'c'], [], ['b']], grid.renderedColumns);
    assertEquals(2, getDistinctRowTops(grid).length);

    // Move `a` one column over, behind `b`.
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
      clientX: x + 320,
      clientY: y,
    }));
    await flushAnimationFrame();

    // The lifted card keeps its full 2x1 size while floating, and the
    // placeholder spans the same cells.
    assertTrue(cardA.hasAttribute('drag-floating'));
    assertTrue(cardA.style.width.endsWith('px'));
    assertTrue(cardA.style.height.endsWith('px'));
    assertNearPx(rectA.width, parseFloat(cardA.style.width));
    assertNearPx(rectA.height, parseFloat(cardA.style.height));
    const placeholder =
        grid.shadowRoot.querySelector<HTMLElement>('.drag-placeholder');
    assertTrue(!!placeholder);
    assertEquals('span 2', placeholder.style.gridColumnStart);
    assertEquals('span 1', placeholder.style.gridRowStart);
    const placeholderRect = placeholder.getBoundingClientRect();
    assertNearPx(rectA.width, placeholderRect.width);
    assertNearPx(rectA.height, placeholderRect.height);
    assertNearPx(rectA.left + 320, placeholderRect.left);
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    assertDeepEquals([['b', 'c'], ['a'], []], grid.renderedColumns);

    await finishPointerDrag(grid, x + 320, y);

    assertFalse(cardA.hasAttribute('drag-floating'));
    assertEquals('', cardA.style.width);
    assertEquals('', cardA.style.height);
    assertDeepEquals([['b', 'a', 'c']], emitted);
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    const droppedRect = cardA.getBoundingClientRect();
    assertNearPx(rectA.left + 320, droppedRect.left);
    assertNearPx(rectA.width, droppedRect.width);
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

  test('announces a committed reorder', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const announced =
        eventToPromise('cr-a11y-announcer-messages-sent', document.body);

    const {x, y} = await liftCardOver(grid, 'a', 'b');
    await finishPointerDrag(grid, x, y);

    assertDeepEquals([['b', 'a', 'c']], emitted);
    const announcementEvent: CrA11yAnnouncerMessagesSentEvent = await announced;
    assertDeepEquals(['Widget moved'], announcementEvent.detail.messages);
  });

  test('does not announce a no-op or cancelled drop', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emitted = trackOrderChanges(grid);
    const announcements: string[] = [];
    const announcer = getAnnouncerInstance();
    const originalAnnounce = announcer.announce;
    announcer.announce = (message: string) => {
      announcements.push(message);
    };

    try {
      // Drop `a` back into its own slot.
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
      await finishPointerDrag(grid, x + 20, y + 20);
      assertFalse(cardA.hasAttribute('drag-floating'));

      // Cancel a drag of `a` over `b`.
      const cancelled = await liftCardOver(grid, 'a', 'b');
      assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
      await finishPointerDrag(grid, cancelled.x, cancelled.y, 'pointercancel');
      assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));

      assertDeepEquals([], emitted);
      assertDeepEquals([], announcements);
    } finally {
      announcer.announce = originalAnnounce;
    }
  });

  test('renders the parent order if a drop is not applied', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const emittedDetails: Array<{moduleIds: string[], movedModuleId: string}> =
        [];
    grid.addEventListener(
        'widget-order-changed',
        (e: WidgetOrderChangedEvent) => emittedDetails.push(e.detail));

    const {x, y} = await liftCardOver(grid, 'a', 'b');
    assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
    await finishPointerDrag(grid, x, y);

    assertDeepEquals(
        [{moduleIds: ['b', 'a', 'c'], movedModuleId: 'a'}], emittedDetails);
    assertDeepEquals(['a', 'b', 'c'], getVisualOrder(grid));
  });

  test(
      'preserves visual order while parent asynchronously applies a drop',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        const emitted = trackOrderChanges(grid, /* apply= */ false);

        const {x, y} = await liftCardOver(grid, 'a', 'b');
        window.dispatchEvent(new PointerEvent('pointerup', {
          button: 0,
          clientX: x,
          clientY: y,
          pointerId: 0,
        }));
        // First `updateComplete` lets `settleDrop_` finish and schedule the
        // `draggedKey_ = null` render; second waits for that render while the
        // parent still has not pushed the reordered `moduleInstances`.
        await grid.updateComplete;
        await grid.updateComplete;
        assertDeepEquals([['b', 'a', 'c']], emitted);
        assertFalse(getCard(grid, 'a').hasAttribute('drag-floating'));
        assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));

        // Once the parent applies the new order, inline `order` styles clear.
        const order = emitted[0]!;
        grid.moduleInstances = [...grid.moduleInstances].sort((a, b) => {
          return order.indexOf(a.descriptor.id) -
              order.indexOf(b.descriptor.id);
        });
        await microtasksFinished();
        assertDeepEquals(['b', 'a', 'c'], getVisualOrder(grid));
        assertEquals('', getCard(grid, 'a').style.order);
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
      'does not scroll container to top when lifting a bottom-row card',
      async () => {
        const scroller = document.createElement('div');
        scroller.style.height = '360px';
        scroller.style.overflow = 'auto';
        document.body.appendChild(scroller);

        const grid = document.createElement('ntp-widget-platform');
        grid.containerWidth = 1280;
        grid.disabledModules = {all: false, ids: []};
        grid.moduleInstances =
            ['a', 'b', 'c', 'd'].map(id => createInstance(id));
        scroller.appendChild(grid);
        await microtasksFinished();

        // Scroll to the bottom so only the second row (`d`) overflows.
        scroller.scrollTop = scroller.scrollHeight;
        const initialScrollTop = scroller.scrollTop;
        assertTrue(initialScrollTop > 100);

        const cardD = getCard(grid, 'd');
        const rectD = cardD.getBoundingClientRect();
        const x = rectD.left + rectD.width / 2;
        const y = rectD.top + rectD.height / 2;

        cardD.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: x,
          clientY: y,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: x + 10,
          clientY: y,
        }));
        // Force a layout read immediately before Lit inserts
        // `.drag-placeholder`: the locked `minHeight` must keep `scrollTop`
        // from clamping back to 0.
        assertNearPx(initialScrollTop, scroller.scrollTop);
        assertTrue(!!grid.$.grid.style.minHeight);

        await flushAnimationFrame();
        assertNearPx(initialScrollTop, scroller.scrollTop);

        await finishPointerDrag(grid, x + 10, y);
        assertEquals('', grid.$.grid.style.minHeight);
        assertNearPx(initialScrollTop, scroller.scrollTop);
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

  test('shields the page from the pointer while a card floats', async () => {
    const grid = await createGrid(['a', 'b', 'c'], 1280);
    const slotted = createElement();
    grid.appendChild(slotted);
    await microtasksFinished();
    const cardA = getCard(grid, 'a');
    const cardB = getCard(grid, 'b');
    const resizeHandle =
        cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
    assertTrue(!!resizeHandle);
    resizeHandle.style.transition = 'none';
    assertEquals('auto', getComputedStyle(grid.$.grid).cursor);
    assertEquals('auto', getComputedStyle(cardB).pointerEvents);
    assertEquals('auto', getComputedStyle(slotted).pointerEvents);

    // Verify a show condition makes `#resizeHandle` visible before lifting so
    // the floating override below is not vacuous.
    cardA.setAttribute('resizing', '');
    assertEquals('1', getComputedStyle(resizeHandle).opacity);
    cardA.removeAttribute('resizing');

    const {x, y} = await liftCardOver(grid, 'a', 'b');
    try {
      assertTrue(cardA.hasAttribute('drag-floating'));
      // `#grid` holds pointer capture and inherits the body's grabbing cursor.
      assertEquals('grabbing', getComputedStyle(grid.$.grid).cursor);
      // Above the OGB (1000) and #presetChip (1001) of `<ntp-app>`.
      assertTrue(Number(getComputedStyle(cardA).zIndex) > 1001);
      assertEquals('none', getComputedStyle(cardA).pointerEvents);
      assertEquals('none', getComputedStyle(cardB).pointerEvents);
      assertEquals('none', getComputedStyle(slotted).pointerEvents);
      cardA.setAttribute('resizing', '');
      assertEquals('0', getComputedStyle(resizeHandle).opacity);
      cardA.removeAttribute('resizing');

      // Sibling cards and trailing content keep ignoring the pointer while
      // the dropped card settles.
      cardA.setAttribute('dropping', '');
      assertEquals('none', getComputedStyle(cardB).pointerEvents);
      assertEquals('none', getComputedStyle(slotted).pointerEvents);
      cardA.removeAttribute('dropping');

      await finishPointerDrag(grid, x, y);
      assertFalse(cardA.hasAttribute('drag-floating'));
      assertEquals('auto', getComputedStyle(grid.$.grid).cursor);
      assertEquals('auto', getComputedStyle(cardB).pointerEvents);
      assertEquals('auto', getComputedStyle(slotted).pointerEvents);
    } finally {
      cardA.removeAttribute('resizing');
      cardA.removeAttribute('dropping');
    }
  });

  test('slotted element alone fills host width across columns', async () => {
    const grid = await createGrid([], 1600);
    grid.style.width = '916px';
    const slotted = createElement();
    grid.appendChild(slotted);
    await microtasksFinished();

    assertEquals('4', grid.style.getPropertyValue('--ntp-grid-cols'));
    assertEquals('span 4', slotted.style.gridColumn);
    assertEquals('wide', slotted.getAttribute('format'));
    assertEquals(916, slotted.clientWidth);

    // Narrower host width also governs the standalone slotted element.
    grid.containerWidth = 800;
    grid.style.width = '752px';
    await microtasksFinished();

    assertEquals('2', grid.style.getPropertyValue('--ntp-grid-cols'));
    assertEquals('span 2', slotted.style.gridColumn);
    assertEquals('wide', slotted.getAttribute('format'));
    assertEquals(752, slotted.clientWidth);

    // Once modules are shown again, fixed-width tracks resume and the slotted
    // element spans the remaining columns in its row.
    grid.containerWidth = 1600;
    grid.style.width = '';
    grid.moduleInstances = [
      createInstance('a'),
      createInstance('b'),
      createInstance('c'),
      createInstance('d'),
    ];
    await microtasksFinished();

    assertEquals('4', grid.style.getPropertyValue('--ntp-grid-cols'));
    assertEquals('span 4', slotted.style.gridColumn);
    assertEquals('wide', slotted.getAttribute('format'));
    assertEquals(1272, slotted.clientWidth);
  });

  test(
      'slotted element pre-attached before initial render is sized on first ' +
          'render',
      async () => {
        const grid = document.createElement('ntp-widget-platform');
        grid.containerWidth = 1280;
        grid.style.width = '916px';
        grid.disabledModules = {all: false, ids: []};
        grid.moduleInstances = [];
        const slotted = createElement();
        grid.appendChild(slotted);
        document.body.appendChild(grid);
        await microtasksFinished();

        assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
        assertEquals('span 3', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(916, slotted.clientWidth);
      });

  test(
      'slotted element takes 1 column next to a single row of modules',
      async () => {
        // 3 columns fit at 1280px. 1 module (1x1) uses 1 of them and the
        // slotted element takes 1 more column in the same row, without
        // spanning the rest.
        const grid = await createGrid(['a'], 1280);
        const slotted = createElement();
        grid.appendChild(slotted);
        await microtasksFinished();

        assertEquals(3, grid.breakpointCols);
        assertColumnTracks(grid, 2);
        assertEquals(
            'narrow', grid.moduleInstances[0]!.element.getAttribute('format'));
        assertEquals(312, grid.moduleInstances[0]!.element.clientWidth);
        assertEquals('', slotted.style.gridColumn);
        assertEquals('narrow', slotted.getAttribute('format'));
        assertEquals(312, slotted.clientWidth);
        assertSharesRowWith(grid, slotted, 'a');

        // 2 modules (1x1) use 2 columns and the slotted element takes the
        // 3rd column in the same row.
        grid.moduleInstances = [createInstance('a'), createInstance('b')];
        await microtasksFinished();

        assertColumnTracks(grid, 3);
        assertEquals('', slotted.style.gridColumn);
        assertEquals('narrow', slotted.getAttribute('format'));
        assertEquals(312, slotted.clientWidth);
        assertSharesRowWith(grid, slotted, 'b');
      });

  test(
      'slotted element does not take a column that holds no module',
      async () => {
        // 4 columns fit at 1400px, but the modules pack best into 3: `a` (1x1)
        // and `b` (2x1) on row 1, `c` (3x2) below them. The slotted element
        // must not open a 4th column next to `c`: it wraps below `c` and
        // spans the 3 columns of that row: 3 * 312 + 2 * 8 = 952px.
        const grid = await createGrid(['a', 'b', 'c'], 1400, {
          b: {colSpan: 2, rowSpan: 1},
          c: {colSpan: 3, rowSpan: 2},
        });
        const slotted = createElement();
        grid.appendChild(slotted);
        await microtasksFinished();

        assertEquals(4, grid.breakpointCols);
        assertColumnTracks(grid, 3);
        assertDeepEquals([['a', 'c'], ['b'], []], grid.renderedColumns);
        assertEquals('span 3', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(952, slotted.clientWidth);
        assertWrapsBelow(grid, slotted, 'c');
      });

  test('slotted element takes 1 column next to a wide module', async () => {
    // 1 module (2x1) uses 2 of the 3 columns that fit. The slotted element
    // takes the 3rd column in the same row.
    const grid = await createGrid(['a'], 1280, {a: {colSpan: 2, rowSpan: 1}});
    const slotted = createElement();
    grid.appendChild(slotted);
    await microtasksFinished();

    assertColumnTracks(grid, 3);
    assertEquals('', slotted.style.gridColumn);
    assertEquals('narrow', slotted.getAttribute('format'));
    assertEquals(312, slotted.clientWidth);
    assertSharesRowWith(grid, slotted, 'a');
  });

  test(
      'removing slotted element keeps grid columns unchanged and updates ' +
          'remaining slotted span',
      async () => {
        // 4 modules at 1280px (3 cols) -> `d` and both slotted elements share
        // row 2.
        const grid = await createGrid(['a', 'b', 'c', 'd'], 1280);
        const firstSlotted = createElement();
        const secondSlotted = createElement();
        grid.appendChild(firstSlotted);
        grid.appendChild(secondSlotted);
        await microtasksFinished();

        assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
        assertEquals('', firstSlotted.style.gridColumn);
        assertEquals(312, firstSlotted.clientWidth);
        assertEquals('', secondSlotted.style.gridColumn);
        assertEquals(312, secondSlotted.clientWidth);

        secondSlotted.remove();
        await microtasksFinished();

        assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
        assertEquals('span 2', firstSlotted.style.gridColumn);
        assertEquals('wide', firstSlotted.getAttribute('format'));
        assertEquals(632, firstSlotted.clientWidth);

        firstSlotted.remove();
        await microtasksFinished();

        assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
        assertEquals(
            'narrow', grid.moduleInstances[0]!.element.getAttribute('format'));
        assertEquals(312, grid.moduleInstances[0]!.element.clientWidth);
      });

  test('hidden slotted element is excluded from slotted layout', async () => {
    const grid = await createGrid(['a', 'b', 'c', 'd'], 1280);
    const visibleSlotted = createElement();
    const hiddenSlotted = createElement();
    hiddenSlotted.hidden = true;
    grid.appendChild(visibleSlotted);
    grid.appendChild(hiddenSlotted);
    await microtasksFinished();

    assertEquals('span 2', visibleSlotted.style.gridColumn);
    assertEquals('wide', visibleSlotted.getAttribute('format'));
    assertEquals(632, visibleSlotted.clientWidth);
    assertEquals('', hiddenSlotted.style.gridColumn);
    assertEquals(null, hiddenSlotted.getAttribute('format'));
  });

  test(
      'final slotted element spans remaining columns in last row', async () => {
        // 3 modules + 1 slotted at 1280px (3 cols) -> slotted wraps onto a row
        // of its own and spans all 3 cols: 3 * 312 + 2 * 8 = 952px.
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        const slotted = createElement();
        grid.appendChild(slotted);
        await microtasksFinished();

        assertEquals('span 3', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(952, slotted.clientWidth);
        assertWrapsBelow(grid, slotted, 'c');

        // 4 modules + 1 slotted at 1280px (3 cols) -> slotted spans 2 remaining
        // cols on the second row: 2 * 312 + 8 = 632px.
        grid.moduleInstances = [
          createInstance('a'),
          createInstance('b'),
          createInstance('c'),
          createInstance('d'),
        ];
        await microtasksFinished();

        assertEquals('span 2', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(632, slotted.clientWidth);

        // 5 modules + 1 slotted at 1280px (3 cols) -> 1 remaining col, clears
        // span and keeps narrow 312px width.
        grid.moduleInstances = [
          createInstance('a'),
          createInstance('b'),
          createInstance('c'),
          createInstance('d'),
          createInstance('e'),
        ];
        await microtasksFinished();

        assertEquals('', slotted.style.gridColumn);
        assertEquals('narrow', slotted.getAttribute('format'));
        assertEquals('100%', slotted.style.width);
        assertEquals(312, slotted.clientWidth);
      });

  test(
      'window resize changing column count updates slotted span and format',
      async () => {
        document.body.style.width = '1400px';
        try {
          const grid = document.createElement('ntp-widget-platform');
          grid.containerWidth = null;
          grid.disabledModules = {all: false, ids: []};
          grid.moduleInstances = [
            createInstance('a'),
            createInstance('b'),
            createInstance('c'),
            createInstance('d'),
          ];
          const slotted = createElement();
          grid.appendChild(slotted);
          document.body.appendChild(grid);
          await microtasksFinished();

          // 1400px fits 4 columns: the modules fill row 1 and the slotted
          // element spans all 4 columns on a row of its own:
          // 4 * 312 + 3 * 8 = 1272px.
          assertEquals('4', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals('span 4', slotted.style.gridColumn);
          assertEquals('wide', slotted.getAttribute('format'));
          assertEquals(1272, slotted.clientWidth);

          document.body.style.width = '1280px';
          window.dispatchEvent(new Event('resize'));
          await microtasksFinished();

          // 1280px fits 3 columns: `d` wraps onto row 2 and the slotted
          // element spans the 2 columns that remain next to it.
          assertEquals('3', grid.style.getPropertyValue('--ntp-grid-cols'));
          assertEquals('span 2', slotted.style.gridColumn);
          assertEquals('wide', slotted.getAttribute('format'));
          assertEquals(632, slotted.clientWidth);
        } finally {
          document.body.style.width = '';
        }
      });

  test(
      'multiple slotted elements only span the final slotted element',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        const firstSlotted = createElement();
        const secondSlotted = createElement();
        grid.appendChild(firstSlotted);
        grid.appendChild(secondSlotted);
        await microtasksFinished();

        assertEquals('', firstSlotted.style.gridColumn);
        assertEquals('narrow', firstSlotted.getAttribute('format'));
        assertEquals(312, firstSlotted.clientWidth);

        assertEquals('span 2', secondSlotted.style.gridColumn);
        assertEquals('wide', secondSlotted.getAttribute('format'));
        assertEquals(632, secondSlotted.clientWidth);
      });

  test(
      'resizing a module column span updates trailing slotted element',
      async () => {
        // 4 modules at 1280px (3 cols) -> `d` starts row 2 and the slotted
        // element spans the 2 columns that remain next to it.
        const grid = await createGrid(['a', 'b', 'c', 'd'], 1280);
        const slotted = createElement();
        grid.appendChild(slotted);
        await microtasksFinished();

        assertEquals('span 2', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(632, slotted.clientWidth);

        const cardA = getCard(grid, 'a');
        const handle =
            cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
        assertTrue(!!handle);

        // Grow `a` from 1x1 to 2x1 (cells are 312px wide with 8px gap).
        const rect = cardA.getBoundingClientRect();
        const startX = rect.right - 4;
        const startY = rect.bottom - 4;
        handle.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: startX,
          clientY: startY,
          pointerId: 1,
        }));
        await microtasksFinished();

        handle.dispatchEvent(new PointerEvent('pointermove', {
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: startX + 320,
          clientY: startY,
          pointerId: 1,
        }));
        await microtasksFinished();

        // `a` (2x1) and `b` fill row 1; `c` and `d` leave 1 column for the
        // slotted element on row 2.
        assertEquals(2, cardA.colSpan);
        assertEquals('', slotted.style.gridColumn);
        assertEquals('narrow', slotted.getAttribute('format'));
        assertEquals(312, slotted.clientWidth);
        assertNearPx(
            getCard(grid, 'd').getBoundingClientRect().top,
            slotted.getBoundingClientRect().top);

        handle.dispatchEvent(new PointerEvent('pointerup', {
          button: 0,
          bubbles: true,
          composed: true,
          clientX: startX + 320,
          clientY: startY,
          pointerId: 1,
        }));
        await waitForDrop(grid);

        // Shrink `a` from 2x1 back to 1x1 via a fresh resize drag.
        const wideRect = cardA.getBoundingClientRect();
        const shrinkStartX = wideRect.right - 4;
        const shrinkStartY = wideRect.bottom - 4;
        handle.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: shrinkStartX,
          clientY: shrinkStartY,
          pointerId: 2,
        }));
        await microtasksFinished();

        handle.dispatchEvent(new PointerEvent('pointermove', {
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: shrinkStartX - 320,
          clientY: shrinkStartY,
          pointerId: 2,
        }));
        await microtasksFinished();

        assertEquals(1, cardA.colSpan);
        assertEquals('span 2', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(632, slotted.clientWidth);

        handle.dispatchEvent(new PointerEvent('pointerup', {
          button: 0,
          bubbles: true,
          composed: true,
          clientX: shrinkStartX - 320,
          clientY: shrinkStartY,
          pointerId: 2,
        }));
        await waitForDrop(grid);
      });

  test(
      'resizing a module row span updates trailing slotted element',
      async () => {
        const grid = await createGrid(['a', 'b', 'c'], 1280);
        const slotted = createElement();
        grid.appendChild(slotted);
        await microtasksFinished();

        // The slotted element is alone on row 2 and spans all 3 columns.
        assertEquals('span 3', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(952, slotted.clientWidth);

        const cardA = getCard(grid, 'a');
        const handle =
            cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
        assertTrue(!!handle);

        // Grow `a` from 1x1 to 1x2 (rows are 360px tall with 8px gap).
        const rect = cardA.getBoundingClientRect();
        const startX = rect.right - 4;
        const startY = rect.bottom - 4;
        handle.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: startX,
          clientY: startY,
          pointerId: 1,
        }));
        await microtasksFinished();

        handle.dispatchEvent(new PointerEvent('pointermove', {
          buttons: 1,
          bubbles: true,
          composed: true,
          clientX: startX,
          clientY: startY + 368,
          pointerId: 1,
        }));
        await microtasksFinished();

        // `a` (1x2) now reaches into row 2, so the slotted element spans the 2
        // columns that remain next to it.
        assertEquals(2, cardA.rowSpan);
        assertEquals('span 2', slotted.style.gridColumn);
        assertEquals('wide', slotted.getAttribute('format'));
        assertEquals(632, slotted.clientWidth);

        handle.dispatchEvent(new PointerEvent('pointerup', {
          button: 0,
          bubbles: true,
          composed: true,
          clientX: startX,
          clientY: startY + 368,
          pointerId: 1,
        }));
        await waitForDrop(grid);
      });

  test('uses widgetPlatformRowHeight from loadTimeData', async () => {
    loadTimeData.overrideValues({widgetPlatformRowHeight: 276});
    const grid = await createGrid(['a', 'b'], 1280);
    const cardA = getCard(grid, 'a');
    assertNearPx(276, cardA.getBoundingClientRect().height);

    const handle = cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
    assertTrue(!!handle);
    const rect = cardA.getBoundingClientRect();
    const startX = rect.right - 4;
    const startY = rect.bottom - 4;
    handle.dispatchEvent(new PointerEvent('pointerdown', {
      isPrimary: true,
      button: 0,
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX: startX,
      clientY: startY,
      pointerId: 1,
    }));
    await microtasksFinished();

    handle.dispatchEvent(new PointerEvent('pointermove', {
      buttons: 1,
      bubbles: true,
      composed: true,
      clientX: startX,
      clientY: startY + 100,
      pointerId: 1,
    }));
    await flushAnimationFrame();

    assertEquals(2, cardA.rowSpan);
    assertNearPx(2 * 276 + 8, cardA.getBoundingClientRect().height);

    handle.dispatchEvent(new PointerEvent('pointerup', {
      button: 0,
      bubbles: true,
      composed: true,
      clientX: startX,
      clientY: startY + 100,
      pointerId: 1,
    }));
    await waitForDrop(grid);
  });

  test('preserves explicit --ntp-grid-row-height style override', async () => {
    loadTimeData.overrideValues({widgetPlatformRowHeight: 276});
    const grid = document.createElement('ntp-widget-platform');
    grid.style.setProperty('--ntp-grid-row-height', '240px');
    grid.containerWidth = 1280;
    grid.disabledModules = {all: false, ids: []};
    grid.moduleInstances = [createInstance('a')];
    document.body.appendChild(grid);
    await microtasksFinished();

    assertNearPx(240, getCard(grid, 'a').getBoundingClientRect().height);
  });

  test('drags from outer frame and module header bar only', async () => {
    const prevWidgetPlatformEnabled =
        loadTimeData.valueExists('widgetPlatformEnabled') ?
        loadTimeData.getBoolean('widgetPlatformEnabled') :
        false;
    loadTimeData.overrideValues({widgetPlatformEnabled: true});
    try {
      const grid = await createGrid(['a', 'b'], 1280);
      grid.style.setProperty('--ntp-module-padding', '16px');
      await microtasksFinished();

      const cardA = getCard(grid, 'a');
      const cardB = getCard(grid, 'b');

      const shadowRoot = cardA.module!.element.attachShadow({mode: 'open'});
      const header = document.createElement('ntp-module-header');
      header.headerText = 'Calendar';

      const titleIcon = document.createElement('img');
      titleIcon.slot = 'title-icon';
      const headerActions = document.createElement('div');
      headerActions.slot = 'title-actions';
      const updatedSpan = document.createElement('span');
      updatedSpan.textContent = 'Updated';
      headerActions.appendChild(updatedSpan);
      const slottedButton = document.createElement('cr-icon-button');
      slottedButton.slot = 'title-actions';
      header.append(titleIcon, headerActions, slottedButton);

      const contentText = document.createElement('p');
      contentText.textContent = 'Launchpad task title';
      const emptyContentDiv = document.createElement('div');
      shadowRoot.append(header, contentText, emptyContentDiv);
      await microtasksFinished();

      const titleContainer =
          header.shadowRoot.querySelector<HTMLElement>('#titleContainer');
      const headerSpacer =
          header.shadowRoot.querySelector<HTMLElement>('#headerSpacer');
      assertTrue(!!titleContainer);
      assertTrue(!!headerSpacer);

      const rectA = cardA.getBoundingClientRect();
      for (const target
               of [cardA.$.moduleElement, titleContainer, headerSpacer]) {
        const startX = rectA.left + 8;
        const startY = rectA.top + 8;
        target.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: startX,
          clientY: startY,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: startX + 20,
          clientY: startY,
        }));
        await flushAnimationFrame();
        assertTrue(cardA.hasAttribute('drag-floating'));
        await finishPointerDrag(grid, startX + 20, startY, 'pointercancel');
        assertFalse(cardA.hasAttribute('drag-floating'));
      }

      const blockedTargets:
          Array<{card: ModuleWrapperElement, target: EventTarget}> = [
            {card: cardB, target: cardB.module!.element},
            {card: cardA, target: emptyContentDiv},
            {card: cardA, target: contentText},
            {card: cardA, target: header},
            {card: cardA, target: header.$.title},
            {card: cardA, target: header.$.menuButton},
            {card: cardA, target: titleIcon},
            {card: cardA, target: headerActions},
            {card: cardA, target: updatedSpan},
            {card: cardA, target: slottedButton},
          ];
      for (const {card, target} of blockedTargets) {
        const rect = card.getBoundingClientRect();
        target.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rect.left + 20,
          clientY: rect.top + 20,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: rect.left + 250,
          clientY: rect.top + 20,
        }));
        await flushAnimationFrame();

        assertFalse(card.hasAttribute('drag-floating'));
        assertFalse(!!grid.shadowRoot.querySelector('.drag-placeholder'));
        assertDeepEquals(['a', 'b'], getVisualOrder(grid));
        await finishPointerDrag(grid, rect.left + 250, rect.top + 20);
      }
    } finally {
      loadTimeData.overrideValues(
          {widgetPlatformEnabled: prevWidgetPlatformEnabled});
    }
  });

  test(
      'allows selecting widget text when idle and disables on drag',
      async () => {
        const grid = await createGrid(['a', 'b'], 1280);
        const cardA = getCard(grid, 'a');
        const textEl = document.createElement('p');
        textEl.textContent = 'Selectable widget task';
        const shadowHost = document.createElement('div');
        const shadowRoot = shadowHost.attachShadow({mode: 'open'});
        const shadowText = document.createElement('p');
        shadowText.textContent = 'Shadow widget task';
        shadowRoot.appendChild(shadowText);
        cardA.module!.element.append(textEl, shadowHost);
        await microtasksFinished();

        assertNotEquals('none', getComputedStyle(cardA).userSelect);
        assertNotEquals('none', getComputedStyle(textEl).userSelect);
        assertNotEquals('none', getComputedStyle(shadowText).userSelect);

        const selection = window.getSelection();
        assertTrue(!!selection);
        const range = document.createRange();
        range.selectNodeContents(textEl);
        selection.removeAllRanges();
        selection.addRange(range);
        assertEquals('Selectable widget task', selection.toString());

        const shadowRange = document.createRange();
        shadowRange.selectNodeContents(shadowText);
        selection.removeAllRanges();
        selection.addRange(shadowRange);
        assertEquals('Shadow widget task', selection.toString());

        const rectA = cardA.getBoundingClientRect();
        cardA.$.moduleElement.dispatchEvent(new PointerEvent('pointerdown', {
          isPrimary: true,
          button: 0,
          bubbles: true,
          composed: true,
          clientX: rectA.left + 8,
          clientY: rectA.top + 8,
        }));
        window.dispatchEvent(new PointerEvent('pointermove', {
          button: 0,
          clientX: rectA.left + 28,
          clientY: rectA.top + 8,
        }));
        await flushAnimationFrame();
        assertTrue(cardA.hasAttribute('drag-floating'));
        assertEquals('none', document.body.style.userSelect);
        assertEquals('', selection.toString());

        await finishPointerDrag(grid, rectA.left + 28, rectA.top + 8);
        assertEquals('', document.body.style.userSelect);
      });

  test('scopes grab cursor to outer frame and header bar', async () => {
    const prevWidgetPlatformEnabled =
        loadTimeData.valueExists('widgetPlatformEnabled') ?
        loadTimeData.getBoolean('widgetPlatformEnabled') :
        false;
    loadTimeData.overrideValues({widgetPlatformEnabled: true});
    try {
      const grid = await createGrid(['a', 'b'], 1280);
      const cardA = getCard(grid, 'a');
      const cardB = getCard(grid, 'b');

      const shadowRoot = cardA.module!.element.attachShadow({mode: 'open'});
      const header = document.createElement('ntp-module-header');
      header.headerText = 'Calendar';

      const titleIcon = document.createElement('img');
      titleIcon.slot = 'title-icon';
      const headerActions = document.createElement('div');
      headerActions.slot = 'title-actions';
      const updatedSpan = document.createElement('span');
      updatedSpan.textContent = 'Updated';
      headerActions.appendChild(updatedSpan);
      const slottedButton = document.createElement('cr-icon-button');
      slottedButton.slot = 'title-actions';
      header.append(titleIcon, headerActions, slottedButton);

      const textEl = document.createElement('p');
      textEl.textContent = 'Widget text';
      shadowRoot.append(header, textEl);

      const cardBText = document.createElement('p');
      cardBText.textContent = 'Other card text';
      cardB.module!.element.appendChild(cardBText);
      await microtasksFinished();

      const titleContainer =
          header.shadowRoot.querySelector<HTMLElement>('#titleContainer');
      const headerSpacer =
          header.shadowRoot.querySelector<HTMLElement>('#headerSpacer');
      const resizeHandle =
          cardA.shadowRoot.querySelector<HTMLElement>('#resizeHandle');
      assertTrue(!!titleContainer);
      assertTrue(!!headerSpacer);
      assertTrue(!!resizeHandle);

      // Idle with 2 cards: grab on card frame and header bar, default/text/
      // pointer cursors on content and controls.
      assertEquals('grab', getComputedStyle(cardA).cursor);
      assertEquals('grab', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('grab', getComputedStyle(titleContainer).cursor);
      assertEquals('grab', getComputedStyle(headerSpacer).cursor);
      assertEquals('nwse-resize', getComputedStyle(resizeHandle).cursor);
      assertEquals('auto', getComputedStyle(cardA.module!.element).cursor);
      assertEquals('auto', getComputedStyle(header).cursor);
      assertEquals('8px', getComputedStyle(header).paddingBottom);
      assertEquals('0px', getComputedStyle(titleContainer).paddingBottom);
      assertEquals('auto', getComputedStyle(textEl).cursor);
      assertEquals('auto', getComputedStyle(header.$.title).cursor);
      assertEquals('auto', getComputedStyle(titleIcon).cursor);
      assertEquals('auto', getComputedStyle(headerActions).cursor);
      const getDragGripOpacity = (card: HTMLElement) => {
        return getComputedStyle(card)
            .getPropertyValue('--ntp-widget-drag-grip-opacity')
            .trim();
      };

      assertEquals('auto', getComputedStyle(updatedSpan).cursor);
      assertEquals('pointer', getComputedStyle(header.$.menuButton).cursor);
      assertEquals('pointer', getComputedStyle(slottedButton).cursor);
      assertEquals('0.4', getDragGripOpacity(cardA));
      assertEquals('0.4', getDragGripOpacity(cardB));

      // While dragging cardA: grabbing across both cards and their content.
      const {x, y} = await liftCardOver(grid, 'a', 'b');
      assertTrue(cardA.hasAttribute('drag-floating'));
      assertEquals('grabbing', getComputedStyle(cardA).cursor);
      assertEquals('grabbing', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('grabbing', getComputedStyle(titleContainer).cursor);
      assertEquals('grabbing', getComputedStyle(textEl).cursor);
      assertEquals('grabbing', getComputedStyle(cardB).cursor);
      assertEquals('grabbing', getComputedStyle(cardB.$.moduleElement).cursor);
      assertEquals('grabbing', getComputedStyle(cardBText).cursor);
      assertEquals('', getDragGripOpacity(cardA));
      assertEquals('', getDragGripOpacity(cardB));

      await finishPointerDrag(grid, x, y, 'pointercancel');
      assertEquals('grab', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('grab', getComputedStyle(titleContainer).cursor);
      assertEquals('auto', getComputedStyle(textEl).cursor);
      assertEquals('auto', getComputedStyle(header.$.title).cursor);
      assertEquals('0.4', getDragGripOpacity(cardA));
      assertEquals('0.4', getDragGripOpacity(cardB));

      // While resizing cardA: resize cursor applies across both cards (cardB
      // inherits document.body's cursor set by WidgetResizeController).
      const {handle, x: rx, y: ry} = await pressResizeHandle(grid, 'a');
      await moveResizeHandle(handle, rx + 20, ry);
      assertTrue(cardA.hasAttribute('resizing'));
      assertEquals('nwse-resize', getComputedStyle(cardA).cursor);
      assertEquals(
          'nwse-resize', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('nwse-resize', getComputedStyle(titleContainer).cursor);
      assertEquals('nwse-resize', getComputedStyle(textEl).cursor);
      assertEquals(
          'nwse-resize', getComputedStyle(cardB.$.moduleElement).cursor);
      assertEquals('nwse-resize', getComputedStyle(cardBText).cursor);
      assertEquals('', getDragGripOpacity(cardA));
      assertEquals('', getDragGripOpacity(cardB));

      handle.dispatchEvent(new PointerEvent('pointerup', {
        button: 0,
        bubbles: true,
        composed: true,
        clientX: rx + 20,
        clientY: ry,
        pointerId: 1,
      }));
      await waitForDrop(grid);
      assertFalse(cardA.hasAttribute('resizing'));
      assertEquals('grab', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('grab', getComputedStyle(cardB.$.moduleElement).cursor);
      assertEquals('0.4', getDragGripOpacity(cardA));
      assertEquals('0.4', getDragGripOpacity(cardB));

      // With only 1 visible card (even with trailing slotted element): auto.
      grid.disabledModules = {all: false, ids: ['b']};
      grid.appendChild(createElement());
      await microtasksFinished();
      assertEquals('auto', getComputedStyle(cardA).cursor);
      assertEquals('auto', getComputedStyle(cardA.$.moduleElement).cursor);
      assertEquals('auto', getComputedStyle(titleContainer).cursor);
      assertEquals('', getDragGripOpacity(cardA));
    } finally {
      loadTimeData.overrideValues(
          {widgetPlatformEnabled: prevWidgetPlatformEnabled});
    }
  });

  test(
      'controls header menu button visibility via card chrome opacity',
      async () => {
        const prevWidgetPlatformEnabled =
            loadTimeData.valueExists('widgetPlatformEnabled') ?
            loadTimeData.getBoolean('widgetPlatformEnabled') :
            false;
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        try {
          const grid = await createGrid(['a', 'b'], 1280);
          const cardA = getCard(grid, 'a');
          assertTrue(cardA.hasAttribute('widget-platform-enabled'));
          const header = document.createElement('ntp-module-header');
          header.headerText = 'Calendar';
          cardA.module!.element.append(header);
          await microtasksFinished();

          const getChromeOpacity = () => {
            return getComputedStyle(cardA)
                .getPropertyValue('--ntp-widget-chrome-opacity')
                .trim();
          };
          // Touch devices keep card chrome visible at rest.
          const restOpacity =
              window.matchMedia('(hover: none)').matches ? '1' : '0';
          const menuButton = header.$.menuButton;
          menuButton.style.transition = 'none';
          assertEquals(restOpacity, getChromeOpacity());
          assertEquals(restOpacity, getComputedStyle(menuButton).opacity);

          // Opening the menu reveals the button even when card chrome is
          // hidden; closing it returns the button to its resting opacity.
          menuButton.click();
          await microtasksFinished();
          assertEquals('true', menuButton.getAttribute('aria-expanded'));
          assertEquals('1', getComputedStyle(menuButton).opacity);

          header.$.actionMenu.close();
          await microtasksFinished();
          menuButton.blur();
          assertEquals('false', menuButton.getAttribute('aria-expanded'));
          assertEquals(restOpacity, getComputedStyle(menuButton).opacity);

          for (const attribute of ['resizing', 'drag-floating']) {
            cardA.setAttribute(attribute, '');
            assertEquals(
                '0', getChromeOpacity(),
                `Expected hidden card chrome while ${attribute}`);
            assertEquals(
                '0', getComputedStyle(menuButton).opacity,
                `Expected hidden menu button while ${attribute}`);
            cardA.removeAttribute(attribute);
            assertEquals(restOpacity, getChromeOpacity());
          }
        } finally {
          loadTimeData.overrideValues(
              {widgetPlatformEnabled: prevWidgetPlatformEnabled});
        }
      });

  test(
      'does not prevent native dragstart on links or module content',
      async () => {
        const prevWidgetPlatformEnabled =
            loadTimeData.valueExists('widgetPlatformEnabled') ?
            loadTimeData.getBoolean('widgetPlatformEnabled') :
            false;
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        try {
          const grid = await createGrid(['a', 'b'], 1280);
          const cardA = getCard(grid, 'a');
          const header = document.createElement('ntp-module-header');
          header.headerText = 'Calendar';
          const link = document.createElement('a');
          link.href = 'https://example.com';
          link.textContent = 'Event';
          const textEl = document.createElement('p');
          textEl.textContent = 'Details';
          cardA.module!.element.append(header, link, textEl);
          await microtasksFinished();

          const titleContainer =
              header.shadowRoot.querySelector<HTMLElement>('#titleContainer');
          assertTrue(!!titleContainer);

          function dispatchDragstart(target: EventTarget): boolean {
            const event = new DragEvent('dragstart', {
              bubbles: true,
              composed: true,
              cancelable: true,
            });
            target.dispatchEvent(event);
            return event.defaultPrevented;
          }

          assertFalse(dispatchDragstart(link));
          assertFalse(dispatchDragstart(textEl));
          assertFalse(dispatchDragstart(cardA.module!.element));
          assertFalse(dispatchDragstart(header.$.title));
          assertTrue(dispatchDragstart(cardA.$.moduleElement));
          assertTrue(dispatchDragstart(titleContainer));
        } finally {
          loadTimeData.overrideValues(
              {widgetPlatformEnabled: prevWidgetPlatformEnabled});
        }
      });

  test('applies elevated drag box-shadow only while lifted', async () => {
    const grid = await createGrid(['a', 'b'], 1280);
    const cardA = getCard(grid, 'a');
    cardA.style.transition = 'none';
    try {
      assertEquals('none', getComputedStyle(cardA).boxShadow);

      cardA.setAttribute('drag-floating', '');
      assertEquals('none', getComputedStyle(cardA).boxShadow);

      cardA.setAttribute('lifted', '');
      assertNotEquals('none', getComputedStyle(cardA).boxShadow);

      cardA.removeAttribute('lifted');
      cardA.setAttribute('dropping', '');
      assertEquals('none', getComputedStyle(cardA).boxShadow);
    } finally {
      cardA.style.transition = '';
    }
  });
});
