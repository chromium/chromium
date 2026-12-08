// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {ModuleInstance, WidgetPlatformElement} from 'chrome://new-tab-page/lazy_load.js';
import {ModuleDescriptor} from 'chrome://new-tab-page/lazy_load.js';
import {newTabPageProxyFactory, PageHandlerRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createElement, initNullModule, installMock} from '../../test_support.js';

suite('NewTabPageModulesWidgetPlatformTest', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    installMock(
        PageHandlerRemote,
        (mock: PageHandlerRemote) => newTabPageProxyFactory.setInstance(
            newTabPageProxyFactory.createForTest(mock).instance));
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
});
