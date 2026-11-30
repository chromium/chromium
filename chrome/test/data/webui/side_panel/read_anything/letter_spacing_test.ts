// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {LetterSpacingMenuElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {LetterSpacing, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {setupTestEnvironment, stubAnimationFrame} from './common.js';

suite('LetterSpacing', () => {
  let letterSpacingMenu: LetterSpacingMenuElement;

  setup(() => {
    setupTestEnvironment();

    letterSpacingMenu = document.createElement('letter-spacing-menu');
    document.body.appendChild(letterSpacingMenu);
  });

  test('spacing change closes all menus', async () => {
    const closePromise = eventToPromise(ToolbarEvent.CLOSE_ALL_MENUS, document);
    letterSpacingMenu.$.menu.dispatchEvent(new CustomEvent(
        ToolbarEvent.LETTER_SPACING,
        {detail: {data: LetterSpacing.kVeryWide}}));
    await closePromise;
  });

  test('restores saved spacing option', async () => {
    const spacing = LetterSpacing.kVeryWide;
    assertNotEquals(spacing, letterSpacingMenu.$.menu.selectedValue);

    letterSpacingMenu.letterSpacing = spacing;
    await microtasksFinished();

    assertEquals(spacing, letterSpacingMenu.$.menu.selectedValue);
  });

  test('can be closed programatically', () => {
    stubAnimationFrame();
    letterSpacingMenu.open(document.body);
    assertTrue(letterSpacingMenu.$.menu.$.lazyMenu.get().open);
    letterSpacingMenu.close();
    assertFalse(letterSpacingMenu.$.menu.$.lazyMenu.get().open);
  });
});
