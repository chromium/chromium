// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible} from 'chrome://webui-test/test_util.js';

suite('ExtensionMochaTest', function() {
  // Exercises assertion helpers imported from
  // chrome://webui-test/chai_assert.js.
  // These take (expected, actual), matching chai_assert.ts.
  test('AssertionHelpers', function() {
    assertTrue(true);
    assertFalse(false);
    assertEquals(1, 1);
    assertNotEquals(1, 2);
    assertDeepEquals({value: 1}, {value: 1});
  });

  // Exercises a helper imported from chrome://webui-test/test_util.js.
  test('TestUtilHelpers', function() {
    const element = document.createElement('div');
    element.textContent = 'visible';
    document.body.appendChild(element);
    assertTrue(isVisible(element));
  });

  test('ExtensionApiAccess', function() {
    assertTrue(typeof chrome !== 'undefined');
    assertTrue(typeof chrome.runtime !== 'undefined');
    assertEquals('Mocha Test Extension', chrome.runtime.getManifest().name);
  });
});
