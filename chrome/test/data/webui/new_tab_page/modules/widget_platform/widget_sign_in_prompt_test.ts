// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {SIGN_IN_URL} from 'chrome://new-tab-page/lazy_load.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

suite('NewTabPageModulesWidgetSignInPromptTest', () => {
  let windowProxy: TestMock<WindowProxy>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      widgetSignInButton: 'Sign in',
    });
    windowProxy = installMock(WindowProxy);
  });

  test('renders icon, heading, description, and button label', async () => {
    const prompt = document.createElement('ntp-widget-sign-in-prompt');
    prompt.icon = 'modules:calendar';
    prompt.heading = 'Sign in to see your meetings';
    prompt.description = 'Today\'s meetings and what\'s next show up here.';
    document.body.append(prompt);
    await microtasksFinished();

    assertTrue(isVisible(prompt.$.container));
    assertEquals('modules:calendar', prompt.$.icon.getAttribute('icon'));
    assertEquals(
        'Sign in to see your meetings', prompt.$.heading.textContent.trim());
    assertEquals(
        'Today\'s meetings and what\'s next show up here.',
        prompt.$.description.textContent.trim());
    assertEquals('Sign in', prompt.$.signInButton.textContent.trim());
  });

  test(
      'clicking sign in navigates to sign-in page and fires usage',
      async () => {
        const prompt = document.createElement('ntp-widget-sign-in-prompt');
        prompt.icon = 'modules:description';
        prompt.heading = 'Sign in to see your files';
        prompt.description = 'Files show up here.';
        document.body.append(prompt);
        await microtasksFinished();

        const usageFired = eventToPromise('usage', prompt);
        prompt.$.signInButton.click();
        await usageFired;

        assertEquals(SIGN_IN_URL, await windowProxy.whenCalled('navigate'));
      });
});
