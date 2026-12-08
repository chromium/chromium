// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Shared constants and types for frame tree registration in the
 * isolated world. Global symbols (`Symbol.for`) allow separate script bundles
 * running in the same content world to access the same `window` state without
 * exposing enumerable properties on `window` or `gCrWeb`.
 */

export interface RegisteredChild {
  window: WeakRef<WindowProxy>;
  element: WeakRef<HTMLIFrameElement|HTMLObjectElement>|null;
}

export const PARENT_CHILD_TOKEN_SYMBOL = Symbol.for('__gCrWebParentChildToken');
export const REGISTERED_CHILDREN_SYMBOL =
    Symbol.for('__gCrWebRegisteredChildren');

declare global {
  interface Window {
    [PARENT_CHILD_TOKEN_SYMBOL]?: string;
    [REGISTERED_CHILDREN_SYMBOL]?: Map<string, RegisteredChild>;
  }
}
