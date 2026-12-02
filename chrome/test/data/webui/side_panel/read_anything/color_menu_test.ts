// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {ColorMenuElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {Colors, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {setupTestEnvironment, stubAnimationFrame} from './common.js';

suite('ColorMenuElement', () => {
  let colorMenu: ColorMenuElement;

  setup(() => {
    setupTestEnvironment();

    colorMenu = document.createElement('color-menu');
    document.body.appendChild(colorMenu);
  });

  test('theme change closes all menus', async () => {
    const closePromise = eventToPromise(ToolbarEvent.CLOSE_ALL_MENUS, document);
    colorMenu.$.menu.dispatchEvent(
        new CustomEvent(ToolbarEvent.THEME, {detail: {data: Colors.kBlue}}));
    await closePromise;
  });

  test('restores saved color option', async () => {
    const color = Colors.kYellow;
    assertNotEquals(color, colorMenu.$.menu.selectedValue);

    colorMenu.theme = color;
    await microtasksFinished();

    assertEquals(color, colorMenu.$.menu.selectedValue);
  });

  test('can be closed programatically', () => {
    stubAnimationFrame();
    colorMenu.open(document.body);
    assertTrue(colorMenu.$.menu.$.lazyMenu.get().open);
    colorMenu.close();
    assertFalse(colorMenu.$.menu.$.lazyMenu.get().open);
  });
});
