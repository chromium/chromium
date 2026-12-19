// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://intro/default_browser/app.js';

import type {AppElement} from 'chrome://intro/default_browser/app.js';
import {DefaultBrowserBrowserProxyImpl} from 'chrome://intro/default_browser/browser_proxy.js';
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestDefaultBrowserBrowserProxy} from './test_default_browser_browser_proxy.js';

suite('DefaultBrowserTest', function() {
  let app: AppElement;
  let browserProxy: TestDefaultBrowserBrowserProxy;

  async function createApp(canPin: boolean) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestDefaultBrowserBrowserProxy();
    browserProxy.setCanPinToTaskbar(canPin);
    DefaultBrowserBrowserProxyImpl.setInstance(browserProxy);
    app = document.createElement('default-browser-app');
    document.body.appendChild(app);
    await browserProxy.whenCalled('getCanPinToTaskbar');
    await microtasksFinished();
  }

  function assertDisplayedStrings(expectPinning: boolean) {
    const title = app.shadowRoot.querySelector('.title');
    const subtitle = app.shadowRoot.querySelector('.subtitle');
    assertTrue(!!title);
    assertTrue(!!subtitle);
    assertEquals(
        loadTimeData.getString(
            expectPinning ? 'defaultBrowserAndPinningTitle' :
                            'defaultBrowserTitle'),
        title.textContent.trim());
    assertEquals(
        loadTimeData.getString(
            expectPinning ? 'defaultBrowserAndPinningSubtitle' :
                            'defaultBrowserSubtitle'),
        subtitle.textContent.trim());
  }

  test('DistinctPinningStringsRegistered', function() {
    assertNotEquals(
        loadTimeData.getString('defaultBrowserTitle'),
        loadTimeData.getString('defaultBrowserAndPinningTitle'));
    assertNotEquals(
        loadTimeData.getString('defaultBrowserSubtitle'),
        loadTimeData.getString('defaultBrowserAndPinningSubtitle'));
  });

  test('InitialCanPinFalseAndUpdatesOnEvent', async function() {
    await createApp(false);
    assertDisplayedStrings(false);

    webUIListenerCallback('can-pin-to-taskbar');
    await microtasksFinished();
    assertDisplayedStrings(true);
  });

  test('InitialCanPinTrue', async function() {
    await createApp(true);
    assertDisplayedStrings(true);
  });

  test('EmptyUntilCanPinResolves', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestDefaultBrowserBrowserProxy();
    browserProxy.setCanPinToTaskbar(true);
    DefaultBrowserBrowserProxyImpl.setInstance(browserProxy);
    app = document.createElement('default-browser-app');
    document.body.appendChild(app);

    // CrLitElement renders synchronously before getCanPinToTaskbar() resolves.
    const title = app.shadowRoot.querySelector('.title');
    const subtitle = app.shadowRoot.querySelector('.subtitle');
    assertTrue(!!title);
    assertTrue(!!subtitle);
    assertEquals('', title.textContent.trim());
    assertEquals('', subtitle.textContent.trim());

    await browserProxy.whenCalled('getCanPinToTaskbar');
    await microtasksFinished();
    assertDisplayedStrings(true);
  });

  test('EventBeforeFalseResponseKeepsPinningStrings', async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestDefaultBrowserBrowserProxy();
    browserProxy.setCanPinToTaskbar(false);
    DefaultBrowserBrowserProxyImpl.setInstance(browserProxy);
    app = document.createElement('default-browser-app');
    document.body.appendChild(app);

    webUIListenerCallback('can-pin-to-taskbar');
    await browserProxy.whenCalled('getCanPinToTaskbar');
    await microtasksFinished();
    assertDisplayedStrings(true);
  });
});
