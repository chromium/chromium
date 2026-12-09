// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Public TypeScript utilities for querying the isolated-world
 * WebFrame tree.
 */

import {REGISTERED_CHILDREN_SYMBOL} from '//ios/web/js_messaging/resources/frame_tree_constants.js';

/**
 * Returns the token for the given frame or object element. This token uniquely
 * identifies a subframe in both JavaScript and the native frame tree
 * representation, and can be passed to native code and resolved via
 * `WebFrame::GetChildFrameWithToken()`. Only populated in the isolated world
 * when frame tree tracking is enabled.
 * @param element The iframe, frame, or object element.
 * @return The token identifying the child frame, or null if not found.
 */
export function getChildTokenForElement(
    element: HTMLIFrameElement|HTMLFrameElement|HTMLObjectElement): string|
    null {
  const registeredChildren = window[REGISTERED_CHILDREN_SYMBOL];
  if (!registeredChildren) {
    return null;
  }
  const contentWindow = element.contentWindow;
  if (!contentWindow) {
    return null;
  }
  for (const [token, registeredChild] of registeredChildren.entries()) {
    const win = registeredChild.window.deref();
    if (win && win === contentWindow) {
      return token;
    }
  }
  return null;
}
