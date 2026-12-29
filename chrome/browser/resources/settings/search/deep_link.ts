// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Scrolls to and focuses the setting deep linked by the
 * `settingId` URL query parameter. The target must be visible a frame after
 * the element being searched has rendered, otherwise the deep link is ignored.
 */

import {assert} from '//resources/js/assert.js';
import {FocusOutlineManager} from '//resources/js/focus_outline_manager.js';
import type {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {Router} from '../router.js';

/**
 * Returns the validated `settingId` query parameter when a deep link should
 * run (feature enabled, not a popstate navigation, and numeric), or null.
 */
export function getDeepLinkSettingId(): number|null {
  if (!loadTimeData.getBoolean('enableSettingsSearch2026')) {
    return null;
  }

  const router = Router.getInstance();
  if (router.lastRouteChangeWasPopstate()) {
    return null;
  }

  // Only accept integers; also makes the value safe in a selector.
  const settingId = router.getQueryParameters().get('settingId');
  return settingId !== null && /^\d+$/.test(settingId) ? Number(settingId) :
                                                         null;
}

/**
 * Returns the first visible element in `root` with the given setting ID, also
 * searching the shadow roots of visible nested components.
 */
function findSetting(root: ShadowRoot, settingId: number): HTMLElement|null {
  for (const target of root.querySelectorAll<HTMLElement>(
           `[data-setting-id="${settingId}"]`)) {
    if (target.checkVisibility()) {
      return target;
    }
  }

  for (const element of root.querySelectorAll('*')) {
    if (element.shadowRoot && element.checkVisibility()) {
      const nestedTarget = findSetting(element.shadowRoot, settingId);
      if (nestedTarget) {
        return nestedTarget;
      }
    }
  }
  return null;
}

/**
 * Scrolls to and focuses the element matching the `settingId` query parameter
 * in `element`'s shadow root, or in a component nested in it. Returns whether
 * the target was focused. Callers must ensure `getDeepLinkSettingId()` is
 * non-null.
 */
export async function showDeepLinkedSetting(element: CrLitElement):
    Promise<boolean> {
  const settingId = getDeepLinkSettingId();
  assert(settingId !== null);

  // Nested cr-view-manager views switch in a microtask after the route change,
  // so wait for a frame before looking for the target. Bail if another
  // navigation happened during the wait.
  const router = Router.getInstance();
  const route = router.getCurrentRoute();
  await element.updateComplete;
  await new Promise(resolve => requestAnimationFrame(resolve));
  if (!element.isConnected || router.getCurrentRoute() !== route ||
      getDeepLinkSettingId() !== settingId) {
    return false;
  }

  // The target may be absent or hidden (e.g. due to a flag or policy).
  if (!element.checkVisibility()) {
    return false;
  }
  const target = findSetting(element.shadowRoot, settingId);
  if (!target) {
    return false;
  }

  target.scrollIntoView({block: 'center'});
  target.focus({focusVisible: true});
  if (!target.matches(':focus-within')) {
    return false;
  }

  // Also show outlines for controls that rely on FocusOutlineManager (e.g.
  // <cr-button> and action links).
  FocusOutlineManager.forDocument(document).visible = true;
  return true;
}
