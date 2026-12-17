// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Common things used by the page context extraction scripts.

import {registerChildFrame} from '//components/autofill/ios/form_util/resources/child_frame_registration_lib.js';
import type {ApcCrashPhase} from '//ios/chrome/browser/intelligence/proto_wrappers/resources/page_content_constants.js';
import {clearCrashKey, setCrashKey} from '//ios/web/public/js_messaging/resources/crash_keys.js';

// Crash key names attached to PageContext extraction JS error reports.
// Uploaded natively with a `JS_` prefix; values must remain bounded and
// free of page-derived PII.
const APC_CRASH_KEY_CFG = 'apc_cfg';
const APC_CRASH_KEY_PHASE = 'apc_phase';

/**
 * Sets the `apc_cfg` crash key on the current document.
 */
export function setApcCrashConfig(config: string): void {
  setCrashKey(APC_CRASH_KEY_CFG, config);
}

/**
 * Sets the `apc_phase` crash key on the current document.
 */
export function setApcCrashPhase(phase: ApcCrashPhase): void {
  setCrashKey(APC_CRASH_KEY_PHASE, phase);
}

/**
 * Clears all APC crash keys from the current document.
 */
export function clearApcCrashKeys(): void {
  clearCrashKey(APC_CRASH_KEY_CFG);
  clearCrashKey(APC_CRASH_KEY_PHASE);
}

/**
 * Returns the remote frame token for the remote `frame` element and triggers
 * a registration.
 *
 * @param frame The iframe element to get the token for.
 * @return The unique remote frame token string.
 */
export function getRemoteFrameRemoteToken(frame: HTMLIFrameElement): string {
  return registerChildFrame(frame);
}
