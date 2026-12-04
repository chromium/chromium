// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import type {ExtensionControlledMessageElement} from 'chrome://settings/settings.js';
import {OpenWindowProxyImpl, ExtensionControlBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {resetRouterForTesting, loadTimeData} from 'chrome://settings/settings.js';

import {TestExtensionControlBrowserProxy} from './test_extension_control_browser_proxy.js';
// clang-format on

suite('extension controlled message', function() {
  let openWindowProxy: TestOpenWindowProxy;
  let browserProxy: TestExtensionControlBrowserProxy;
  let message: ExtensionControlledMessageElement;

  setup(function() {
    loadTimeData.overrideValues({searchSettingsUpdate: true});
    resetRouterForTesting();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestExtensionControlBrowserProxy();
    ExtensionControlBrowserProxyImpl.setInstance(browserProxy);
    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    message = document.createElement('extension-controlled-message');
    message.extensionId = 'peiafolljookckjknpgofpbjobgbmpge';
    message.extensionCanBeDisabled = true;
    message.extensionName = 'The Bestest Name Ever';
    document.body.appendChild(message);
  });

  test('disable link tracks extensionCanBeDisabled', async function() {
    assertTrue(message.extensionCanBeDisabled);
    assertTrue(!!message.shadowRoot.querySelector('#disableLink'));

    message.extensionCanBeDisabled = false;
    await microtasksFinished();
    assertFalse(!!message.shadowRoot.querySelector('#disableLink'));
  });

  test('tapping manage link invokes browser proxy', async function() {
    const manageLink =
        message.shadowRoot.querySelector<HTMLElement>('#manageLink');
    assertTrue(!!manageLink);
    assertEquals(
        'Opens in new tab', manageLink.getAttribute('aria-description'));
    manageLink.click();
    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(url, `chrome://extensions/?id=${message.extensionId}`);
  });

  test('tapping disable link invokes browser proxy', async function() {
    const disableLink =
        message.shadowRoot.querySelector<HTMLElement>('#disableLink');
    assertTrue(!!disableLink);
    disableLink.click();
    const extensionId = await browserProxy.whenCalled('disableExtension');
    assertEquals(extensionId, message.extensionId);
  });

  test('extension name is rendered as text', async function() {
    const name = '<a href="https://attacker.example/" id="injected">Name</a>';
    message.extensionName = name;
    await microtasksFinished();

    const disclaimer =
        message.shadowRoot.querySelector<HTMLElement>('.secondary');
    assertTrue(!!disclaimer);
    assertFalse(!!disclaimer.querySelector('#injected'));
    const links = disclaimer.querySelectorAll('a');
    // Verify that two valid links are rendered: disable and manage.
    assertEquals(2, links.length);
    assertEquals('disableLink', links[0]!.id);
    assertEquals('manageLink', links[1]!.id);
    assertTrue(disclaimer.textContent.includes(name));
  });
});
