// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {browserProxyFactory, ErrorPanelType, GlicOverlayPageHandlerRemote, LoadingStyle} from 'chrome://glic/glic_overlay.js';
import type {GlicOverlayElement, GlicOverlayPageRemote} from 'chrome://glic/glic_overlay.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';

// GlicOverlaySafeAreaWebUIBrowserTest emulates a 10px top / 12px bottom safe
// area inset with an 18px / 24px max inset before this suite runs.
suite('GlicOverlaySafeAreaTest', () => {
  let overlay: GlicOverlayElement;
  let remote: GlicOverlayPageRemote;
  let overlayTemplate: HTMLElement;

  suiteSetup(() => {
    const initialOverlay = document.querySelector('glic-overlay');
    assertTrue(
        !!initialOverlay, 'initial glic-overlay element not found in DOM');
    overlayTemplate = initialOverlay.cloneNode(true) as HTMLElement;
  });

  setup(() => {
    document.body.className = '';
    document.body.replaceChildren();

    const testProxy = browserProxyFactory.createForTest(
        TestMock.fromClass(GlicOverlayPageHandlerRemote));
    browserProxyFactory.setInstance(testProxy.instance);
    remote = testProxy.remote;

    overlay = overlayTemplate.cloneNode(true) as GlicOverlayElement;
    document.body.appendChild(overlay);
  });

  function getElement<T extends HTMLElement = HTMLElement>(id: string): T {
    const el = overlay.querySelector<T>(`#${id}`);
    assertTrue(!!el, `Element #${id} not found`);
    return el;
  }

  function getRect(container: HTMLElement, selector: string): DOMRect {
    const el = container.querySelector(selector);
    assertTrue(!!el, `${selector} not found`);
    return el.getBoundingClientRect();
  }

  test('LoadingContentIsInsetByMaxSafeArea', async () => {
    remote.setOverlayState({loading: LoadingStyle.kSidePanel});
    await remote.$.flushForTesting();

    const container = getElement('sidePanelLoading');
    const containerRect = container.getBoundingClientRect();
    assertEquals(0, containerRect.top);
    assertEquals(window.innerHeight, containerRect.bottom);
    assertEquals(18, getRect(container, '.header').top);
    assertEquals(
        window.innerHeight - 24, getRect(container, '.secondline').bottom);
  });

  test('ErrorPanelIsInsetByMaxSafeArea', async () => {
    remote.setOverlayState({error: ErrorPanelType.kError});
    await remote.$.flushForTesting();

    const errorPanel = getElement('errorPanel');
    assertEquals(18, getRect(errorPanel, '.container .header').top);

    const showError = getElement('showError');
    showError.hidden = false;
    assertEquals(
        window.innerHeight - 20 - 24, showError.getBoundingClientRect().bottom);
  });
});
