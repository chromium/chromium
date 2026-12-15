// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {loadTimeData, resetRouterForTesting, Router, routes, SettingId} from 'chrome://settings/settings.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('SettingsSubpageFocus', function() {
  setup(function() {
    assertTrue(document.hasFocus());
    loadTimeData.overrideValues({enableSettingsSearch2026: true});
    resetRouterForTesting();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('SkipsBackButtonOnLoadWhenDeepLinking', async function() {
    // Baseline: opening a subpage directly without a deep link focuses its
    // back button.
    Router.getInstance().navigateTo(routes.COOKIES);
    const baselineSubpage = document.createElement('settings-subpage');
    baselineSubpage.setAttribute('route-path', routes.COOKIES.path);
    document.body.appendChild(baselineSubpage);
    await microtasksFinished();
    assertEquals(baselineSubpage.$.closeButton, getDeepActiveElement());
    baselineSubpage.remove();

    // With a deep link, <settings-subpage> skips focusing its back button so
    // <settings-main> can focus the target without transiently focusing the
    // back button first.
    Router.getInstance().navigateTo(
        routes.COOKIES,
        new URLSearchParams({settingId: `${SettingId.kDoNotTrack}`}));
    const subpage = document.createElement('settings-subpage');
    subpage.setAttribute('route-path', routes.COOKIES.path);
    document.body.appendChild(subpage);
    await microtasksFinished();
    assertEquals(document.body, getDeepActiveElement());
  });
});
