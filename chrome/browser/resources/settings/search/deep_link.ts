// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Scrolls to and focuses the setting deep linked by the
 * `settingId` URL query parameter. The element with the matching
 * data-setting-id must be focusable or forward focus() to an inner control. It
 * must also be visible a frame after its view has rendered, otherwise the deep
 * link is ignored.
 */

import {focusWithoutInk} from '//resources/js/focus_without_ink.js';
import type {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {Router} from '../router.js';

/**
 * Scrolls to and focuses the element in `view`'s shadow root matching the
 * `settingId` query parameter. No-op on back/forward navigation, or when
 * kSettingsSearch2026 is disabled.
 */
export async function showDeepLinkedSetting(view: CrLitElement): Promise<void> {
  if (!loadTimeData.getBoolean('enableSettingsSearch2026')) {
    return;
  }

  const router = Router.getInstance();
  if (router.lastRouteChangeWasPopstate()) {
    return;
  }

  // Only accept integers; also makes the value safe in a selector.
  const settingId = router.getQueryParameters().get('settingId');
  if (settingId === null || !/^\d+$/.test(settingId)) {
    return;
  }

  // The view's containers (settings-main, cr-view-manager) show it shortly
  // after the route change, so wait for a frame before looking for the target.
  // Bail if another navigation happened during the wait.
  const route = router.getCurrentRoute();
  await view.updateComplete;
  await new Promise(resolve => requestAnimationFrame(resolve));
  if (!view.isConnected || router.getCurrentRoute() !== route ||
      router.lastRouteChangeWasPopstate() ||
      router.getQueryParameters().get('settingId') !== settingId) {
    return;
  }

  // Settings inside nested components can't be targeted. The target may be
  // absent or hidden (e.g. due to a flag or policy).
  const target = view.shadowRoot.querySelector<HTMLElement>(
      `[data-setting-id="${settingId}"]`);
  if (!target || !target.checkVisibility()) {
    return;
  }

  target.scrollIntoView({block: 'center'});
  focusWithoutInk(target);
}
