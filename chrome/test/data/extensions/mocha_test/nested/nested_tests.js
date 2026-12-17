// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Fixture for ExtensionMochaBrowserTest tests of test files in subdirectories.

import {assertEquals} from 'chrome://webui-test/chai_assert.js';

import {getNestedValue} from './nested_helper.js';

suite('NestedTests', function() {
  test('ImportsSiblingModule', function() {
    assertEquals(42, getNestedValue());
  });
});
