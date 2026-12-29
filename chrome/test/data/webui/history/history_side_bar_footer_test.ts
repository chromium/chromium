// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {HistoryAppElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import type {PageRemote} from 'ui/webui/resources/cr_components/history/history.mojom-webui.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

suite('GoogleAccountFooter', function() {
  let app: HistoryAppElement;
  let testProxy: TestHistoryBrowserProxy;
  let callbackRouterRemote: PageRemote;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    callbackRouterRemote = testProxy.pageRemote;
  });

  async function createApp() {
    app = document.createElement('history-app');
    document.body.appendChild(app);
    return testProxy.handler.whenCalled('queryHistory');
  }

  // Simulate the browser notifying the page about other forms of history
  // changes.
  async function callOnHasOtherFormsChanged(hasChanged: boolean) {
    callbackRouterRemote.onHasOtherFormsChanged(hasChanged);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  function getGoogleAccountFooter() {
    const sidebar = app.$['contentSideBar'];
    const googleAccountFooter =
        sidebar.shadowRoot.querySelector<HTMLElement>('#google-account-footer');
    assertTrue(!!googleAccountFooter);
    return googleAccountFooter;
  }

  function isGoogleAccountFooterVisible() {
    const googleAccountFooter = getGoogleAccountFooter();
    return !googleAccountFooter.hidden;
  }

  function getGoogleAccountFooterMessageHTML() {
    const googleAccountFooter = getGoogleAccountFooter();

    const divElement = googleAccountFooter.querySelector('div:not([hidden])');
    assertTrue(!!divElement);

    // Make sure other div elements are hidden.
    const divHiddenElements =
        googleAccountFooter.querySelectorAll('div[hidden]');
    assertEquals(divHiddenElements.length, 2);

    return divElement.textContent;
  }

  function clickGoogleAccountFooterLinkWithId(id: string) {
    const googleAccountFooter = getGoogleAccountFooter();

    const divElement = googleAccountFooter.querySelector('div:not([hidden])');
    assertTrue(!!divElement);

    const linkElement = divElement.querySelector<HTMLAnchorElement>(`a#${id}`);
    assertTrue(!!linkElement);

    linkElement.click();
  }

  test('Neither My Activity nor Gemini Apps Activity visible', async () => {
    await createApp();
    assertFalse(isGoogleAccountFooterVisible());
  });

  test('Only My Activity visible', async () => {
    await createApp();
    await callOnHasOtherFormsChanged(true);

    assertTrue(isGoogleAccountFooterVisible());

    const expectedGmaOnlyMessage =
        'Your Google Account may have other forms of ' +
        'browsing history at myactivity.google.com';
    assertEquals(getGoogleAccountFooterMessageHTML(), expectedGmaOnlyMessage);

    // Verify that metric is recorded when the link is clicked and the correct
    // URL is opened.
    clickGoogleAccountFooterLinkWithId('footerGoogleMyActivityLink');
    assertEquals(1, testProxy.actionMap['SideBarFooterGoogleMyActivityClick']);

    const [url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals(
        'https://myactivity.google.com/myactivity/?utm_source=chrome_h', url);
  });

  test('Only Gemini Apps Activity visible', async () => {
    loadTimeData.overrideValues({
      isManaged: false,
      isGlicEnabled: true,
    });
    await createApp();

    assertTrue(isGoogleAccountFooterVisible());

    const expectedGaaOnlyMessage =
        'Your Google Account may have your Gemini History';
    assertEquals(getGoogleAccountFooterMessageHTML(), expectedGaaOnlyMessage);

    // Verify that metric is recorded when the link is clicked and the correct
    // URL is opened.
    clickGoogleAccountFooterLinkWithId('footerGeminiAppsActivityLink');
    assertEquals(
        1, testProxy.actionMap['SideBarFooterGeminiAppsActivityClick']);

    const [url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals('https://myactivity.google.com/product/gemini', url);
  });

  test('Both My Activity and Gemini Apps Activity visible', async () => {
    loadTimeData.overrideValues({
      isManaged: false,
      isGlicEnabled: true,
    });
    await createApp();
    await callOnHasOtherFormsChanged(true);

    assertTrue(isGoogleAccountFooterVisible());

    const expectedGmaAndGaaMessage =
        loadTimeData.getBoolean('isCriticalActionsEnabled') ?
        'Your Google Account may have other forms of browsing history at ' +
            'myactivity.google.com, such as auto browse visits in your ' +
            'Gemini History' :
        'Your Google Account may have other forms of browsing history at ' +
            'myactivity.google.com, such as your Gemini History';
    assertEquals(getGoogleAccountFooterMessageHTML(), expectedGmaAndGaaMessage);

    // Verify that metric is recorded when the link is clicked and the correct
    // URLs are opened.
    clickGoogleAccountFooterLinkWithId('footerGoogleMyActivityLink');
    assertEquals(1, testProxy.actionMap['SideBarFooterGoogleMyActivityClick']);

    const [gma_url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals(
        'https://myactivity.google.com/myactivity/?utm_source=chrome_h',
        gma_url);
    testProxy.handler.resetResolver('navigateToUrl');

    clickGoogleAccountFooterLinkWithId('footerGeminiAppsActivityLink');
    assertEquals(
        1, testProxy.actionMap['SideBarFooterGeminiAppsActivityClick']);

    const [gaa_url] = await testProxy.handler.whenCalled('navigateToUrl');
    assertEquals('https://myactivity.google.com/product/gemini', gaa_url);
  });

  test('Gemini Apps Activity hidden when glic disabled', async () => {
    loadTimeData.overrideValues({
      isManaged: false,
      isGlicEnabled: false,
    });
    await createApp();

    assertFalse(isGoogleAccountFooterVisible());
  });

  // <if expr="is_android">
  test('FooterLeavesBottomClearanceForUrlBubble', async () => {
    await createApp();
    await callOnHasOtherFormsChanged(true);

    const sidebar = app.$['contentSideBar'];
    const footer = sidebar.shadowRoot.querySelector<HTMLElement>('#footer');
    assertTrue(!!footer);
    const googleAccountFooter = getGoogleAccountFooter();

    const footerRect = footer.getBoundingClientRect();
    const googleAccountFooterRect = googleAccountFooter.getBoundingClientRect();
    const marginBottom = Number.parseFloat(
        getComputedStyle(googleAccountFooter).marginBottom);
    assertTrue(
        footerRect.bottom - googleAccountFooterRect.bottom >
        marginBottom + 0.05);
  });
  // </if>

  test('GoogleAccountFooterLinksConveyOpensInNewTab', async () => {
    loadTimeData.overrideValues({
      isManaged: false,
      isGlicEnabled: true,
    });
    await createApp();
    await microtasksFinished();
    await callOnHasOtherFormsChanged(true);

    const expected = loadTimeData.getString('opensInNewTab');
    assertTrue(expected.length > 0);
    const assertFooterLinksHaveDescription = () => {
      const links =
          getGoogleAccountFooter().querySelectorAll<HTMLAnchorElement>(
              'a[target="_blank"]');
      assertTrue(links.length > 0);
      for (const link of links) {
        assertEquals(expected, link.getAttribute('aria-description'));
      }
    };

    assertFooterLinksHaveDescription();

    // Verify aria-description persists across sidebar re-renders (which
    // re-assign .innerHTML on the footer containers).
    app.$['contentSideBar'].selectedPage = 'syncedTabs';
    await microtasksFinished();
    assertFooterLinksHaveDescription();
  });
});
