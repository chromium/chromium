// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {OnDeviceAiCapability, SettingsOnDeviceAiPageElement, SettingsOnDeviceAiPageEntryElement} from 'chrome://settings/lazy_load.js';
import {OnDeviceAiBrowserProxyImpl, OnDeviceModelCategory, OnDeviceModelStatus} from 'chrome://settings/lazy_load.js';
import {AiPageOnDeviceAiTurnOffDialogAction, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefsBrowserProxy, PrefService, resetRouterForTesting, Router} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createAsrCapability, createGemmaCapability} from './on_device_ai_page_test_util.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import {TestOnDeviceAiBrowserProxy} from './test_on_device_ai_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

const ON_DEVICE_AI_PREF_KEY = 'synthetic.settings.on_device_ai_enabled';

suite('OnDeviceAiPage', function() {
  let metricsBrowserProxy: TestMetricsBrowserProxy;
  let testBrowserProxy: TestOnDeviceAiBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  let page: SettingsOnDeviceAiPageElement;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('settings-on-device-ai-page');
    document.body.appendChild(page);
    await Promise.all([
      testBrowserProxy.whenCalled('getOnDeviceAiEnabled'),
      testBrowserProxy.whenCalled('getOnDeviceAiCapabilities'),
    ]);
    await microtasksFinished();
  }

  function getModelEntries(): NodeListOf<SettingsOnDeviceAiPageEntryElement> {
    return page.shadowRoot.querySelectorAll('settings-on-device-ai-page-entry');
  }

  function getDeleteButton(index: number): HTMLElement {
    const deleteButton =
        getModelEntries()[index]!.shadowRoot.querySelector<HTMLElement>(
            '#delete');
    assertTrue(!!deleteButton);
    return deleteButton;
  }

  function clickDeleteButton(index: number) {
    getDeleteButton(index).click();
  }

  async function search(searchTerm: string) {
    const subpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    const searchField = subpage.shadowRoot.querySelector('cr-search-field');
    assertTrue(!!searchField);
    searchField.setValue(searchTerm);
    await microtasksFinished();
  }

  async function assertTurnOffDialogAction(
      expected: AiPageOnDeviceAiTurnOffDialogAction) {
    assertEquals(
        expected,
        await metricsBrowserProxy.whenCalled(
            'recordAiPageOnDeviceAiTurnOffDialogAction'));
    assertEquals(
        1,
        metricsBrowserProxy.getCallCount(
            'recordAiPageOnDeviceAiTurnOffDialogAction'));
    metricsBrowserProxy.resetResolver(
        'recordAiPageOnDeviceAiTurnOffDialogAction');
  }

  setup(async function() {
    const prefsBrowserProxy = new TestPrefsBrowserProxy([]);
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();

    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showOnDeviceAiAdvancedSettings: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    testBrowserProxy = new TestOnDeviceAiBrowserProxy();
    OnDeviceAiBrowserProxyImpl.setInstance(testBrowserProxy);
    await createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    openWindowProxy.reset();
  });

  test('toggle default on and updates browser proxy', async function() {
    assertTrue(isVisible(page.$.onDeviceAiToggle));
    assertTrue(page.$.onDeviceAiToggle.checked);

    // Turning off requires confirmation: the toggle flips visually, but
    // nothing is committed until the dialog is confirmed.
    page.$.onDeviceAiToggle.$.control.click();
    await microtasksFinished();
    assertFalse(page.$.onDeviceAiToggle.checked);
    assertEquals(0, testBrowserProxy.getCallCount('setOnDeviceAiEnabled'));
    assertTrue(PrefService.getInstance()
                   .getPref<boolean>(ON_DEVICE_AI_PREF_KEY)
                   .value);

    const dialog =
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog');
    assertTrue(!!dialog);
    assertTrue(dialog.$.dialog.open);
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.INITIATED);

    const whenClosed = eventToPromise('close', dialog);
    dialog.$.confirm.click();
    await whenClosed;
    assertFalse(await testBrowserProxy.whenCalled('setOnDeviceAiEnabled'));
    await microtasksFinished();
    assertFalse(page.$.onDeviceAiToggle.checked);
    assertFalse(PrefService.getInstance()
                    .getPref<boolean>(ON_DEVICE_AI_PREF_KEY)
                    .value);
    assertNull(
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog'));
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.CONFIRMED);

    // Turning back on does not need confirmation.
    testBrowserProxy.resetResolver('setOnDeviceAiEnabled');
    page.$.onDeviceAiToggle.$.control.click();
    await microtasksFinished();
    assertTrue(page.$.onDeviceAiToggle.checked);
    assertNull(
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog'));
    assertTrue(await testBrowserProxy.whenCalled('setOnDeviceAiEnabled'));
    assertTrue(PrefService.getInstance()
                   .getPref<boolean>(ON_DEVICE_AI_PREF_KEY)
                   .value);
    assertEquals(
        0,
        metricsBrowserProxy.getCallCount(
            'recordAiPageOnDeviceAiTurnOffDialogAction'));
  });

  test('infoSectionAccordion', async function() {
    assertTrue(page.$.infoCollapse.opened);
    assertTrue(page.$.infoExpand.expanded);

    // Clicking the expand button collapses and expands without toggling.
    page.$.infoExpand.click();
    await microtasksFinished();
    assertFalse(page.$.infoCollapse.opened);
    assertFalse(page.$.infoExpand.expanded);
    assertTrue(page.$.onDeviceAiToggle.checked);
    assertEquals(0, testBrowserProxy.getCallCount('setOnDeviceAiEnabled'));

    page.$.infoExpand.click();
    await microtasksFinished();
    assertTrue(page.$.infoCollapse.opened);
    assertTrue(page.$.infoExpand.expanded);

    // Clicking the toggle row outside the switch collapses and expands without
    // toggling.
    page.$.onDeviceAiToggle.click();
    await microtasksFinished();
    assertFalse(page.$.infoCollapse.opened);
    assertFalse(page.$.infoExpand.expanded);
    assertTrue(page.$.onDeviceAiToggle.checked);
    assertEquals(0, testBrowserProxy.getCallCount('setOnDeviceAiEnabled'));

    page.$.onDeviceAiToggle.click();
    await microtasksFinished();
    assertTrue(page.$.infoCollapse.opened);
    assertTrue(page.$.infoExpand.expanded);
    assertTrue(page.$.onDeviceAiToggle.checked);

    // Clicking the switch itself does not collapse the info section.
    page.$.onDeviceAiToggle.$.control.click();
    await microtasksFinished();
    assertTrue(page.$.infoCollapse.opened);
    assertTrue(page.$.infoExpand.expanded);
    assertFalse(page.$.onDeviceAiToggle.checked);
  });

  test('turnOffDialogCancelKeepsOnDeviceAiOn', async function() {
    page.$.onDeviceAiToggle.$.control.click();
    await microtasksFinished();
    assertFalse(page.$.onDeviceAiToggle.checked);
    const dialog =
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog');
    assertTrue(!!dialog);
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.INITIATED);

    const whenClosed = eventToPromise('close', dialog);
    dialog.$.cancel.click();
    await whenClosed;
    await microtasksFinished();
    assertTrue(page.$.onDeviceAiToggle.checked);
    assertEquals(0, testBrowserProxy.getCallCount('setOnDeviceAiEnabled'));
    assertTrue(PrefService.getInstance()
                   .getPref<boolean>(ON_DEVICE_AI_PREF_KEY)
                   .value);
    assertNull(
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog'));
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.CANCELLED);
  });

  test('turnOffDialogEscapeKeepsOnDeviceAiOn', async function() {
    page.$.onDeviceAiToggle.$.control.click();
    await microtasksFinished();
    const dialog =
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog');
    assertTrue(!!dialog);
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.INITIATED);

    // Dismissing the dialog (e.g. with the Escape key) cancels the inner
    // cr-dialog and closes it without confirming.
    const whenClosed = eventToPromise('close', dialog);
    dialog.$.dialog.cancel();
    await whenClosed;
    await microtasksFinished();
    assertTrue(page.$.onDeviceAiToggle.checked);
    assertEquals(0, testBrowserProxy.getCallCount('setOnDeviceAiEnabled'));
    assertNull(
        page.shadowRoot.querySelector('settings-simple-confirmation-dialog'));
    await assertTurnOffDialogAction(
        AiPageOnDeviceAiTurnOffDialogAction.CANCELLED);
  });

  test('disallowed by policy disables toggle', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiEnabledResponse({
      enabled: true,
      allowedByPolicy: false,
    });
    await createPage();

    assertTrue(page.$.onDeviceAiToggle.controlDisabled());
    assertTrue(page.$.onDeviceAiToggle.isPrefEnforced());
    assertFalse(page.$.onDeviceAiToggle.checked);
  });

  test('learnMoreLinkClicked', async function() {
    page.$.onDeviceAiToggle.dispatchEvent(
        new CustomEvent('sub-label-link-clicked'));

    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(loadTimeData.getString('onDeviceAiLearnMoreUrl'), url);
  });

  test('webUiListenerUpdatesToggle', async function() {
    assertTrue(page.$.onDeviceAiToggle.checked);

    webUIListenerCallback('on-device-ai-enabled-changed', {
      enabled: false,
      allowedByPolicy: true,
    });
    await microtasksFinished();
    assertFalse(page.$.onDeviceAiToggle.checked);
  });

  test('models section shows empty state when no models', function() {
    assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));
    assertFalse(!!page.shadowRoot.querySelector('#modelsList'));
    assertEquals(0, getModelEntries().length);
  });

  test('models section lists installed models', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();

    assertFalse(!!page.shadowRoot.querySelector('#noModels'));
    const entries = getModelEntries();
    assertEquals(2, entries.length);
    assertDeepEquals(createGemmaCapability(), entries[0]!.capability);
    assertDeepEquals(createAsrCapability(), entries[1]!.capability);
  });

  test('models section hides downloadable models', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([
      createGemmaCapability(),
      {...createAsrCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
    ]);
    await createPage();

    assertFalse(!!page.shadowRoot.querySelector('#noModels'));
    const entries = getModelEntries();
    assertEquals(1, entries.length);
    assertDeepEquals(createGemmaCapability(), entries[0]!.capability);
  });

  test(
      'models section lists downloading and updating models', async function() {
        const downloadingCapability =
            createGemmaCapability({status: OnDeviceModelStatus.DOWNLOADING});
        const updatingCapability =
            createAsrCapability({status: OnDeviceModelStatus.UPDATING});
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([
          downloadingCapability,
          updatingCapability,
          createGemmaCapability(
              {id: 3, status: OnDeviceModelStatus.DOWNLOADABLE}),
        ]);
        await createPage();

        assertFalse(!!page.shadowRoot.querySelector('#noModels'));
        const entries = getModelEntries();
        assertEquals(2, entries.length);
        assertDeepEquals(downloadingCapability, entries[0]!.capability);
        assertDeepEquals(updatingCapability, entries[1]!.capability);
      });

  test('delete button removes model', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();
    assertEquals(2, getModelEntries().length);

    // Expand the second entry to ensure deleting the first preserves its state.
    getModelEntries()[1]!.$.expand.click();
    await microtasksFinished();
    assertTrue(getModelEntries()[1]!.$.collapse.opened);

    // The browser still lists a deleted model, but no longer as ready.
    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      {...createGemmaCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
      createAsrCapability(),
    ]);
    clickDeleteButton(0);
    assertEquals(
        createGemmaCapability().id,
        await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability'));
    await microtasksFinished();

    const entries = getModelEntries();
    assertEquals(1, entries.length);
    assertDeepEquals(createAsrCapability(), entries[0]!.capability);
    assertTrue(entries[0]!.$.collapse.opened);
  });

  test('deleting last model shows empty state', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability()]);
    await createPage();
    assertEquals(1, getModelEntries().length);

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      {...createGemmaCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
    ]);
    clickDeleteButton(0);
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    assertEquals(0, getModelEntries().length);
    assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));
  });

  test('deleting focused model moves focus to next model', async function() {
    const createThirdModel = () => {
      return createGemmaCapability({
        id: 3,
        category: OnDeviceModelCategory.PROOFREADING,
        categoryTitle: 'Proofreading',
      });
    };
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([
      createGemmaCapability({id: 1}),
      createAsrCapability({id: 2}),
      createThirdModel(),
    ]);
    await createPage();

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      createGemmaCapability({id: 1, status: OnDeviceModelStatus.DOWNLOADABLE}),
      createAsrCapability({id: 2}),
      createThirdModel(),
    ]);
    const deleteButton = getDeleteButton(0);
    deleteButton.focus();
    deleteButton.click();
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    assertEquals(getModelEntries()[0], page.shadowRoot.activeElement);
  });

  test(
      'deleting focused last model moves focus to previous model',
      async function() {
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
            [createGemmaCapability(), createAsrCapability()]);
        await createPage();

        testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
          createGemmaCapability(),
          {...createAsrCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
        ]);
        const deleteButton = getDeleteButton(1);
        deleteButton.focus();
        deleteButton.click();
        await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
        await microtasksFinished();

        assertEquals(getModelEntries()[0], page.shadowRoot.activeElement);
      });

  test('deleting focused only model moves focus to toggle', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability()]);
    await createPage();

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      {...createGemmaCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
    ]);
    const deleteButton = getDeleteButton(0);
    deleteButton.focus();
    deleteButton.click();
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    assertEquals(page.$.onDeviceAiToggle, page.shadowRoot.activeElement);
  });

  test('deleting unfocused model does not steal focus', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      {...createGemmaCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
      createAsrCapability(),
    ]);
    page.$.onDeviceAiToggle.focus();
    clickDeleteButton(0);
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    assertEquals(page.$.onDeviceAiToggle, page.shadowRoot.activeElement);
  });

  test(
      'deleting focused model keeps focus when row remains in list',
      async function() {
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
            [createGemmaCapability(), createAsrCapability()]);
        await createPage();

        testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse(
            [createGemmaCapability(), createAsrCapability()]);
        const deleteButton = getDeleteButton(0);
        deleteButton.focus();
        deleteButton.click();
        await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
        await microtasksFinished();

        assertEquals(
            deleteButton, getModelEntries()[0]!.shadowRoot.activeElement);
      });

  test('deleting model shows removed toast', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();
    assertFalse(page.$.toast.open);

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      createGemmaCapability(),
      {...createAsrCapability(), status: OnDeviceModelStatus.DOWNLOADABLE},
    ]);
    clickDeleteButton(1);
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    assertTrue(page.$.toast.open);
    assertEquals(
        loadTimeData.getStringF(
            'onDeviceAiModelRemovedToastLabel',
            createAsrCapability().categoryTitle),
        page.$.toast.textContent.trim());
  });

  test('search filters models by category title', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();

    await search('general-purpose');

    const entries = getModelEntries();
    assertEquals(1, entries.length);
    assertDeepEquals(createGemmaCapability(), entries[0]!.capability);
  });

  test('search filters models by description', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();

    await search('AUDIO');

    const entries = getModelEntries();
    assertEquals(1, entries.length);
    assertDeepEquals(createAsrCapability(), entries[0]!.capability);
  });

  test('search filters models by model name', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();

    await search('gemma');

    const entries = getModelEntries();
    assertEquals(1, entries.length);
    assertDeepEquals(createGemmaCapability(), entries[0]!.capability);
  });

  test('search without matches shows no results message', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();
    assertFalse(!!page.shadowRoot.querySelector('#noSearchResults'));

    await search('does not exist');

    assertEquals(0, getModelEntries().length);
    assertTrue(isVisible(page.shadowRoot.querySelector('#noSearchResults')));
    assertFalse(!!page.shadowRoot.querySelector('#noModels'));
  });

  test('search with no models keeps empty state', async function() {
    await search('gemma');

    assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));
    assertFalse(!!page.shadowRoot.querySelector('#noSearchResults'));
  });

  test('clearing search shows all models', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();
    await search('gemma');
    assertEquals(1, getModelEntries().length);

    await search('');

    assertEquals(2, getModelEntries().length);
  });

  test(
      'deleting one of multiple matching models keeps search filter',
      async function() {
        const createSecondMatch = () => {
          return createGemmaCapability({
            id: 3,
            category: OnDeviceModelCategory.PROOFREADING,
            categoryTitle: 'Proofreading',
          });
        };
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([
          createGemmaCapability({id: 1}),
          createAsrCapability({id: 2}),
          createSecondMatch(),
        ]);
        await createPage();
        await search('gemma');
        assertEquals(2, getModelEntries().length);

        testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
          createGemmaCapability(
              {id: 1, status: OnDeviceModelStatus.DOWNLOADABLE}),
          createAsrCapability({id: 2}),
          createSecondMatch(),
        ]);
        clickDeleteButton(0);
        await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
        await microtasksFinished();

        const entries = getModelEntries();
        assertEquals(1, entries.length);
        assertDeepEquals(createSecondMatch(), entries[0]!.capability);
        assertFalse(!!page.shadowRoot.querySelector('#noSearchResults'));
      });

  test('deleting only matching model keeps search filter', async function() {
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    await createPage();
    await search('gemma');
    assertEquals(1, getModelEntries().length);

    testBrowserProxy.setDeleteOnDeviceAiCapabilityResponse([
      createGemmaCapability({status: OnDeviceModelStatus.DOWNLOADABLE}),
      createAsrCapability(),
    ]);
    clickDeleteButton(0);
    await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability');
    await microtasksFinished();

    // The remaining model does not match the search term.
    assertEquals(0, getModelEntries().length);
    assertTrue(isVisible(page.shadowRoot.querySelector('#noSearchResults')));
  });

  test(
      'refreshes models when on-device AI enabled state changes',
      async function() {
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
            [createGemmaCapability(), createAsrCapability()]);
        await createPage();

        // Baseline: both models are shown and empty state is absent.
        assertEquals(2, getModelEntries().length);
        assertNull(page.shadowRoot.querySelector('#noModels'));

        // Turning on-device AI off fires 'on-device-ai-enabled-changed' and
        // uninstalls models in the backend.
        testBrowserProxy.resetResolver('getOnDeviceAiCapabilities');
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([]);
        webUIListenerCallback('on-device-ai-enabled-changed', {
          enabled: false,
          allowedByPolicy: true,
        });
        await testBrowserProxy.whenCalled('getOnDeviceAiCapabilities');
        await microtasksFinished();

        assertFalse(page.$.onDeviceAiToggle.checked);
        assertEquals(0, getModelEntries().length);
        assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));
      });

  test('refreshes models when navigating back to route', async function() {
    const routes = Router.getInstance().getRoutes();
    Router.getInstance().navigateTo(routes.ON_DEVICE_AI);
    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability()]);
    await createPage();

    // Baseline: only the initial model is shown.
    assertEquals(1, getModelEntries().length);

    // Leave the subpage, update backend models, and return to ON_DEVICE_AI.
    Router.getInstance().navigateTo(routes.AI);
    testBrowserProxy.resetResolver('getOnDeviceAiCapabilities');
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability(), createAsrCapability()]);
    Router.getInstance().navigateTo(routes.ON_DEVICE_AI);
    await testBrowserProxy.whenCalled('getOnDeviceAiCapabilities');
    await microtasksFinished();

    const entries = getModelEntries();
    assertEquals(2, entries.length);
    assertDeepEquals(createGemmaCapability(), entries[0]!.capability);
    assertDeepEquals(createAsrCapability(), entries[1]!.capability);
  });

  test(
      'ignores stale delete response when a newer refresh completes',
      async function() {
        testBrowserProxy.reset();
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
            [createGemmaCapability(), createAsrCapability()]);
        await createPage();
        assertEquals(2, getModelEntries().length);

        const deleteResolver = new PromiseResolver<OnDeviceAiCapability[]>();
        testBrowserProxy.deleteOnDeviceAiCapability = (id: number) => {
          testBrowserProxy.methodCalled('deleteOnDeviceAiCapability', id);
          return deleteResolver.promise;
        };

        clickDeleteButton(0);
        assertEquals(
            createGemmaCapability().id,
            await testBrowserProxy.whenCalled('deleteOnDeviceAiCapability'));

        // While the deletion is in-flight, turning on-device AI off triggers a
        // newer refresh that resolves with no installed models.
        testBrowserProxy.resetResolver('getOnDeviceAiCapabilities');
        testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse([]);
        webUIListenerCallback('on-device-ai-enabled-changed', {
          enabled: false,
          allowedByPolicy: true,
        });
        await testBrowserProxy.whenCalled('getOnDeviceAiCapabilities');
        await microtasksFinished();
        assertEquals(0, getModelEntries().length);
        assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));

        // When the older deletion resolves later with a stale list, it must not
        // overwrite the newer empty state.
        deleteResolver.resolve([
          createGemmaCapability({status: OnDeviceModelStatus.DOWNLOADABLE}),
          createAsrCapability(),
        ]);
        await microtasksFinished();

        assertEquals(0, getModelEntries().length);
        assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));
      });

  test('send feedback', async function() {
    assertTrue(isVisible(page.$.feedback));
    assertEquals(
        loadTimeData.getString('onDeviceAiEnabledLabel'),
        page.$.feedback.getAttribute('aria-label'));
    assertEquals(
        loadTimeData.getString('sendFeedbackButton'),
        page.$.feedback.getAttribute('aria-roledescription'));

    page.$.feedback.click();
    await testBrowserProxy.whenCalled('openFeedbackDialog');
  });

  test('settingsRefresh2026Layout', async function() {
    let subpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    assertFalse(subpage.classList.contains('multi-card'));

    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    testBrowserProxy.reset();
    await createPage();

    subpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    assertTrue(subpage.classList.contains('multi-card'));
    assertTrue(isVisible(page.$.feedback));
    assertTrue(isVisible(page.$.onDeviceAiToggle));
    assertTrue(isVisible(page.shadowRoot.querySelector('#modelsHeader')));
    assertTrue(isVisible(page.shadowRoot.querySelector('#noModels')));

    testBrowserProxy.reset();
    testBrowserProxy.setGetOnDeviceAiCapabilitiesResponse(
        [createGemmaCapability()]);
    await createPage();

    subpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    assertTrue(subpage.classList.contains('multi-card'));
    assertTrue(isVisible(page.$.feedback));
    assertTrue(isVisible(page.$.onDeviceAiToggle));
    assertTrue(isVisible(page.shadowRoot.querySelector('#modelsHeader')));
    assertTrue(isVisible(page.shadowRoot.querySelector('#modelsList')));
  });
});
