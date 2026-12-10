// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {ModuleDescriptor, ModuleRegistry, WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import {newTabPageProxyFactory, PageHandlerRemote, WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import type {ModuleIdName, PageRemote, WidgetPlatformPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';

import {createElement, initNullModule, installMock} from '../test_support.js';

suite('NewTabPageModulesModuleRegistryTest', () => {
  let windowProxy: TestMock<WindowProxy>;
  let handler: TestMock<PageHandlerRemote>;
  let callbackRouterRemote: PageRemote;
  let metrics: MetricsTracker;

  setup(() => {
    metrics = fakeMetricsPrivate();
    windowProxy = installMock(WindowProxy);
    handler = installMock(PageHandlerRemote, (mock: PageHandlerRemote) => {
      const {instance, remote} = newTabPageProxyFactory.createForTest(mock);
      newTabPageProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
  });

  test('multi instance', async () => {
    const fooElements = [createElement(), createElement()];
    const barElement = createElement();
    const descriptors = [
      new ModuleDescriptor('foo', () => Promise.resolve(fooElements)),
      new ModuleDescriptor('bar', () => Promise.resolve(barElement)),
      new ModuleDescriptor('baz', initNullModule),
    ];

    handler.setPromiseResolveFor('getModulesIdNames', {
      data: descriptors.map(d => ({id: d.id, name: d.id} as ModuleIdName)),
    });
    handler.setPromiseResolveFor('getModulesOrder', {
      moduleIds: [],
    });

    const moduleRegistry = new ModuleRegistry(descriptors);
    const modulesPromise = moduleRegistry.initializeModules(0);
    callbackRouterRemote.setDisabledModules(false, []);

    const modules = await modulesPromise;
    assertEquals(2, modules.length);
    assertEquals('foo', modules[0]!.descriptor.id);
    assertEquals(2, modules[0]!.elements.length);
    assertEquals('bar', modules[1]!.descriptor.id);
    assertEquals(1, modules[1]!.elements.length);
  });

  test('instantiates non-reordered modules', async () => {
    // Arrange.
    const fooModule = createElement();
    const bazModule = createElement();
    const bazModuleResolver: PromiseResolver<HTMLElement> =
        new PromiseResolver();
    const descriptors = [
      new ModuleDescriptor('foo', () => Promise.resolve(fooModule)),
      new ModuleDescriptor('bar', initNullModule),
      new ModuleDescriptor('baz', () => bazModuleResolver.promise),
      new ModuleDescriptor('buz', () => Promise.resolve(fooModule)),
    ];
    windowProxy.setResultFor('now', 5.0);
    handler.setPromiseResolveFor('getModulesIdNames', {
      data: descriptors.map(d => ({id: d.id, name: d.id} as ModuleIdName)),
    });
    handler.setPromiseResolveFor('getModulesOrder', {
      moduleIds: [],
    });

    // Act.
    const moduleRegistry = new ModuleRegistry(descriptors);
    const modulesPromise = moduleRegistry.initializeModules(0);
    callbackRouterRemote.setDisabledModules(false, ['buz']);
    // Deliver setDisabledModules so foo finishes loading at t=5 before
    // moving time forward.
    await callbackRouterRemote.$.flushForTesting();
    // Move time forward to test metrics.
    windowProxy.setResultFor('now', 123.0);
    // Delayed promise resolution to test async module instantiation.
    bazModuleResolver.resolve(bazModule);
    const modules = await modulesPromise;

    // Assert.
    assertEquals(1, handler.getCallCount('updateDisabledModules'));
    assertEquals(2, modules.length);
    assertEquals('foo', modules[0]!.descriptor.id);
    assertDeepEquals(fooModule, modules[0]!.elements[0]);
    assertEquals('baz', modules[1]!.descriptor.id);
    assertDeepEquals(bazModule, modules[1]!.elements[0]);
    assertEquals(2, metrics.count('NewTabPage.Modules.Loaded'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded', 5));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded', 123));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded.foo'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded.foo', 5));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded.baz'));
    assertEquals(1, metrics.count('NewTabPage.Modules.Loaded.baz', 123));
    assertEquals(2, metrics.count('NewTabPage.Modules.LoadDuration'));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration', 0));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration', 118));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration.foo'));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration.foo', 0));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration.baz'));
    assertEquals(1, metrics.count('NewTabPage.Modules.LoadDuration.baz', 118));
  });

  test('does not initialize module without id and name', async () => {
    // Arrange.
    const fooElement = createElement();
    const barElement = createElement();
    const fooDescriptor =
        new ModuleDescriptor('foo', () => Promise.resolve(fooElement));
    const barDescriptor =
        new ModuleDescriptor('bar', () => Promise.resolve(barElement));
    handler.setPromiseResolveFor('getModulesOrder', {
      moduleIds: [],
    });
    // Only return barDescriptor when `getModulesIdNames` is called.
    handler.setPromiseResolveFor('getModulesIdNames', {
      data: [{id: barDescriptor.id, name: barDescriptor.id} as ModuleIdName],
    });

    // Act - Attempt to initialize both foo and bar modules.
    const moduleRegistry = new ModuleRegistry([fooDescriptor, barDescriptor]);
    const modulesPromise = moduleRegistry.initializeModules(0);
    callbackRouterRemote.setDisabledModules(false, []);

    // Arrange - Ensure only bar module loads since foo was not part of result
    // for `getModulesIdNames`.
    const modules = await modulesPromise;
    assertEquals(1, modules.length);
    assertEquals('bar', modules[0]!.descriptor.id);
    assertDeepEquals(barElement, modules[0]!.elements[0]);
  });

  suite('initializes module by id', () => {
    test(
        'returns module if valid descriptor and instantiated element',
        async () => {
          // Arrange.
          const fooModule = createElement();
          const fooDescriptor =
              new ModuleDescriptor('foo', () => Promise.resolve(fooModule));
          const moduleRegistry = new ModuleRegistry([fooDescriptor]);

          // Act.
          const modulesPromise =
              moduleRegistry.initializeModuleById(fooDescriptor.id, 0);

          // Assert.
          const module = await modulesPromise;
          assertTrue(!!module);
          assertEquals('foo', module.descriptor.id);
          assertDeepEquals(fooModule, module.elements[0]);
        });

    test('returns null if missing descriptor', async () => {
      // Arrange.
      const fooModule = createElement();
      const fooDescriptor =
          new ModuleDescriptor('foo', () => Promise.resolve(fooModule));
      const moduleRegistry = new ModuleRegistry([fooDescriptor]);

      // Act.
      const barDescriptor = new ModuleDescriptor('bar', initNullModule);
      const modulesPromise =
          moduleRegistry.initializeModuleById(barDescriptor.id, 0);

      // Assert.
      const module = await modulesPromise;
      assertFalse(!!module);
    });

    test('returns null if uninstantiated element', async () => {
      // Arrange.
      const fooDescriptor = new ModuleDescriptor('foo', initNullModule);
      const moduleRegistry = new ModuleRegistry([fooDescriptor]);

      // Act.
      const modulesPromise =
          moduleRegistry.initializeModuleById(fooDescriptor.id, 0);

      // Assert.
      const module = await modulesPromise;
      assertFalse(!!module);
    });
  });

  suite('reorder', () => {
    test(
        'instantiates reordered modules without disabled modules', async () => {
          // Arrange.
          const fooModule = createElement();
          const barModule = createElement();
          const bazModule = createElement();
          const descriptors = [
            new ModuleDescriptor('foo', () => Promise.resolve(fooModule)),
            new ModuleDescriptor('bar', () => Promise.resolve(barModule)),
            new ModuleDescriptor('baz', () => Promise.resolve(bazModule)),
          ];
          handler.setPromiseResolveFor('getModulesIdNames', {
            data:
                descriptors.map(d => ({id: d.id, name: d.id} as ModuleIdName)),
          });
          handler.setPromiseResolveFor('getModulesOrder', {
            moduleIds: ['bar', 'baz', 'foo'],
          });

          // Act.
          const moduleRegistry = new ModuleRegistry(descriptors);
          const modulesPromise = moduleRegistry.initializeModules(0);
          callbackRouterRemote.setDisabledModules(false, []);
          const modules = await modulesPromise;

          // Assert.
          assertEquals(3, modules.length);
          assertEquals('bar', modules[0]!.descriptor.id);
          assertDeepEquals(barModule, modules[0]!.elements[0]);
          assertEquals('baz', modules[1]!.descriptor.id);
          assertDeepEquals(bazModule, modules[1]!.elements[0]);
          assertEquals('foo', modules[2]!.descriptor.id);
          assertDeepEquals(fooModule, modules[2]!.elements[0]);
        });

    test('instantiates reordered modules with disabled modules', async () => {
      // Arrange.
      const fooModule = createElement();
      const barModule = createElement();
      const bazModule = createElement();
      const bizModule = createElement();
      const buzModule = createElement();
      const descriptors = [
        new ModuleDescriptor('foo', () => Promise.resolve(fooModule)),
        new ModuleDescriptor('bar', () => Promise.resolve(barModule)),
        new ModuleDescriptor('baz', () => Promise.resolve(bazModule)),
        new ModuleDescriptor('biz', () => Promise.resolve(bizModule)),
        new ModuleDescriptor('buz', () => Promise.resolve(buzModule)),
      ];
      handler.setResultFor('getModulesIdNames', Promise.resolve({
        data: descriptors.map(d => ({id: d.id, name: d.id} as ModuleIdName)),
      }));
      handler.setPromiseResolveFor('getModulesOrder', {
        moduleIds: ['biz', 'bar'],
      });

      // Act.
      const moduleRegistry = new ModuleRegistry(descriptors);
      let modulesPromise = moduleRegistry.initializeModules(0);
      callbackRouterRemote.setDisabledModules(false, ['foo', 'baz', 'buz']);
      let modules = await modulesPromise;

      // Assert.
      assertEquals(2, modules.length);
      assertEquals('biz', modules[0]!.descriptor.id);
      assertDeepEquals(bizModule, modules[0]!.elements[0]);
      assertEquals('bar', modules[1]!.descriptor.id);
      assertDeepEquals(barModule, modules[1]!.elements[0]);

      // Act.
      modulesPromise = moduleRegistry.initializeModules(0);
      callbackRouterRemote.setDisabledModules(false, []);
      modules = await modulesPromise;

      // Assert.
      assertEquals(5, modules.length);
      assertEquals('biz', modules[0]!.descriptor.id);
      assertDeepEquals(bizModule, modules[0]!.elements[0]);
      assertEquals('bar', modules[1]!.descriptor.id);
      assertDeepEquals(barModule, modules[1]!.elements[0]);
      assertEquals('foo', modules[2]!.descriptor.id);
      assertDeepEquals(fooModule, modules[2]!.elements[0]);
      assertEquals('baz', modules[3]!.descriptor.id);
      assertDeepEquals(bazModule, modules[3]!.elements[0]);
      assertEquals('buz', modules[4]!.descriptor.id);
      assertDeepEquals(buzModule, modules[4]!.elements[0]);
    });
  });

  suite('widget platform', () => {
    let widgetPlatformHandler: TestMock<WidgetPlatformPageHandlerRemote>;
    let widgetPlatformCallbackRouterRemote: WidgetPlatformPageRemote;

    setup(() => {
      widgetPlatformHandler =
          installMock(WidgetPlatformPageHandlerRemote, mock => {
            const {instance, remote} =
                widgetPlatformProxyFactory.createForTest(mock);
            widgetPlatformProxyFactory.setInstance(instance);
            widgetPlatformCallbackRouterRemote = remote;
          });
      WidgetPlatformProxy.resetInstanceForTesting();
    });

    teardown(() => {
      WidgetPlatformProxy.resetInstanceForTesting();
    });

    test(
        'initializes enabled modules in layout order without legacy pref calls',
        async () => {
          const fooElement = createElement();
          const barElement = createElement();
          const descriptors = [
            new ModuleDescriptor('foo', () => Promise.resolve(fooElement)),
            new ModuleDescriptor('bar', () => Promise.resolve(barElement)),
            new ModuleDescriptor('baz', initNullModule),
            new ModuleDescriptor('disabled_mod', initNullModule),
          ];

          const moduleRegistry = new ModuleRegistry(descriptors);
          const modulesPromise =
              moduleRegistry.initializeWidgetPlatformModules(0);
          widgetPlatformCallbackRouterRemote.setWidgetPlatformState({
            activePresetId: 'productivity',
            layout: [
              {moduleId: 'bar', size: {colSpan: 1, rowSpan: 1}, enabled: true},
              {
                moduleId: 'disabled_mod',
                size: {colSpan: 1, rowSpan: 1},
                enabled: false,
              },
              {
                moduleId: 'unknown_id',
                size: {colSpan: 1, rowSpan: 1},
                enabled: true,
              },
              {moduleId: 'baz', size: {colSpan: 1, rowSpan: 1}, enabled: true},
              {moduleId: 'foo', size: {colSpan: 2, rowSpan: 1}, enabled: true},
            ],
            previewing: false,
            browseWidgetsDismissed: false,
          });
          const modules = await modulesPromise;

          assertEquals(
              1,
              widgetPlatformHandler.getCallCount('updateWidgetPlatformState'));
          assertEquals(0, handler.getCallCount('updateDisabledModules'));
          assertEquals(0, handler.getCallCount('getModulesOrder'));
          assertEquals(2, modules.length);
          assertEquals('bar', modules[0]!.descriptor.id);
          assertDeepEquals(barElement, modules[0]!.elements[0]);
          assertEquals('foo', modules[1]!.descriptor.id);
          assertDeepEquals(fooElement, modules[1]!.elements[0]);
        });
  });
});
