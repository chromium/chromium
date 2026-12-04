// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Small DOM and formatting helpers for chrome://ttc-internals.

import {getRequiredElement} from '//resources/js/util.js';

// Short alias, as the page looks up elements by id in many places.
export const $ = getRequiredElement;

// Rejection handler for promises that nothing awaits.
export function logError(error: unknown) {
  console.error(error);
}
