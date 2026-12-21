// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

suite('FocusOutlineManagerTest', function() {
  let manager: FocusOutlineManager;

  setup(function() {
    manager = FocusOutlineManager.forDocument(document);
    // Reset via real events so tests don't depend on the `visible` setter
    // under test to clear state from previous tests.
    document.dispatchEvent(new MouseEvent('mousedown'));
    document.dispatchEvent(new KeyboardEvent('keydown'));
  });

  test('ReturnsSingletonPerDocument', function() {
    assertEquals(manager, FocusOutlineManager.forDocument(document));
  });

  test('TogglesOnMouseAndKeyboard', function() {
    assertTrue(manager.visible);
    assertTrue(
        document.documentElement.classList.contains('focus-outline-visible'));

    document.dispatchEvent(new MouseEvent('mousedown'));
    assertFalse(manager.visible);
    assertFalse(
        document.documentElement.classList.contains('focus-outline-visible'));

    // Repeated keydown events should not re-enable the focus outline.
    document.dispatchEvent(new KeyboardEvent('keydown', {repeat: true}));
    assertFalse(manager.visible);

    document.dispatchEvent(new KeyboardEvent('keydown'));
    assertTrue(manager.visible);
    assertTrue(
        document.documentElement.classList.contains('focus-outline-visible'));
  });

  test('ClearsOnMouseDownAfterProgrammaticVisible', function() {
    assertTrue(manager.visible);

    document.dispatchEvent(new MouseEvent('mousedown'));
    assertFalse(manager.visible);

    manager.visible = true;
    assertTrue(manager.visible);

    document.dispatchEvent(new MouseEvent('mousedown'));
    assertFalse(manager.visible);
  });

  test('ShowsOnKeyDownAfterProgrammaticHidden', function() {
    document.dispatchEvent(new KeyboardEvent('keydown'));
    assertTrue(manager.visible);

    manager.visible = false;
    assertFalse(manager.visible);

    document.dispatchEvent(new KeyboardEvent('keydown'));
    assertTrue(manager.visible);
  });
});
