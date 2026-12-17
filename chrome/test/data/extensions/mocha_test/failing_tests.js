// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Fixture for ExtensionMochaBrowserTest tests that need a failing Mocha test.
//
// Running the whole file fails, so a test that selects only `PassingSuite` or
// only the passing test within `MixedSuite` and still succeeds proves that the
// suite and test filters are actually applied.

import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';

suite('PassingSuite', function() {
  test('Passes', function() {
    assertTrue(true);
  });
});

suite('MixedSuite', function() {
  test('Passes', function() {
    assertTrue(true);
  });

  test('Fails', function() {
    assertEquals('the expected value', 'the actual value');
  });
});
