// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';
import {BrowserProxyImpl, ContextMenuType} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';
import type {BatterySaverButtonElement} from 'chrome://webui-toolbar.top-chrome/webui_toolbar.js';

import {TestToolbarBrowserProxy} from './test_toolbar_browser_proxy.js';

suite('BatterySaverButton', function() {
  let button: BatterySaverButtonElement;
  let browserProxy: TestToolbarBrowserProxy;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    browserProxy = new TestToolbarBrowserProxy();
    BrowserProxyImpl.setInstance(browserProxy);

    button = document.createElement('battery-saver-button');
    document.body.appendChild(button);
    await microtasksFinished();
  });

  test('ClickShowsBubble', async () => {
    assertEquals(
        0, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));

    assertTrue(!!button.shadowRoot, 'shadowRoot should not be null');

    // Simulate click
    button.$.button.click();

    const [menuType] =
        await browserProxy.toolbarUIHandler.whenCalled('showContextMenu');
    assertEquals(
        1, browserProxy.toolbarUIHandler.getCallCount('showContextMenu'));
    assertEquals(ContextMenuType.kBatterySaver, menuType);
  });

  // Returns the <button> rendered by the toolbar-chip-button, which carries
  // the tooltip and ARIA attributes.
  function getInnerButton(): HTMLElement {
    const chip = button.$.button;
    return chip.$.button;
  }

  test('ShowsTooltip', () => {
    const innerButton = getInnerButton();
    // Tooltip and aria-label strings should be set
    assertEquals('Energy Saver is on', innerButton.title);
    assertEquals('Energy Saver is on', innerButton.getAttribute('aria-label'));
  });

  test('TabindexIsZero', () => {
    assertEquals('0', getInnerButton().getAttribute('tabindex'));
  });

  test('AriaHasPopupIsDialog', () => {
    assertEquals('dialog', getInnerButton().getAttribute('aria-haspopup'));
  });
});
