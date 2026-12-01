// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://feedback/system_info_app.js';
import 'chrome://feedback/strings.m.js';

import {FeedbackBrowserProxyImpl} from 'chrome://feedback/js/feedback_browser_proxy.js';
import type {SystemInfoAppElement} from 'chrome://feedback/system_info_app.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestFeedbackBrowserProxy} from './test_feedback_browser_proxy.js';

export const SYSTEM_LOGS: chrome.feedbackPrivate.LogsMapEntry[] = [
  {key: 'CHROME VERSION', value: '122.0.6261.94'},
  {key: 'OS VERSION', value: 'Linux'},
];

suite('SystemInfoTest', function() {
  let app: SystemInfoAppElement;
  let browserProxy: TestFeedbackBrowserProxy;

  setup(function() {
    browserProxy = new TestFeedbackBrowserProxy();
    browserProxy.setSystemInfomation(SYSTEM_LOGS);
    FeedbackBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    app = document.createElement('system-info-app');
    document.body.appendChild(app);
  });

  test('RequestSystemInfoTest', function() {
    return browserProxy.whenCalled('getSystemInformation');
  });

  test('SystemInfoTitleTest', function() {
    assertEquals(
        loadTimeData.getString('sysinfoPageTitle'), app.$.title.textContent);
  });
});

suite('SystemInfoExcludedKeysTest', function() {
  const TAB_INFO_KEY = 'mem_usage_with_title';
  const LOGS_WITH_TAB_INFO: chrome.feedbackPrivate.LogsMapEntry[] = [
    ...SYSTEM_LOGS,
    {key: TAB_INFO_KEY, value: 'Tab [example.com] 100 MB'},
  ];

  let browserProxy: TestFeedbackBrowserProxy;

  setup(function() {
    browserProxy = new TestFeedbackBrowserProxy();
    browserProxy.setSystemInfomation(LOGS_WITH_TAB_INFO);
    FeedbackBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  // Creates the app (set the dialog args first) and returns the keys shown.
  async function getRenderedKeys(): Promise<string[]> {
    const app = document.createElement('system-info-app');
    document.body.appendChild(app);
    await browserProxy.whenCalled('getSystemInformation');
    await microtasksFinished();
    const viewer = app.shadowRoot.querySelector<
        HTMLElement&{entries: chrome.feedbackPrivate.LogsMapEntry[]}>(
        'key-value-pair-viewer');
    assertTrue(!!viewer);
    return viewer.entries.map(entry => entry.key);
  }

  test('HidesExcludedKeys', async function() {
    browserProxy.setDialogArguments(
        JSON.stringify({excludedKeys: [TAB_INFO_KEY]}));
    const keys = await getRenderedKeys();
    assertFalse(keys.includes(TAB_INFO_KEY));
    assertEquals(SYSTEM_LOGS.length, keys.length);
  });

  test('ShowsAllWhenNothingExcluded', async function() {
    browserProxy.setDialogArguments(JSON.stringify({excludedKeys: []}));
    const keys = await getRenderedKeys();
    assertTrue(keys.includes(TAB_INFO_KEY));
  });

  test('ShowsAllWithoutDialogArgs', async function() {
    // Classic feedback opens the page without args.
    browserProxy.setDialogArguments('');
    const keys = await getRenderedKeys();
    assertEquals(LOGS_WITH_TAB_INFO.length, keys.length);
  });

  test('ShowsAllWithInvalidDialogArgs', async function() {
    browserProxy.setDialogArguments('not json');
    const keys = await getRenderedKeys();
    assertEquals(LOGS_WITH_TAB_INFO.length, keys.length);
  });
});
