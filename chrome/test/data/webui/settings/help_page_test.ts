// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/** @fileoverview Suite of tests for the Settings help page. */

import 'chrome://settings/settings.js';

import {assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('SettingsHelpPage', function() {
  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // The ChromeContentBrowserClient will rewrite chrome://help to
    // chrome://settings/help.
    window.history.pushState('', 'Test', 'chrome://settings/help');
  });

  test('about section', async () => {
    const settingsUi = document.createElement('settings-ui');
    document.body.appendChild(settingsUi);
    const settingsMain = settingsUi.shadowRoot.querySelector('settings-main');
    assertTrue(!!settingsMain);
    await microtasksFinished();
    const aboutPage =
        settingsMain.shadowRoot.querySelector('settings-about-page');
    assertTrue(!!aboutPage);
  });
});
