// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AimButtonMode, SubmitButtonIconType} from 'chrome://new-tab-page/lazy_load.js';
import {VoiceAction} from 'chrome://new-tab-page/new_tab_page.js';
import {SingleTabMenuItemAction, SingleTabType} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxAimButtonElement} from 'chrome://resources/cr_components/composebox/composebox_aim_button.js';
import {ContextUploadStatus} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import type {ComposeboxSubmitElement} from 'chrome://resources/cr_components/composebox/composebox_submit.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {createAutocompleteResult, createSearchMatch} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {addTab, createComposeboxElement, FAKE_TOKEN_STRING, getSubmitContainer, setupComposeboxTest} from './test_support.js';

suite('ComposeboxSubmitTest', () => {
  let submitButton: ComposeboxSubmitElement;

  setup(async () => {
    loadTimeData.overrideValues({
      'composeboxSubmitButtonTitle': 'Submit',
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    submitButton = document.createElement('cr-composebox-submit');
    document.body.appendChild(submitButton);
    await microtasksFinished();
  });

  teardown(() => {
    document.body.removeAttribute('energy-effect-animation-enabled_');
  });

  test('renders default properties', () => {
    assertFalse(submitButton.disabled);
    assertEquals(SubmitButtonIconType.UPWARD, submitButton.iconType);

    const icon = submitButton.$.submitIcon;
    const overlay =
        submitButton.shadowRoot.querySelector<HTMLElement>('#submitOverlay');

    // Assert icon properties.
    assertTrue(icon.classList.contains('icon-arrow-upward'));
    assertFalse(icon.hasAttribute('disabled'));
    // Assert overlay properties.
    assertTrue(!!overlay);
    assertEquals('Submit', overlay.getAttribute('title'));
  });

  test('renders passed in properties', async () => {
    submitButton.disabled = true;
    submitButton.iconType = SubmitButtonIconType.FORWARD;
    submitButton.submitButtonTitle = 'Custom Title';
    await microtasksFinished();

    const icon = submitButton.$.submitIcon;
    const overlay =
        submitButton.shadowRoot.querySelector<HTMLElement>('#submitOverlay');

    // Assert icon properties.
    assertTrue(icon.classList.contains('icon-arrow-forward'));
    assertTrue(icon.hasAttribute('disabled'));
    // Assert overlay properties.
    assertTrue(!!overlay);
    assertEquals('Custom Title', overlay.getAttribute('title'));
  });

  test('dims energy layer when disabled and energy effect is on', async () => {
    // The energy layer holds the background color only when the energy
    // effect is enabled, so the dimming rule is gated on the same attribute.
    const energy =
        submitButton.shadowRoot.querySelector<HTMLElement>('#submitEnergy');
    assertTrue(!!energy);
    assertEquals('none', window.getComputedStyle(energy, '::after').content);

    document.body.toggleAttribute('energy-effect-animation-enabled_', true);
    assertEquals('""', window.getComputedStyle(energy, '::after').content);
    assertEquals(
        'blur(7px)', window.getComputedStyle(energy, '::after').filter);
    assertEquals('1', window.getComputedStyle(energy).opacity);

    submitButton.disabled = true;
    await microtasksFinished();

    assertEquals('0.4', window.getComputedStyle(energy).opacity);
  });

  test('dispatches submit-click when not disabled', async () => {
    let eventCount = 0;
    submitButton.addEventListener('submit-click', () => {
      eventCount++;
    });
    const container = submitButton.$.submitContainer;

    container.click();
    await microtasksFinished();

    assertEquals(1, eventCount);
  });

  test('does not dispatch submit-click when disabled', async () => {
    let eventCount = 0;
    submitButton.addEventListener('submit-click', () => {
      eventCount++;
    });
    submitButton.disabled = true;
    await microtasksFinished();
    const container = submitButton.$.submitContainer;

    container.click();
    await microtasksFinished();

    assertEquals(0, eventCount);
  });

  test('dispatches submit-focusin event', async () => {
    const focusinPromise = eventToPromise('submit-focusin', submitButton);
    const container = submitButton.$.submitContainer;

    container.dispatchEvent(new FocusEvent('focusin'));
    const event = await focusinPromise;

    assertTrue(!!event);
  });
});

suite('ComposeboxSmartComposeSubmitTest', () => {
  const testProxy = setupComposeboxTest();

  test('populates and passes smartComposeStats on submit', async () => {
    loadTimeData.overrideValues({
      composeboxSmartComposeEnabled: true,
      composeboxShowZps: true,
    });
    createComposeboxElement(testProxy, {
      searchboxNextEnabled: true,
    });
    await microtasksFinished();

    const inputElement = testProxy.element.getInputElement()
                             .shadowRoot.querySelector<HTMLElement>('#input')!;

    testProxy.element.smartComposeStats = {
      enabled: true,
      shownCount: 0,
      acceptedCount: 0,
      charactersAccepted: 0,
      shownLength: 0,
    };

    // Trigger render containing inline hint.
    const hint = ' hint';
    const matches = [createSearchMatch({
      fillIntoEdit: 'test',
      allowedToBeDefaultMatch: true,
    })];
    testProxy.element.lastQueriedInput = 'test';
    testProxy.element.haveReceivedSynchronousAutocompleteResponse = true;
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test',
          matches,
          smartComposeInlineHint: hint,
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Verification: shownCount and shownLength populated.
    assertDeepEquals(testProxy.element.smartComposeStats, {
      enabled: true,
      shownCount: 1,
      acceptedCount: 0,
      charactersAccepted: 0,
      shownLength: 5,  // Length of " hint"
    });

    // Trigger acceptance by tabbing.
    inputElement.focus();
    const tabEvent = new KeyboardEvent(
        'keydown',
        {key: 'Tab', bubbles: true, cancelable: true, composed: true});
    inputElement.dispatchEvent(tabEvent);
    await microtasksFinished();

    // Verification: acceptedCount and charactersAccepted populated.
    assertDeepEquals(testProxy.element.smartComposeStats, {
      enabled: true,
      shownCount: 1,
      acceptedCount: 1,
      charactersAccepted: 5,
      shownLength: 5,
    });

    // Delivering fresh results including a SECOND hint to verify accumulation.
    const hint2 = ' and more';
    testProxy.element.lastQueriedInput = 'test hint';
    testProxy.element.haveReceivedSynchronousAutocompleteResponse = true;
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test hint',
          matches,
          smartComposeInlineHint: hint2,
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Verification: shownCount and shownLength accumulated properly.
    assertDeepEquals(testProxy.element.smartComposeStats, {
      enabled: true,
      shownCount: 2,
      acceptedCount: 1,
      charactersAccepted: 5,
      shownLength: 14,  // 5 + 9 chars
    });

    // Accept the second hint.
    inputElement.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', bubbles: true, cancelable: true, composed: true}));
    await microtasksFinished();

    // Verification: acceptedCount and charactersAccepted accumulated.
    assertDeepEquals(testProxy.element.smartComposeStats, {
      enabled: true,
      shownCount: 2,
      acceptedCount: 2,
      charactersAccepted: 14,
      shownLength: 14,
    });

    // Delivering one last fresh result sets the final state for selection.
    testProxy.element.lastQueriedInput = 'test hint and more';
    testProxy.element.haveReceivedSynchronousAutocompleteResponse = true;
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test hint and more',
          matches,
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Select dummy match manually and trigger submit via submit container.
    testProxy.element.getDropdownElement().selectIndex(0);
    await microtasksFinished();

    const submitBtn =
        testProxy.element.shadowRoot.querySelector('cr-composebox-submit');
    assertTrue(!!submitBtn);
    const submitContainer = submitBtn.$.submitContainer;
    submitContainer.click();
    await microtasksFinished();

    // Verification: correct sequence of calls is triggered.
    assertEquals(
        testProxy.searchboxHandler.getCallCount('setSmartComposeStats'), 1);
    assertEquals(
        testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'), 1);

    const passedStats =
        testProxy.searchboxHandler.getArgs('setSmartComposeStats')[0];
    assertDeepEquals(passedStats, {
      enabled: true,
      shownCount: 2,
      acceptedCount: 2,
      charactersAccepted: 14,
      shownLength: 14,
    });
  });
});

suite('ComposeboxDelayedTabSubmitTest', () => {
  const testProxy = setupComposeboxTest();

  // Attaches a delayed tab whose snapshot has not been taken yet, which is
  // the state in which every submission path must be held.
  async function attachPendingDelayedTab(): Promise<string> {
    createComposeboxElement(testProxy, {searchboxNextEnabled: true});
    await microtasksFinished();
    const token = await addTab(testProxy, /*delayUpload=*/ true);
    await testProxy.element.updateComplete;
    assertFalse(testProxy.element.fileUploadsComplete);
    return token;
  }

  async function markSnapshotReady(token: string) {
    testProxy.searchboxCallbackRouterRemote.onContextualInputStatusChanged(
        token, ContextUploadStatus.kProcessing, null);
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(testProxy.element.fileUploadsComplete);
  }

  async function showMatch() {
    testProxy.searchboxCallbackRouterRemote.autocompleteResultChanged(
        createAutocompleteResult({
          queryId: testProxy.element.activeQueryId,
          input: 'test',
          matches: [createSearchMatch({fillIntoEdit: 'test'})],
        }));
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    const match =
        testProxy.element.getDropdownElement()
            .shadowRoot.querySelector<HTMLElement>('cr-composebox-match');
    assertTrue(!!match);
    return match;
  }

  test('submit button is held until the snapshot is ready', async () => {
    const token = await attachPendingDelayedTab();

    getSubmitContainer(testProxy).click();
    await microtasksFinished();
    assertEquals(0, testProxy.searchboxHandler.getCallCount('submitQuery'));

    await markSnapshotReady(token);
    getSubmitContainer(testProxy).click();
    await microtasksFinished();
    assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
  });

  test('suggestion click is held until the snapshot is ready', async () => {
    const token = await attachPendingDelayedTab();
    const match = await showMatch();

    match.click();
    await microtasksFinished();
    assertEquals(
        0, testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'));

    await markSnapshotReady(token);
    (await showMatch()).click();
    await microtasksFinished();
    assertEquals(
        1, testProxy.searchboxHandler.getCallCount('openAutocompleteMatch'));
  });

  test('voice result is kept but not submitted while held', async () => {
    const token = await attachPendingDelayedTab();
    const voiceActions: VoiceAction[] = [];
    testProxy.element.addEventListener('voice-search-action', (e: Event) => {
      voiceActions.push((e as CustomEvent<{value: VoiceAction}>).detail.value);
    });

    testProxy.element.onVoiceSearchFinalResult(
        new CustomEvent('voice-search-final-result', {detail: 'hello'}));
    await microtasksFinished();
    assertEquals(0, testProxy.searchboxHandler.getCallCount('submitQuery'));
    assertEquals('hello', testProxy.element.input);
    assertDeepEquals([], voiceActions);

    await markSnapshotReady(token);
    testProxy.element.onVoiceSearchFinalResult(
        new CustomEvent('voice-search-final-result', {detail: 'hello'}));
    await microtasksFinished();
    assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
    assertDeepEquals([VoiceAction.QUERY_SUBMITTED], voiceActions);
  });

  test('programmatic submit is held before the next render', async () => {
    createComposeboxElement(testProxy);
    testProxy.element.input = 'test';
    await microtasksFinished();
    testProxy.searchboxHandler.setPromiseResolveFor(
        'addTabContext', FAKE_TOKEN_STRING);
    const attachment = testProxy.element.addTabContextHandleCallback({
      tabId: 1,
      title: 'test',
      url: 'https://example.com',
      delayUpload: true,
      origin: TabAttachmentSource.kActionChip,
    });
    assertTrue(testProxy.element.canSubmitFilesAndInput);
    testProxy.element.submitQuery();
    assertEquals(0, testProxy.searchboxHandler.getCallCount('submitQuery'));

    await attachment;
    await markSnapshotReady(FAKE_TOKEN_STRING);
    testProxy.element.submitQuery();
    assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
  });

  test('AIM button is held until the snapshot is ready', async () => {
    // Read when attachPendingDelayedTab() constructs the element.
    loadTimeData.overrideValues({'composeboxPersistentAimButton': true});
    const token = await attachPendingDelayedTab();
    const aimButton =
        testProxy.element.shadowRoot.querySelector<ComposeboxAimButtonElement>(
            'cr-composebox-aim-button');
    assertTrue(!!aimButton);
    assertEquals(AimButtonMode.SEND, aimButton.mode);
    assertTrue(aimButton.disabled);

    await markSnapshotReady(token);
    assertEquals(AimButtonMode.SEND, aimButton.mode);
    assertFalse(aimButton.disabled);
  });
});

suite('ComposeboxSingleTabMenuItemSubmitTest', () => {
  const testProxy = setupComposeboxTest();

  test(
      'records Submitted when submitted with single tab menu item attached',
      async () => {
        createComposeboxElement(testProxy);
        testProxy.element.composeboxSource = 'NewTabPage';
        testProxy.element.input = 'summarize this tab';
        await microtasksFinished();

        testProxy.searchboxHandler.setPromiseResolveFor(
            'addTabContext', FAKE_TOKEN_STRING);
        await testProxy.element.onAddTabContext(
            new CustomEvent('add-tab-context', {
              detail: {
                id: 1,
                title: 'Recent Tab',
                url: 'https://example.com',
                delayUpload: false,
                origin: TabAttachmentSource.kContextMenu,
                singleTabType: SingleTabType.RECENT_TAB,
              },
            }));
        testProxy.searchboxCallbackRouterRemote.onContextualInputStatusChanged(
            FAKE_TOKEN_STRING, ContextUploadStatus.kUploadSuccessful, null);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        testProxy.element.submitQuery();
        assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
        assertEquals(
            1,
            testProxy.metrics.count(
                'ContextualSearch.SingleTabMenuItem.Action.NewTabPage',
                SingleTabMenuItemAction.RECENT_TAB_SUBMITTED));
      });

  test(
      'records CurrentTab Submitted when singleTabType is CurrentTab',
      async () => {
        createComposeboxElement(testProxy);
        testProxy.element.composeboxSource = 'ContextualTasks';
        testProxy.element.input = 'summarize current tab';
        await microtasksFinished();

        testProxy.searchboxHandler.setPromiseResolveFor(
            'addTabContext', FAKE_TOKEN_STRING);
        await testProxy.element.onAddTabContext(
            new CustomEvent('add-tab-context', {
              detail: {
                id: 1,
                title: 'Current Tab',
                url: 'https://example.com',
                delayUpload: false,
                origin: TabAttachmentSource.kContextMenu,
                singleTabType: SingleTabType.CURRENT_TAB,
              },
            }));
        testProxy.searchboxCallbackRouterRemote.onContextualInputStatusChanged(
            FAKE_TOKEN_STRING, ContextUploadStatus.kUploadSuccessful, null);
        await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        testProxy.element.submitQuery();
        assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
        assertEquals(
            1,
            testProxy.metrics.count(
                'ContextualSearch.SingleTabMenuItem.Action.ContextualTasks',
                SingleTabMenuItemAction.CURRENT_TAB_SUBMITTED));
      });

  test(
      'does not record Submitted when single tab item deselected before submit',
      async () => {
        createComposeboxElement(testProxy);
        testProxy.element.composeboxSource = 'NewTabPage';
        testProxy.element.input = 'summarize this tab';
        await microtasksFinished();

        testProxy.searchboxHandler.setPromiseResolveFor(
            'addTabContext', FAKE_TOKEN_STRING);
        await testProxy.element.onAddTabContext(
            new CustomEvent('add-tab-context', {
              detail: {
                id: 1,
                title: 'Recent Tab',
                url: 'https://example.com',
                delayUpload: false,
                origin: TabAttachmentSource.kContextMenu,
                singleTabType: SingleTabType.RECENT_TAB,
              },
            }));
        await testProxy.element.onDeleteTabContext(new CustomEvent(
            'delete-tab-context', {detail: {tabId: 1, fromUserAction: true}}));
        await microtasksFinished();

        testProxy.element.submitQuery();
        assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
        assertEquals(
            0,
            testProxy.metrics.count(
                'ContextualSearch.SingleTabMenuItem.Action.NewTabPage'));
      });

  test('does not record Submitted when tab was added from flyout', async () => {
    createComposeboxElement(testProxy);
    testProxy.element.composeboxSource = 'NewTabPage';
    testProxy.element.input = 'summarize this tab';
    await microtasksFinished();

    testProxy.searchboxHandler.setPromiseResolveFor(
        'addTabContext', FAKE_TOKEN_STRING);
    await testProxy.element.onAddTabContext(new CustomEvent('add-tab-context', {
      detail: {
        id: 1,
        title: 'Flyout Tab',
        url: 'https://example.com',
        delayUpload: false,
        origin: TabAttachmentSource.kContextMenu,
      },
    }));
    testProxy.searchboxCallbackRouterRemote.onContextualInputStatusChanged(
        FAKE_TOKEN_STRING, ContextUploadStatus.kUploadSuccessful, null);
    await testProxy.searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    testProxy.element.submitQuery();
    assertEquals(1, testProxy.searchboxHandler.getCallCount('submitQuery'));
    assertEquals(
        0,
        testProxy.metrics.count(
            'ContextualSearch.SingleTabMenuItem.Action.NewTabPage'));
  });
});
