// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Module, ModulesElement, ModuleWrapperElement, NamedWidth} from 'chrome://new-tab-page/lazy_load.js';
import {ModuleDescriptor, ModuleRegistry, SUPPORTED_MODULE_WIDTHS, WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import type {PageRemote, WidgetPlatformPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {getAnnouncerInstance, newTabPageProxyFactory, PageHandlerRemote, WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {assert} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertNotStyle, assertStyle, createElement, initNullModule, installMock} from '../test_support.js';

const SAMPLE_SCREEN_WIDTH = 1080;
const MAX_COLUMN_COUNT = 5;
const NO_MAX_INSTANCE_COUNT = -1;

suite('NewTabPageModulesModulesV2Test', () => {
  let callbackRouterRemote: PageRemote;
  let handler: TestMock<PageHandlerRemote>;
  let widgetPlatformCallbackRouterRemote: WidgetPlatformPageRemote;
  let widgetPlatformHandler: TestMock<WidgetPlatformPageHandlerRemote>;
  let metrics: MetricsTracker;
  let moduleRegistry: TestMock<ModuleRegistry>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      enableThreadsRail: false,
      widgetPlatformEnabled: false,
      modulesMaxColumnCount: MAX_COLUMN_COUNT,
      multipleLoadedModulesMaxModuleInstanceCount: NO_MAX_INSTANCE_COUNT,
    });
    handler = installMock(PageHandlerRemote, (mock: PageHandlerRemote) => {
      const {instance, remote} = newTabPageProxyFactory.createForTest(mock);
      newTabPageProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
    widgetPlatformHandler = installMock(
        WidgetPlatformPageHandlerRemote,
        (mock: WidgetPlatformPageHandlerRemote) => {
          const {instance, remote} =
              widgetPlatformProxyFactory.createForTest(mock);
          widgetPlatformProxyFactory.setInstance(instance);
          widgetPlatformCallbackRouterRemote = remote;
        });
    WidgetPlatformProxy.resetInstanceForTesting();

    metrics = fakeMetricsPrivate();
    moduleRegistry = installMock(ModuleRegistry);
    handler.setResultFor('getModulesEligibleForRemoval', {moduleIds: []});
  });

  async function createModulesElement(
      modules: Module[], enabled: boolean, width: number,
      disabledModuleIds: string[] = []): Promise<ModulesElement> {
    if (!enabled) {
      assertTrue(
          modules.length === 0,
          'modules array must be empty if modules disabled');
    }
    const modulesPromise = new Promise<Module[]>((resolve, _) => {
      callbackRouterRemote.setDisabledModules(!enabled, disabledModuleIds);
      callbackRouterRemote.$.flushForTesting().then(() => {
        resolve(modules);
      });
    });

    moduleRegistry.setResultFor('initializeModulesHavingIds', modulesPromise);
    const element = document.createElement('ntp-modules');
    document.body.style.width = `${width}px`;
    document.body.appendChild(element);
    await modulesPromise;
    await microtasksFinished();
    return element;
  }

  async function createModulesElementFromDescriptors(
      enabledDescriptors: ModuleDescriptor[], instanceCount: number = 1,
      disabledDescriptors: ModuleDescriptor[] = []): Promise<HTMLElement> {
    handler.setResultFor('getModulesIdNames', {
      data: [...enabledDescriptors, ...disabledDescriptors],
    });

    const modules: Module[] = enabledDescriptors.map(descriptor => {
      return {
        descriptor: descriptor,
        elements: Array(instanceCount).fill(0).map(_ => createElement()),
      } as Module;
    });

    const disabledModuleIds: string[] = disabledDescriptors.map(descriptor => {
      return descriptor.id;
    });

    const modulesElement = await createModulesElement(
        modules, true, SAMPLE_SCREEN_WIDTH, disabledModuleIds);
    return modulesElement;
  }

  const NARROW_WIDTH = SUPPORTED_MODULE_WIDTHS[0]!;
  const MEDIUM_WIDTH = SUPPORTED_MODULE_WIDTHS[1]!;
  const WIDE_WIDTH = SUPPORTED_MODULE_WIDTHS[2]!;

  interface Scenario {
    width: number;
    count: number;
    rows: NamedWidth[][];
  }

  interface LayoutChangeScenario {
    setup: Array<{name: string, count: number}>;
    before: Scenario;
    after: Scenario;
  }

  function generateScenarioCompactName(scenario: Scenario): string {
    return `scenario: ${scenario.width}W-${scenario.count}I[${
        scenario.rows.map(row => `${row.length}C`)}]`;
  }

  [{
    // 312px (narrow) * 5 + 8px (gap) * 4 + 48px (margin) * 2
    width: 1688,
    count: MAX_COLUMN_COUNT,
    rows: [[
      NARROW_WIDTH,
      NARROW_WIDTH,
      NARROW_WIDTH,
      NARROW_WIDTH,
      NARROW_WIDTH,
    ]],
  },
   {
     // 312px (narrow) * 4 + 8px (gap) * 3 + 48px (margin) * 2
     width: 1368,
     count: MAX_COLUMN_COUNT,
     rows: [
       [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
       [WIDE_WIDTH],
     ],
   },
   {
     // 312px (narrow) * 3 + 8px (gap) * 2 + 48px (margin) * 2
     width: 1048,
     count: 3,
     rows: [[NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH]],
   },
   {
     // 360px (medium) * 2 + 8px (gap) + 48px (margin) * 2
     width: 856,
     count: 3,
     rows: [[MEDIUM_WIDTH, MEDIUM_WIDTH], [WIDE_WIDTH]],
   },
   {
     // 728px (wide) * 1, + 48px (margin) * 2
     width: 824,
     count: 1,
     rows: [[WIDE_WIDTH]],
   },
   {
     // 312px (narrow) * 2 + 8px (gap) + 48px (margin) * 2
     width: 728,
     count: 3,
     rows: [[NARROW_WIDTH, NARROW_WIDTH], [MEDIUM_WIDTH]],
   },
   {
     // 360 (medium) * 1 + 48px (margin) * 2
     width: 456,
     count: 3,
     rows: [[MEDIUM_WIDTH], [MEDIUM_WIDTH], [MEDIUM_WIDTH]],
   },
   {
     // 360 (medium) * 1 + 48px (margin) * 2
     width: 456,
     count: 1,
     rows: [[MEDIUM_WIDTH]],
   },
   {
     // 312 (narrow) * 1 + 48px (margin) * 2
     width: 408,
     count: 3,
     rows: [[NARROW_WIDTH], [NARROW_WIDTH], [NARROW_WIDTH]],
   },
   {
     // 312 (narrow) * 1 + 48px (margin) * 2
     width: 408,
     count: 1,
     rows: [[NARROW_WIDTH]],
   },
  ].forEach((scenario: Scenario) => {
    test(`Layout ${generateScenarioCompactName(scenario)}`, async () => {
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      handler.setResultFor('getModulesIdNames', {
        data: [
          {id: fooDescriptor.id, name: fooDescriptor.id},
        ],
      });

      const modulesElement = await createModulesElement(
          [
            {
              descriptor: fooDescriptor,
              elements: Array(scenario.count).fill(0).map(_ => createElement()),
            },
          ],
          true, scenario.width);

      const wrappers = modulesElement.shadowRoot.querySelectorAll(
          'ntp-module-wrapper:not([hidden])');
      assertEquals(scenario.count, wrappers.length);

      let index = 0;
      scenario.rows.forEach((expectedRowWidths, i) => {
        expectedRowWidths.forEach((expectedWidth, j) => {
          const wrapper = wrappers[index]! as ModuleWrapperElement;
          const instance = wrapper.lastChild! as HTMLElement;
          assertEquals(expectedWidth.name, instance.getAttribute('format'));
          assertEquals(
              expectedWidth.value, wrapper.clientWidth,
              `Element at row ${i} column ${j}`);
          index++;
        });
      });
    });
  });

  test('No modules rendered when all disabled', async () => {
    const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
    const barDescriptor = new ModuleDescriptor('bar', initNullModule);
    handler.setResultFor('getModulesIdNames', {
      data: [
        {id: fooDescriptor.id, name: fooDescriptor.id},
        {id: barDescriptor.id, name: barDescriptor.id},
      ],
    });

    const modulesElement =
        await createModulesElement([], false, SAMPLE_SCREEN_WIDTH);
    const moduleWrappers =
        modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
    assertEquals(0, moduleWrappers.length);
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadedModulesCount', 0));
    assertEquals(1, metrics.count('NewTabPage.Modules.InstanceCount', 0));
    assertEquals(
        1, metrics.count('NewTabPage.Modules.VisibleOnNTPLoad', false));
  });

  test(
      'module(s) with multiple element instances render correcly', async () => {
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        const barDescriptor = new ModuleDescriptor('bar', initNullModule);
        handler.setResultFor('getModulesIdNames', {
          data: [
            {id: fooDescriptor.id, name: fooDescriptor.id},
            {id: barDescriptor.id, name: barDescriptor.id},
          ],
        });

        const modulesElement = await createModulesElement(
            [
              {
                descriptor: fooDescriptor,
                elements: Array(3).fill(0).map(_ => createElement()),
              },
              {
                descriptor: barDescriptor,
                elements: [createElement()],
              },
            ],
            true, SAMPLE_SCREEN_WIDTH);

        const moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(4, moduleWrappers.length);
        assertEquals(1, metrics.count('NewTabPage.Modules.LoadedModulesCount'));
        assertEquals(1, metrics.count('NewTabPage.Modules.InstanceCount', 4));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.VisibleOnNTPLoad', true));

        // Assert metrics for module loaded with other modules.
        assertEquals(
            1, metrics.count('NewTabPage.Modules.LoadedWith.foo', 'bar'));
        assertEquals(
            0, metrics.count('NewTabPage.Modules.LoadedWith.foo', 'foo'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.LoadedWith.bar', 'foo'));
        assertEquals(
            0, metrics.count('NewTabPage.Modules.LoadedWith.bar', 'bar'));
      });

  enum UndoStrategy {
    BUTTON_ACTIVATION = 'button activation',
    SHORTCUT_KEY = 'shortcut key',
  }

  [UndoStrategy.BUTTON_ACTIVATION, UndoStrategy.SHORTCUT_KEY].forEach(
      (undoStrategy: UndoStrategy) => {
        test(
            `modules can be disabled and restored via ${undoStrategy}`,
            async () => {
              // Arrange.
              const moduleId = 'foo';
              const fooDescriptor =
                  new ModuleDescriptor(moduleId, initNullModule);
              handler.setResultFor('getModulesIdNames', {
                data: [
                  {id: fooDescriptor.id, name: fooDescriptor.id},
                ],
              });
              const modulesElement = await createModulesElement(
                  [{
                    descriptor: fooDescriptor,
                    elements: [createElement()],
                  }],
                  true, SAMPLE_SCREEN_WIDTH);

              // Assert.
              const moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                  'ntp-module-wrapper');
              assertEquals(1, moduleWrappers.length);
              assertNotStyle(moduleWrappers[0]!, 'display', 'none');
              assertFalse(modulesElement.$.undoToast.open);

              // Act.
              let restoreCalled = false;
              const moduleElement =
                  moduleWrappers[0]!.lastChild! as HTMLElement;
              moduleElement.dispatchEvent(new CustomEvent('disable-module', {
                bubbles: true,
                composed: true,
                detail: {
                  message: 'Foo',
                  restoreCallback: () => {
                    restoreCalled = true;
                  },
                },
              }));

              // Assert.
              assertDeepEquals(
                  [['foo'], /*disabled=*/ true, /*is_user_action=*/ true],
                  handler.getArgs('setModulesDisabled')[0]);

              // Act.
              callbackRouterRemote.setDisabledModules(false, [moduleId]);
              await callbackRouterRemote.$.flushForTesting();

              // Assert.
              assertStyle(moduleWrappers[0]!, 'display', 'none');
              assertTrue(modulesElement.$.undoToast.open);
              assertEquals(
                  'Foo', modulesElement.$.undoToastMessage.textContent.trim());
              assertEquals(
                  1, metrics.count('NewTabPage.Modules.Disabled', moduleId));
              assertEquals(
                  1,
                  metrics.count(
                      'NewTabPage.Modules.Disabled.ModuleRequest', moduleId));
              assertFalse(restoreCalled);

              // Act.
              await microtasksFinished();
              if (undoStrategy === UndoStrategy.BUTTON_ACTIVATION) {
                const undoButton =
                    modulesElement.shadowRoot.querySelector<HTMLElement>(
                        '#undoButton');
                assertTrue(!!undoButton);
                undoButton.click();
              } else if (undoStrategy === UndoStrategy.SHORTCUT_KEY) {
                window.dispatchEvent(new KeyboardEvent('keydown', {
                  key: 'z',
                  ctrlKey: true,
                }));
              }

              // Assert.
              assertDeepEquals(
                  [['foo'], /*disabled=*/ false, /*is_user_action=*/ true],
                  handler.getArgs('setModulesDisabled')[1]);

              // Act.
              callbackRouterRemote.setDisabledModules(false, []);
              await callbackRouterRemote.$.flushForTesting();

              // Assert.
              assertNotStyle(moduleWrappers[0]!, 'display', 'none');
              assertFalse(modulesElement.$.undoToast.open);
              assertTrue(restoreCalled);
              assertEquals(
                  1, metrics.count('NewTabPage.Modules.Enabled', moduleId));
              assertEquals(
                  1,
                  metrics.count('NewTabPage.Modules.Enabled.Toast', moduleId));
            });

        test(
            `modules can be dismissed and restored via ${undoStrategy}`,
            async () => {
              const moduleId = 'foo';
              const fooDescriptor =
                  new ModuleDescriptor(moduleId, initNullModule);
              handler.setResultFor('getModulesIdNames', {
                data: [
                  {id: fooDescriptor.id, name: fooDescriptor.id},
                ],
              });
              const modulesElement = await createModulesElement(
                  [{
                    descriptor: fooDescriptor,
                    elements: [createElement()],
                  }],
                  true, SAMPLE_SCREEN_WIDTH);

              assert(modulesElement.shadowRoot);
              let moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                  'ntp-module-wrapper');
              assertEquals(1, moduleWrappers.length);
              assertFalse(modulesElement.$.undoToast.open);

              let restoreCalled = false;
              moduleWrappers[0]!.fire('dismiss-module-instance', {
                message: 'Foo',
                restoreCallback: () => {
                  restoreCalled = true;
                },
              });
              await microtasksFinished();

              assertEquals(
                  0,
                  modulesElement.shadowRoot
                      .querySelectorAll('ntp-module-wrapper')
                      .length);
              assertTrue(modulesElement.$.undoToast.open);
              assertFalse(restoreCalled);
              assertEquals(1, handler.getCallCount('onDismissModule'));
              assertEquals(moduleId, handler.getArgs('onDismissModule')[0]);

              await microtasksFinished();
              if (undoStrategy === UndoStrategy.BUTTON_ACTIVATION) {
                assert(modulesElement.shadowRoot);
                const undoButton =
                    modulesElement.shadowRoot.querySelector<HTMLElement>(
                        '#undoButton');
                assertTrue(!!undoButton);
                undoButton.click();
              } else if (undoStrategy === UndoStrategy.SHORTCUT_KEY) {
                window.dispatchEvent(new KeyboardEvent('keydown', {
                  key: 'z',
                  ctrlKey: true,
                }));
              }

              await microtasksFinished();
              moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                  'ntp-module-wrapper');
              assertEquals(1, moduleWrappers.length);
              assertFalse(modulesElement.$.undoToast.open);
              assertTrue(restoreCalled);
              assertEquals(
                  1, metrics.count('NewTabPage.Modules.Restored'),
                  'Restore metric value');
              assertEquals(1, metrics.count('NewTabPage.Modules.Restored.foo'));
            });
      });

  test('Undo shortcut ignored if no undo state', async () => {
    // Arrange
    const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
    handler.setResultFor('getModulesIdNames', {
      data: [
        {id: fooDescriptor.id, name: fooDescriptor.id},
      ],
    });
    await createModulesElement(
        [{
          descriptor: fooDescriptor,
          elements: [createElement()],
        }],
        true, SAMPLE_SCREEN_WIDTH);
    await microtasksFinished();

    // Act.
    window.dispatchEvent(new KeyboardEvent('keydown', {
      key: 'z',
      ctrlKey: true,
    }));

    // Assert: no crash.
  });

  test(
      'hides #container when no module is shown and keeps the undo toast ' +
          'visible',
      async () => {
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        handler.setResultFor('getModulesIdNames', {
          data: [{id: fooDescriptor.id, name: fooDescriptor.id}],
        });
        const modulesElement = await createModulesElement(
            [{
              descriptor: fooDescriptor,
              elements: [createElement()],
            }],
            true, SAMPLE_SCREEN_WIDTH);

        const container =
            modulesElement.shadowRoot.querySelector<HTMLElement>('#container');
        assertTrue(!!container);
        assertTrue(modulesElement.modulesShownToUser);
        assertNotStyle(container, 'display', 'none');

        const wrapper =
            modulesElement.shadowRoot.querySelector('ntp-module-wrapper');
        assertTrue(!!wrapper);
        wrapper.fire('dismiss-module-instance', {
          message: 'Foo',
          restoreCallback: () => {},
        });
        await microtasksFinished();

        assertFalse(modulesElement.modulesShownToUser);
        assertStyle(container, 'display', 'none');
        assertTrue(modulesElement.$.undoToast.open);
        assertTrue(isVisible(modulesElement.$.undoToast));

        const undoButton =
            modulesElement.shadowRoot.querySelector<HTMLElement>('#undoButton');
        assertTrue(!!undoButton);
        undoButton.click();
        await microtasksFinished();

        assertTrue(modulesElement.modulesShownToUser);
        assertNotStyle(container, 'display', 'none');
      });

  function assertContainerLayout(
      moduleWrappers: ModuleWrapperElement[], scenario: Scenario) {
    assertEquals(scenario.count, moduleWrappers.length);

    let index = 0;
    scenario.rows.forEach((expectedRowWidths, i) => {
      expectedRowWidths.forEach((expectedWidth, j) => {
        const wrapper = moduleWrappers[index]!;
        const instance = wrapper.lastChild! as HTMLElement;
        assertEquals(expectedWidth.name, instance.getAttribute('format'));
        assertEquals(
            expectedWidth.value, wrapper.clientWidth,
            `Element at row ${i} column ${j}`);
        index++;
      });
    });

    assertEquals(
        scenario.rows.length,
        new Set(moduleWrappers.map(wrapper => wrapper.offsetTop)).size);
  }

  [{
    setup: [
      {name: 'foo', count: 3},
      {name: 'bar', count: 2},
      {name: 'baz', count: 1},
    ],
    before: {
      width: 1080,
      count: 6,
      rows: [
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
      ],
    },
    after: {
      width: 1080,
      count: 3,
      rows: [
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
      ],
    },
  },
   {
     setup: [
       {name: 'foo', count: 1},
       {name: 'bar', count: 2},
       {name: 'baz', count: 3},
     ],
     before: {
       width: 1080,
       count: 6,
       rows: [
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
       ],
     },
     after: {
       width: 1080,
       count: 5,
       rows: [
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
         [MEDIUM_WIDTH, MEDIUM_WIDTH],
       ],
     },
   }].forEach((layoutChangeScenario: LayoutChangeScenario, index) => {
    test(
        `Disabling one of many modules updates layout correctly ${index}`,
        async () => {
          const modules = layoutChangeScenario.setup.map(details => {
            return {
              descriptor: new ModuleDescriptor(details.name, initNullModule),
              elements: Array(details.count).fill(0).map(() => createElement()),
            };
          });
          handler.setResultFor('getModulesIdNames', {
            data: modules.map((module) => {
              return {id: module.descriptor.id, name: module.descriptor.id};
            }),
          });
          const modulesElement =
              await createModulesElement(modules, true, SAMPLE_SCREEN_WIDTH);
          await microtasksFinished();

          const moduleWrappers =
              Array.from(
                  modulesElement.shadowRoot.querySelectorAll<HTMLElement>(
                      'ntp-module-wrapper')) as ModuleWrapperElement[];
          assertContainerLayout(moduleWrappers, layoutChangeScenario.before);

          moduleWrappers[0]!.lastChild!.dispatchEvent(
              new CustomEvent('disable-module', {
                bubbles: true,
                composed: true,
                detail: {
                  message: 'Foo',
                },
              }));
          assertDeepEquals(
              [['foo'], /*disabled=*/ true, /*is_user_action=*/ true],
              handler.getArgs('setModulesDisabled')[0]);
          callbackRouterRemote.setDisabledModules(false, ['foo']);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          assertContainerLayout(
              Array.from(
                  modulesElement.shadowRoot.querySelectorAll<HTMLElement>(
                      'ntp-module-wrapper:not([hidden])')) as
                  ModuleWrapperElement[],
              layoutChangeScenario.after);
        });
  });

  [{
    setup: [
      {name: 'foo', count: 3},
      {name: 'bar', count: 2},
      {name: 'baz', count: 1},
    ],
    before: {
      width: 1080,
      count: 6,
      rows: [
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
      ],
    },
    after: {
      width: 1080,
      count: 5,
      rows: [
        [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
        [MEDIUM_WIDTH, MEDIUM_WIDTH],
      ],
    },
  },
   {
     setup: [
       {name: 'foo', count: 1},
       {name: 'bar', count: 2},
       {name: 'baz', count: 3},
     ],
     before: {
       width: 1080,
       count: 6,
       rows: [
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
       ],
     },
     after: {
       width: 1080,
       count: 5,
       rows: [
         [NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH],
         [MEDIUM_WIDTH, MEDIUM_WIDTH],
       ],
     },
   }].forEach((layoutChangeScenario: LayoutChangeScenario, index) => {
    test(
        `Dismissing one of many modules updates layout correctly ${index}`,
        async () => {
          const modules = layoutChangeScenario.setup.map(details => {
            return {
              descriptor: new ModuleDescriptor(details.name, initNullModule),
              elements: Array(details.count).fill(0).map(() => createElement()),
            };
          });
          handler.setResultFor('getModulesIdNames', {
            data: modules.map((module) => {
              return {id: module.descriptor.id, name: module.descriptor.id};
            }),
          });
          const modulesElement =
              await createModulesElement(modules, true, SAMPLE_SCREEN_WIDTH);
          await microtasksFinished();

          assert(modulesElement.shadowRoot);
          const moduleWrappers =
              Array.from(
                  modulesElement.shadowRoot.querySelectorAll<HTMLElement>(
                      'ntp-module-wrapper')) as ModuleWrapperElement[];
          assertContainerLayout(moduleWrappers, layoutChangeScenario.before);

          let restoreCalled = false;
          moduleWrappers[0]!.fire('dismiss-module-instance', {
            message: 'Foo',
            restoreCallback: () => {
              restoreCalled = true;
            },
          });
          assertFalse(restoreCalled);
          await microtasksFinished();

          assertContainerLayout(
              Array.from(
                  modulesElement.shadowRoot.querySelectorAll<HTMLElement>(
                      'ntp-module-wrapper')) as ModuleWrapperElement[],
              layoutChangeScenario.after);
        });
  });

  suite('ContainerWidth', () => {
    // 360px (medium) * 1 + 48px (margin) * 2
    const NARROW_LAYOUT: Scenario = {
      width: 456,
      count: 3,
      rows: [[MEDIUM_WIDTH], [MEDIUM_WIDTH], [MEDIUM_WIDTH]],
    };
    // 312px (narrow) * 3 + 8px (gap) * 2 + 48px (margin) * 2
    const WIDE_LAYOUT: Scenario = {
      width: 1048,
      count: 3,
      rows: [[NARROW_WIDTH, NARROW_WIDTH, NARROW_WIDTH]],
    };

    let modulesElement: ModulesElement;
    let windowProxy: TestMock<WindowProxy>;

    function assertLayout(scenario: Scenario) {
      assertContainerLayout(
          Array.from(modulesElement.shadowRoot.querySelectorAll<HTMLElement>(
              'ntp-module-wrapper')) as ModuleWrapperElement[],
          scenario);
    }

    setup(async () => {
      loadTimeData.overrideValues({enableThreadsRail: true});
      windowProxy = installMock(WindowProxy);
      windowProxy.setResultMapperFor(
          'matchMedia', (query: string) => new FakeMediaQueryList(query));

      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      handler.setResultFor('getModulesIdNames', {
        data: [{id: fooDescriptor.id, name: fooDescriptor.id}],
      });

      modulesElement = await createModulesElement(
          [{
            descriptor: fooDescriptor,
            elements: Array(3).fill(0).map(_ => createElement()),
          }],
          true, SAMPLE_SCREEN_WIDTH);
    });

    teardown(() => {
      WindowProxy.setInstance(new WindowProxy());
    });

    test('layout follows the container width', async () => {
      modulesElement.containerWidth = NARROW_LAYOUT.width;
      await microtasksFinished();
      assertLayout(NARROW_LAYOUT);

      modulesElement.containerWidth = WIDE_LAYOUT.width;
      await microtasksFinished();
      assertLayout(WIDE_LAYOUT);
    });

    test('does not use the window width', () => {
      assertEquals(0, windowProxy.getCallCount('matchMedia'));
    });
  });

  suite('ModuleAutoRemoval', () => {
    function setupModuleAutoRemovalTest() {
      loadTimeData.overrideValues({
        moduleInactivityRemovalMsg: 'Single module has been removed',
        modulesInactivityRemovalMsg: 'Multiple modules have been removed',
      });
    }

    function setupAutoRemovalListener() {
      let event: CustomEvent<{message: string, undo: () => void}>|null = null;
      document.body.addEventListener('modules-auto-removed', (e: Event) => {
        event = e as CustomEvent<{message: string, undo: () => void}>;
      }, {once: true});
      return {
        get event() {
          return event;
        },
      };
    }

    function assertAutoRemovalMetrics(
        moduleIds: string[], disabled: boolean, expectedCount: number) {
      const histogramBase = disabled ? 'NewTabPage.Modules.AutoRemoval' :
                                       'NewTabPage.Modules.AutoRemovalUndone';

      assertEquals(expectedCount, metrics.count(histogramBase, 1));
      for (const moduleId of moduleIds) {
        assertEquals(
            expectedCount, metrics.count(`${histogramBase}ModuleId`, moduleId));
      }
    }

    test('ModulesAutoRemoval: Single module auto removed', async () => {
      // Arrange.
      setupModuleAutoRemovalTest();
      const removedModuleIds = ['calendarModuleId'];
      const existingModuleId = 'existingModuleId';
      const existingModuleDescriptor =
          new ModuleDescriptor(existingModuleId, initNullModule);

      // GetModulesIdNames returns all modules, including the removed ones.
      handler.setResultFor('getModulesIdNames', {
        data: [
          {id: existingModuleId, name: existingModuleId},
          {id: removedModuleIds[0], name: removedModuleIds[0]},
        ],
      });

      handler.setResultFor('getModulesEligibleForRemoval', {
        moduleIds: removedModuleIds,
      });

      const autoRemovalListener = setupAutoRemovalListener();

      // Act - Creates and loads the modules element.
      const modulesElement = await createModulesElement(
          [
            {
              descriptor: existingModuleDescriptor,
              elements: [createElement()],
            },
            {
              descriptor:
                  new ModuleDescriptor(removedModuleIds[0]!, initNullModule),
              elements: [createElement()],
            },
          ],
          true, SAMPLE_SCREEN_WIDTH);

      // Assert.
      assertEquals(1, handler.getCallCount('setModulesDisabled'));
      assertDeepEquals(
          [removedModuleIds, /*disabled=*/ true, /*is_user_action=*/ false],
          handler.getArgs('setModulesDisabled')[0]);
      assertNotEquals(null, autoRemovalListener.event);
      assertEquals(
          'Single module has been removed',
          autoRemovalListener.event!.detail.message);
      assertFalse(modulesElement.$.undoToast.open);
      assertAutoRemovalMetrics(
          removedModuleIds, /*disabled=*/ true, /*expectedCount=*/ 1);

      // Act - Execute the undo callback.
      autoRemovalListener.event!.detail.undo();

      // Assert.
      assertEquals(2, handler.getCallCount('setModulesDisabled'));
      assertDeepEquals(
          [removedModuleIds, /*disabled=*/ false, /*is_user_action=*/ true],
          handler.getArgs('setModulesDisabled')[1]);
      assertAutoRemovalMetrics(
          removedModuleIds, /*disabled=*/ false, /*expectedCount=*/ 1);
    });

    test('ModulesAutoRemoval: Multiple modules auto removed', async () => {
      // Arrange.
      setupModuleAutoRemovalTest();
      const removedModuleIds = ['calendarModuleId', 'driveModuleId'];
      const existingModuleId = 'existingModuleId';
      const existingModuleDescriptor =
          new ModuleDescriptor(existingModuleId, initNullModule);

      // GetModulesIdNames returns all modules, including the removed ones.
      handler.setResultFor('getModulesIdNames', {
        data: [
          {id: existingModuleId, name: existingModuleId},
          {id: removedModuleIds[0], name: removedModuleIds[0]},
          {id: removedModuleIds[1], name: removedModuleIds[1]},
        ],
      });

      handler.setResultFor('getModulesEligibleForRemoval', {
        moduleIds: removedModuleIds,
      });

      const autoRemovalListener = setupAutoRemovalListener();

      // Act - Creates and loads the modules element.
      const modulesElement = await createModulesElement(
          [
            {
              descriptor: existingModuleDescriptor,
              elements: [createElement()],
            },
            {
              descriptor:
                  new ModuleDescriptor(removedModuleIds[0]!, initNullModule),
              elements: [createElement()],
            },
            {
              descriptor:
                  new ModuleDescriptor(removedModuleIds[1]!, initNullModule),
              elements: [createElement()],
            },
          ],
          true, SAMPLE_SCREEN_WIDTH);

      // Assert.
      assertEquals(1, handler.getCallCount('setModulesDisabled'));
      assertDeepEquals(
          [removedModuleIds, /*disabled=*/ true, /*is_user_action=*/ false],
          handler.getArgs('setModulesDisabled')[0]);
      assertNotEquals(null, autoRemovalListener.event);
      assertEquals(
          'Multiple modules have been removed',
          autoRemovalListener.event!.detail.message);
      assertFalse(modulesElement.$.undoToast.open);
      assertAutoRemovalMetrics(
          removedModuleIds, /*disabled=*/ true, /*expectedCount=*/ 1);

      // Act - Execute the undo callback.
      autoRemovalListener.event!.detail.undo();

      // Assert.
      assertEquals(2, handler.getCallCount('setModulesDisabled'));
      assertDeepEquals(
          [removedModuleIds, /*disabled=*/ false, /*is_user_action=*/ true],
          handler.getArgs('setModulesDisabled')[1]);
      assertAutoRemovalMetrics(
          removedModuleIds, /*disabled=*/ false, /*expectedCount=*/ 1);
    });

    test(
        'ModulesAutoRemoval: No auto removal if module is not loaded',
        async () => {
          // Arrange.
          const removedModuleIds = ['calendarModuleId'];
          const existingModuleId = 'existingModuleId';
          const existingModuleDescriptor =
              new ModuleDescriptor(existingModuleId, initNullModule);

          // GetModulesIdNames returns all modules, including the removed ones.
          handler.setResultFor('getModulesIdNames', {
            data: [
              {id: existingModuleId, name: existingModuleId},
              {id: removedModuleIds[0], name: removedModuleIds[0]},
            ],
          });

          handler.setResultFor('getModulesEligibleForRemoval', {
            moduleIds: removedModuleIds,
          });

          const autoRemovalListener = setupAutoRemovalListener();

          // Act - Creates and loads the modules element. In this case, the
          // removed module is not loaded, so no auto removal should occur.
          const modulesElement = await createModulesElement(
              [
                {
                  descriptor: existingModuleDescriptor,
                  elements: [createElement()],
                },
              ],
              true, SAMPLE_SCREEN_WIDTH);

          // Assert.
          assertEquals(0, handler.getCallCount('setModulesDisabled'));
          assertEquals(null, autoRemovalListener.event);
          assertFalse(modulesElement.$.undoToast.open);
          assertAutoRemovalMetrics(
              removedModuleIds, /*disabled=*/ true, /*expectedCount=*/ 0);
        });

    test(
        'ModulesAutoRemoval: Module disabled if pending auto removal',
        async () => {
          // Arrange.
          const removedModuleId = 'removedModuleId';
          const removedModuleDescriptor =
              new ModuleDescriptor(removedModuleId, initNullModule);

          handler.setResultFor('getModulesIdNames', {
            data: [
              {id: removedModuleId, name: removedModuleId},
            ],
          });

          handler.setResultFor('getModulesEligibleForRemoval', {
            moduleIds: [removedModuleId],
          });

          // Act - Creates and loads the modules element, but puts it in the
          // pending auto removed state.
          const modulesElement = await createModulesElement(
              [
                {
                  descriptor: removedModuleDescriptor,
                  elements: [createElement()],
                },
              ],
              true, SAMPLE_SCREEN_WIDTH);

          // Assert.
          const instance = modulesElement.moduleInstances_[0];
          assertTrue(!!instance);
          let hiddenModule =
              modulesElement.shadowRoot.querySelector<ModuleWrapperElement>(
                  'ntp-module-wrapper[hidden]');
          assertTrue(!!hiddenModule);
          assertEquals(hiddenModule.module, instance);

          // Act - Trigger the callback with the module ID as disabled.
          callbackRouterRemote.setDisabledModules(false, [removedModuleId]);
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          // Assert.
          hiddenModule =
              modulesElement.shadowRoot.querySelector<ModuleWrapperElement>(
                  'ntp-module-wrapper[hidden]');
          assertTrue(!!hiddenModule);
          assertEquals(hiddenModule.module, instance);
        });
  });

  suite('DynamicLoading', () => {
    function getModulePromise(descriptor: ModuleDescriptor): Promise<Module> {
      const module: Module = {
        descriptor: descriptor,
        elements: [createElement()],
      } as Module;

      const modulePromise = new Promise<Module>((resolve, _) => {
        callbackRouterRemote.$.flushForTesting().then(() => {
          resolve(module);
        });
      });

      return modulePromise;
    }

    suite('Reloadable', () => {
      setup(() => {
        loadTimeData.overrideValues({
          modulesReloadable: true,
          waitToLoadModules: false,
        });

        handler.setPromiseResolveFor('getModulesOrder', {moduleIds: []});
      });

      test('loads module container with newly enabled module', async () => {
        // Arrange - Create modules element with no enabled modules.
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        handler.setResultFor('getModulesIdNames', {
          data: [
            {id: fooDescriptor.id, name: fooDescriptor.id},
          ],
        });
        const modulesElement = await createModulesElement(
            [], true, SAMPLE_SCREEN_WIDTH,
            /*disabledModuleIds=*/[fooDescriptor.id]);
        await microtasksFinished();
        let moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(0, moduleWrappers.length);

        // Mock required data for loading foo module.
        const fooModulePromise = getModulePromise(fooDescriptor);
        moduleRegistry.setResultFor('initializeModuleById', fooModulePromise);

        // Act - Remove foo module from disabled modules list and trigger a
        // reload operation.
        callbackRouterRemote.setDisabledModules(false, []);
        callbackRouterRemote.setModulesLoadable();
        await fooModulePromise;
        await microtasksFinished();

        moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(1, moduleWrappers.length);
        const fooModule = (moduleWrappers[0] as ModuleWrapperElement).module;
        assert(fooModule);
        assertEquals(fooDescriptor.id, fooModule.descriptor.id);
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedModulesCount'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 1));
      });

      test(
          'enabling module after container has loaded with some modules',
          async () => {
            // Arrange.
            loadTimeData.overrideValues({
              modulesReloadable: true,
              // Prevent initial module loading to ensure module enabling during
              // container load is tested.
              waitToLoadModules: true,
            });
            const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
            const barDescriptor = new ModuleDescriptor('bar', initNullModule);
            const bazDescriptor = new ModuleDescriptor('baz', initNullModule);
            // Initial state: foo and bar enabled, baz disabled.
            const enabledDescriptors = [fooDescriptor, barDescriptor];
            const modulesElement = await createModulesElementFromDescriptors(
                enabledDescriptors, /*instanceCount=*/ 1, [bazDescriptor]);
            callbackRouterRemote.setModulesLoadable();
            await microtasksFinished();

            const bazReloadPromise = getModulePromise(bazDescriptor);
            moduleRegistry.setResultFor(
                'initializeModuleById', bazReloadPromise);

            // Act - Enable baz by clearing the disabled modules list and
            // trigger a reload operation.
            callbackRouterRemote.setDisabledModules(false, []);
            callbackRouterRemote.setModulesLoadable();
            await bazReloadPromise;
            await microtasksFinished();

            // Assert.
            assert(modulesElement.shadowRoot);
            const moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                'ntp-module-wrapper');
            assertEquals(3, moduleWrappers.length);
          });

      test('reloads module container after initial load', async () => {
        // Arrange.
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        const barDescriptor = new ModuleDescriptor('bar', initNullModule);
        const bazDescriptor = new ModuleDescriptor('baz', initNullModule);
        // Initial state: foo enabled, bar and baz disabled.
        const enabledDescriptors = [fooDescriptor];
        const modulesElement = await createModulesElementFromDescriptors(
            enabledDescriptors, /*instanceCount=*/ 1,
            [barDescriptor, bazDescriptor]);
        // Ensure only foo module loaded.
        assert(modulesElement.shadowRoot);
        let moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(1, moduleWrappers.length);
        const fooModule = (moduleWrappers[0] as ModuleWrapperElement).module;
        assert(fooModule);
        assertEquals(fooDescriptor.id, fooModule.descriptor.id);
        assertEquals(1, metrics.count('NewTabPage.Modules.LoadedModulesCount'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.LoadedModulesCount', 1));
        assertEquals(0, metrics.count('NewTabPage.Modules.LoadedWith'));
        assertEquals(0, metrics.count('NewTabPage.Modules.ReloadedWith'));

        // Arrange - Prepare to load bar module.
        const barModulePromise = getModulePromise(barDescriptor);
        moduleRegistry.setResultFor('initializeModuleById', barModulePromise);
        // Set the modules order, without the foo module, to be verified later.
        handler.setPromiseResolveFor('getModulesOrder', {
          moduleIds: [barDescriptor.id, bazDescriptor.id],
        });

        // Act - Enable the bar module by removing it from the disabled modules
        // list and trigger a reload operation.
        callbackRouterRemote.setDisabledModules(false, [bazDescriptor.id]);
        callbackRouterRemote.setModulesLoadable();
        await barModulePromise;
        await microtasksFinished();

        // Assert.
        moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(2, moduleWrappers.length);
        // Ensure the 'foo' module loads last, as it was not included in the
        // module order returned by |getModulesOrder()|.
        let wrapperModule = (moduleWrappers[0] as ModuleWrapperElement).module;
        assert(wrapperModule);
        assertEquals(barDescriptor.id, wrapperModule.descriptor.id);
        wrapperModule = (moduleWrappers[1] as ModuleWrapperElement).module;
        assert(wrapperModule);
        assertEquals(fooDescriptor.id, wrapperModule.descriptor.id);
        assertEquals(1, metrics.count('NewTabPage.Modules.LoadedModulesCount'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedModulesCount'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 2));
        assertEquals(1, metrics.count('NewTabPage.Modules.ReloadedWith.foo'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedWith.foo', 'bar'));
        assertEquals(1, metrics.count('NewTabPage.Modules.ReloadedWith.bar'));
        assertEquals(
            1, metrics.count('NewTabPage.Modules.ReloadedWith.bar', 'foo'));
      });

      test(
          'does not reload container for a previously enabled module',
          async () => {
            // Arrange.
            const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
            const barDescriptor = new ModuleDescriptor('bar', initNullModule);
            // Initial state: foo enabled, bar disabled.
            const modulesElement = await createModulesElementFromDescriptors(
                /*enabledDescriptors=*/[fooDescriptor],
                /*instanceCount=*/ 1,
                /*disabledDescriptors=*/[barDescriptor]);
            // Ensure foo module shows.
            assert(modulesElement.shadowRoot);
            let moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                'ntp-module-wrapper');
            assertEquals(1, moduleWrappers.length);

            let fooModule = moduleWrappers[0] as ModuleWrapperElement;
            assertEquals(fooDescriptor.id, fooModule.module!.descriptor.id);
            assertNotStyle(fooModule, 'display', 'none');
            // Disable foo module.
            callbackRouterRemote.setDisabledModules(
                false, [barDescriptor.id, fooDescriptor.id]);
            await callbackRouterRemote.$.flushForTesting();
            assertStyle(fooModule, 'display', 'none');
            // Set result for `initializeModuleById` so that any reload attempt,
            // will initialize the bar module instead of foo.
            const barModulePromise = getModulePromise(barDescriptor);
            moduleRegistry.setResultFor(
                'initializeModuleById', barModulePromise);

            // Act - Remove foo module from disabled modules list.
            callbackRouterRemote.setDisabledModules(false, [barDescriptor.id]);
            await callbackRouterRemote.$.flushForTesting();

            // Assert - Foo module shows and bar module never loaded.
            moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                'ntp-module-wrapper');
            assertEquals(1, moduleWrappers.length);
            fooModule = moduleWrappers[0] as ModuleWrapperElement;
            assertEquals(fooDescriptor.id, fooModule.module!.descriptor.id);
            assertNotStyle(fooModule, 'display', 'none');
          });

      test('load occurs only once despite repeated requests', async () => {
        // Arrange.
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        const barDescriptor = new ModuleDescriptor('bar', initNullModule);
        // Initial state: foo enabled, bar and baz disabled.
        const modulesElement = await createModulesElementFromDescriptors(
            [fooDescriptor], /*instanceCount=*/ 1, [barDescriptor]);
        // Ensure only foo module loaded.
        assert(modulesElement.shadowRoot);
        let moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(1, moduleWrappers.length);
        let fooModule = (moduleWrappers[0] as ModuleWrapperElement).module;
        assert(fooModule);
        assertEquals(fooDescriptor.id, fooModule.descriptor.id);
        // Prepare to load bar module.
        const barModulePromise = getModulePromise(barDescriptor);
        moduleRegistry.setResultFor('initializeModuleById', barModulePromise);
        // Set the module order, to be verified later.
        handler.setPromiseResolveFor(
            'getModulesOrder',
            {moduleIds: [fooDescriptor.id, barDescriptor.id]});

        // Act - Clear the disabled modules list multiple times.
        callbackRouterRemote.setDisabledModules(false, []);
        callbackRouterRemote.setDisabledModules(false, []);
        callbackRouterRemote.setDisabledModules(false, []);
        callbackRouterRemote.setModulesLoadable();
        await barModulePromise;
        await microtasksFinished();

        // Assert - Ensure only one instance of the bar module populated.
        moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(2, moduleWrappers.length);
        fooModule = (moduleWrappers[0] as ModuleWrapperElement).module;
        assert(fooModule);
        assertEquals(fooDescriptor.id, fooModule.descriptor.id);
        const barModule = (moduleWrappers[1] as ModuleWrapperElement).module;
        assert(barModule);
        assertEquals(barDescriptor.id, barModule.descriptor.id);
      });

      test(
          'modules not in `getModulesIdNames()` data are not loaded',
          async () => {
            // Arrange.
            const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
            const barDescriptor = new ModuleDescriptor('bar', initNullModule);
            handler.setResultFor('getModulesIdNames', {
              data: [
                {id: fooDescriptor.id, name: fooDescriptor.id},
              ],
            });
            const modulesElement = await createModulesElement(
                [{
                  descriptor: fooDescriptor,
                  elements: [createElement()],
                }],
                true, SAMPLE_SCREEN_WIDTH,
                /*disabledModuleIds=*/[barDescriptor.id]);
            await microtasksFinished();
            const barReloadPromise = getModulePromise(barDescriptor);
            moduleRegistry.setResultFor(
                'initializeModuleById', barReloadPromise);

            // Act - Enable the bar module by removing it from the disabled
            // modules list.
            callbackRouterRemote.setDisabledModules(false, []);
            await barReloadPromise;
            await microtasksFinished();

            // Assert - Foo module shows and bar module never loaded.
            const moduleWrappers = modulesElement.shadowRoot.querySelectorAll(
                'ntp-module-wrapper');
            assertEquals(1, moduleWrappers.length);
            const fooModule = moduleWrappers[0] as ModuleWrapperElement;
            assertEquals(fooDescriptor.id, fooModule.module!.descriptor.id);
          });
    });

    suite('Deferrable', () => {
      [true, false].forEach((waitToLoadModules: boolean) => {
        test(`waits to load modules ${waitToLoadModules}`, async () => {
          // Arrange.
          loadTimeData.overrideValues({
            waitToLoadModules: waitToLoadModules,
          });
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);

          // Act.
          const modulesElement = await createModulesElementFromDescriptors(
              /*enabledDescriptors=*/[fooDescriptor]);
          await microtasksFinished();

          // Assert.
          assert(modulesElement.shadowRoot);
          const moduleWrappers =
              modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
          if (waitToLoadModules) {
            assertEquals(0, moduleWrappers.length);
          } else {
            assertEquals(1, moduleWrappers.length);
            const fooModule = moduleWrappers[0] as ModuleWrapperElement;
            assertEquals(fooDescriptor.id, fooModule.module!.descriptor.id);
            assertNotStyle(fooModule, 'display', 'none');
          }
        });
      });

      test('loads modules if modules set loadable', async () => {
        // Arrange.
        loadTimeData.overrideValues({
          waitToLoadModules: true,
        });
        const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
        const modulesElement = await createModulesElementFromDescriptors(
            /*enabledDescriptors=*/[fooDescriptor]);
        await microtasksFinished();
        assert(modulesElement.shadowRoot);
        let moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(0, moduleWrappers.length);

        // Act.
        callbackRouterRemote.setModulesLoadable();
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        // Assert.
        moduleWrappers =
            modulesElement.shadowRoot.querySelectorAll('ntp-module-wrapper');
        assertEquals(1, moduleWrappers.length);
        const fooModule = moduleWrappers[0] as ModuleWrapperElement;
        assertEquals(fooDescriptor.id, fooModule.module!.descriptor.id);
        assertNotStyle(fooModule, 'display', 'none');
      });
    });
  });

  suite('WidgetPlatform', () => {
    setup(() => {
      loadTimeData.overrideValues({
        widgetPlatformEnabled: true,
        waitToLoadModules: false,
        modulesReloadable: false,
      });
      // TODO(crbug.com/592754522): Stub ariaNotify() so force-accessibility
      // Linux builds (ATK < 2.50) do not hit a DCHECK in AXTree when layout
      // changes occur between announcements.
      getAnnouncerInstance().$.messages.ariaNotify = () => {};
    });

    async function createWidgetPlatformModulesElement(
        enabledDescriptors: ModuleDescriptor[],
        disabledDescriptors: ModuleDescriptor[] = []): Promise<ModulesElement> {
      handler.setResultFor('getModulesIdNames', {
        data: [...enabledDescriptors, ...disabledDescriptors],
      });
      moduleRegistry.setResultFor(
          'initializeWidgetPlatformModules',
          enabledDescriptors.map(descriptor => {
            return {
              descriptor,
              elements: [createElement()],
            };
          }));

      const modulesElement = document.createElement('ntp-modules');
      document.body.style.width = `${SAMPLE_SCREEN_WIDTH}px`;
      document.body.appendChild(modulesElement);
      widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
        activePresetId: 'productivity',
        layout: [
          ...enabledDescriptors.map(d => {
            return {
              moduleId: d.id,
              size: {colSpan: 1, rowSpan: 1},
              enabled: true,
            };
          }),
          ...disabledDescriptors.map(d => {
            return {
              moduleId: d.id,
              size: {colSpan: 1, rowSpan: 1},
              enabled: false,
            };
          }),
        ],
        previewing: false,
        browseWidgetsDismissed: false,
      });
      await widgetPlatformCallbackRouterRemote.$.flushForTesting();
      await moduleRegistry.whenCalled('initializeWidgetPlatformModules');
      await microtasksFinished();
      return modulesElement;
    }

    test('renders default container when flag is disabled', async () => {
      // Arrange.
      loadTimeData.overrideValues({
        widgetPlatformEnabled: false,
      });
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      const barDescriptor = new ModuleDescriptor('bar', initNullModule);

      // Act.
      const modulesElement =
          await createModulesElementFromDescriptors(
              /*enabledDescriptors=*/[fooDescriptor, barDescriptor]) as
          ModulesElement;
      await microtasksFinished();

      // Assert.
      assertEquals(
          0, widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
      const container = modulesElement.shadowRoot.querySelector('#container');
      assertTrue(!!container);
      assertFalse(
          !!modulesElement.shadowRoot.querySelector('ntp-widget-platform'));
      assertEquals(2, container.querySelectorAll('ntp-module-wrapper').length);
    });

    test(
        'swaps container for ntp-widget-platform when flag is enabled',
        async () => {
          // Arrange.
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);

          // Act.
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor, barDescriptor]);

          // Assert.
          assertFalse(!!modulesElement.shadowRoot.querySelector('#container'));
          const grid =
              modulesElement.shadowRoot.querySelector('ntp-widget-platform');
          assertTrue(!!grid);
          assertEquals(2, grid.moduleInstances.length);
          const items = Array.from(
              grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'));
          assertDeepEquals(
              ['foo', 'bar'], items.map(item => item.dataset['moduleId']));
        });

    test(
        'hides ntp-widget-platform when no widget is shown and nothing is ' +
            'slotted',
        async () => {
          const modulesElement = await createWidgetPlatformModulesElement([]);
          const widgetPlatform =
              modulesElement.shadowRoot.querySelector<HTMLElement>(
                  'ntp-widget-platform');
          assertTrue(!!widgetPlatform);
          assertFalse(modulesElement.modulesShownToUser);
          assertStyle(widgetPlatform, 'display', 'none');

          const slotted = createElement();
          modulesElement.appendChild(slotted);
          await microtasksFinished();
          assertNotStyle(widgetPlatform, 'display', 'none');

          slotted.remove();
          await microtasksFinished();
          assertStyle(widgetPlatform, 'display', 'none');
        });

    test(
        'keeps the undo toast visible after the last widget is dismissed',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const modulesElement =
              await createWidgetPlatformModulesElement([fooDescriptor]);
          const widgetPlatform =
              modulesElement.shadowRoot.querySelector<HTMLElement>(
                  'ntp-widget-platform');
          assertTrue(!!widgetPlatform);
          assertTrue(modulesElement.modulesShownToUser);
          assertNotStyle(widgetPlatform, 'display', 'none');

          const wrapper =
              widgetPlatform.shadowRoot!.querySelector('ntp-module-wrapper');
          assertTrue(!!wrapper);
          wrapper.fire('dismiss-module-instance', {
            message: 'Foo',
            restoreCallback: () => {},
          });
          await microtasksFinished();

          assertFalse(modulesElement.modulesShownToUser);
          assertStyle(widgetPlatform, 'display', 'none');
          assertTrue(modulesElement.$.undoToast.open);
          assertTrue(isVisible(modulesElement.$.undoToast));

          const undoButton =
              modulesElement.shadowRoot.querySelector<HTMLElement>(
                  '#undoButton');
          assertTrue(!!undoButton);
          undoButton.click();
          await microtasksFinished();

          assertTrue(modulesElement.modulesShownToUser);
          assertNotStyle(widgetPlatform, 'display', 'none');
        });

    test('disables module through ntp-widget-platform', async () => {
      // Arrange.
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      const modulesElement = await createWidgetPlatformModulesElement(
          /*enabledDescriptors=*/[fooDescriptor]);
      const grid =
          modulesElement.shadowRoot.querySelector('ntp-widget-platform');
      assertTrue(!!grid);
      const wrapper = grid.shadowRoot.querySelector('ntp-module-wrapper');
      assertTrue(!!wrapper);

      // Act.
      wrapper.module!.element.dispatchEvent(new CustomEvent('disable-module', {
        bubbles: true,
        composed: true,
        detail: {message: 'Foo'},
      }));

      // Assert.
      assertDeepEquals(
          [['foo'], /*disabled=*/ true, /*is_user_action=*/ true],
          handler.getArgs('setModulesDisabled')[0]);
    });

    test('reorders moduleInstances on widget-order-changed', async () => {
      // Arrange.
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      const barDescriptor = new ModuleDescriptor('bar', initNullModule);
      const modulesElement = await createWidgetPlatformModulesElement(
          /*enabledDescriptors=*/[fooDescriptor, barDescriptor]);
      const grid =
          modulesElement.shadowRoot.querySelector('ntp-widget-platform');
      assertTrue(!!grid);

      // Act: move `bar` before `foo`.
      grid.fire(
          'widget-order-changed',
          {moduleIds: ['bar', 'foo'], movedModuleId: 'bar'});
      await microtasksFinished();

      // Assert.
      assertDeepEquals(
          ['bar', 'foo'],
          grid.moduleInstances.map(instance => instance.descriptor.id));
      let items = Array.from(
          grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'));
      assertDeepEquals(
          ['bar', 'foo'], items.map(item => item.dataset['moduleId']));
      assertEquals(1, widgetPlatformHandler.getCallCount('setWidgetPosition'));
      assertDeepEquals(
          ['bar', 'foo'],
          widgetPlatformHandler.getArgs('setWidgetPosition')[0]);

      // Act: move `bar` to the end (`insertBeforeModuleId` should be null).
      grid.fire(
          'widget-order-changed',
          {moduleIds: ['foo', 'bar'], movedModuleId: 'bar'});
      await microtasksFinished();

      // Assert.
      items = Array.from(
          grid.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'));
      assertDeepEquals(
          ['foo', 'bar'], items.map(item => item.dataset['moduleId']));
      assertEquals(2, widgetPlatformHandler.getCallCount('setWidgetPosition'));
      assertDeepEquals(
          ['bar', null], widgetPlatformHandler.getArgs('setWidgetPosition')[1]);
    });

    test('persists widget size on widget-resize-committed', async () => {
      // Arrange.
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      const modulesElement = await createWidgetPlatformModulesElement(
          /*enabledDescriptors=*/[fooDescriptor]);
      const grid =
          modulesElement.shadowRoot.querySelector('ntp-widget-platform');
      assertTrue(!!grid);
      const wrapper = grid.shadowRoot.querySelector('ntp-module-wrapper');
      assertTrue(!!wrapper);

      // Act.
      wrapper.fire('widget-resize-committed', {colSpan: 2, rowSpan: 3});
      await microtasksFinished();

      // Assert.
      assertEquals(1, widgetPlatformHandler.getCallCount('setWidgetSize'));
      assertDeepEquals(
          ['foo', {colSpan: 2, rowSpan: 3}],
          widgetPlatformHandler.getArgs('setWidgetSize')[0]);
    });

    test(
        'persists widget size when resized from module header menu',
        async () => {
          // Arrange.
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor]);
          const grid =
              modulesElement.shadowRoot.querySelector('ntp-widget-platform');
          assertTrue(!!grid);
          const wrapper = grid.shadowRoot.querySelector('ntp-module-wrapper');
          assertTrue(!!wrapper);

          const header = document.createElement('ntp-module-header');
          header.headerText = 'Foo';
          wrapper.module!.element.appendChild(header);
          await microtasksFinished();

          // Act.
          header.$.menuButton.click();
          await microtasksFinished();
          const button2x2 = header.shadowRoot.querySelector<HTMLButtonElement>(
              'button.size-option[data-col-span="2"][data-row-span="2"]');
          assertTrue(!!button2x2);
          button2x2.click();
          await microtasksFinished();

          // Assert.
          assertEquals(2, wrapper.colSpan);
          assertEquals(2, wrapper.rowSpan);
          assertEquals(1, widgetPlatformHandler.getCallCount('setWidgetSize'));
          assertDeepEquals(
              ['foo', {colSpan: 2, rowSpan: 2}],
              widgetPlatformHandler.getArgs('setWidgetSize')[0]);
        });

    test(
        'loads enabled modules in widgetPlatformState layout order without ' +
            'legacy pref RPCs',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          const bazDescriptor = new ModuleDescriptor('baz', initNullModule);
          handler.setResultFor('getModulesIdNames', {
            data: [fooDescriptor, barDescriptor, bazDescriptor],
          });
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', [
            {descriptor: barDescriptor, elements: [createElement()]},
            {descriptor: fooDescriptor, elements: [createElement()]},
          ]);

          const modulesElement = document.createElement('ntp-modules');
          document.body.style.width = `${SAMPLE_SCREEN_WIDTH}px`;
          document.body.appendChild(modulesElement);
          assertEquals(
              1,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'bar', size: {colSpan: 1, rowSpan: 1}, enabled: true},
              {moduleId: 'baz', size: {colSpan: 1, rowSpan: 1}, enabled: false},
              {moduleId: 'foo', size: {colSpan: 2, rowSpan: 1}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await moduleRegistry.whenCalled('initializeWidgetPlatformModules');
          await microtasksFinished();

          assertEquals(0, handler.getCallCount('updateDisabledModules'));
          assertEquals(0, handler.getCallCount('getModulesOrder'));
          assertEquals(0, handler.getCallCount('getModulesEligibleForRemoval'));
          assertEquals(
              1,
              moduleRegistry.getCallCount('initializeWidgetPlatformModules'));

          const grid =
              modulesElement.shadowRoot.querySelector('ntp-widget-platform');
          assertTrue(!!grid);
          const wrappers =
              Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
                  'ntp-module-wrapper'));
          assertEquals(2, wrappers.length);
          assertEquals('bar', wrappers[0]!.module!.descriptor.id);
          assertEquals(1, wrappers[0]!.colSpan);
          assertEquals(1, wrappers[0]!.rowSpan);
          assertEquals('foo', wrappers[1]!.module!.descriptor.id);
          assertEquals(2, wrappers[1]!.colSpan);
          assertEquals(1, wrappers[1]!.rowSpan);
          assertTrue(modulesElement.modulesShownToUser);
          assertEquals(
              1,
              metrics.count('NewTabPage.Modules.EnabledOnNTPLoad.bar', true));
          assertEquals(
              1,
              metrics.count('NewTabPage.Modules.EnabledOnNTPLoad.foo', true));
          assertEquals(
              1,
              metrics.count('NewTabPage.Modules.EnabledOnNTPLoad.baz', false));
        });

    test(
        'reacts to widgetPlatformState updates for hiding and reordering',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor, barDescriptor]);

          const grid =
              modulesElement.shadowRoot.querySelector('ntp-widget-platform');
          assertTrue(!!grid);

          // Disable `foo` via updated state.
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'foo', size: {colSpan: 1, rowSpan: 1}, enabled: false},
              {moduleId: 'bar', size: {colSpan: 1, rowSpan: 1}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          let wrappers =
              Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
                  'ntp-module-wrapper'));
          assertDeepEquals(['bar'], wrappers.map(w => w.module!.descriptor.id));

          // Re-enable `foo` moved to the end with an updated span.
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'bar', size: {colSpan: 1, rowSpan: 1}, enabled: true},
              {moduleId: 'foo', size: {colSpan: 2, rowSpan: 3}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          wrappers =
              Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
                  'ntp-module-wrapper'));
          assertDeepEquals(
              ['bar', 'foo'], wrappers.map(w => w.module!.descriptor.id));
          assertEquals(2, wrappers[1]!.colSpan);
          assertEquals(3, wrappers[1]!.rowSpan);

          // Live span-only update preserves wrapper identity and updates spans.
          const fooWrapper = wrappers[1]!;
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'bar', size: {colSpan: 1, rowSpan: 1}, enabled: true},
              {moduleId: 'foo', size: {colSpan: 3, rowSpan: 1}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          wrappers =
              Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
                  'ntp-module-wrapper'));
          assertEquals(fooWrapper, wrappers[1]);
          assertEquals(3, wrappers[1]!.colSpan);
          assertEquals(1, wrappers[1]!.rowSpan);

          // Switching to an empty preset (`classic`) hides all modules.
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'classic',
            layout: [],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          wrappers =
              Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
                  'ntp-module-wrapper'));
          assertEquals(0, wrappers.length);
          assertFalse(modulesElement.modulesShownToUser);
        });

    async function pushWidgetPlatformState(
        layout: Array<{
          moduleId: string,
          size?: {colSpan: number, rowSpan: number}, enabled: boolean,
        }>,
        options: {
          activePresetId?: string,
          previewing?: boolean,
          browseWidgetsDismissed?: boolean,
        } = {}) {
      widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
        activePresetId: options.activePresetId ?? 'productivity',
        layout: layout.map(item => {
          return {
            moduleId: item.moduleId,
            size: item.size ?? {colSpan: 1, rowSpan: 1},
            enabled: item.enabled,
          };
        }),
        previewing: options.previewing ?? false,
        browseWidgetsDismissed: options.browseWidgetsDismissed ?? false,
      });
      await widgetPlatformCallbackRouterRemote.$.flushForTesting();
      await microtasksFinished();
    }

    function getWidgetWrappers(modulesElement: ModulesElement):
        ModuleWrapperElement[] {
      const grid =
          modulesElement.shadowRoot.querySelector('ntp-widget-platform');
      assertTrue(!!grid);
      return Array.from(grid.shadowRoot.querySelectorAll<ModuleWrapperElement>(
          'ntp-module-wrapper'));
    }

    test(
        'dynamically loads module enabled after initial load with layout ' +
            'order and spans',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor],
              /*disabledDescriptors=*/[barDescriptor]);

          assertEquals(1, handler.getCallCount('onModulesLoadedWithData'));
          assertDeepEquals(
              ['foo'], handler.getArgs('onModulesLoadedWithData')[0]);

          moduleRegistry.setResultMapperFor(
              'initializeModuleById', (id: string) => {
                assertEquals('bar', id);
                return Promise.resolve({
                  descriptor: barDescriptor,
                  elements: [createElement()],
                });
              });

          await pushWidgetPlatformState([
            {moduleId: 'bar', size: {colSpan: 2, rowSpan: 2}, enabled: true},
            {moduleId: 'foo', enabled: true},
          ]);

          assertEquals(1, moduleRegistry.getCallCount('initializeModuleById'));
          const wrappers = getWidgetWrappers(modulesElement);
          assertDeepEquals(
              ['bar', 'foo'], wrappers.map(w => w.module!.descriptor.id));
          assertEquals(2, wrappers[0]!.colSpan);
          assertEquals(2, wrappers[0]!.rowSpan);
          assertEquals(1, wrappers[1]!.colSpan);
          assertEquals(1, wrappers[1]!.rowSpan);
          assertEquals(2, handler.getCallCount('onModulesLoadedWithData'));
          assertDeepEquals(
              ['bar'], handler.getArgs('onModulesLoadedWithData')[1]);
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 2));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.bar', 'foo'));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.foo', 'bar'));
        });

    test(
        'loads multiple modules in parallel on preset switch and commits as ' +
            'a single batch',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          handler.setResultFor('getModulesIdNames', {
            data: [fooDescriptor, barDescriptor],
          });
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', []);

          const modulesElement = document.createElement('ntp-modules');
          document.body.style.width = `${SAMPLE_SCREEN_WIDTH}px`;
          document.body.appendChild(modulesElement);
          await pushWidgetPlatformState([], {activePresetId: 'classic'});
          await moduleRegistry.whenCalled('initializeWidgetPlatformModules');
          await microtasksFinished();

          assertFalse(modulesElement.modulesShownToUser);
          assertEquals(0, handler.getCallCount('onModulesLoadedWithData'));

          const fooResolver = new PromiseResolver<Module|null>();
          const barResolver = new PromiseResolver<Module|null>();
          moduleRegistry.setResultMapperFor(
              'initializeModuleById', (id: string) => {
                if (id === 'foo') {
                  return fooResolver.promise;
                }
                if (id === 'bar') {
                  return barResolver.promise;
                }
                return Promise.resolve(null);
              });

          await pushWidgetPlatformState(
              [
                {
                  moduleId: 'bar',
                  size: {colSpan: 2, rowSpan: 1},
                  enabled: true,
                },
                {
                  moduleId: 'foo',
                  size: {colSpan: 1, rowSpan: 2},
                  enabled: true,
                },
              ],
              {previewing: true});

          // Both initializations start in parallel before either resolves.
          assertEquals(2, moduleRegistry.getCallCount('initializeModuleById'));
          assertDeepEquals(
              ['bar', 'foo'],
              moduleRegistry.getArgs('initializeModuleById').map(a => a[0]));
          assertEquals(0, getWidgetWrappers(modulesElement).length);
          assertFalse(modulesElement.modulesShownToUser);

          // Resolving only the first module does not insert yet.
          fooResolver.resolve({
            descriptor: fooDescriptor,
            elements: [createElement()],
          });
          await microtasksFinished();
          assertEquals(0, getWidgetWrappers(modulesElement).length);
          assertFalse(modulesElement.modulesShownToUser);
          assertEquals(0, handler.getCallCount('onModulesLoadedWithData'));

          // Resolving the second commits the batch in layout order.
          barResolver.resolve({
            descriptor: barDescriptor,
            elements: [createElement()],
          });
          await microtasksFinished();

          const wrappers = getWidgetWrappers(modulesElement);
          assertDeepEquals(
              ['bar', 'foo'], wrappers.map(w => w.module!.descriptor.id));
          assertEquals(2, wrappers[0]!.colSpan);
          assertEquals(1, wrappers[0]!.rowSpan);
          assertEquals(1, wrappers[1]!.colSpan);
          assertEquals(2, wrappers[1]!.rowSpan);
          assertTrue(modulesElement.modulesShownToUser);
          assertEquals(1, handler.getCallCount('onModulesLoadedWithData'));
          assertDeepEquals(
              ['bar', 'foo'], handler.getArgs('onModulesLoadedWithData')[0]);
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 2));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.bar', 'foo'));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.foo', 'bar'));
        });

    test(
        'reload metrics count only visible modules and exclude disabled ones',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          const bazDescriptor = new ModuleDescriptor('baz', initNullModule);
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor, barDescriptor],
              /*disabledDescriptors=*/[bazDescriptor]);

          moduleRegistry.setResultMapperFor(
              'initializeModuleById', (id: string) => {
                assertEquals('baz', id);
                return Promise.resolve({
                  descriptor: bazDescriptor,
                  elements: [createElement()],
                });
              });

          // Disable `foo` while enabling `baz`.
          await pushWidgetPlatformState([
            {moduleId: 'foo', enabled: false},
            {moduleId: 'bar', enabled: true},
            {moduleId: 'baz', enabled: true},
          ]);

          assertDeepEquals(
              ['bar', 'baz'],
              getWidgetWrappers(modulesElement)
                  .map(w => w.module!.descriptor.id));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 2));
          assertEquals(
              0, metrics.count('NewTabPage.Modules.ReloadedModulesCount', 3));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.bar', 'baz'));
          assertEquals(
              1, metrics.count('NewTabPage.Modules.ReloadedWith.baz', 'bar'));
          assertEquals(
              0, metrics.count('NewTabPage.Modules.ReloadedWith.bar', 'foo'));
          assertEquals(
              0, metrics.count('NewTabPage.Modules.ReloadedWith.baz', 'foo'));
          assertEquals(0, metrics.count('NewTabPage.Modules.ReloadedWith.foo'));
        });

    test(
        'aborts cleanly if disconnected while dynamic load is in flight',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const barDescriptor = new ModuleDescriptor('bar', initNullModule);
          const modulesElement = await createWidgetPlatformModulesElement(
              /*enabledDescriptors=*/[fooDescriptor],
              /*disabledDescriptors=*/[barDescriptor]);

          assertEquals(1, handler.getCallCount('onModulesLoadedWithData'));

          const barResolver = new PromiseResolver<Module|null>();
          moduleRegistry.setResultMapperFor(
              'initializeModuleById', () => barResolver.promise);

          await pushWidgetPlatformState([
            {moduleId: 'foo', enabled: true},
            {moduleId: 'bar', enabled: true},
          ]);
          assertEquals(1, moduleRegistry.getCallCount('initializeModuleById'));

          modulesElement.remove();
          barResolver.resolve({
            descriptor: barDescriptor,
            elements: [createElement()],
          });
          await microtasksFinished();

          assertEquals(1, handler.getCallCount('onModulesLoadedWithData'));
          assertEquals(
              0, metrics.count('NewTabPage.Modules.ReloadedModulesCount'));
          assertEquals(0, metrics.count('NewTabPage.Modules.ReloadedWith.bar'));
        });
  });

  suite('TrailingSlot', () => {
    setup(() => {
      loadTimeData.overrideValues({
        waitToLoadModules: false,
        widgetPlatformEnabled: true,
      });
    });

    test(
        'slotted element forwards into ntp-widget-platform at wide width ' +
            'when no modules are shown',
        async () => {
          handler.setResultFor('getModulesIdNames', {data: []});
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', []);
          const modulesElement = document.createElement('ntp-modules');
          modulesElement.style.display = 'block';
          modulesElement.style.width = '916px';
          document.body.style.width = `${SAMPLE_SCREEN_WIDTH}px`;
          document.body.appendChild(modulesElement);
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'classic',
            layout: [],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await moduleRegistry.whenCalled('initializeWidgetPlatformModules');
          await microtasksFinished();

          const slotted = createElement();
          modulesElement.appendChild(slotted);
          await microtasksFinished();

          assertFalse(modulesElement.modulesShownToUser);
          assertEquals(WIDE_WIDTH.name, slotted.getAttribute('format'));
          assertEquals('span 3', slotted.style.gridColumn);
          assertEquals(916, slotted.clientWidth);
        });

    test(
        'slotted element shares row with one module and removing it leaves ' +
            'module unchanged',
        async () => {
          const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
          const moduleElement = createElement();
          handler.setResultFor('getModulesIdNames', {
            data: [{id: fooDescriptor.id, name: fooDescriptor.id}],
          });
          moduleRegistry.setResultFor('initializeWidgetPlatformModules', [
            {descriptor: fooDescriptor, elements: [moduleElement]},
          ]);
          const modulesElement = document.createElement('ntp-modules');
          document.body.style.width = `${SAMPLE_SCREEN_WIDTH}px`;
          document.body.appendChild(modulesElement);
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'foo', size: {colSpan: 1, rowSpan: 1}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          await widgetPlatformCallbackRouterRemote.$.flushForTesting();
          await moduleRegistry.whenCalled('initializeWidgetPlatformModules');
          await microtasksFinished();

          const slotted = createElement();
          modulesElement.appendChild(slotted);
          await microtasksFinished();

          // SAMPLE_SCREEN_WIDTH (1080) - 96 = 984 -> breakpointCols = 3.
          // 1 module takes 1 track (312px) and the slotted element takes 1
          // more track (312px) in the same row.
          assertTrue(modulesElement.modulesShownToUser);
          assertEquals(NARROW_WIDTH.name, moduleElement.getAttribute('format'));
          assertEquals(NARROW_WIDTH.value, moduleElement.clientWidth);
          assertEquals(NARROW_WIDTH.name, slotted.getAttribute('format'));
          assertEquals('', slotted.style.gridColumn);
          assertEquals(NARROW_WIDTH.value, slotted.clientWidth);

          slotted.remove();
          await microtasksFinished();

          assertFalse(slotted.isConnected);
          assertEquals(NARROW_WIDTH.name, moduleElement.getAttribute('format'));
          assertEquals(NARROW_WIDTH.value, moduleElement.clientWidth);
        });

    test(
        'does not render trailing slot when widgetPlatformEnabled is false',
        async () => {
          loadTimeData.overrideValues({
            widgetPlatformEnabled: false,
          });
          handler.setResultFor('getModulesIdNames', {data: []});
          const modulesElement =
              await createModulesElement([], true, SAMPLE_SCREEN_WIDTH);

          assertTrue(!!modulesElement.shadowRoot.querySelector('#container'));
          assertFalse(
              !!modulesElement.shadowRoot.querySelector('#trailingSlot'));
        });
  });
});
