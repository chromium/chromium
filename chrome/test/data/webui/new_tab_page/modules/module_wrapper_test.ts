// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {calculateSnappedSpan, ModuleDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import type {ModuleHeaderElementV2, ModuleInstance, ModuleWrapperElement, WidgetResizeMenuState, WidgetSpanChangedEvent} from 'chrome://new-tab-page/lazy_load.js';
import type {File} from 'chrome://new-tab-page/new_tab_page.js';
import {getAnnouncerInstance, newTabPageProxyFactory, PageHandlerRemote, TimeBucket, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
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
    handler = installMock(PageHandlerRemote, (mock: PageHandlerRemote) => {
      newTabPageProxyFactory.setInstance(
          newTabPageProxyFactory.createForTest(mock).instance);
    });
    metrics = fakeMetricsPrivate();
    windowProxy = installMock(WindowProxy);
    // TODO(crbug.com/592754522): Stub ariaNotify() so force-accessibility
    // test runs do not crash on announcements.
    getAnnouncerInstance().$.messages.ariaNotify = () => {};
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
    function stopTrustedWindowBlur(e: Event) {
      if (e.isTrusted && e.target === window) {
        e.stopImmediatePropagation();
      }
    }

    setup(() => {
      // Ignore trusted OS window blurs when parallel browser_tests windows
      // steal focus mid-resize; synthetic blur events still pass through.
      window.addEventListener('blur', stopTrustedWindowBlur, {capture: true});
    });

    teardown(() => {
      window.removeEventListener(
          'blur', stopTrustedWindowBlur, {capture: true});
    });

    function assertNearPx(expected: number, actual: number) {
      assertTrue(
          Math.abs(actual - expected) <= 1,
          `Expected ${actual} to be within 1px of ${expected}`);
    }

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

    test('renders an accessible resize button and drag grip', async () => {
      const moduleWrapper = createModuleWrapper({
        descriptor: new ModuleDescriptor('foo', initNullModule),
        element: createElement(),
        initialized: false,
        impressed: false,
      });
      document.body.appendChild(moduleWrapper);
      await microtasksFinished();

      assertEquals(null, moduleWrapper.shadowRoot.querySelector('#dragGrip'));
      assertEquals('visible', getComputedStyle(moduleWrapper).overflow);

      moduleWrapper.widgetPlatformEnabled = true;
      moduleWrapper.colSpan = 2;
      await microtasksFinished();

      assertEquals('clip', getComputedStyle(moduleWrapper).overflow);
      const handle = moduleWrapper.shadowRoot.querySelector('#resizeHandle');
      assertTrue(handle instanceof HTMLButtonElement);
      assertEquals('button', handle.type);
      assertEquals(
          'Drag corner to resize (2 × 1)', handle.getAttribute('aria-label'));
      assertEquals(
          'Use arrow keys to resize, or Home to reset',
          handle.getAttribute('aria-description'));
      assertEquals(
          'ArrowUp ArrowDown ArrowLeft ArrowRight Home',
          handle.getAttribute('aria-keyshortcuts'));
      const grip = moduleWrapper.shadowRoot.querySelector('#dragGrip');
      assertTrue(!!grip);
      assertEquals('true', grip.getAttribute('aria-hidden'));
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

    test('arrow keys resize the widget and announce it', async () => {
      const moduleWrapper = createModuleWrapper({
        descriptor: new ModuleDescriptor('foo', initNullModule),
        element: createElement(),
        initialized: false,
        impressed: false,
      });
      moduleWrapper.widgetPlatformEnabled = true;
      moduleWrapper.maxColSpan = 2;
      document.body.appendChild(moduleWrapper);
      await microtasksFinished();

      const announcements: string[] = [];
      getAnnouncerInstance().announce = (message: string) => {
        announcements.push(message);
      };
      const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
      moduleWrapper.addEventListener(
          'widget-span-changed',
          (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));

      const handle =
          moduleWrapper.shadowRoot.querySelector<HTMLElement>('#resizeHandle')!;
      function pressKey(key: string): KeyboardEvent {
        const event = new KeyboardEvent(
            'keydown', {key, bubbles: true, composed: true, cancelable: true});
        handle.dispatchEvent(event);
        return event;
      }

      assertTrue(pressKey('ArrowRight').defaultPrevented);
      assertEquals(2, moduleWrapper.colSpan);
      assertEquals(1, moduleWrapper.rowSpan);

      // Clamped to `maxColSpan`; nothing fires.
      assertTrue(pressKey('ArrowRight').defaultPrevented);
      assertEquals(2, moduleWrapper.colSpan);

      pressKey('ArrowDown');
      assertEquals(2, moduleWrapper.rowSpan);
      pressKey('ArrowUp');
      pressKey('ArrowUp');
      assertEquals(1, moduleWrapper.rowSpan);
      pressKey('ArrowLeft');
      assertEquals(1, moduleWrapper.colSpan);

      // Other keys are ignored.
      assertFalse(pressKey('Enter').defaultPrevented);

      // Horizontal arrows are mirrored in RTL, and Home resets to 1x1.
      moduleWrapper.dir = 'rtl';
      pressKey('ArrowLeft');
      assertEquals(2, moduleWrapper.colSpan);
      assertTrue(pressKey('Home').defaultPrevented);
      assertEquals(1, moduleWrapper.colSpan);

      const expectedSpans = [
        {colSpan: 2, rowSpan: 1},
        {colSpan: 2, rowSpan: 2},
        {colSpan: 2, rowSpan: 1},
        {colSpan: 1, rowSpan: 1},
        {colSpan: 2, rowSpan: 1},
        {colSpan: 1, rowSpan: 1},
      ];
      assertDeepEquals(expectedSpans, spanChanges);
      assertDeepEquals(
          [
            'Widget resized to 2 by 1',
            'Maximum size',
            'Widget resized to 2 by 2',
            'Widget resized to 2 by 1',
            'Minimum size',
            'Widget resized to 1 by 1',
            'Widget resized to 2 by 1',
            'Widget resized to 1 by 1',
          ],
          announcements);
    });

    test('double-clicking the resize handle resets to 1x1', async () => {
      const moduleWrapper = createModuleWrapper({
        descriptor: new ModuleDescriptor('foo', initNullModule),
        element: createElement(),
        initialized: false,
        impressed: false,
      });
      moduleWrapper.widgetPlatformEnabled = true;
      moduleWrapper.maxColSpan = 4;
      moduleWrapper.colSpan = 3;
      moduleWrapper.rowSpan = 2;
      document.body.appendChild(moduleWrapper);
      await microtasksFinished();

      const announcements: string[] = [];
      getAnnouncerInstance().announce = (message: string) => {
        announcements.push(message);
      };
      const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
      moduleWrapper.addEventListener(
          'widget-span-changed',
          (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));

      const handle =
          moduleWrapper.shadowRoot.querySelector<HTMLElement>('#resizeHandle')!;
      handle.dispatchEvent(
          new MouseEvent('dblclick', {bubbles: true, composed: true}));
      await microtasksFinished();

      assertEquals(1, moduleWrapper.colSpan);
      assertEquals(1, moduleWrapper.rowSpan);
      assertEquals(
          '1', moduleWrapper.style.getPropertyValue('--widget-col-span'));
      assertDeepEquals([{colSpan: 1, rowSpan: 1}], spanChanges);
      assertDeepEquals(['Widget resized to 1 by 1'], announcements);

      // Already 1x1: nothing fires.
      handle.dispatchEvent(
          new MouseEvent('dblclick', {bubbles: true, composed: true}));
      assertEquals(1, spanChanges.length);
      assertEquals(1, announcements.length);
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
        'pointer resize fires widget-resize-committed once on end when span ' +
            'changed',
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

          const committed: Array<{colSpan: number, rowSpan: number}> = [];
          moduleWrapper.addEventListener('widget-resize-committed', e => {
            committed.push(e.detail);
          });

          const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
              '#resizeHandle')!;
          // Dragging through multiple spans only commits once on pointer end.
          handle.dispatchEvent(new PointerEvent('pointerdown', {
            button: 0,
            buttons: 1,
            pointerId: 1,
            clientX: 220,
            clientY: 276,
          }));
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 460,
            clientY: 570,
          }));
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 1,
            clientX: 700,
            clientY: 570,
          }));
          await microtasksFinished();
          assertDeepEquals([], committed);

          handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));
          await microtasksFinished();
          assertDeepEquals([{colSpan: 3, rowSpan: 2}], committed);

          // Dragging out and back to the starting span does not commit.
          handle.dispatchEvent(new PointerEvent('pointerdown', {
            button: 0,
            buttons: 1,
            pointerId: 2,
            clientX: 700,
            clientY: 570,
          }));
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 2,
            clientX: 460,
            clientY: 570,
          }));
          handle.dispatchEvent(new PointerEvent('pointermove', {
            buttons: 1,
            pointerId: 2,
            clientX: 700,
            clientY: 570,
          }));
          handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 2}));
          await microtasksFinished();
          assertEquals(1, committed.length);

          // Keyboard resize and double-click reset commit immediately.
          handle.dispatchEvent(new KeyboardEvent('keydown', {
            key: 'ArrowLeft',
            bubbles: true,
            composed: true,
            cancelable: true,
          }));
          assertDeepEquals(
              [{colSpan: 3, rowSpan: 2}, {colSpan: 2, rowSpan: 2}], committed);

          handle.dispatchEvent(
              new MouseEvent('dblclick', {bubbles: true, composed: true}));
          assertDeepEquals(
              [
                {colSpan: 3, rowSpan: 2},
                {colSpan: 2, rowSpan: 2},
                {colSpan: 1, rowSpan: 1},
              ],
              committed);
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
        'pulling past the ceiling shows Max feedback and restores body styles',
        async () => {
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          });
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.maxColSpan = 2;
          moduleWrapper.style.width = '220px';
          moduleWrapper.style.height = '276px';
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          const announcements: string[] = [];
          getAnnouncerInstance().announce = (message: string) => {
            announcements.push(message);
          };
          document.body.style.cursor = 'text';
          document.body.style.userSelect = 'text';
          try {
            const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
                '#resizeHandle')!;
            function movePointer(clientX: number, clientY: number) {
              handle.dispatchEvent(new PointerEvent('pointermove', {
                buttons: 1,
                pointerId: 1,
                clientX,
                clientY,
              }));
            }

            handle.dispatchEvent(new PointerEvent('pointerdown', {
              button: 0,
              buttons: 1,
              pointerId: 1,
              clientX: 220,
              clientY: 276,
            }));
            await microtasksFinished();
            assertEquals('nwse-resize', document.body.style.cursor);
            assertEquals('none', document.body.style.userSelect);

            // Pull well past the 2-column ceiling (stepX 232).
            movePointer(820, 276);
            await microtasksFinished();
            assertEquals(2, moduleWrapper.colSpan);
            let badge = moduleWrapper.shadowRoot.querySelector('#resizeBadge')!;
            assertTrue(badge.hasAttribute('at-max'));
            assertEquals('2 × 1 · Max', badge.textContent.trim());
            assertTrue(moduleWrapper.hasAttribute('resize-at-max'));
            assertEquals('not-allowed', document.body.style.cursor);

            // Back within the grow threshold of the ceiling.
            movePointer(470, 276);
            await microtasksFinished();
            badge = moduleWrapper.shadowRoot.querySelector('#resizeBadge')!;
            assertFalse(badge.hasAttribute('at-max'));
            assertEquals('2 × 1', badge.textContent.trim());
            assertFalse(moduleWrapper.hasAttribute('resize-at-max'));
            assertEquals('nwse-resize', document.body.style.cursor);

            // Pull well past the 3-row ceiling (stepY 288).
            movePointer(470, 1176);
            await microtasksFinished();
            assertEquals(3, moduleWrapper.rowSpan);
            assertEquals('2 × 3 · Max', badge.textContent.trim());
            assertEquals('not-allowed', document.body.style.cursor);
            assertDeepEquals([], announcements);

            handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));
            await microtasksFinished();

            assertFalse(moduleWrapper.hasAttribute('resizing'));
            assertFalse(moduleWrapper.hasAttribute('resize-at-max'));
            assertEquals('text', document.body.style.cursor);
            assertEquals('text', document.body.style.userSelect);
            assertDeepEquals(['Widget resized to 2 by 3'], announcements);

            // RTL uses the mirrored diagonal resize cursor.
            moduleWrapper.style.direction = 'rtl';
            handle.dispatchEvent(new PointerEvent('pointerdown', {
              button: 0,
              buttons: 1,
              pointerId: 2,
              clientX: 220,
              clientY: 276,
            }));
            await microtasksFinished();
            assertEquals('nesw-resize', document.body.style.cursor);
            handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 2}));
            await microtasksFinished();
            assertEquals('text', document.body.style.cursor);
          } finally {
            document.body.style.cursor = '';
            document.body.style.userSelect = '';
          }
        });

    test(
        'Escape cancels a pointer resize without committing or announcing',
        async () => {
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          });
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
          const committed: Array<{colSpan: number, rowSpan: number}> = [];
          moduleWrapper.addEventListener('widget-resize-committed', e => {
            committed.push(e.detail);
          });
          const announcements: string[] = [];
          getAnnouncerInstance().announce = (message: string) => {
            announcements.push(message);
          };
          function pressEscape(): KeyboardEvent {
            const event = new KeyboardEvent('keydown', {
              key: 'Escape',
              bubbles: true,
              composed: true,
              cancelable: true,
            });
            document.body.dispatchEvent(event);
            return event;
          }

          let bubbledKeydowns = 0;
          const onKeydown = () => bubbledKeydowns++;
          window.addEventListener('keydown', onKeydown);
          document.body.style.cursor = 'text';
          document.body.style.userSelect = 'text';
          try {
            const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
                '#resizeHandle')!;
            handle.dispatchEvent(new PointerEvent('pointerdown', {
              button: 0,
              buttons: 1,
              pointerId: 1,
              clientX: 220,
              clientY: 276,
            }));
            handle.dispatchEvent(new PointerEvent('pointermove', {
              buttons: 1,
              pointerId: 1,
              clientX: 460,
              clientY: 570,
            }));
            await microtasksFinished();
            assertTrue(moduleWrapper.hasAttribute('resizing'));
            assertEquals(2, moduleWrapper.colSpan);
            assertEquals(2, moduleWrapper.rowSpan);
            assertEquals('nwse-resize', document.body.style.cursor);

            const escape = pressEscape();
            await microtasksFinished();
            assertTrue(escape.defaultPrevented);
            assertEquals(0, bubbledKeydowns);
            assertFalse(moduleWrapper.hasAttribute('resizing'));
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertDeepEquals(
                [{colSpan: 2, rowSpan: 2}, {colSpan: 1, rowSpan: 1}],
                spanChanges);
            assertDeepEquals([], committed);
            assertDeepEquals([], announcements);
            assertEquals('text', document.body.style.cursor);
            assertEquals('text', document.body.style.userSelect);

            // The pointer that is still down no longer resizes the widget.
            handle.dispatchEvent(new PointerEvent('pointermove', {
              buttons: 1,
              pointerId: 1,
              clientX: 700,
              clientY: 570,
            }));
            handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(2, spanChanges.length);
            assertDeepEquals([], committed);
            assertDeepEquals([], announcements);

            // Escape is only handled while resizing.
            assertFalse(pressEscape().defaultPrevented);
            assertEquals(1, bubbledKeydowns);
          } finally {
            window.removeEventListener('keydown', onKeydown);
            document.body.style.cursor = '';
            document.body.style.userSelect = '';
          }
        });

    test(
        'Escape with a modifier or while composing does not cancel a resize',
        async () => {
          const moduleWrapper = createModuleWrapper({
            descriptor: new ModuleDescriptor('foo', initNullModule),
            element: createElement(),
            initialized: false,
            impressed: false,
          });
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.maxColSpan = 4;
          moduleWrapper.style.width = '220px';
          moduleWrapper.style.height = '276px';
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          const committed: Array<{colSpan: number, rowSpan: number}> = [];
          moduleWrapper.addEventListener('widget-resize-committed', e => {
            committed.push(e.detail);
          });

          let bubbledKeydowns = 0;
          const onKeydown = () => bubbledKeydowns++;
          window.addEventListener('keydown', onKeydown);
          try {
            const handle = moduleWrapper.shadowRoot.querySelector<HTMLElement>(
                '#resizeHandle')!;
            handle.dispatchEvent(new PointerEvent('pointerdown', {
              button: 0,
              buttons: 1,
              pointerId: 1,
              clientX: 220,
              clientY: 276,
            }));
            handle.dispatchEvent(new PointerEvent('pointermove', {
              buttons: 1,
              pointerId: 1,
              clientX: 460,
              clientY: 570,
            }));
            await microtasksFinished();
            assertTrue(moduleWrapper.hasAttribute('resizing'));

            const inits: KeyboardEventInit[] = [
              {shiftKey: true},
              {metaKey: true},
              {ctrlKey: true},
              {altKey: true},
              {isComposing: true},
            ];
            inits.forEach((init, i) => {
              const event = new KeyboardEvent('keydown', {
                key: 'Escape',
                bubbles: true,
                composed: true,
                cancelable: true,
                ...init,
              });
              document.body.dispatchEvent(event);
              assertFalse(event.defaultPrevented);
              assertEquals(i + 1, bubbledKeydowns);
            });
            await microtasksFinished();
            assertTrue(moduleWrapper.hasAttribute('resizing'));
            assertEquals(2, moduleWrapper.colSpan);
            assertEquals(2, moduleWrapper.rowSpan);

            // The pointer can still commit the resize.
            handle.dispatchEvent(new PointerEvent('pointerup', {pointerId: 1}));
            await microtasksFinished();
            assertFalse(moduleWrapper.hasAttribute('resizing'));
            assertDeepEquals([{colSpan: 2, rowSpan: 2}], committed);
          } finally {
            window.removeEventListener('keydown', onKeydown);
            document.body.style.cursor = '';
            document.body.style.userSelect = '';
          }
        });

    test(
        'calculateSnappedSpan snaps with grow/shrink hysteresis and clamps',
        () => {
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
                             currentColSpan: 1,
                             currentRowSpan: 1,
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
                             currentColSpan: 1,
                             currentRowSpan: 1,
                           }));

          // Shrinking from 2x2 (452x564): pulling back <85% of a cell
          // (>1.15 units, ~197px / ~245px) stays 2x2; >=85% (<=1.15 units)
          // snaps down to 1x1.
          assertDeepEquals({colSpan: 2, rowSpan: 2}, calculateSnappedSpan({
                             startWidth: 452,
                             startHeight: 564,
                             deltaX: -190,
                             deltaY: -240,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                             currentColSpan: 2,
                             currentRowSpan: 2,
                           }));
          assertDeepEquals({colSpan: 1, rowSpan: 1}, calculateSnappedSpan({
                             startWidth: 452,
                             startHeight: 564,
                             deltaX: -200,
                             deltaY: -248,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                             currentColSpan: 2,
                             currentRowSpan: 2,
                           }));

          // True hysteresis deadband when `currentColSpan`/`currentRowSpan` are
          // supplied: after growing to 2x2 at +30%, wobbling back to +25% stays
          // 2x2 and only shrinks back to 1x1 at <= 1.15 units (+15%).
          assertDeepEquals({colSpan: 2, rowSpan: 2}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: 58,
                             deltaY: 72,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                             currentColSpan: 2,
                             currentRowSpan: 2,
                           }));
          assertDeepEquals({colSpan: 1, rowSpan: 1}, calculateSnappedSpan({
                             startWidth: 220,
                             startHeight: 276,
                             deltaX: 30,
                             deltaY: 40,
                             stepX: 232,
                             stepY: 288,
                             gap: 12,
                             maxColSpan: 4,
                             currentColSpan: 2,
                             currentRowSpan: 2,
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
                             currentColSpan: 1,
                             currentRowSpan: 1,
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
                             currentColSpan: 2,
                             currentRowSpan: 2,
                           }));
        });

    test(
        'clips only the items list of a height-constrained module',
        async () => {
          const prevWidgetPlatformEnabled =
              loadTimeData.valueExists('widgetPlatformEnabled') ?
              loadTimeData.getBoolean('widgetPlatformEnabled') :
              false;
          loadTimeData.overrideValues({widgetPlatformEnabled: true});
          try {
            const fileSuggestion =
                document.createElement('ntp-file-suggestion');
            const files: File[] = [];
            for (let i = 0; i < 8; i++) {
              files.push({
                justificationText: `Edited ${i} days ago`,
                title: `${i} title`,
                id: `${i} id`,
                iconUrl: `https://example.com/${i}.png`,
                itemUrl: `https://${i}.com`,
                recommendationType: null,
                timeBucket: TimeBucket.kToday,
                hasMention: false,
              });
            }
            fileSuggestion.files = files;
            fileSuggestion.seeMoreUrl = 'https://drive.google.com';
            fileSuggestion.seeMoreText = 'See more';
            const moduleElement = createElement();
            moduleElement.appendChild(fileSuggestion);
            const moduleWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element: moduleElement,
              initialized: false,
              impressed: false,
            });
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.style.setProperty(
                '--ntp-module-padding', '16px 16px 10px 16px');
            moduleWrapper.style.width = '312px';
            moduleWrapper.style.height = '276px';
            document.body.appendChild(moduleWrapper);
            await microtasksFinished();
            // ResizeObserver runs after rAF callbacks and
            // WidgetOverflowObserver coalesces updates into the next frame.
            await new Promise(resolve => requestAnimationFrame(resolve));
            await new Promise(resolve => requestAnimationFrame(resolve));
            await microtasksFinished();

            const moduleStyle = getComputedStyle(moduleElement);
            assertEquals('flex', moduleStyle.display);
            assertEquals('column', moduleStyle.flexDirection);

            // The items list fits only the rows that do not overflow.
            const root = fileSuggestion.shadowRoot;
            const filesList = root.querySelector<HTMLElement>('#filesList')!;
            assertTrue(filesList.scrollHeight <= filesList.clientHeight);
            assertTrue(
                root.querySelectorAll('.file-row:not([hidden])').length <
                files.length);

            // The frame stays inside the wrapper's bottom padding, and
            // the see more link stays fully visible below the list.
            const wrapperRect = moduleWrapper.getBoundingClientRect();
            const frameRect =
                root.querySelector('#files')!.getBoundingClientRect();
            const seeMoreRect =
                root.querySelector(
                        '#seeMoreButtonContainer')!.getBoundingClientRect();
            assertNearPx(wrapperRect.bottom - 10, frameRect.bottom);
            assertNearPx(frameRect.bottom, seeMoreRect.bottom);
            assertNearPx(
                filesList.getBoundingClientRect().bottom, seeMoreRect.top);
          } finally {
            loadTimeData.overrideValues(
                {widgetPlatformEnabled: prevWidgetPlatformEnabled});
          }
        });

    test(
        'non-resizable module hides resize handle and blocks resizing',
        async () => {
          const element = createElement();
          const moduleWrapper = createModuleWrapper({
            descriptor:
                new ModuleDescriptor('foo', initNullModule, {resizable: false}),
            element,
            initialized: false,
            impressed: false,
          });
          moduleWrapper.widgetPlatformEnabled = true;
          moduleWrapper.colSpan = 2;
          moduleWrapper.rowSpan = 1;
          document.body.appendChild(moduleWrapper);
          await microtasksFinished();

          assertEquals(
              null, moduleWrapper.shadowRoot.querySelector('#resizeHandle'));
          assertEquals(
              null, moduleWrapper.shadowRoot.querySelector('#resizeBadge'));
          assertTrue(!!moduleWrapper.shadowRoot.querySelector('#dragGrip'));
          assertEquals(
              '2', moduleWrapper.style.getPropertyValue('--widget-col-span'));
          assertEquals(
              '1', moduleWrapper.style.getPropertyValue('--widget-row-span'));
          assertEquals('wide', element.getAttribute('format'));

          const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
          moduleWrapper.addEventListener(
              'widget-span-changed',
              (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));

          const guarded = moduleWrapper as unknown as {
            onResizeHandleKeydown_(e: KeyboardEvent): void,
          };
          for (const key
                   of ['ArrowRight',
                       'ArrowLeft',
                       'ArrowDown',
                       'ArrowUp',
                       'Home',
          ]) {
            const event = new KeyboardEvent('keydown', {key, cancelable: true});
            guarded.onResizeHandleKeydown_(event);
            assertFalse(event.defaultPrevented);
          }
          await microtasksFinished();

          assertEquals(2, moduleWrapper.colSpan);
          assertEquals(1, moduleWrapper.rowSpan);
          assertDeepEquals([], spanChanges);
        });

    suite('ResizeMenu', () => {
      let prevWidgetPlatformEnabled: boolean;

      setup(() => {
        prevWidgetPlatformEnabled =
            loadTimeData.valueExists('widgetPlatformEnabled') ?
            loadTimeData.getBoolean('widgetPlatformEnabled') :
            false;
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
      });

      teardown(() => {
        loadTimeData.overrideValues(
            {widgetPlatformEnabled: prevWidgetPlatformEnabled});
      });

      function createModuleWithHeader():
          {element: HTMLElement, header: ModuleHeaderElementV2} {
        const element = createElement();
        const shadowRoot = element.attachShadow({mode: 'open'});
        const header = document.createElement('ntp-module-header');
        header.headerText = 'Test module';
        shadowRoot.appendChild(header);
        return {element, header};
      }

      test(
          'module header menu resizes widget, emits events, and announces',
          async () => {
            const {element, header} = createModuleWithHeader();
            const module: ModuleInstance = {
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element,
              initialized: false,
              impressed: false,
            };
            const moduleWrapper = createModuleWrapper(module);
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.maxColSpan = 4;
            document.body.appendChild(moduleWrapper);
            await microtasksFinished();

            const announcements: string[] = [];
            getAnnouncerInstance().announce = (message: string) => {
              announcements.push(message);
            };
            const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
            const committed: Array<{colSpan: number, rowSpan: number}> = [];
            moduleWrapper.addEventListener(
                'widget-span-changed',
                (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));
            moduleWrapper.addEventListener(
                'widget-resize-committed', e => committed.push(e.detail));

            // Opening the header menu populates resize options from wrapper.
            header.$.menuButton.click();
            await microtasksFinished();

            assertTrue(header.$.actionMenu.open);
            assertTrue(!!header.shadowRoot.querySelector('#sizeSection'));
            const sizeButtons = Array.from(
                header.shadowRoot.querySelectorAll<HTMLButtonElement>(
                    'button.size-option'));
            assertDeepEquals(
                ['true', 'false', 'false', 'false'],
                sizeButtons.map(b => b.getAttribute('aria-checked')));
            assertDeepEquals(
                [false, false, false, false], sizeButtons.map(b => b.disabled));

            // Selecting 2x2 resizes the widget and commits immediately.
            const button2x2 =
                header.shadowRoot.querySelector<HTMLButtonElement>(
                    'button.size-option[data-col-span="2"][data-row-span="2"]');
            assertTrue(!!button2x2);
            button2x2.click();
            await microtasksFinished();

            assertFalse(header.$.actionMenu.open);
            assertEquals(2, moduleWrapper.colSpan);
            assertEquals(2, moduleWrapper.rowSpan);
            assertEquals(2, module.colSpan);
            assertEquals(2, module.rowSpan);
            assertEquals(
                '2', moduleWrapper.style.getPropertyValue('--widget-col-span'));
            assertEquals(
                '2', moduleWrapper.style.getPropertyValue('--widget-row-span'));
            assertEquals('wide', element.getAttribute('format'));
            assertDeepEquals([{colSpan: 2, rowSpan: 2}], spanChanges);
            assertDeepEquals([{colSpan: 2, rowSpan: 2}], committed);
            assertDeepEquals(['Widget resized to 2 by 2'], announcements);

            // Re-opening the menu reflects 2x2 as active; clicking it again is
            // a no-op.
            header.$.menuButton.click();
            await microtasksFinished();
            const activeButton =
                header.shadowRoot.querySelector<HTMLButtonElement>(
                    'button.size-option[aria-checked="true"]');
            assertTrue(!!activeButton);
            assertEquals('2×2', activeButton.textContent.trim());

            activeButton.click();
            await microtasksFinished();
            assertEquals(1, spanChanges.length);
            assertEquals(1, committed.length);
            assertEquals(1, announcements.length);
          });

      test(
          'module header menu hides resize options when non-resizable or ' +
              'legacy',
          async () => {
            // Non-resizable module in widget platform mode (e.g. Launchpad).
            const nonResizable = createModuleWithHeader();
            const nonResizableWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor(
                  'foo', initNullModule, {resizable: false}),
              element: nonResizable.element,
              initialized: false,
              impressed: false,
            });
            nonResizableWrapper.widgetPlatformEnabled = true;
            nonResizableWrapper.colSpan = 2;
            nonResizableWrapper.rowSpan = 1;
            document.body.appendChild(nonResizableWrapper);
            await microtasksFinished();

            nonResizable.header.$.menuButton.click();
            await microtasksFinished();
            assertEquals(
                null,
                nonResizable.header.shadowRoot.querySelector('#sizeSection'));
            const nonResizableStates: WidgetResizeMenuState[] = [];
            nonResizable.header.fire('widget-resize-state-request', {
              setState: (state: WidgetResizeMenuState) => {
                nonResizableStates.push(state);
              },
            });
            assertDeepEquals([{options: []}], nonResizableStates);
            const nonResizableButtonRect =
                nonResizable.header.$.menuButton.getBoundingClientRect();
            const nonResizableDialogRect =
                nonResizable.header.$.actionMenu.getDialog()
                    .getBoundingClientRect();
            assertTrue(
                nonResizableDialogRect.top >= nonResizableButtonRect.bottom);
            nonResizable.header.$.actionMenu.close();
            await microtasksFinished();

            // Programmatic resize requests are ignored when non-resizable.
            nonResizable.header.fire(
                'widget-resize-request', {colSpan: 1, rowSpan: 2});
            await microtasksFinished();
            assertEquals(2, nonResizableWrapper.colSpan);
            assertEquals(1, nonResizableWrapper.rowSpan);

            // Legacy mode (widgetPlatformEnabled = false).
            loadTimeData.overrideValues({widgetPlatformEnabled: false});
            const legacy = createModuleWithHeader();
            const legacyWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('bar', initNullModule),
              element: legacy.element,
              initialized: false,
              impressed: false,
            });
            legacyWrapper.widgetPlatformEnabled = false;
            document.body.appendChild(legacyWrapper);
            await microtasksFinished();

            legacy.header.$.menuButton.click();
            await microtasksFinished();
            assertEquals(
                null, legacy.header.shadowRoot.querySelector('#sizeSection'));

            const legacyStates: WidgetResizeMenuState[] = [];
            legacy.header.fire('widget-resize-state-request', {
              setState: (state: WidgetResizeMenuState) => {
                legacyStates.push(state);
              },
            });
            assertDeepEquals([{options: []}], legacyStates);

            legacy.header.fire(
                'widget-resize-request', {colSpan: 2, rowSpan: 2});
            await microtasksFinished();
            assertEquals(1, legacyWrapper.colSpan);
            assertEquals(1, legacyWrapper.rowSpan);
          });

      test(
          'module header menu respects maxColSpan and clamps resize requests',
          async () => {
            const {element, header} = createModuleWithHeader();
            const moduleWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element,
              initialized: false,
              impressed: false,
            });
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.maxColSpan = 1;
            document.body.appendChild(moduleWrapper);
            await microtasksFinished();

            const announcements: string[] = [];
            getAnnouncerInstance().announce = (message: string) => {
              announcements.push(message);
            };
            const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
            const committed: Array<{colSpan: number, rowSpan: number}> = [];
            moduleWrapper.addEventListener(
                'widget-span-changed',
                (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));
            moduleWrapper.addEventListener(
                'widget-resize-committed', e => committed.push(e.detail));

            header.$.menuButton.click();
            await microtasksFinished();

            const buttons = Array.from(
                header.shadowRoot.querySelectorAll<HTMLButtonElement>(
                    'button.size-option'));
            assertDeepEquals(
                [false, true, false, true], buttons.map(b => b.disabled));

            // Selecting 1x2 succeeds within maxColSpan=1.
            buttons[2]!.click();
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(2, moduleWrapper.rowSpan);
            assertDeepEquals([{colSpan: 1, rowSpan: 2}], spanChanges);
            assertDeepEquals([{colSpan: 1, rowSpan: 2}], committed);
            assertDeepEquals(['Widget resized to 1 by 2'], announcements);

            // Programmatic request wider than maxColSpan and taller than max
            // rowSpan clamps both axes.
            header.fire('widget-resize-request', {colSpan: 2, rowSpan: 5});
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(3, moduleWrapper.rowSpan);
            assertDeepEquals(
                [{colSpan: 1, rowSpan: 2}, {colSpan: 1, rowSpan: 3}],
                spanChanges);
            assertDeepEquals(
                [{colSpan: 1, rowSpan: 2}, {colSpan: 1, rowSpan: 3}],
                committed);
            assertDeepEquals(
                ['Widget resized to 1 by 2', 'Widget resized to 1 by 3'],
                announcements);

            // Clamped request matching current span is a no-op.
            header.fire('widget-resize-request', {colSpan: 3, rowSpan: 5});
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(3, moduleWrapper.rowSpan);
            assertEquals(2, spanChanges.length);
            assertEquals(2, committed.length);
            assertEquals(2, announcements.length);

            // Non-positive requested spans clamp to 1x1.
            header.fire('widget-resize-request', {colSpan: 0, rowSpan: -1});
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertDeepEquals({colSpan: 1, rowSpan: 1}, spanChanges[2]);
            assertDeepEquals({colSpan: 1, rowSpan: 1}, committed[2]);
            assertEquals('Widget resized to 1 by 1', announcements[2]);

            // colSpan > 4 clamps to MAX_WIDGET_COL_SPAN (4) even with
            // maxColSpan = 5.
            moduleWrapper.maxColSpan = 5;
            await microtasksFinished();
            header.fire('widget-resize-request', {colSpan: 6, rowSpan: 1});
            await microtasksFinished();
            assertEquals(4, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertDeepEquals({colSpan: 4, rowSpan: 1}, spanChanges[3]);
            assertDeepEquals({colSpan: 4, rowSpan: 1}, committed[3]);
            assertEquals('Widget resized to 4 by 1', announcements[3]);

            function requestResizeState(): WidgetResizeMenuState[] {
              const states: WidgetResizeMenuState[] = [];
              header.fire('widget-resize-state-request', {
                setState: (state: WidgetResizeMenuState) => {
                  states.push(state);
                },
              });
              return states;
            }

            // State request returns options using the clamped effective span.
            moduleWrapper.colSpan = 3;
            moduleWrapper.rowSpan = 2;
            moduleWrapper.maxColSpan = 2;
            await microtasksFinished();
            assertDeepEquals(
                [{
                  options: [
                    {colSpan: 1, rowSpan: 1, disabled: false, selected: false},
                    {colSpan: 2, rowSpan: 1, disabled: false, selected: false},
                    {colSpan: 1, rowSpan: 2, disabled: false, selected: false},
                    {colSpan: 2, rowSpan: 2, disabled: false, selected: true},
                  ],
                }],
                requestResizeState());

            // Spans outside the preset options leave every option unselected.
            moduleWrapper.maxColSpan = 4;
            await microtasksFinished();
            assertDeepEquals(
                [{
                  options: [
                    {colSpan: 1, rowSpan: 1, disabled: false, selected: false},
                    {colSpan: 2, rowSpan: 1, disabled: false, selected: false},
                    {colSpan: 1, rowSpan: 2, disabled: false, selected: false},
                    {colSpan: 2, rowSpan: 2, disabled: false, selected: false},
                  ],
                }],
                requestResizeState());

            // maxColSpan <= 1 clamps to 1, disabling wider options and clamping
            // the selected option.
            moduleWrapper.colSpan = 2;
            moduleWrapper.rowSpan = 1;
            for (const maxColSpan of [1, 0, -1]) {
              moduleWrapper.maxColSpan = maxColSpan;
              await microtasksFinished();
              assertDeepEquals(
                  [{
                    options: [
                      {colSpan: 1, rowSpan: 1, disabled: false, selected: true},
                      {colSpan: 2, rowSpan: 1, disabled: true, selected: false},
                      {
                        colSpan: 1,
                        rowSpan: 2,
                        disabled: false,
                        selected: false,
                      },
                      {colSpan: 2, rowSpan: 2, disabled: true, selected: false},
                    ],
                  }],
                  requestResizeState());
            }
          });

      test(
          'module header menu ignores resize requests during pointer drag',
          async () => {
            const {element, header} = createModuleWithHeader();
            const moduleWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element,
              initialized: false,
              impressed: false,
            });
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.maxColSpan = 4;
            moduleWrapper.style.width = '220px';
            moduleWrapper.style.height = '276px';
            document.body.appendChild(moduleWrapper);
            await microtasksFinished();

            const announcements: string[] = [];
            getAnnouncerInstance().announce = (message: string) => {
              announcements.push(message);
            };
            const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
            const committed: Array<{colSpan: number, rowSpan: number}> = [];
            moduleWrapper.addEventListener(
                'widget-span-changed',
                (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));
            moduleWrapper.addEventListener(
                'widget-resize-committed', e => committed.push(e.detail));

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

            header.fire('widget-resize-request', {colSpan: 2, rowSpan: 2});
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertDeepEquals([], spanChanges);
            assertDeepEquals([], committed);
            assertDeepEquals([], announcements);

            handle.dispatchEvent(
                new PointerEvent('lostpointercapture', {pointerId: 1}));
            await microtasksFinished();
            assertFalse(moduleWrapper.hasAttribute('resizing'));
          });

      test(
          'module header menu ignores non-integer resize requests',
          async () => {
            const {element, header} = createModuleWithHeader();
            const moduleWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element,
              initialized: false,
              impressed: false,
            });
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.maxColSpan = 4;
            document.body.appendChild(moduleWrapper);
            await microtasksFinished();

            const announcements: string[] = [];
            getAnnouncerInstance().announce = (message: string) => {
              announcements.push(message);
            };
            const spanChanges: Array<{colSpan: number, rowSpan: number}> = [];
            const committed: Array<{colSpan: number, rowSpan: number}> = [];
            moduleWrapper.addEventListener(
                'widget-span-changed',
                (e: WidgetSpanChangedEvent) => spanChanges.push(e.detail));
            moduleWrapper.addEventListener(
                'widget-resize-committed', e => committed.push(e.detail));

            for (const detail
                     of [{colSpan: 1.5, rowSpan: 1},
                         {colSpan: 1, rowSpan: 2.5},
                         {colSpan: Number.NaN, rowSpan: 2},
                         {colSpan: 2, rowSpan: Number.POSITIVE_INFINITY},
                         {colSpan: Number.NEGATIVE_INFINITY, rowSpan: 1},
            ]) {
              header.fire('widget-resize-request', detail);
            }
            await microtasksFinished();

            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertDeepEquals([], spanChanges);
            assertDeepEquals([], committed);
            assertDeepEquals([], announcements);
          });

      test(
          'resize menu events stop propagation and follow element lifecycle',
          async () => {
            const {element, header} = createModuleWithHeader();
            const moduleWrapper = createModuleWrapper({
              descriptor: new ModuleDescriptor('foo', initNullModule),
              element,
              initialized: false,
              impressed: false,
            });
            moduleWrapper.widgetPlatformEnabled = true;
            moduleWrapper.maxColSpan = 4;

            const parent = document.createElement('div');
            let parentStateRequests = 0;
            let parentResizeRequests = 0;
            parent.addEventListener('widget-resize-state-request', () => {
              parentStateRequests++;
            });
            parent.addEventListener('widget-resize-request', () => {
              parentResizeRequests++;
            });
            parent.appendChild(moduleWrapper);
            document.body.appendChild(parent);
            await microtasksFinished();

            // Connected: wrapper handles both events and stops propagation.
            const receivedConnected: WidgetResizeMenuState[] = [];
            header.fire('widget-resize-state-request', {
              setState: (state: WidgetResizeMenuState) => {
                receivedConnected.push(state);
              },
            });
            assertEquals(1, receivedConnected.length);
            header.fire('widget-resize-request', {colSpan: 2, rowSpan: 1});
            await microtasksFinished();
            assertEquals(2, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);
            assertEquals(0, parentStateRequests);
            assertEquals(0, parentResizeRequests);

            // Disconnected: listeners are removed.
            moduleWrapper.remove();
            const receivedDisconnected: WidgetResizeMenuState[] = [];
            header.fire('widget-resize-state-request', {
              setState: (state: WidgetResizeMenuState) => {
                receivedDisconnected.push(state);
              },
            });
            assertEquals(0, receivedDisconnected.length);
            header.fire('widget-resize-request', {colSpan: 1, rowSpan: 2});
            await microtasksFinished();
            assertEquals(2, moduleWrapper.colSpan);
            assertEquals(1, moduleWrapper.rowSpan);

            // Reconnected: listeners attach exactly once and stop propagation.
            parent.appendChild(moduleWrapper);
            await microtasksFinished();
            const receivedReconnected: WidgetResizeMenuState[] = [];
            header.fire('widget-resize-state-request', {
              setState: (state: WidgetResizeMenuState) => {
                receivedReconnected.push(state);
              },
            });
            assertEquals(1, receivedReconnected.length);
            header.fire('widget-resize-request', {colSpan: 1, rowSpan: 2});
            await microtasksFinished();
            assertEquals(1, moduleWrapper.colSpan);
            assertEquals(2, moduleWrapper.rowSpan);
            assertEquals(0, parentStateRequests);
            assertEquals(0, parentResizeRequests);
          });
    });
  });
});
