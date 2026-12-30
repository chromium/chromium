// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/** @fileoverview DOM assertion helpers for WebUI tests. */

import {assertTrue} from './chai_assert.js';
import {isVisible} from './test_util.js';

/**
 * Asserts that |element| is non-null and visible, narrowing its type.
 */
export function assertVisible(
    element: Element|null|undefined, message?: string): asserts element {
  assertTrue(isVisible(element ?? null), message);
}
