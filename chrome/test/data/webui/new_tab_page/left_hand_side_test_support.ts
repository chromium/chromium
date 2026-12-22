// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {IframeElement} from 'chrome://new-tab-page/lazy_load.js';
import type {LeftHandSideElement, LhsBrandmarkElement, LhsExpandedHeaderElement} from 'chrome://new-tab-page/new_tab_page.js';
import {WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from './test_support.js';

export const EXPANDED_LHS_LOAD_TIMEOUT_MS = 30000;
export const EXPANDED_LHS_ORIGIN = 'https://www.google.com';
export const EXPANDED_LHS_URL = `${EXPANDED_LHS_ORIGIN}/search?nem=341`;

export function setupLeftHandSideTest(): {
  metrics: MetricsTracker,
  windowProxy: TestMock<WindowProxy>,
} {
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  // Like new_tab_page.html, so that cr-tooltip's offsetParent (body) aligns
  // with the initial containing block at x = 0.
  document.body.style.margin = '0';
  // So that width and fade changes apply immediately instead of transitioning.
  document.documentElement.style.setProperty('--cr-animations-disabled', '1');
  loadTimeData.overrideValues({
    enableThreadsRailBrandmarkOverlay: false,
    expandedLhsUrl: EXPANDED_LHS_URL,
    lhsRailConfig: {items: [], ghostLoaderMenuItemCount: 2},
    threadsRailLoadTimeoutMs: 0,
    threadsRailPreloadDebounceMs: 0,
  });
  const metrics = fakeMetricsPrivate();
  const windowProxy = installMock(WindowProxy);
  // TestMock returns undefined for unmocked getters, which reads as offline.
  windowProxy.setResultFor('onLine', true);
  // Prevents the iframe from actually loading the LHS page.
  windowProxy.setResultFor('createIframeSrc', '');
  windowProxy.setResultFor('matchMedia', {matches: true});
  return {metrics, windowProxy};
}

export function teardownLeftHandSideTest() {
  document.body.style.margin = '';
  document.documentElement.style.removeProperty('--cr-animations-disabled');
  document.documentElement.dir = '';
  Reflect.deleteProperty(document, 'visibilityState');
}

// Ignore OS-level pointer events (e.g. from the real cursor resting over the
// rail in browser_tests) so hover preload and duration tracking do not fire
// unexpectedly. Attach in capture phase on `shadowRoot` because
// pointerenter/pointerleave do not bubble or cross shadow boundaries.
// Synthetic events (`!e.isTrusted`) dispatched by tests still propagate.
function stopTrustedPointerEvent(e: Event) {
  if (e.isTrusted) {
    e.stopImmediatePropagation();
  }
}

export async function createLeftHandSideElement():
    Promise<LeftHandSideElement> {
  const leftHandSide = document.createElement('cr-left-hand-side');
  document.body.appendChild(leftHandSide);
  for (const eventName of ['pointerenter', 'pointerleave']) {
    leftHandSide.shadowRoot.addEventListener(
        eventName, stopTrustedPointerEvent, true);
  }
  await microtasksFinished();
  return leftHandSide;
}

export function getExpandedIframe(leftHandSide: LeftHandSideElement):
    IframeElement|null {
  return leftHandSide.shadowRoot.querySelector<IframeElement>('#expanded');
}

export function getGhostLoader(leftHandSide: LeftHandSideElement): HTMLElement|
    null {
  return leftHandSide.shadowRoot.querySelector<HTMLElement>('#ghostLoader');
}

// The ghost loader is only in the DOM while the rail is expanded, so a missing
// ghost loader is not visible.
export function isGhostLoaderVisible(leftHandSide: LeftHandSideElement):
    boolean {
  const ghostLoader = getGhostLoader(leftHandSide);
  return !!ghostLoader &&
      getComputedStyle(ghostLoader).visibility === 'visible';
}

export function getGhostLoaderShadowRoot(leftHandSide: LeftHandSideElement):
    ShadowRoot {
  const ghostLoader = getGhostLoader(leftHandSide);
  assertTrue(!!ghostLoader);
  const element =
      ghostLoader.querySelector<HTMLElement>('ntp-lhs-ghost-loader');
  assertTrue(!!element);
  assertTrue(!!element.shadowRoot);
  return element.shadowRoot;
}

export function getGhostLoaderHeader(leftHandSide: LeftHandSideElement):
    LhsExpandedHeaderElement {
  const header =
      getGhostLoaderShadowRoot(leftHandSide)
          .querySelector<LhsExpandedHeaderElement>('ntp-lhs-expanded-header');
  assertTrue(!!header);
  return header;
}

export function getErrorView(leftHandSide: LeftHandSideElement): HTMLElement|
    null {
  return leftHandSide.shadowRoot.querySelector<HTMLElement>('#errorView');
}

// The error view is only in the DOM while the rail is expanded after a load
// error, so a missing error view is not visible.
export function isErrorViewVisible(leftHandSide: LeftHandSideElement): boolean {
  const errorView = getErrorView(leftHandSide);
  return !!errorView && getComputedStyle(errorView).visibility === 'visible';
}

export function getErrorViewShadowRoot(leftHandSide: LeftHandSideElement):
    ShadowRoot {
  const errorView = getErrorView(leftHandSide);
  assertTrue(!!errorView);
  const element = errorView.querySelector<HTMLElement>('ntp-lhs-error-view');
  assertTrue(!!element);
  assertTrue(!!element.shadowRoot);
  return element.shadowRoot;
}

export function getErrorViewHeader(leftHandSide: LeftHandSideElement):
    LhsExpandedHeaderElement {
  const header =
      getErrorViewShadowRoot(leftHandSide)
          .querySelector<LhsExpandedHeaderElement>('ntp-lhs-expanded-header');
  assertTrue(!!header);
  return header;
}

export function getExpandedIframeWindow(leftHandSide: LeftHandSideElement):
    Window {
  const iframeElement = getExpandedIframe(leftHandSide);
  assertTrue(!!iframeElement);
  const iframe = iframeElement.shadowRoot.querySelector('iframe');
  assertTrue(!!iframe);
  assertTrue(!!iframe.contentWindow);
  return iframe.contentWindow;
}

export function postLhsMessage(
    leftHandSide: LeftHandSideElement, data: unknown,
    origin: string = EXPANDED_LHS_ORIGIN,
    source: MessageEventSource|null = getExpandedIframeWindow(leftHandSide)) {
  window.dispatchEvent(new MessageEvent('message', {
    data,
    origin,
    source,
  }));
}

export function getBrandmark(leftHandSide: LeftHandSideElement):
    LhsBrandmarkElement {
  const brandmark =
      leftHandSide.shadowRoot.querySelector<LhsBrandmarkElement>('#brandmark');
  assertTrue(!!brandmark);
  return brandmark;
}
