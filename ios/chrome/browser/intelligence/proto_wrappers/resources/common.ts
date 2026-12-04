// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Common things used by the page context extraction scripts.

import {registerChildFrame} from '//components/autofill/ios/form_util/resources/child_frame_registration_lib.js';
import {clearCrashKey, setCrashKey} from '//ios/web/public/js_messaging/resources/crash_keys.js';

export const NONCE_ATTR = 'data-__gCrWeb-annotatedPageContent-processed';

// Crash key names attached to PageContext extraction JS error reports.
// Uploaded natively with a `JS_` prefix; values must remain bounded and
// free of page-derived PII.
const APC_CRASH_KEY_CFG = 'apc_cfg';
const APC_CRASH_KEY_PHASE = 'apc_phase';

/**
 * Coarse extraction pipeline stages reported in `apc_phase` during top-level
 * `extractPageContext` execution.
 */
export enum ApcCrashPhase {
  DETACH_CHECK = 'detach_check',
  INNER_TEXT = 'inner_text',
  APC_INIT = 'apc_init',
  PAID_CONTENT = 'paid_content',
  ROOT_SETUP = 'root_setup',
  TREE_WALK = 'tree_walk',
  PAGE_INTERACTION = 'page_interaction',
  Z_ORDER = 'z_order',
  FRAME_DATA = 'frame_data',
  JSON_STRINGIFY = 'json_stringify',
}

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

// Matches kMaximumParsingRecursionDepth in
// ios/web/js_messaging/web_view_js_utils.mm, which is effectively the max
// depth of the response payload json object.
export const MAX_APC_RESPONSE_DEPTH = 200;

// Maximum depth that we expect for an APC node object. This is just an
// estimation used to calculate the maximal depth for nesting APC nodes.
// Deeper apc nodes are allowed but may exceed MAX_APC_RESPONSE_DEPTH when
// inserted in the APC tree which information may get truncated when parsed on
// the native side, wasting message payload.
//
// Example of a single node structure:
// {
//    // Level 1: PageContentNode
//    "contentAttributes": {
//      // Level 2: PageContentAttributes
//      "formControlData": {
//        // Level 3: PageContentFormControlData
//        "selectOptions": [
//          // Level 4: PageContentSelectOption[]
//          {
//            // Level 5: PageContentSelectOption
//            "value": "..."
//          }
//        ]
//      }
//    },
//    // "childrenNodes": [...] (Excluded from this constant calculation)
// }
//
// We see here that a single node can have a depth of 5. We double this value
// to be safe and use 10 as the maximum depth for a single node.
export const MAX_APC_NODE_DEPTH = 10;

// Cost in terms of depth for each APC node that has children and forms a tree
// of nodes. Parsing the list object costs 1 then parsing the child nodes
// within the list costs 1, which gives a total cost of 2.
export const APC_NODE_DEPTH_COST = 2;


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
