// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {calculateSnappedSpan, ModuleDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {ModuleInstance, ModuleWrapperElement, WidgetSpanChangedEvent} from 'chrome://new-tab-page/lazy_load.js';
import {newTabPageProxyFactory, PageHandlerRemote, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createElement, initNullModule, installMock} from '../test_support.js';

suite('NewTabPageModulesModuleWrapperTest', () => {
  let handler: TestMock<PageHandlerRemote>;
  let metrics: MetricsTracker;
  let windowProxy: TestMock<WindowProxy>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(
        PageHandlerRemote,
        (mock: PageHandlerRemote) => newTabPageProxyFactory.setInstance(
            newTabPageProxyFactory.createForTest(mock).instance));
    metrics = fakeMetricsPrivate();
    windowProxy = installMock(WindowProxy);
  });

  function createModuleWrapper(module: ModuleInstance): ModuleWrapperElement {
    const moduleWrapper: ModuleWrapperElement =
        document.createElement('ntp-module-wrapper');
    moduleWrapper.module = module;
    return moduleWrapper;
  }

  test('renders module descriptor', async () => {
    // Arrange.
    const moduleElement = createElement();
    moduleElement.style.height = '100px';
    const moduleWrapper = createModuleWrapper({
      descriptor: new ModuleDescriptor('foo', initNullModule),
      element: moduleElement,
      initialized: false,
      impressed: false,
    });
    const detectedImpression =
        eventToPromise('detect-impression', moduleWrapper);
    document.body.appendChild(moduleWrapper);
    windowProxy.setResultFor('now', 123);

    // Act.
    await detectedImpression;

    // Assert.
    assertEquals(100, moduleWrapper.$.moduleElement.offsetHeight);
    assertDeepEquals(moduleElement, moduleWrapper.querySelector('div'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Impression'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Impression.foo'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Impression', 123));
    assertEquals(1, metrics.count('NewTabPage.Modules.Impression.foo', 123));
  });

  test('receiving usage events records usage', () => {
    // Arrange.
    const moduleElement = createElement();
    const moduleWrapper = createModuleWrapper({
      descriptor: new ModuleDescriptor('foo', initNullModule),
      element: moduleElement,
      initialized: false,
      impressed: false,
    });
    document.body.appendChild(moduleWrapper);

    // Act.
    moduleElement.dispatchEvent(new Event('usage', {bubbles: true}));

    // Assert.
    assertEquals(1, metrics.count('NewTabPage.Modules.Usage'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Usage.foo'));
  });

  ['usage', 'menu-button-click'].forEach((eventName: string) => {
    test(
        `module ${eventName} event triggers onModuleUsed
              function`,
        () => {
          const moduleId = 'foo';
          const moduleElement = createElement();
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor(moduleId, initNullModule),
            element: moduleElement,
            initialized: false,
            impressed: false,
          });
          document.body.appendChild(moduleWrapper);

          moduleElement.dispatchEvent(new Event(eventName, {bubbles: true}));

          assertEquals(1, handler.getCallCount('onModuleUsed'));
          assertEquals(moduleId, handler.getArgs('onModuleUsed')[0]);
        });
  });

  test('clicking info button records click and module id', () => {
    // Arrange.
    const moduleElement = createElement();
    const moduleWrapper = createModuleWrapper({
      descriptor: new ModuleDescriptor('foo', initNullModule),
      element: moduleElement,
      initialized: false,
      impressed: false,
    });
    document.body.appendChild(moduleWrapper);

    // Act.
    moduleElement.dispatchEvent(new Event('info-button-click'));

    // Assert.
    assertEquals(
        1, metrics.count('NewTabPage.Modules.InfoButtonClicked', 'foo'));
  });

  suite('WidgetPlatform', () => {
    test(
        'renders resize handle only when widgetPlatformEnabled is true',
        async () => {
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          });
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          assertEquals(
              null, moduleWrapper.shadowRoot.querySelector('#resizeHandle'));

          moduleWrapper.widgetPlatformEnabled = true;
          await microtasksFinished();

          assertTrue(!!moduleWrapper.shadowRoot.querySelector('#resizeHandle'));
          assertEquals(
              null, moduleWrapper.shadowRoot.querySelector('#resizeBadge'));
        });

    test(
        'updates span CSS vars, format attribute, and clamps colSpan',
        async () => {
          const moduleElement = createElement();
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: moduleElement,
            initialized: false,
            impressed: false,
          });
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.maxColSpan = 3;
          moduleWrapper.colSpan = 4;
          moduleWrapper.rowSpan = 5;
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          assertEquals(
              '3', moduleWrapper.style.getPropertyValue('--widget-col-span'));
          assertEquals(
              '3', moduleWrapper.style.getPropertyValue('--widget-row-span'));
          assertEquals('wide', moduleElement.getAttribute('format'));

          moduleWrapper.colSpan = 1;
          await microtasksFinished();

          assertEquals(
              '1', moduleWrapper.style.getPropertyValue('--widget-col-span'));
          assertEquals('narrow', moduleElement.getAttribute('format'));
        });

    test(
        'pointer resize updates spans, badge, and module instance',
        async () => {
          const module: ModuleInstance = {
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          };
          const moduleWrapper = createModuleWrapper(module);
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.maxColSpan = 4;
          moduleWrapper.style.width = '220px';
          moduleWrapper.style.height = '276px';
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
              '#resizeHandle')!;
          handle.dispatchEvent(new PointerEvent('pointerdown', {
            button: 0,
            buttons: 1,
            pointerId: 1,
            clientX: 220,
            clientY: 276,
          }));
          await microtasksFinished();

          assertTrue(moduleWrapper.hasAttribute('resizing'));
          const badge = moduleWrapper.shadowRoot.querySelector('#resizeBadge');
          assertTrue(!!badge);
          assertEquals('1 × 1', badge.textContent.trim());

          // Drag ~1 column right and ~1 row down (gap 12 => stepX 232, stepY
          // 288).
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 460,
            clientY: 570,
          }));
          await microtasksFinished();

          assertEquals(2, moduleWrapper.colSpan);
          assertEquals(2, moduleWrapper.rowSpan);
          assertEquals(2, module.colSpan);
          assertEquals(2, module.rowSpan);
          assertEquals('2 × 2', badge.textContent.trim());

          handle.dispatchEvent(
              new PointerEvent('lostpointercapture', {pointerId: 1}));
          await microtasksFinished();

          assertFalse(moduleWrapper.hasAttribute('resizing'));
          assertEquals(
              null, moduleWrapper.shadowRoot.querySelector('#resizeBadge'));
        });

    test(
        'pointer resize fires widget-span-changed only when span changes',
        async () => {
          const module: ModuleInstance = {
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          };
          const moduleWrapper = createModuleWrapper(module);
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.maxColSpan = 4;
          moduleWrapper.style.width = '220px';
          moduleWrapper.style.height = '276px';
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
          moduleWrapper.addEventListener(
              'widget-span-changed',
              (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));

          const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
              '#resizeHandle')!;
          handle.dispatchEvent(new PointerEvent('pointerdown', {
            button: 0,
            buttons: 1,
            pointerId: 1,
            clientX: 220,
            clientY: 276,
          }));
          await microtasksFinished();
          assertDeepEquals([], spanChanges);

          // Small move within snap threshold stays 1x1 and emits no event.
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 230,
            clientY: 280,
          }));
          await microtasksFinished();
          assertDeepEquals([], spanChanges);

          // Move past threshold to snap to 2x2; emits once.
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 460,
            clientY: 570,
          }));
          await microtasksFinished();
          assertDeepEquals([{colSpan: 2, rowSpan: 2}], spanChanges);
          assertEquals(2, moduleWrapper.colSpan);
          assertEquals(2, moduleWrapper.rowSpan);

          // Moving further within 2x2 does not emit a duplicate event.
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 470,
            clientY: 580,
          }));
          await microtasksFinished();
          assertDeepEquals([{colSpan: 2, rowSpan: 2}], spanChanges);

          // Shrinking back to 2x1 emits once with updated rowSpan.
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 460,
            clientY: 280,
          }));
          await microtasksFinished();
          assertDeepEquals(
              [{colSpan: 2, rowSpan: 2}, {colSpan: 2, rowSpan: 1}],
              spanChanges);
          assertEquals(2, moduleWrapper.colSpan);
          assertEquals(1, moduleWrapper.rowSpan);

          handle.dispatchEvent(
              new PointerEvent('lostpointercapture', {pointerId: 1}));
          await microtasksFinished();
          assertEquals(2, spanChanges.length);
        });

    test(
        'pointer resize auto-scrolls near the bottom edge and updates row span',
        async () => {
          const scroller = document.createElement('div');
          scroller.style.overflowY = 'auto';
          scroller.style.height = '280px';
          scroller.style.width = '300px';

          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          });
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.style.width = '220px';
          moduleWrapper.style.height = '276px';
          scroller.appendChild(moduleWrapper);

          const spacer = document.createElement('div');
          spacer.style.height = '1200px';
          scroller.appendChild(spacer);
          document.body.appendChild(scroller);
          await microtasksFinished();

          const origRaf = window.requestAnimationFrame;
          const origCancelRaf = window.cancelAnimationFrame;
          let nextRafId = 1;
          const rafCallbacks = new Map<number, FrameRequestCallback>();
          window.requestAnimationFrame = (cb: FrameRequestCallback) => {
            const id = nextRafId++;
            rafCallbacks.set(id, cb);
            return id;
          };
          window.cancelAnimationFrame = (id: number) => {
            rafCallbacks.delete(id);
          };

          try {
            const bottomEdge = Math.min(
                scroller.getBoundingClientRect().bottom, window.innerHeight);
            const startY = bottomEdge - 50;
            const edgeY = bottomEdge - 5;

            const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
                '#resizeHandle')!;
            handle.dispatchEvent(new PointerEvent('pointerdown', {
              button: 0,
              buttons: 1,
              pointerId: 1,
              clientX: 220,
              clientY: startY,
            }));
            await microtasksFinished();

            // Move into the bottom auto-scroll edge zone; the pointer delta
            // alone (45px) is below the 2-row snap threshold (~86px).
            handle.dispatchEvent(new PointerEvent('pointermove', {
              buttons: 1,
              pointerId: 1,
              clientX: 220,
              clientY: edgeY,
            }));
            await microtasksFinished();
            assertEquals(1, moduleWrapper.rowSpan);
            assertEquals(0, scroller.scrollTop);
            assertTrue(rafCallbacks.size > 0);

            // Step auto-scroll frames until accumulated scroll delta snaps the
            // widget to 2 rows via WidgetResizeController's onScroll callback.
            for (let i = 0; i < 6 && rafCallbacks.size > 0; i++) {
              const callbacks = Array.from(rafCallbacks.values());
              rafCallbacks.clear();
              callbacks.forEach(cb => cb(0));
            }
            await microtasksFinished();
            assertTrue(scroller.scrollTop > 0);
            assertEquals(2, moduleWrapper.rowSpan);

            handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));
            await microtasksFinished();
            assertEquals(0, rafCallbacks.size);
          } finally {
            window.requestAnimationFrame = origRaf;
            window.cancelAnimationFrame = origCancelRaf;
          }
        });

    test(
        'calculateSnappedSpan snaps at 30% threshold and clamps bounds', () => {
          // Growing from 1x1 (stepX=232, stepY=288 => 30% is ~70px / ~86px).
          // Below 30% stays 1x1; past 30% snaps to 2x2.
          assertDeepEquals({colSpan: 1, rowSpan: 1}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: 65,
                             deltaY: 80,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                           }));
          assertDeepEquals({colSpan: 2, rowSpan: 2}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: 72,
                             deltaY: 90,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                           }));

          // Shrinking from 2x2 (452x564): pulling back <30% stays 2x2; >30%
          // snaps down to 1x1.
          assertDeepEquals({colSpan: 2, rowSpan: 2}, calculateSnappedSpan({
                             startWidth: 452,
                             startHeight: 564,
                             deltaX: -65,
                             deltaY: -80,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                           }));
          assertDeepEquals({colSpan: 1, rowSpan: 1}, calculateSnappedSpan({
                             startWidth: 452,
                             startHeight: 564,
                             deltaX: -72,
                             deltaY: -90,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                           }));

          // Clamping to upper and lower bounds.
          assertDeepEquals({colSpan: 3, rowSpan: 3}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: 1200,
                             deltaY: 1200,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 3,
                           }));
          assertDeepEquals({colSpan: 1, rowSpan: 1}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: -500,
                             deltaY: -500,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                           }));
        });
  });
});
