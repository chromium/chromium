// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {RegisteredChild} from '//ios/web/js_messaging/resources/frame_tree_constants.js';
import {PARENT_CHILD_TOKEN_SYMBOL, REGISTERED_CHILDREN_SYMBOL} from '//ios/web/js_messaging/resources/frame_tree_constants.js';
import {setRegisterCallback} from '//ios/web/public/js_messaging/resources/gcrweb.js';
import {generateRandomId} from '//ios/web/public/js_messaging/resources/utils.js';

// Unique token generated once per window to identify the parent-child
// relationship between this frame and its parent frame. It must not be leaked
// to the content world.
const parentChildToken = generateRandomId();
window[PARENT_CHILD_TOKEN_SYMBOL] = parentChildToken;

// Map of registered child frames, initialized once per window and shared with
// `frame_tree_listeners.ts` via `REGISTERED_CHILDREN_SYMBOL`.
window[REGISTERED_CHILDREN_SYMBOL] = new Map<string, RegisteredChild>();

// Secret string replaced by C++ ($(SECRET)) that is only known to scripts
// running in the isolated world. It must not be leaked to the content world.
// Used to guarantee that the registration message sent via postMessage between
// frames was sent from the isolated world.
const ISOLATED_WORLD_SECRET = '$(SECRET)';

setRegisterCallback((payload: any) => {
  // Only subframes need to register with their parent frame. Main frames do not
  // have a parent frame.
  // If window does not have a parent (e.g. is top frame), window.parent will
  // point to window and lead to infinite loops.
  if (window.parent !== window) {
    payload['crwParentChildToken'] = parentChildToken;
    window.parent.postMessage(
        {
          type: 'org.chromium.registerChildFrame',
          parentChildToken: parentChildToken,
          secret: ISOLATED_WORLD_SECRET,
        },
        '*');
  }
});
