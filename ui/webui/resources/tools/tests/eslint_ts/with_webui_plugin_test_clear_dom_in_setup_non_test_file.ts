// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

declare function suite(name: string, fn: () => void): void;
declare function test(name: string, fn: () => void): void;

// This file does not end with `_test.ts`, so WebUI test ESLint checks should
// not run on it even when enable_webui_test_checks is True.
suite('IgnoredNonTestFile', () => {
  test('case', () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.appendChild(document.createElement('div'));
  });
});
