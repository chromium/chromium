// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

/**
 * Reads and validates an HTTPS URL from `loadTimeData` for Launchpad.
 * Returns the normalized URL string, or `''` if missing, blank, or non-HTTPS.
 */
export function getValidatedLaunchpadHttpsUrl(key: string): string {
  if (!loadTimeData.valueExists(key)) {
    return '';
  }
  const rawUrl = loadTimeData.getString(key).trim();
  if (!rawUrl) {
    return '';
  }
  try {
    const url = new URL(rawUrl);
    return url.protocol === 'https:' ? url.href : '';
  } catch {
    return '';
  }
}
