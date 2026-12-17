// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Fixture for ExtensionMochaBrowserTest tests of an extension with the default
// CSP, which only allows the extension's own scripts. That CSP blocks
// chrome://webui-test, so this file doesn't use its assertion helpers.

suite('DefaultCspTests', function() {
  // Shows that the tests run without chrome://webui-test being available.
  test('BlocksWebUITestImports', async function() {
    let blocked = false;
    try {
      await import('chrome://webui-test/test_util.js');
    } catch (e) {
      blocked = true;
    }
    if (!blocked) {
      throw new Error('Expected the CSP to block chrome://webui-test.');
    }
  });
});
