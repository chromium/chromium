// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {ClearBrowsingDataBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import type {SettingsOtherGoogleDataDialogElement} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement} from 'chrome://settings/settings.js';
import {AiSettingsSection, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PasswordManagerImpl, PasswordManagerPage, SignedInState, SyncBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestClearBrowsingDataBrowserProxy} from './test_clear_browsing_data_browser_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import {TestPasswordManagerProxy} from './test_password_manager_proxy.js';
import {TestSyncBrowserProxy} from './test_sync_browser_proxy.js';

// TODO(crbug.com/422340428): Add tests for back & cancel buttons.
suite('OtherGoogleDataDialog', function() {
  let dialog: SettingsOtherGoogleDataDialogElement;
  let passwordManagerProxy: TestPasswordManagerProxy;
  let testOpenWindowProxy: TestOpenWindowProxy;
  let testMetricsBrowserProxy: TestMetricsBrowserProxy;
  let testSyncBrowserProxy: TestSyncBrowserProxy;
  let testClearBrowsingDataBrowserProxy: TestClearBrowsingDataBrowserProxy;

  setup(async function() {
    passwordManagerProxy = new TestPasswordManagerProxy();
    PasswordManagerImpl.setInstance(passwordManagerProxy);

    testOpenWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(testOpenWindowProxy);

    testMetricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(testMetricsBrowserProxy);

    testSyncBrowserProxy = new TestSyncBrowserProxy();
    SyncBrowserProxyImpl.setInstance(testSyncBrowserProxy);

    testClearBrowsingDataBrowserProxy = new TestClearBrowsingDataBrowserProxy();
    ClearBrowsingDataBrowserProxyImpl.setInstance(
        testClearBrowsingDataBrowserProxy);

    loadTimeData.overrideValues({
      aiSettingsSection: AiSettingsSection.GEMINI,
    });
    await createDialog();
  });

  async function createDialog() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testSyncBrowserProxy.resetResolver('getSyncStatus');
    testClearBrowsingDataBrowserProxy.resetResolver('getSyncState');
    dialog = document.createElement('settings-other-google-data-dialog');
    document.body.appendChild(dialog);
    await Promise.all([
      testSyncBrowserProxy.whenCalled('getSyncStatus'),
      testClearBrowsingDataBrowserProxy.whenCalled('getSyncState'),
    ]);
    await microtasksFinished();
  }

  function setSignedInAndDseState(
      signedInState: SignedInState, isGoogleDse: boolean,
      nonGoogleSearchHistoryString?: string) {
    webUIListenerCallback('update-sync-state', {
      isNonGoogleDse: !isGoogleDse,
      nonGoogleSearchHistoryString: nonGoogleSearchHistoryString,
    });
    webUIListenerCallback('sync-status-changed', {
      signedInState: signedInState,
    });
  }

  test('PasswordManagerLinkClick', async function() {
    dialog.$.passwordManagerLink.click();

    assertEquals(
        PasswordManagerPage.PASSWORDS,
        await passwordManagerProxy.whenCalled('showPasswordManager'));

    assertEquals(
        'Settings.DeleteBrowsingData.PasswordManagerLinkClick',
        await testMetricsBrowserProxy.whenCalled('recordAction'));
  });

  test('MyActivityLinkClick', async function() {
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();

    const myActivityLink =
        dialog.shadowRoot.querySelector<CrLinkRowElement>('#myActivityLink');
    assertTrue(!!myActivityLink);
    assertTrue(isVisible(myActivityLink));
    myActivityLink.click();

    const url = await testOpenWindowProxy.whenCalled('openUrl');
    assertEquals(
        loadTimeData.getString('deleteBrowsingDataMyActivityUrl'), url);

    assertEquals(
        'Settings.DeleteBrowsingData.MyActivityLinkClick',
        await testMetricsBrowserProxy.whenCalled('recordAction'));
  });

  test('GoogleSearchHistoryLinkClick', async function() {
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();

    const googleSearchHistoryLink =
        dialog.shadowRoot.querySelector<CrLinkRowElement>(
            '#googleSearchHistoryLink');
    assertTrue(!!googleSearchHistoryLink);
    assertTrue(isVisible(googleSearchHistoryLink));
    googleSearchHistoryLink.click();

    const url = await testOpenWindowProxy.whenCalled('openUrl');
    assertEquals(
        loadTimeData.getString('deleteBrowsingDataSearchHistoryUrl'), url);

    assertEquals(
        'Settings.DeleteBrowsingData.GoogleSearchHistoryLinkClick',
        await testMetricsBrowserProxy.whenCalled('recordAction'));
  });

  test('NonGoogleSearchHistorySubLabel', async function() {
    setSignedInAndDseState(
        SignedInState.SIGNED_IN, /*isGoogleDse=*/ false,
        /*nonGoogleSearchHistoryString=*/ 'test');
    await microtasksFinished();

    const nonGoogleSearchHistoryLink =
        dialog.shadowRoot.querySelector<CrLinkRowElement>(
            '#nonGoogleSearchHistoryLink');
    assertTrue(!!nonGoogleSearchHistoryLink);
    assertTrue(isVisible(nonGoogleSearchHistoryLink));
    assertEquals('test', nonGoogleSearchHistoryLink.subLabel);
  });

  test('MyActivityVisibility', async function() {
    // Case 1: User is signed in, MyActivity link should be visible.
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#myActivityLink'));

    // Case 2: User is syncing, MyActivity link should be visible.
    setSignedInAndDseState(SignedInState.SYNCING, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#myActivityLink'));

    // Case 3: User is signed in paused, MyActivity link should be visible.
    setSignedInAndDseState(
        SignedInState.SIGNED_IN_PAUSED, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#myActivityLink'));

    // Case 4: User has web only sign-in in, MyActivity link should be hidden.
    setSignedInAndDseState(
        SignedInState.WEB_ONLY_SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#myActivityLink'));

    // Case 5: User is signed out, MyActivity link should be hidden.
    setSignedInAndDseState(SignedInState.SIGNED_OUT, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#myActivityLink'));

    // Case 6: User has undefined signedInState (e.g. ChromeOS Guest mode),
    // MyActivity link should be hidden.
    webUIListenerCallback('sync-status-changed', {});
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#myActivityLink'));
  });

  test('SearchHistoryVisibility', async function() {
    // Case 1: User is signed-in and has Google as their DSE, Google search
    // history link should be visible, non-Google search history row should be
    // hidden.
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 2: User is syncing and has Google as their DSE, Google search
    // history link should be visible, non-Google search history row should be
    // hidden.
    setSignedInAndDseState(SignedInState.SYNCING, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 3: User is signed-in paused and has Google as their DSE, Google
    // search history link should be visible, non-Google search history row
    // should be hidden.
    setSignedInAndDseState(
        SignedInState.SIGNED_IN_PAUSED, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 4: User is signed-in and does not have Google as their DSE, Google
    // search history link should be hidden, non-Google search history row
    // should be visible.
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ false);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertTrue(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 5: User has web only sign-in and does not have Google as their DSE,
    // Google search history link should be hidden, non-Google search history
    // row should be visible.
    setSignedInAndDseState(SignedInState.SIGNED_OUT, /*isGoogleDse=*/ false);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertTrue(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 6: User is signed out and has Google as their DSE, Google search
    // history link and non-Google search history row should be hidden.
    setSignedInAndDseState(SignedInState.SIGNED_OUT, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

    // Case 7: User has undefined signedInState (e.g. ChromeOS Guest mode) and
    // has Google as their DSE, Google search history link and non-Google search
    // history row should be hidden.
    webUIListenerCallback('sync-status-changed', {});
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#googleSearchHistoryLink'));
    assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));
  });

  test('DialogTitle', async function() {
    // Case 1: DSE is Google.
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    const title = dialog.shadowRoot.querySelector('[slot=title]');
    assertTrue(!!title);
    assertEquals(
        loadTimeData.getString('otherGoogleDataTitle'),
        title.textContent.trim());

    // Case 2: DSE is not Google.
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ false);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('otherDataTitle'), title.textContent.trim());
  });

  test('GeminiAppsActivityLinkClick', async function() {
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();

    const geminiAppsActivityLink =
        dialog.shadowRoot.querySelector<CrLinkRowElement>(
            '#geminiAppsActivityLink');
    assertTrue(!!geminiAppsActivityLink);
    assertTrue(isVisible(geminiAppsActivityLink));
    geminiAppsActivityLink.click();

    const url = await testOpenWindowProxy.whenCalled('openUrl');
    assertEquals(loadTimeData.getString('myActivityGeminiAppsUrl'), url);

    assertEquals(
        'Settings.DeleteBrowsingData.GeminiAppsActivityLinkClick',
        await testMetricsBrowserProxy.whenCalled('recordAction'));
  });

  test('GeminiAppsActivityVisibility', async function() {
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertTrue(isChildVisible(dialog, '#geminiAppsActivityLink'));

    setSignedInAndDseState(SignedInState.SIGNED_OUT, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#geminiAppsActivityLink'));

    webUIListenerCallback('sync-status-changed', {});
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#geminiAppsActivityLink'));

    loadTimeData.overrideValues({
      aiSettingsSection: AiSettingsSection.NONE,
    });
    await createDialog();
    setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
    await microtasksFinished();
    assertFalse(isChildVisible(dialog, '#geminiAppsActivityLink'));
  });

  test(
      'NonGoogleSearchHistoryRowAccessibilityAndPlainTextSubLabel',
      async function() {
        // Baseline: Google DSE hides the non-Google search history row even
        // when nonGoogleSearchHistoryString is omitted by C++.
        setSignedInAndDseState(SignedInState.SIGNED_IN, /*isGoogleDse=*/ true);
        await microtasksFinished();
        assertFalse(isChildVisible(dialog, '#nonGoogleSearchHistoryLink'));

        // Switch to a non-Google DSE whose name contains '&' and '<...>'.
        const rawInstruction =
            'Your search engine is Duck & Go <Work>. See their instructions ' +
            'for deleting your search history, if applicable.';
        setSignedInAndDseState(
            SignedInState.SIGNED_IN, /*isGoogleDse=*/ false, rawInstruction);
        await microtasksFinished();

        const row = dialog.shadowRoot.querySelector<CrLinkRowElement>(
            '#nonGoogleSearchHistoryLink');
        assertTrue(row !== null);
        assertTrue(isVisible(row));

        // Plain-text sub-label must not HTML-escape '&' or fail on '<...>'.
        assertEquals(rawInstruction, row.subLabel);

        // Because the trailing icon button is hidden via CSS, the row must not
        // expose external-link/hover affordances and must keep #label and
        // #subLabel exposed to assistive technology (aria-hidden="false").
        assertFalse(row.external);
        assertTrue(row.hasAttribute('no-hover'));
        assertEquals('default', getComputedStyle(row).cursor);

        const labelEl = row.shadowRoot.querySelector('#label');
        const subLabelEl = row.shadowRoot.querySelector('#subLabel');
        assertTrue(labelEl !== null);
        assertTrue(subLabelEl !== null);
        assertEquals('false', labelEl.getAttribute('aria-hidden'));
        assertEquals('false', subLabelEl.getAttribute('aria-hidden'));
      });
});
