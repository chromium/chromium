// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// cc_file_path: chrome/browser/glic/host/glic_api_browsertest.cc

import {                             //
  ActuationLocality,                 //
  ActuationTarget,                   //
  CancelActionsResult,               //
  ClientCapabilities,                //
  DataTransferAction,                //
  DataTransferActionsBlockedReason,  //
  ExperimentalTriggeringUpdateType,  //
  FileUploadPolicyState,             //
  FormFactor,                        //
  HostCapability,                    //
  InvocationSource,                  //
  MetricUserInputReactionType,       //
  PanelStateKind,                    //
  Platform,                          //
  PromptType,                        //
  ResponseStopCause,                 //
  SbThreatType,                      //
  ScreenshotEncryptionScheme,        //
  ScriptToolRejectionReason,         //
  ScrollToErrorReason,               //
  SendTabToSelfErrorReason,          //
  TooltipImpressionType,             //
  WebClientMode,                     //
  WebUseCounter,                     //
} from '/glic/glic_api/glic_api.js';
import type {                                  //
             ActuationLocalityState,           //
             AdditionalContext,                //
             CounterAbuseVerdict,              //
             DataTransferActionsBlockedNotice, //
             ExperimentalTriggeringUpdate,     //
             FocusedTabData,                   //
             GetPinCandidatesOptions,          //
             GlicBrowserHost,                  //
             GlicWebClient,                    //
             InvokeOptions,                    //
             Observable,                       //
             Observable2,                      //
             OpenPanelInfo,                    //
             PageMetadata,                     //
             PanelOpeningData,                 //
             PanelState,                       //
             ScriptToolRejection,              //
             ScriptToolRejectionDocument,      //
             ScrollToError,                    //
             SendTabToSelfError,               //
             TabContextResult,                 //
             TabData,                          //
             UserConfirmationDialogRequest,    //
             UserProfileInfo,                  //
} from '/glic/glic_api/glic_api.js';
import type {GlicBrowserHostImpl} from '/glic/glic_api_impl/glic_api_client.js';
import {Subject} from '/glic/observable.js';

import {               //
  ApiTestError,        //
  ApiTestFixtureBase,  //
  assertDefined,       //
  assertEquals,        //
  assertFalse,         //
  assertNotEquals,     //
  assertRejects,       //
  assertTrue,          //
  assertUndefined,     //
  checkDefined,        //
  mapObservable,       //
  observeSequence,     //
  readStream,          //
  runUntil,            //
  sleep,               //
  testMain,            //
  waitFor,             //
  WebClient,           //
} from './browser_test_base.js';
import type {SequencedSubscriber} from './browser_test_base.js';

class ApiTests extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testDoNothing() {}

  async testGetSendTabToSelfDevicesFeatureDisabled() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    assertFalse(capabilities.has(HostCapability.SEND_TAB_TO_SELF));
    assertUndefined(this.host.getSendTabToSelfDevices);
  }

  async testGetSendTabToSelfDevicesFeatureEnabled() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    assertTrue(capabilities.has(HostCapability.SEND_TAB_TO_SELF));
    assertDefined(this.host.getSendTabToSelfDevices);
    const devices = await this.host.getSendTabToSelfDevices();
    assertDefined(devices);
    assertEquals(devices.length, 1);
    assertEquals(devices[0]!.deviceGuid, 'device_guid_1');
    assertEquals(devices[0]!.deviceName, 'My Phone');
    assertEquals(devices[0]!.formFactor, FormFactor.PHONE);
    assertEquals(devices[0]!.lastUpdatedTime?.getTime(), 1700000000000);
  }

  async testGetSendTabToSelfDevicesModelNotReady() {
    assertDefined(this.host.getSendTabToSelfDevices);
    const devices = await this.host.getSendTabToSelfDevices();
    assertDefined(devices);
    assertEquals(devices.length, 0);
  }

  async testSendTabToSelfFeatureDisabled() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    assertFalse(capabilities.has(HostCapability.SEND_TAB_TO_SELF));
    assertUndefined(this.host.sendTabToSelf);
  }

  async testSendTabToSelfCustomUrl() {
    assertDefined(this.host.sendTabToSelf);
    await this.host.sendTabToSelf({
      targetDeviceGuid: 'device_guid_1',
      url: 'https://www.example.com/article',
      title: 'Example Article',
    });
    await this.host.sendTabToSelf({
      targetDeviceGuid: 'device_guid_1',
      url: 'https://www.example.com/untitled',
    });
  }

  async testSendTabToSelfExplicitTabId() {
    assertDefined(this.host.sendTabToSelf);
    const tabId = (this.testParams as {tabId: string}).tabId;
    await this.host.sendTabToSelf({
      targetDeviceGuid: 'device_guid_1',
      tabId,
    });
  }

  private async assertSendTabToSelfError(
      promise: Promise<void>,
      expectedReason: SendTabToSelfErrorReason): Promise<void> {
    let actualReason: SendTabToSelfErrorReason|undefined;
    try {
      await promise;
    } catch (e) {
      assertEquals((e as SendTabToSelfError).reasonType, 'sendTabToSelf');
      actualReason = (e as SendTabToSelfError).reason;
    }
    assertEquals(actualReason, expectedReason);
  }

  async testSendTabToSelfRejectsErrors() {
    assertDefined(this.host.sendTabToSelf);
    const params = this.testParams as {
      invalidUrlTabId: string,
      otherProfileTabId?: string,
    };

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'unknown_guid',
          url: 'https://www.example.com/',
        }),
        SendTabToSelfErrorReason.TARGET_DEVICE_NOT_FOUND);

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          url: 'chrome://flags',
        }),
        SendTabToSelfErrorReason.INVALID_URL);

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          url: '',
        }),
        SendTabToSelfErrorReason.INVALID_URL);

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          url: 'not-a-url',
        }),
        SendTabToSelfErrorReason.INVALID_URL);

    // Sending a tab navigated to an internal page (chrome://version) should
    // reject with INVALID_URL.
    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          tabId: params.invalidUrlTabId,
        }),
        SendTabToSelfErrorReason.INVALID_URL);

    // Omitting both url and tabId should reject with INVALID_REQUEST.
    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
        }),
        SendTabToSelfErrorReason.INVALID_REQUEST);

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          url: 'https://www.example.com/',
          tabId: '1',
        }),
        SendTabToSelfErrorReason.INVALID_REQUEST);

    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          tabId: '999999',
        }),
        SendTabToSelfErrorReason.TAB_NOT_FOUND);

    if (params.otherProfileTabId) {
      await this.assertSendTabToSelfError(
          this.host.sendTabToSelf({
            targetDeviceGuid: 'device_guid_1',
            tabId: params.otherProfileTabId,
          }),
          SendTabToSelfErrorReason.TAB_NOT_FOUND);
    }
  }

  async testSendTabToSelfModelNotReady() {
    assertDefined(this.host.sendTabToSelf);
    await this.assertSendTabToSelfError(
        this.host.sendTabToSelf({
          targetDeviceGuid: 'device_guid_1',
          url: 'https://www.example.com/',
        }),
        SendTabToSelfErrorReason.MODEL_NOT_READY);
  }

  async testRecordUseCounter() {
    assertDefined(this.host.getMetrics);
    const metrics = this.host.getMetrics();
    assertDefined(metrics);
    assertDefined(metrics.onRecordUseCounter);
    metrics.onRecordUseCounter(WebUseCounter.SUBMIT_PROMPT_WITH_AUTO_MODE);
  }

  async testDefaultInvocationSource() {
    const panelOpenData =
        checkDefined(this.client.panelOpenData.getCurrentValue());
    assertEquals(
        panelOpenData.invocationSource, InvocationSource.TOP_CHROME_BUTTON);
  }

  async testIsBrowserOpen() {
    assertDefined(this.host.isBrowserOpen);
    const isBrowserOpen = observeSequence(this.host.isBrowserOpen());
    assertTrue(await isBrowserOpen.next());
    // Close the browser.
    await this.advanceToNextStep();
    assertTrue(!await isBrowserOpen.next());
  }

  async testNavigateToDifferentClientPage() {
    // This test function is run twice.
    const runCount: number = this.testParams;

    const url = new URL(window.location.href);
    // First time:
    if (runCount === 0) {
      url.searchParams.set('foobar', '1');
      (async () => {
        await sleep(100);
        location.href = url.toString();
      })();
      return;
    }

    // Second time:
    assertEquals(runCount, 1);
    assertEquals(url.searchParams.get('foobar'), '1');
  }

  async testPanelWillOpenBeforeClientReady() {
    const openData = await observeSequence(this.client.panelOpenData).next();
    assertEquals('test_conversation_id', openData.conversationId);
    assertEquals(
        'Test Conversation Title',
        openData.conversationInfo?.conversationTitle);
    assertEquals(
        'test_client_data_from_cc', openData.conversationInfo?.clientData);
  }

  async testConversationRestoredAfterHibernation() {
    if (this.testParams === 'register') {
      assertDefined(this.host.registerConversation);
      await this.host.registerConversation({
        conversationId: 'hibernation_conversation',
        conversationTitle: 'Hibernation Title',
      });
    } else if (this.testParams === 'verify') {
      // This is a new client, loaded when the instance was awakened.
      const openData = await observeSequence(this.client.panelOpenData).next();
      assertEquals('hibernation_conversation', openData.conversationId);
      assertEquals(
          'hibernation_conversation',
          openData.conversationInfo?.conversationId);
      assertEquals(
          'Hibernation Title', openData.conversationInfo?.conversationTitle);
    } else {
      throw new Error(`Unexpected step: ${this.testParams}`);
    }
  }

  async testMaybeRefreshUserStatus() {
    assertDefined(this.host.maybeRefreshUserStatus);
    await this.host.maybeRefreshUserStatus();
  }

  async testMaybeRefreshUserStatusThrottled() {
    assertDefined(this.host.maybeRefreshUserStatus);
    for (let i = 0; i < 10; i++) {
      this.host.maybeRefreshUserStatus();
      await sleep(100);
    }
  }
  async testGetModelQualityClientIdFeatureDisabled() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    assertFalse(capabilities.has(HostCapability.GET_MODEL_QUALITY_CLIENT_ID));

    assertUndefined(this.host.getModelQualityClientId);
  }

  async testGetModelQualityClientIdFeatureEnabled() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    assertTrue(capabilities.has(HostCapability.GET_MODEL_QUALITY_CLIENT_ID));

    assertDefined(this.host.getModelQualityClientId);
    const clientId: string = await this.host.getModelQualityClientId();
    assertDefined(clientId);
  }

  async testGetFocusedTabStateV2BrowserClosed() {
    assertDefined(this.host.getFocusedTabStateV2);
    const sequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    // Ignore the initial focus.
    await sequence.next();
    await this.advanceToNextStep();
    const focus = await sequence.next();
    assertFalse(!!focus.hasFocus);
    assertDefined(focus.hasNoFocus);
  }

  // Helper function to pin the active tab. Asserts the tab is pinned, and
  // returns the tab ID.
  async pinActiveTab(): Promise<string> {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);
    const tabId = this.getActiveTabId();
    await this.host.pinTabs([tabId]);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.some(t => t.tabId === tabId));
    return tabId;
  }

  // Asserts that there is an active tab, and returns its tab ID.
  getActiveTabId(): string {
    const focus =
        checkDefined(this.host.getFocusedTabStateV2?.().getCurrentValue());
    return checkDefined(
        focus.hasFocus?.tabData.tabId ??
        focus.hasNoFocus?.tabFocusCandidateData?.tabId);
  }

  getFocusedTabId(): string {
    assertDefined(this.host.getFocusedTabStateV2);
    const focus = this.host.getFocusedTabStateV2().getCurrentValue();
    return checkDefined(focus?.hasFocus?.tabData.tabId);
  }

  observeActiveTab(): SequencedSubscriber<TabData|undefined> {
    return observeSequence(
        mapObservable(this.host.getFocusedTabStateV2!(), (focus) => {
          return focus?.hasFocus?.tabData ??
              focus?.hasNoFocus?.tabFocusCandidateData;
        }));
  }

  async testPinTabs() {
    // Pin the focused tab and verify it's sent.
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);
    await this.pinActiveTab();

    // Unpin and verify the pinned tab list is updated.
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    const tabId = checkDefined((await pinnedTabsUpdates.next())[0]?.tabId);
    assertTrue(await this.host.unpinTabs([tabId]));
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 0);
  }

  async testOpenPinnedTabPicker() {
    assertDefined(this.host.openPinnedTabPicker);
    // Verifies that calling openPinnedTabPicker resolves cleanly without error
    // on non-mobile test platforms (where it is currently a no-op).
    // TODO(crbug.com/548681335): Augment with end-to-end assertions once
    // Android picker mocking/delegation is testable in browser tests.
    await this.host.openPinnedTabPicker();
    await this.host.openPinnedTabPicker({});
  }

  async testPinTabsFailsWhenDoesNotExist() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);

    const tabId = this.getFocusedTabId();
    const nonExistTabId = 'not-exist';
    // Pinning a non existing tab id should fail.
    assertFalse(await this.host.pinTabs([tabId, nonExistTabId]));

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.length === 1 && tabs.some(t => t.tabId === tabId));

    // Un-pinning a non existing tab id should fail.
    assertFalse(await this.host.unpinTabs([tabId, nonExistTabId]));
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 0);
  }

  async testPinTabsStatePersistWhenClientRestarts() {
    const isFirstRun: boolean = (this.testParams as any).isFirstRun;

    if (isFirstRun) {
      assertDefined(this.host.pinTabs);
      assertDefined(this.host.getPinnedTabs);

      const tabId = (this.testParams as any).tabId;

      assertTrue(await this.host.pinTabs([tabId]));
      const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
      await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);
    } else {
      assertEquals(this.host.getPinnedTabs?.().getCurrentValue()?.length, 2);
    }
  }

  async testPinTabsStatePersistWhenClosePanelAndReopen() {
    assertDefined(this.host.closePanel);
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);

    const tabId = (this.testParams as any).tabId;

    assertTrue(await this.host.pinTabs([tabId]));
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    await this.host.closePanel();

    // Open glic window again.
    await this.advanceToNextStep();

    assertEquals(this.host.getPinnedTabs().getCurrentValue()?.length, 2);
  }

  async testUnpinTabsFailsWhenNotPinned() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);

    const tabId = this.testParams.tabId;

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    // Unpin tabId.
    assertTrue(await this.host.unpinTabs([tabId]));
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);

    // Unpinning a tab that is not pinned should fail.
    assertFalse(await this.host.unpinTabs([tabId]));
  }

  async testUnpinAllTabs() {
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinAllTabs);

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    // Unpin all tabs.
    this.host.unpinAllTabs();
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 0);
  }

  async testPinTabsHaveNoEffectOnFocusedTab() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.unpinAllTabs);

    const tabId1 = (this.testParams as any).tabId1;
    const tabId2 = (this.testParams as any).tabId2;

    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.setTabContextPermissionState);

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs!());
    // Initially, only the active tab (tabId2) is auto-pinned.
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);

    // Focused tab should be tabId2, which is active and pinned.
    const focusedTabUpdates =
        observeSequence(this.host.getFocusedTabStateV2!());
    await focusedTabUpdates.waitFor(
        (focus) => focus?.hasFocus?.tabData.tabId === tabId2);

    await this.host.setTabContextPermissionState(true);

    // Pin first tab (tabId1) which is in the background.
    assertTrue(await this.host.pinTabs([tabId1]));
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    // Focused tab should still be tabId2.
    assertEquals(
        this.host.getFocusedTabStateV2!
        ().getCurrentValue()
            ?.hasFocus?.tabData.tabId,
        tabId2);

    // Unpin all.
    await this.host.unpinAllTabs();
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 0);
  }

  async testUnpinTabsThatNavigateInBackground() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.closePanel);

    const tabId = (this.testParams as any).tabId;
    // Pin first_tab (background tab).
    assertTrue(await this.host.pinTabs([tabId]));

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs!());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    // Wait for the background tab to navigate. It should stay pinned.
    await this.advanceToNextStep();

    assertEquals(this.host.getPinnedTabs!().getCurrentValue()?.length, 2);

    // Close the panel.
    await this.host.closePanel();

    // The background tab will navigate again. It should be unpinned.
    await this.advanceToNextStep();

    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);
  }

  async testGetContextFromTabIgnorePermissionWhenPinned() {
    assertDefined(this.host.getContextFromTab);
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);

    // Fail getContextFromTab due to no tab context permission not granted.
    await this.host.setTabContextPermissionState(false);
    const tabId: string = this.getFocusedTabId();
    await this.host.unpinTabs([tabId]);  // Unpin required for multi-instance.
    await assertRejects(this.host.getContextFromTab(tabId, {}), {
      withErrorMessage: 'getContextFromTab failed: permission denied:' +
          ' context permission not enabled',
    });

    // Pinning the tab should allow ignoring the tab context permission.
    await this.host.pinTabs([tabId]);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.length === 1 && tabs.some((t) => t.tabId === tabId));

    const result = await this.host.getContextFromTab(tabId, {});
    assertDefined(result);
    assertEquals(result.tabData.tabId, tabId);
  }

  async testGetContextFromTabFailDifferentlyBasedOnPermission() {
    assertDefined(this.host.getContextFromTab);

    const tabId: string = this.testParams.tabId;
    // Make sure tabId is not the focused tab.
    assertNotEquals(tabId, this.getFocusedTabId());

    await this.host.setTabContextPermissionState(false);
    await assertRejects(this.host.getContextFromTab(tabId, {}), {
      withErrorMessage: 'getContextFromTab failed: permission denied:' +
          ' context permission not enabled',
    });

    await this.host.setTabContextPermissionState(true);
    await assertRejects(this.host.getContextFromTab(tabId, {}), {
      withErrorMessage: 'getContextFromTab failed: permission denied',
    });
  }

  async testGetContextFromTabFailsIfNotPinned() {
    assertDefined(this.host.getContextFromTab);
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.unpinTabs);
    assertDefined(this.host.getPinnedTabs);

    const tabId: string = this.testParams.tabId;
    // Make sure tabId is not the focused tab.
    assertNotEquals(tabId, this.getFocusedTabId());

    // Initially, only the active tab is auto-pinned.
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);

    await this.host.pinTabs([tabId]);
    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.length === 2 && tabs.some((t) => t.tabId === tabId));

    const result = await this.host.getContextFromTab(tabId, {});
    assertDefined(result);
    assertEquals(result.tabData.tabId, tabId);

    await this.host.unpinTabs([tabId]);
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);
    await assertRejects(this.host.getContextFromTab(tabId, {}), {
      withErrorMessage: 'getContextFromTab failed: permission denied:' +
          ' context permission not enabled',
    });
  }

  async testGetContextFromTabFailsIfDoesNotExist() {
    assertDefined(this.host.onModeChange);
    assertDefined(this.host.getContextFromTab);

    this.host.onModeChange(WebClientMode.TEXT);

    await assertRejects(
        this.host.getContextFromTab('not-exist', {}),
        {withErrorMessage: 'getContextFromTab failed: tab not found'},
    );
  }

  async testGetContextFromPinnedTabWithoutPermission() {
    assertDefined(this.host.getContextFromTab);
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getHostCapabilities);
    await this.host.setTabContextPermissionState(false);

    const focusSequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus = await focusSequence.next();
    const tabId = checkDefined(focus?.hasFocus?.tabData.tabId);

    // Tab is already pinned in multi-instance mode.
    if (!this.host.getHostCapabilities().has(HostCapability.MULTI_INSTANCE)) {
      assertTrue(await this.host.pinTabs([tabId]));
    }

    const result = await this.host.getContextFromTab(tabId, {});
    assertDefined(result);
    assertEquals(
        new URL(result.tabData.url).pathname, '/test_data/page.html',
        `Tab data has unexpected url ${result.tabData.url}`);
  }

  async testGetContextForActorFromTabWithoutPermission() {
    assertDefined(this.host.getContextForActorFromTab);
    assertDefined(this.host.getFocusedTabStateV2);
    await this.host.setTabContextPermissionState(true);
    const focusSequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus = await focusSequence.next();
    const tabId: string = checkDefined(focus?.hasFocus?.tabData.tabId);
    await this.host.setTabContextPermissionState(false);
    const result: TabContextResult =
        await this.host.getContextForActorFromTab(tabId, {});
    assertDefined(result);
  }

  async testGetContextForActorFromTabWithRestrictedUrl() {
    assertDefined(this.host.getContextForActorFromTab);
    assertDefined(this.host.getFocusedTabStateV2);
    await this.host.setTabContextPermissionState(true);
    const focusSequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus = await focusSequence.next();
    const tabId: string =
        checkDefined(focus?.hasNoFocus?.tabFocusCandidateData?.tabId);
    await assertRejects(this.host.getContextForActorFromTab(tabId, {}), {
      withErrorMessage: 'tabContext failed: permission denied',
    });
  }

  async testGetContextFromFocusedTabWithTopLevelPdf() {
    assertDefined(this.host.getContextFromFocusedTab);
    await this.host.setTabContextPermissionState(true);

    // The C++ part of this browser test already ensures the PDF has been loaded
    // by `pdf_extension_test_util::EnsurePDFHasLoaded`.
    const result = await this.host.getContextFromFocusedTab({pdfData: true});
    assertDefined(result);
    assertDefined(result.pdfDocumentData);
    assertDefined(result.pdfDocumentData.pdfData);
    assertEquals(
        result.pdfDocumentData.origin, new URL(result.tabData.url).origin);

    assertEquals(
        new URL(result.tabData.url).pathname, '/pdf/test.pdf',
        `Tab data has unexpected url ${result.tabData.url}`);
    assertFalse(!!result.webPageData);

    // Original PDF size is 7984 bytes, because Chrome reserializes the PDF,
    // the size can change, but it shouldn't be too small.
    const pdfData: Uint8Array =
        await readStream(result.pdfDocumentData!.pdfData!);
    assertTrue(
        pdfData.byteLength > 5000,
        `PDF data is too short. length=${pdfData.byteLength}`);
    assertEquals('%PDF', new TextDecoder().decode(pdfData.slice(0, 4)));
    assertFalse(result.pdfDocumentData!.pdfSizeLimitExceeded);
  }

  async testGetContextFromFocusedTabWithEmbeddedPdf() {
    assertDefined(this.host.getContextFromFocusedTab);
    assertDefined(this.host.getHostCapabilities);
    await this.host.setTabContextPermissionState(true);

    const embeddedPdfExtractionSupported = this.host.getHostCapabilities().has(
        HostCapability.EMBEDDED_PDF_BYTES_EXTRACTION);
    const result = await this.host.getContextFromFocusedTab(
        {pdfData: embeddedPdfExtractionSupported});

    if (embeddedPdfExtractionSupported) {
      // Embedded PDF bytes extraction should only be requested if the host has
      // the capability.
      // The C++ part of this browser test already ensures the PDF has been
      // loaded by `pdf_extension_test_util::EnsurePDFHasLoaded`.
      assertDefined(result);
      assertDefined(result.pdfDocumentData);
      assertDefined(result.pdfDocumentData.pdfData);
      assertEquals(
          result.pdfDocumentData.origin, this.testParams.expectedPdfOrigin);

      assertEquals(
          new URL(result.tabData.url).pathname, '/iframe.html',
          `Tab data has unexpected url ${result.tabData.url}`);

      // Original PDF size is 7984 bytes, because Chrome reserializes the PDF,
      // the size can change, but it shouldn't be too small.
      const pdfData: Uint8Array =
          await readStream(result.pdfDocumentData!.pdfData!);
      assertTrue(
          pdfData.byteLength > 5000,
          `PDF data is too short. length=${pdfData.byteLength}`);
      assertEquals('%PDF', new TextDecoder().decode(pdfData.slice(0, 4)));
      assertFalse(result.pdfDocumentData!.pdfSizeLimitExceeded);
    } else {
      // The host does not support embedded PDF bytes extraction, the context
      // request should not request PDF data.
      assertDefined(result);
      assertEquals(
          new URL(result.tabData.url).pathname, '/iframe.html',
          `Tab data has unexpected url ${result.tabData.url}`);
      assertUndefined(result.pdfDocumentData);
    }
  }

  async testGetContextFromFocusedTabWithEmbeddedPdfFeatureDisabled() {
    assertDefined(this.host.getContextFromFocusedTab);
    assertDefined(this.host.getHostCapabilities);
    await this.host.setTabContextPermissionState(true);

    const result = await this.host.getContextFromFocusedTab({pdfData: true});

    // The host does not support embedded PDF bytes extraction, the context
    // request should not request PDF data.
    assertDefined(result);
    assertEquals(
        new URL(result.tabData.url).pathname, '/iframe.html',
        `Tab data has unexpected url ${result.tabData.url}`);
    assertUndefined(result.pdfDocumentData);
  }

  async testGetContextFromFocusedTabWithoutPdf() {
    assertDefined(this.host.getContextFromFocusedTab);
    assertDefined(this.host.getHostCapabilities);
    await this.host.setTabContextPermissionState(true);

    const embeddedPdfExtractionSupported = this.host.getHostCapabilities().has(
        HostCapability.EMBEDDED_PDF_BYTES_EXTRACTION);

    const result = await this.host.getContextFromFocusedTab({
      pdfData: embeddedPdfExtractionSupported,
    });
    assertDefined(result);
    assertEquals(
        new URL(result.tabData.url).pathname, '/iframe.html',
        `Tab data has unexpected url ${result.tabData.url}`);
    assertUndefined(result.pdfDocumentData);
  }

  async testGetContextFromFocusedTabWithUnFocusablePage() {
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getContextFromFocusedTab);
    assertDefined(this.host.setTabContextPermissionState);

    // Confirms that the current tab has an un-focusable page.
    const focusSequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus = await focusSequence.next();
    assertDefined(focus.hasNoFocus);
    assertTrue(focusSequence.isEmpty());

    // Focused tab extraction should fail for an un-focusable page.
    await this.host.setTabContextPermissionState(true);
    await assertRejects(this.host.getContextFromFocusedTab({}), {
      withErrorMessage: 'getContextFromFocusedTab failed: permission denied',
    });
  }

  async testIsOnboardingCompleted() {
    assertDefined(this.host.isOnboardingCompleted);
    const completedSequence =
        observeSequence<boolean>(this.host.isOnboardingCompleted());
    assertFalse(await completedSequence.next());

    // Mark onboarding as completed.
    await this.advanceToNextStep();

    assertTrue(await completedSequence.next());
  }

  async testSetOnboardingCompleted() {
    assertDefined(this.host.setOnboardingCompleted);

    // Check that onboarding is not completed yet.
    await this.advanceToNextStep();

    // Call mojo to set onboarding completed.
    await this.host.setOnboardingCompleted();

    // Check that onboarding is completed.
    await this.advanceToNextStep();
  }

  async testOpenOsMediaPermissionSettings() {
    assertDefined(this.host.openOsPermissionSettingsMenu);
    this.host.openOsPermissionSettingsMenu('media');
  }

  async testOpenOsGeoPermissionSettings() {
    assertDefined(this.host.openOsPermissionSettingsMenu);
    this.host.openOsPermissionSettingsMenu('geolocation');
  }

  async testGetOsMicrophonePermissionStatusAllowed() {
    assertDefined(this.host.getOsMicrophonePermissionStatus);
    assertTrue(await this.host.getOsMicrophonePermissionStatus());
  }

  async testGetOsMicrophonePermissionStatusNotAllowed() {
    assertDefined(this.host.getOsMicrophonePermissionStatus);
    assertFalse(await this.host.getOsMicrophonePermissionStatus());
  }

  async testGetOsHotkeyState() {
    assertDefined(this.host.getOsHotkeyState);
    const osHotkeyState = observeSequence(this.host.getOsHotkeyState());
    let hotkeyState = await osHotkeyState.next();
    assertEquals(this.testParams.expectedHotkey, hotkeyState.hotkey);
    await this.advanceToNextStep();
    hotkeyState = await osHotkeyState.next();
    assertEquals(this.testParams.expectedHotkey, hotkeyState.hotkey);
    await this.advanceToNextStep();
    hotkeyState = await osHotkeyState.next();
    assertEquals(this.testParams.expectedHotkey, hotkeyState.hotkey);
  }

  async testGetFocusedTabStateV2WithNavigation() {
    assertDefined(this.host.getFocusedTabStateV2);
    const sequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus: FocusedTabData = await sequence.next();
    assertDefined(focus.hasFocus);
    assertEquals(
        new URL(focus.hasFocus.tabData.url).pathname, '/test_data/page.html',
        `url=${focus.hasFocus.tabData.url}`);
    assertFalse(!!focus.hasNoFocus);

    // After a second navigation occurs.
    await this.advanceToNextStep();
    const focus2: FocusedTabData = await sequence.next();
    assertDefined(focus2.hasFocus);
    assertEquals(
        new URL(focus2.hasFocus.tabData.url).pathname, '/test_data/page2.html',
        `url=${focus2.hasFocus.tabData.url}`);

    await this.advanceToNextStep();
    let focus3: FocusedTabData = await sequence.next();

    // After a navigation occurs in a new tab, there could first exist a
    // transitory states where the focus is not yet available, is empty, or
    // still previous page.
    while (focus3.hasNoFocus ||
           (!!focus3.hasFocus &&
            (focus3.hasFocus.tabData.url === '' ||
             focus3.hasFocus.tabData.url.endsWith('page2.html')))) {
      focus3 = await sequence.next();
    }

    // Final state, after the tab is fully loaded.
    assertDefined(focus3.hasFocus);
    assertEquals(
        new URL(focus3.hasFocus.tabData.url).pathname,
        '/glic/browser_tests/test.html', `url=${focus3.hasFocus.tabData.url}`);
    assertFalse(!!focus3.hasNoFocus);
  }

  async testGetFocusedTabStateV2WithNavigationWhenInactive() {
    assertDefined(this.host.getFocusedTabStateV2);
    const sequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus: FocusedTabData = await sequence.next();
    assertDefined(focus.hasFocus);
    assertEquals(
        new URL(focus.hasFocus.tabData.url).pathname, '/test_data/page.html',
        `url=${focus.hasFocus.tabData.url}`);
    assertFalse(!!focus.hasNoFocus);

    // After Glic is closed, navigation occurs.
    await this.advanceToNextStep();

    // The client should receive the updated state even while closed (since it's
    // kept alive).
    const focus2: FocusedTabData = await sequence.next();
    assertDefined(focus2.hasFocus);
    assertEquals(
        new URL(focus2.hasFocus.tabData.url).pathname, '/test_data/page2.html',
        `url=${focus2.hasFocus.tabData.url}`);

    // Reopen the panel.
    await this.advanceToNextStep();
  }

  async testSingleFocusedTabUpdatesOnTabEvents() {
    assertDefined(this.host.getFocusedTabStateV2);
    const sequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());

    // #1: Initial state has the first tab open.
    {
      const focus: FocusedTabData = await sequence.next();
      assertDefined(focus.hasFocus);
      assertEquals(
          new URL(focus.hasFocus.tabData.url).pathname, '/test_data/page.html',
          `url=${focus.hasFocus.tabData.url}`);
      assertFalse(!!focus.hasNoFocus);
      assertTrue(sequence.isEmpty());
    }

    // #2: After navigation in the first tab.
    {
      await this.advanceToNextStep();
      const focus: FocusedTabData = await sequence.next();
      assertDefined(focus.hasFocus);
      assertEquals(
          new URL(focus.hasFocus.tabData.url).pathname, '/test_data/page2.html',
          `url=${focus.hasFocus.tabData.url}`);
      assertFalse(!!focus.hasNoFocus);
      assertTrue(sequence.isEmpty());
    }

    // #3: After a second tab is created and focused.
    {
      await this.advanceToNextStep();
      // Tab creation and activation triggers transient deactivation and load
      // states (sending hasNoFocus) before the tab is pinned and fully loaded.
      const focus = await sequence.waitFor(
          f => !!f.hasFocus && f.hasFocus.tabData.url.endsWith('page.html'));
      assertDefined(focus.hasFocus);
      assertEquals(
          new URL(focus.hasFocus.tabData.url).pathname, '/test_data/page.html',
          `url=${focus.hasFocus.tabData.url}`);
      assertFalse(!!focus.hasNoFocus);
      assertTrue(sequence.isEmpty());
    }
  }

  async testGetZoomLevel() {
    assertDefined(this.host.getZoomLevel);
    const zoomLevelSequence = observeSequence(this.host.getZoomLevel());
    const initialZoom = await zoomLevelSequence.next();
    // Verify that the initial zoom is around 1.0.
    assertTrue(
        initialZoom > 0.8 && initialZoom < 1.2,
        `Initial zoom is unexpected: ${initialZoom}`);

    await this.advanceToNextStep();

    const newZoom = await zoomLevelSequence.next();
    // Verify that zoom increased.
    assertTrue(
        newZoom > initialZoom,
        `Zoom did not increase: initial=${initialZoom}, new=${newZoom}`);
    // Verify that the zoom change is reasonable (e.g. around 10% change, but
    // can be smaller due to display scaling).
    const diff = newZoom - initialZoom;
    assertTrue(
        diff > 0.005 && diff < 0.3, `Zoom change is unexpected: diff=${diff}`);
  }

  async testGetHostCapabilities() {
    assertDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await this.host.getHostCapabilities();
    const expectedCapabilities: HostCapability[] = this.testParams ?? [];
    assertEquals(
        this.capabilitiesToString(Array.from(capabilities)),
        this.capabilitiesToString(expectedCapabilities));
  }

  private capabilitiesToString(capabilities: HostCapability[]): string {
    return `[${capabilities.map(this.capabilityToString).sort().join(',')}]`;
  }

  private capabilityToString(capability: HostCapability): string {
    const capabilityName = HostCapability[capability];
    if (capabilityName) {
      return capabilityName;
    }
    throw new Error(`Unknown capability: ${capability}`);
  }

  async testGetContextFromFocusedTabWithoutPermission() {
    assertDefined(this.host.onModeChange);
    this.host.onModeChange(WebClientMode.AUDIO);

    assertDefined(this.host.unpinTabs);
    const tabId = this.getFocusedTabId();
    await this.host.unpinTabs([tabId]);

    assertDefined(this.host.getContextFromFocusedTab);
    await assertRejects(this.host.getContextFromFocusedTab({}), {
      withErrorMessage: 'getContextFromFocusedTab failed: permission denied:' +
          ' context permission not enabled',
    });
  }

  async testGetContextFromFocusedTabWithNoRequestedData() {
    assertDefined(this.host.getContextFromFocusedTab);
    const result = await this.host.getContextFromFocusedTab({});
    assertDefined(result);
    // tabData is present, but pageContent and screenshot are not.
    assertDefined(result.tabData);
    assertEquals(
        new URL(result.tabData.url).pathname, '/glic/browser_tests/test.html',
        `Tab data has unexpected url ${result.tabData.url}`);
    assertFalse('pageContent' in result);
    assertFalse('screenshot' in result);
  }

  async testGetContextFromFocusedTabWithAllRequestedData() {
    assertDefined(this.host.getContextFromFocusedTab);
    const result = await this.host.getContextFromFocusedTab({
      innerText: true,
      viewportScreenshot: true,
      annotatedPageContent: true,
      maxMetaTags: 32,
      pdfData: true,
    });
    assertDefined(result);
    assertDefined(result.tabData);
    assertEquals(
        new URL(result.tabData.url).pathname, '/glic/browser_tests/test.html',
        `Tab data has unexpected url ${result.tabData.url}`);
    assertFalse(!!result.pdfDocumentData);  // The page is not a PDF.
    assertDefined(result.webPageData);
    assertEquals(
        'This is a test page', result.webPageData.mainDocument.innerText);
    assertDefined(result.viewportScreenshot);
    assertTrue(
        (result.viewportScreenshot.data.byteLength ?? 0) > 0,
        `Expected viewport screenshot bytes, got ${
            result.viewportScreenshot.data.byteLength}`);
    assertTrue(result.viewportScreenshot.heightPixels > 0);
    assertTrue(result.viewportScreenshot.widthPixels > 0);
    assertEquals('image/jpeg', result.viewportScreenshot.mimeType);
    assertDefined(result.annotatedPageData);
    const annotatedPageContentSize =
        (await new Response(result.annotatedPageData.annotatedPageContent)
             .bytes())
            .length;
    assertTrue(annotatedPageContentSize > 1);

    // Check metadata.
    assertDefined(result.annotatedPageData.metadata);
    assertDefined(result.annotatedPageData.metadata.frameMetadata);
    assertEquals(result.annotatedPageData.metadata.frameMetadata.length, 1);
    const frameMetadata = result.annotatedPageData.metadata.frameMetadata[0];
    assertDefined(frameMetadata);
    const url: URL = new URL(frameMetadata.url);
    assertEquals(url.pathname, '/glic/browser_tests/test.html');
    assertEquals(frameMetadata.metaTags.length, 1);
    const metaTag = frameMetadata.metaTags[0];
    assertDefined(metaTag);
    assertEquals(metaTag.name, 'author');
    assertEquals(metaTag.content, 'George');
  }

  // Returns the focused tab's innerText and decoded annotated page content,
  // after checking that the context is for the focused tab.
  async getFocusedTabTextContext():
      Promise<{innerText: string, annotatedPageContent: string}> {
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getContextFromFocusedTab);
    assertDefined(this.host.setTabContextPermissionState);
    await this.host.setTabContextPermissionState(true);
    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const focusedTab = checkDefined(focus.hasFocus?.tabData);

    const result = await this.host.getContextFromFocusedTab({
      innerText: true,
      annotatedPageContent: true,
    });
    assertEquals(focusedTab.tabId, result.tabData.tabId);
    assertEquals(focusedTab.url, result.tabData.url);
    const annotatedPageData = checkDefined(result.annotatedPageData);
    const annotatedPageContent =
        await new Response(annotatedPageData.annotatedPageContent).text();
    return {
      innerText:
          checkDefined(checkDefined(result.webPageData).mainDocument.innerText),
      annotatedPageContent,
    };
  }

  async testGetContextFromFocusedTabWithModalDialog() {
    const {innerText, annotatedPageContent} =
        await this.getFocusedTabTextContext();
    // The modal dialog makes the rest of the page inert, but the background
    // text is still extracted.
    for (const text of ['Background report text', 'Modal dialog text']) {
      assertTrue(
          innerText.includes(text),
          `innerText should include '${text}', got: ${innerText}`);
      assertTrue(
          annotatedPageContent.includes(text),
          `annotatedPageContent should include '${text}'`);
    }
  }

  async testGetContextFromFocusedTabWithTable() {
    const {innerText, annotatedPageContent} =
        await this.getFocusedTabTextContext();
    // innerText separates cells with tabs and rows with newlines.
    for (const row
             of ['Region\tTarget\tActual', 'Europe\t1250.5\t1078.25',
                 'Latin America\t640.75\t525.4']) {
      assertTrue(
          innerText.includes(row),
          `innerText should include row '${row}', got: ${
              JSON.stringify(innerText)}`);
    }
    // Annotated page content is a serialized proto, so this only checks that
    // the cell strings are in it.
    for (const cell
             of ['Region', 'Europe', '1078.25', 'Latin America', '525.4']) {
      assertTrue(
          annotatedPageContent.includes(cell),
          `annotatedPageContent should include cell '${cell}'`);
    }
  }

  async testPinTabsFailsWhenIncognitoWindow() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);

    assertFalse(await this.host.pinTabs([this.testParams.incognitoTabId]));

    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    // The active tab is auto-pinned (length = 1), but the incognito tab cannot
    // be pinned.
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 1);
  }

  async testUnpinTabsWhileClosing() {
    assertDefined(this.host.closePanel);
    const tabId = await this.pinActiveTab();
    const {promise, resolve} = Promise.withResolvers<boolean>();
    this.client.onNotifyPanelWasClosed = () => {
      this.host.unpinTabs!([tabId]).then(resolve);
    };
    await this.host.closePanel();
    assertTrue(await promise);
  }

  async testPinTabsWithTwoTabs() {
    // Pin the focused tab and verify it's sent.
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.unpinTabs);
    assertDefined(this.host.getFocusedTabStateV2);

    const tabId = await this.pinActiveTab();

    // Focus the next tab.
    await this.advanceToNextStep();

    // Wait for active tab to change and pin the focused tab.
    await this.observeActiveTab().waitFor((f) => f?.tabId !== tabId);
    const tabId2 = await this.pinActiveTab();

    // Wait until we see two pinned tabs.
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 2);

    assertTrue(await this.host.unpinTabs([tabId, tabId2]));
    await pinnedTabsUpdates.waitFor((tabs) => tabs.length === 0);

    // Detach / Close the tab.
    await this.advanceToNextStep();
  }

  async testGetTabByIdWithDiscard() {
    assertDefined(this.host.getTabById);

    // Observe a valid tab id.
    const tabId = this.testParams as string;
    const obs = this.host.getTabById(tabId);
    assertUndefined(obs.getCurrentValue());
    const sequence = observeSequence(obs);
    const tabData = await sequence.next();
    assertEquals(tabId, tabData.tabId);
    assertTrue(
        tabData.url.endsWith('test.html'), `unexpected url: ${tabData.url}`);

    // Discard the tab in C++.
    await this.advanceToNextStep();

    // Navigate the new discarded tab in C++.
    await sequence.waitFor(tabData => tabData.url.endsWith('test.html?q=hi'));

    // Close the tab in C++.
    await this.advanceToNextStep();
    await sequence.waitForComplete();

    // A new subscription should complete without receiving anything.
    const newSeq = observeSequence(this.host.getTabById(tabId));
    await newSeq.waitForComplete();
    assertTrue(newSeq.isEmpty());
  }

  async testGetTabById() {
    assertDefined(this.host.getTabById);

    // Observe an invalid tab id.
    {
      const seq = observeSequence(this.host.getTabById('notA_TabId'));
      await seq.completed;
      assertTrue(seq.isEmpty());
    }

    // Observe a valid tab id that is not found.
    {
      const seq = observeSequence(this.host.getTabById('31415926'));
      await seq.completed;
      assertTrue(seq.isEmpty());
    }

    // Observe a valid tab id.
    {
      const tabId = this.testParams as string;
      const obs = this.host.getTabById(tabId);
      assertTrue(
          obs === this.host.getTabById(tabId),
          'Should return the same observable instance while active');
      assertUndefined(obs.getCurrentValue());

      // 1. First subscriber connects to source over Mojo.
      const sequence1 = observeSequence(obs);
      const tabData1 = await sequence1.next();
      assertEquals(tabId, tabData1.tabId);
      assertTrue(
          tabData1.url.endsWith('test.html'),
          `unexpected url: ${tabData1.url}`);
      assertEquals(obs.getCurrentValue()?.url, tabData1.url);

      // 2. Late subscriber immediately receives the current cached value.
      const sequence2 = observeSequence(obs);
      const tabData2 = await sequence2.next();
      assertEquals(tabData1.url, tabData2.url);

      // 3. Unsubscribing one subscriber leaves the second subscriber active
      // and connected over Mojo (deduplication & ref-counting).
      sequence1.unsubscribe();

      // Navigate the tab in C++.
      await this.advanceToNextStep();
      const updatedData =
          await sequence2.waitFor(t => t.url.endsWith('test.html?q=hi'));
      assertEquals(obs.getCurrentValue()?.url, updatedData.url);

      // 4. Unsubscribing the last subscriber starts the unsubscription timer.
      // Resubscribing to the same cached observable reconnects to source.
      sequence2.unsubscribe();
      const sequence3 = observeSequence(obs);
      const tabData3 = await sequence3.next();
      assertEquals(updatedData.url, tabData3.url);
      assertTrue(
          obs === this.host.getTabById(tabId),
          'Cached observable should remain in set while tab is open');
      assertFalse((obs as any).isStopped());

      // 5. Close the tab in C++.
      await this.advanceToNextStep();
      await sequence3.waitForComplete();
      assertTrue((obs as any).isStopped());

      // 6. A new request for the closed tab should return a fresh observable
      // that completes without receiving anything.
      const newObs = this.host.getTabById(tabId);
      assertTrue(
          obs !== newObs,
          'Expected a new observable instance after the previous completed');
      const newSeq = observeSequence(newObs);
      await newSeq.waitForComplete();
      assertTrue(newSeq.isEmpty());
    }
  }

  async testUnallowedOriginNavigationBlocked() {}

  async testGetUserProfileInfo() {
    assertDefined(this.host.getUserProfileInfo);
    assertDefined(this.host.getPlatform);
    const profileInfo: UserProfileInfo = await this.host.getUserProfileInfo();
    const platform = await this.host.getPlatform();

    assertEquals('Glic Testing', profileInfo.displayName);
    assertEquals('glic-test@example.com', profileInfo.email);

    assertEquals('Glic', profileInfo.givenName);
    assertEquals(false, profileInfo.isManaged!);
    if (platform !== Platform.CHROME_OS) {
      assertTrue((profileInfo.localProfileName?.length ?? 0) > 0);
      // Can be 'Your Chrome' or 'Your Chromium'.
      assertEquals('Your C', profileInfo.localProfileName?.substring(0, 6));
    }
  }

  async testGetUserProfileInfoCached() {
    assertDefined(this.host.getUserProfileInfo);
    assertDefined(this.host.getPlatform);

    // 1. Fetch the profile (non-cached).
    const profileInfo1: UserProfileInfo = await this.host.getUserProfileInfo();

    // Verify basic data validity.
    assertEquals('Glic Testing', profileInfo1.displayName);
    assertEquals('glic-test@example.com', profileInfo1.email);

    // 2. Fetch the profile again (cached).
    const profileInfo2: UserProfileInfo = await this.host.getUserProfileInfo();

    // 3. Verify that the returned object is the *same instance* as the first
    // one.
    assertTrue(
        profileInfo1 === profileInfo2,
        'Expected cached profile object identity to match');

    // 4. Verify Avatar Blob Caching (Lazy Loading).
    if (profileInfo1.avatarIcon) {
      const avatarPromise1: Promise<Blob|undefined> = profileInfo1.avatarIcon();
      const avatarPromise2: Promise<Blob|undefined> = profileInfo1.avatarIcon();

      // Ensure that the implementation caches the promise itself.
      assertTrue(
          avatarPromise1 === avatarPromise2,
          'Expected avatar promise identity to match');

      const blob1: Blob|undefined = await avatarPromise1;

      // If the user has an avatar, verify the blob.
      if (blob1) {
        assertTrue(blob1.size > 0);
      }
    }
  }

  async testGetUserProfileInfoDoesNotDeferWhenInactive() {
    assertDefined(this.host.getUserProfileInfo);
    assertDefined(this.host.closePanel);
    assertDefined(this.host.getPlatform);
    await this.closePanelAndWaitUntilInactive();
    const profileInfo: UserProfileInfo = await this.host.getUserProfileInfo();
    const platform = await this.host.getPlatform();
    assertEquals('glic-test@example.com', profileInfo.email);
    if (platform !== Platform.CHROME_OS) {
      // Can be 'Your Chrome' or 'Your Chromium'.
      assertEquals('Your C', profileInfo.localProfileName?.substring(0, 6));
    }
  }

  async testErrorShownOnMojoPipeError() {
    if (this.testParams?.triggerError) {
      // Calling getModelQualityClientId triggers a mojo pipe error because the
      // runtime feature is disabled.
      (this.host as GlicBrowserHostImpl)
          .getHandler()
          .getModelQualityClientId()
          .catch(() => {});
    }
  }

  async testPanelActiveWithMicrophone() {
    await this.advanceToNextStep();
    await this.advanceToNextStep();
  }

  async testRequestHeader() {
    const rpcUrls: string[] = this.testParams.rpcUrls;
    await Promise.all(rpcUrls.map(url => fetch(url)));
  }

  async testRequestHeaderFreNotStarted() {}

  async testDialogResponseCallOrder() {
    assertDefined(this.host.uninterruptActorTask);
    assertDefined(this.host.createTask);
    assertDefined(this.host.interruptActorTask);
    assertDefined(this.host.selectUserConfirmationDialogRequestHandler);

    // Create a task and subscribe to user confirmation dialog requests.
    const task_id = await this.host.createTask();
    const dialogRequestPromise =
        new Promise<UserConfirmationDialogRequest>((resolve) => {
          assertDefined(this.host.selectUserConfirmationDialogRequestHandler);
          this.host.selectUserConfirmationDialogRequestHandler!
              ().subscribe((request: UserConfirmationDialogRequest) => {
                resolve(request);
              });
        });

    // Wait for the C++ side to request a dialog.
    await this.advanceToNextStep();
    const request: UserConfirmationDialogRequest = await dialogRequestPromise;

    // Respond to the dialog request and then uninterrupt the actor task. The
    // C++ side will check that the dialog response and uninterrupt happen in
    // the called order.
    assertDefined(request);
    request.onDialogClosed({response: {permissionGranted: false}});

    // TODO(b/477060111): This test fails without this. Because onDialogClosed
    // resolves a promise, the Mojo response isn't sent until the promise's
    // microtask runs. It should probably return a promise which can be
    // awaited. This await yields so that the response message is sent before
    // uninterruptActorTask.
    await new Promise((resolve) => void setTimeout(resolve, 0));

    this.host.uninterruptActorTask(task_id);
  }

  async testPopupOpens() {
    const link = document.createElement('a');
    link.setAttribute('href', 'https://www.chromium.org');

    // Attach a click listener to force opening as a popup with specific
    // dimensions. Including features like width/height forces a new window
    // instead of a tab.
    link.addEventListener('click', (e) => {
      e.preventDefault();
      window.open(
          link.getAttribute('href')!, 'popup_window',
          'width=500,height=500,scrollbars=yes,resizable=yes');
    });

    document.body.appendChild(link);
    link.click();
  }

  async testWindowOpenOpensTab() {
    const button = document.createElement('button');
    button.addEventListener('click', () => {
      window.open('https://www.chromium.org', '_blank');
    });
    document.body.appendChild(button);
    button.click();
  }

  async testCtrlClickLinkOpensTab() {
    const link = document.createElement('a');
    link.setAttribute('href', 'https://www.chromium.org');
    document.body.appendChild(link);
    const isMac = (await this.host.getPlatform?.()) === Platform.MAC_OS ||
        /Mac/.test(navigator.platform);
    link.dispatchEvent(new MouseEvent('click', {
      ctrlKey: !isMac,
      metaKey: isMac,
      bubbles: true,
      cancelable: true,
      view: window,
    }));
  }

  async testOpenGlicSettingsPage() {
    assertDefined(this.host.openGlicSettingsPage);
    this.host.openGlicSettingsPage();
  }

  async testOpenPasswordManagerSettingsPage() {
    assertDefined(this.host.openPasswordManagerSettingsPage);
    this.host.openPasswordManagerSettingsPage();
  }

  async testOpenContactInfoSettingsPage() {
    assertDefined(this.host.openContactInfoSettingsPage);
    this.host.openContactInfoSettingsPage();
  }

  async testSwitchConversationToOldConversationInPlace() {
    assertDefined(this.host.switchConversation);
    await this.host.switchConversation(
        {conversationId: 'A', conversationTitle: 'Title A'});
  }

  async testSwitchConversationToNewConversationInPlace() {
    assertDefined(this.host.switchConversation);
    await this.host.switchConversation();
  }

  async testClosedCaptioning() {
    assertDefined(this.host.getClosedCaptioningSetting);
    assertDefined(this.host.setClosedCaptioningSetting);
    const closedCaptioningState =
        observeSequence(this.host.getClosedCaptioningSetting());
    assertFalse(await closedCaptioningState.next());
    await this.host.setClosedCaptioningSetting(true);
    assertTrue(await closedCaptioningState.next());
  }

  async testRefreshSignInCookies() {
    assertDefined(this.host.refreshSignInCookies);
    await this.host.refreshSignInCookies();
  }

  async testSignInPauseState() {
    assertDefined(this.host.getUserProfileInfo);
    assertDefined(this.host.getPlatform);
    const profileInfo = await this.host.getUserProfileInfo();
    assertEquals('Glic Testing', profileInfo.displayName);
  }

  async testSwitchConversationToOldConversationNewInstance() {
    assertDefined(this.host.switchConversation);
    await this.host.switchConversation(
        {conversationId: 'initial_id', conversationTitle: 'Initial Title'});
    await this.advanceToNextStep();
    await this.host.switchConversation(
        {conversationId: 'A', conversationTitle: 'Title A'});
  }

  async testSwitchConversationToNewConversationNewInstance() {
    assertDefined(this.host.switchConversation);
    await this.host.switchConversation(
        {conversationId: 'initial_id', conversationTitle: 'Initial Title'});
    await this.advanceToNextStep();
    await this.host.switchConversation();
  }

  async testCanAttachPanelToFallbackEmbedder() {
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.canAttachPanel);
    const pinOnBindEnabled = Boolean(this.initData?.pinOnBindEnabled);
    const link = document.createElement('a');
    link.setAttribute('href', 'https://www.chromium.org');
    link.setAttribute('target', '_blank');
    document.body.appendChild(link);
    link.click();
    if (pinOnBindEnabled) {
      // The opened tab should be pinned.
      await observeSequence(this.host.getPinnedTabs())
          .waitFor(tabs => tabs.length === 2);
    } else {
      // When pin-on-bind is disabled, the opened tab is daisy-chained (bound)
      // but not auto-pinned.
      await observeSequence(this.host.getFocusedTabStateV2()).waitFor(state => {
        return state.hasNoFocus?.tabFocusCandidateData?.url ===
            'https://www.chromium.org/';
      });
      assertEquals(1, this.host.getPinnedTabs().getCurrentValue()?.length);
    }

    // Detach panel
    this.host.detachPanel!();

    // Verify state.
    await observeSequence(this.host.getPanelState!())
        .waitFor(
            state =>
                state !== undefined && state.kind === PanelStateKind.DETACHED);

    // The user will close the tab in C++.
    await this.advanceToNextStep();

    // The panel should still be detached.
    const panelStateAfterClose = this.host.getPanelState!().getCurrentValue();
    assertDefined(panelStateAfterClose);
    assertEquals(panelStateAfterClose.kind, PanelStateKind.DETACHED);

    // Verify it is possible to attach
    await observeSequence(this.host.canAttachPanel!()).waitForValue(true);
  }

  async testUnresponsive() {
    // Don't respond to responsiveness checks.
    this.client.checkResponsive = () => {
      return new Promise<void>(() => {});
    };
  }

  async testGetFileUploadAllowedCapability() {
    assertTrue(!!this.host.getFileUploadAllowedCapability);
    const allowed =
        this.host.getFileUploadAllowedCapability!().getCurrentValue();
    assertTrue(allowed === FileUploadPolicyState.ENABLED);

    const stateUpdate = new Promise<void>((resolve) => {
      this.host.getFileUploadAllowedCapability!().subscribe((val) => {
        if (val === FileUploadPolicyState.DISABLED) {
          resolve();
        }
      });
    });

    await this.advanceToNextStep();
    await stateUpdate;
  }

  async testGetContextFromFocusedTabWithIframe() {
    await this.host.setTabContextPermissionState(true);

    const result = await this.host.getContextFromFocusedTab?.({
      viewportScreenshot: true,
    });

    assertDefined(result);
    assertEquals(
        new URL(result.tabData.url).pathname, '/browser_tests/test_iframe.html',
        `Tab data has unexpected url ${result.tabData.url}`);

    assertDefined(result.screenshotInfo);
    const bytes = await new Response(result.screenshotInfo).bytes();
    assertTrue(bytes.length > 0, 'screenshotInfo should not be empty');

    const decoded = new TextDecoder().decode(bytes);
    assertTrue(
        decoded.includes('test.html'),
        `screenshotInfo should contain the iframe URL 'test.html', got: ${
            decoded}`);
  }

  async testReloadWebUi() {}

  async testReloadDetachedRemainsResizable() {}

  async testDefaultTabContextApiIsUndefinedWhenFeatureDisabled() {
    assertTrue(this.host.getDefaultTabContextPermissionState === undefined);
  }

  async testGetDefaultTabContextPermissionState() {
    assertDefined(this.host.getDefaultTabContextPermissionState);
    const defaultTabContextState =
        observeSequence(this.host.getDefaultTabContextPermissionState());
    assertTrue(await defaultTabContextState.next() as boolean);
    await this.advanceToNextStep();
    assertFalse(await defaultTabContextState.next() as boolean);
  }

  async testPinOnBind() {
    assertDefined(this.host.getDefaultTabContextPermissionState);
    assertDefined(this.host.getFocusedTabStateV2);
    const defaultTabContextState =
        observeSequence(this.host.getDefaultTabContextPermissionState());
    assertTrue(await defaultTabContextState.next() as boolean);
    assertDefined(this.host.getPinnedTabs);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());

    // The active tab should be automatically pinned on bind.
    const pinnedTabs =
        await pinnedTabsUpdates.waitFor(tabs => tabs.length === 1);
    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const activeTabId = checkDefined(focus.hasFocus?.tabData.tabId);
    assertEquals(pinnedTabs[0]!.tabId, activeTabId);
  }

  async testNoPinOnBindWhenSettingOff() {
    assertDefined(this.host.getPinnedTabs);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());

    // The initial value is an empty array.
    const initialTabs = await pinnedTabsUpdates.next();
    assertEquals(0, initialTabs.length);

    // Wait briefly to ensure no unexpected updates arrive.
    await sleep(200);
    assertTrue(
        pinnedTabsUpdates.isEmpty(),
        'Pinned tabs should remain empty when auto-pinning is disabled.');
  }

  async testWebActuationSettingIsUndefinedWhenFeatureDisabled() {
    assertTrue(this.host.getActuationOnWebSetting === undefined);
  }

  async testGetWebActuationSetting() {
    assertDefined(this.host.getActuationOnWebSetting);
    const webActuationSetting =
        observeSequence(this.host.getActuationOnWebSetting());
    assertFalse(await webActuationSetting.next() as boolean);
    await this.advanceToNextStep();
    assertTrue(await webActuationSetting.next() as boolean);
  }

  async testInvocationSource() {
    const expectedSource = this.testParams as number;
    await observeSequence(this.client.panelOpenData)
        .waitFor((data) => data && data.invocationSource === expectedSource);
  }

  private async assertCreateTabFails(url: string) {
    assertDefined(this.host.createTab);
    await assertRejects(
        this.host.createTab(url, {openInBackground: false}),
        {withErrorMessage: 'createTab: failed'});
  }

  async testCreateTab() {
    assertDefined(this.host.createTab);
    // Open a tab pointing to test.html.
    const url = location.href;
    const data = await this.host.createTab(url, {openInBackground: false});
    assertEquals(data.url, url);
  }

  async testCreateTabSimple() {
    assertDefined(this.host.createTab);
    const url = location.href + '#simple';
    const data = await this.host.createTab(url, {openInBackground: false});
    assertEquals(data.url, url);
  }

  // Hands off to a new tab, then closes the panel, as the GE web app does when
  // opening a conversation in the full web app.
  private async createTabThenClosePanel() {
    assertDefined(this.host.createTab);
    assertDefined(this.host.closePanel);
    const url = location.href + '#handoff';
    const data = await this.host.createTab(url, {openInBackground: false});
    assertEquals(data.url, url);

    const closedPromise = Promise.withResolvers<void>();
    this.client.onNotifyPanelWasClosed = closedPromise.resolve;
    await this.host.closePanel();
    await waitFor(closedPromise.promise);
  }

  async testCreateTabThenClosePanel() {
    await this.createTabThenClosePanel();
  }

  async testCreateTabThenClosePanelDetached() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);
    this.host.detachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.DETACHED);

    await this.createTabThenClosePanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.HIDDEN);
  }

  async testActivateTabWithUrl() {
    assertDefined(this.host.createTab);
    assertDefined(this.host.activateTabWithUrl);
    const prodUrl = location.href + '#activate_prod';
    const createdProd = await this.host.createTab(prodUrl, {});
    assertEquals(createdProd.url, prodUrl);
    assertTrue(await this.browser.navigateTab(createdProd.tabId, prodUrl));

    // Open another tab so prodUrl is no longer the active tab.
    const blankUrl = location.href + '#blank';
    const createdBlank = await this.host.createTab(blankUrl, {});
    assertEquals(createdBlank.url, blankUrl);
    assertTrue(await this.browser.navigateTab(createdBlank.tabId, blankUrl));

    // Activating with autopush URL but matching prod pattern should deduplicate
    // and return prod tab.
    const autopushUrl = location.href + '#activate_autopush';
    const activated = await this.host.activateTabWithUrl(
        autopushUrl, {pattern: '*activate_prod*'});
    assertDefined(activated);
    assertEquals(activated.tabId, createdProd.tabId);
    assertEquals(activated.url, prodUrl);

    // Activating a non-existent URL should fall back to creating a new tab
    // without showing the Glic side panel.
    const fallbackUrl = location.href + '&nonexistent=1#activate_fallback';
    const fallbackCreated = await this.host.activateTabWithUrl(
        fallbackUrl, {pattern: '*activate_nonexistent*'});
    assertDefined(fallbackCreated);
    assertEquals(fallbackCreated.url, fallbackUrl);
  }

  async testActivateTabWithUrlAcrossWindows() {
    assertDefined(this.host.createTab);
    assertDefined(this.host.activateTabWithUrl);
    const targetUrl = location.href + '#target_in_second_window';
    const createdTab = await this.host.createTab(targetUrl, {});
    assertEquals(createdTab.url, targetUrl);
    assertTrue(await this.browser.navigateTab(createdTab.tabId, targetUrl));

    await this.advanceToNextStep();

    const activated = await this.host.activateTabWithUrl(targetUrl, {});
    assertDefined(activated);
    assertEquals(activated.tabId, createdTab.tabId);
    assertEquals(activated.url, targetUrl);
  }

  async testCreateTabFailsWithUnsupportedScheme() {
    assertDefined(this.host.createTab);

    this.assertCreateTabFails('chrome://settings');
    this.assertCreateTabFails('ftps://www.google.com');
    this.assertCreateTabFails('chrome-extension://www.google.com');
    this.assertCreateTabFails('mailto:user@google.com');
    this.assertCreateTabFails(
        'data:text/html;charset=utf-8,<html>Hello World</html>');
    this.assertCreateTabFails('file:///tmp/test.html');
  }

  async testNoRemoveBlankInstanceOnCloseIfInputSubmitted() {
    assertDefined(this.host.getMetrics);
    const metrics = this.host.getMetrics();
    assertDefined(metrics.onUserInputSubmitted);
    metrics.onUserInputSubmitted(WebClientMode.TEXT);
  }

  async testCreateTabInBackground() {
    assertDefined(this.host.createTab);

    await this.host.createTab(
        location.href + '#foreground', {openInBackground: false});

    await this.advanceToNextStep();

    await this.host.createTab(
        location.href + '#background', {openInBackground: true});
  }

  async testCreateTabByClickingOnLink() {
    assertDefined(this.host.setAudioDucking);
    // Check that audio ducking still works after clicking a link.
    await this.host.setAudioDucking(true);
    const link = document.createElement('a');
    link.setAttribute('href', 'https://www.chromium.org');
    link.setAttribute('target', '_blank');
    document.body.appendChild(link);
    link.click();

    await this.advanceToNextStep();
    await this.host.setAudioDucking(false);
  }

  async testCreateTabByClickingOnLinkDaisyChains() {
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getPinnedTabs);
    const pinOnBindEnabled = Boolean(this.initData?.pinOnBindEnabled);
    const link = document.createElement('a');
    link.setAttribute('href', 'https://www.chromium.org');
    link.setAttribute('target', '_blank');
    document.body.appendChild(link);
    link.click();
    if (pinOnBindEnabled) {
      // The opened tab should be pinned.
      await observeSequence(this.host.getPinnedTabs())
          .waitFor(tabs => tabs.length === 2);
    } else {
      // When pin-on-bind is disabled, the opened tab is daisy-chained (bound)
      // but not auto-pinned.
      await observeSequence(this.host.getFocusedTabStateV2()).waitFor(state => {
        return state.hasNoFocus?.tabFocusCandidateData?.url ===
            'https://www.chromium.org/';
      });
      assertEquals(1, this.host.getPinnedTabs().getCurrentValue()?.length);
    }
  }

  async testFailureForCapturedApiTestError() {
    try {
      throw new ApiTestError('Non-throwing test error');
    } catch (e) {
    }
  }

  async testLoadWhileWindowClosed() {
    await observeSequence(this.host.panelActive()).waitForValue(false);
  }

  async testGetPageMetadata() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable = this.host.getPageMetadata(tabId, ['author']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    const metadata: PageMetadata = await metadataSequence.next();

    assertEquals(1, metadata.frameMetadata.length);
    const authorTag =
        metadata.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('George', authorTag.content);
  }

  /**
   * Ensures that subscribing to metadata for an invalid `tabId` does not
   * result in any emissions.
   */
  async testGetPageMetadataInvalidTabId() {
    assertDefined(this.host.getPageMetadata);

    const metadataObservable =
        this.host.getPageMetadata('invalid-tab-id', ['author']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    // The observable should not emit any values, and should complete.
    await waitFor(metadataSequence.completed);
    assertTrue(metadataSequence.isEmpty());
  }

  /**
   * Confirms that calling `getPageMetadata` with an empty array of meta tag
   * names throws an error, as expected.
   */
  async testGetPageMetadataEmptyNames() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    try {
      this.host.getPageMetadata(tabId, []);
      assertTrue(false, 'Should have thrown an error');
    } catch (e) {
      assertEquals('names must not be empty', (e as Error).message);
    }
  }

  /**
   * Verifies that subsequent calls to `getPageMetadata` for the same `tabId`
   * return the same `ObservableValue` instance, ignoring the new `names`
   * parameter.
   */
  async testGetPageMetadataMultipleSubscriptions() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable1 = this.host.getPageMetadata(tabId, ['author']);
    assertDefined(metadataObservable1);

    const metadataObservable2 =
        this.host.getPageMetadata(tabId, ['description']);
    assertDefined(metadataObservable2);

    assertTrue(metadataObservable1 === metadataObservable2);
  }

  /**
   * Tests that the `ObservableValue` returned by `getPageMetadata` emits new
   * values when the page's metadata changes.
   */
  async testGetPageMetadataUpdates() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable = this.host.getPageMetadata(tabId, ['author']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    const metadata: PageMetadata = await metadataSequence.next();
    assertEquals(1, metadata.frameMetadata.length);
    const authorTag =
        metadata.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('George', authorTag.content);

    // Change the content of the 'author' meta tag from "George" to "Ruth".
    assertTrue(await this.browser.execJsInTab(tabId, `
      document.querySelector("meta[name='author']").content = 'Ruth';
    `));

    const metadata2: PageMetadata = await metadataSequence.next();
    assertEquals(1, metadata2.frameMetadata.length);
    const authorTag2 =
        metadata2.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag2);
    assertEquals('Ruth', authorTag2.content);
  }

  /**
   * Verifies that getPageMetadata emits new values when the tab navigates to a
   * new page.
   */
  async testGetPageMetadataOnNavigation() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable =
        this.host.getPageMetadata(tabId, ['author', 'description']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    // The initial page has one meta tag.
    let metadata: PageMetadata = await metadataSequence.next();
    assertDefined(metadata);
    assertEquals(1, metadata.frameMetadata.length);
    assertEquals(1, metadata.frameMetadata[0]!.metaTags.length);
    const authorTag =
        metadata.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('George', authorTag.content);

    // Navigate to a page with no meta tags.
    assertTrue(
        await this.browser.navigateTab(tabId, this.getUrl('/title1.html')));

    metadata = await metadataSequence.next();
    assertDefined(metadata);
    assertEquals(1, metadata.frameMetadata.length);
    assertEquals(0, metadata.frameMetadata[0]!.metaTags.length);
  }

  /**
   * Verifies that unsubscribing from getPageMetadata clears the cached metadata
   * so re-subscribing after a navigation does not replay stale metadata from
   * the previous page.
   */
  async testGetPageMetadataResubscribeAfterNavigation() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable =
        this.host.getPageMetadata(tabId, ['author', 'description']);
    assertDefined(metadataObservable);
    const metadataSequence1 = observeSequence(metadataObservable);

    // Initial page has author="George".
    const metadata1: PageMetadata = await metadataSequence1.next();
    assertEquals(1, metadata1.frameMetadata.length);
    const authorTag =
        metadata1.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('George', authorTag.content);

    // Unsubscribe and verify the stored value is cleared immediately.
    metadataSequence1.unsubscribe();
    assertTrue(metadataObservable.getCurrentValue() === undefined);

    // Navigate while unsubscribed to a page with no meta tags.
    assertTrue(
        await this.browser.navigateTab(tabId, this.getUrl('/title1.html')));

    // Re-requesting the observable for the same tab returns the cached
    // instance without a stale stored value, and subscribing emits the new
    // page's metadata first rather than replaying 'George'.
    const metadataObservable2 =
        this.host.getPageMetadata(tabId, ['author', 'description']);
    assertTrue(metadataObservable === metadataObservable2);
    assertTrue(metadataObservable2.getCurrentValue() === undefined);

    const metadataSequence2 = observeSequence(metadataObservable2);
    const metadata2: PageMetadata = await metadataSequence2.next();
    assertEquals(1, metadata2.frameMetadata.length);
    assertEquals(0, metadata2.frameMetadata[0]!.metaTags.length);
    metadataSequence2.unsubscribe();
  }

  /**
   * Verifies that metadata updates are still received after a tab's
   * WebContents has been discarded and recreated.
   */
  async testGetPageMetadataWebContentsChanged() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.createTab);

    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabId = checkDefined(focus.hasFocus?.tabData.tabId);

    const metadataObservable = this.host.getPageMetadata(tabId, ['author']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    let metadata: PageMetadata = await metadataSequence.next();
    assertDefined(metadata);
    assertEquals(1, metadata.frameMetadata.length);
    let authorTag =
        metadata.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('George', authorTag.content);

    // Keep the browser alive by opening another tab.
    await this.host.createTab(location.href, {openInBackground: true});

    // C++ side will discard and reload the tab, then change the meta tag.
    await this.advanceToNextStep();

    // After a WebContents change, we might get intermediate updates (e.g.,
    // empty metadata) before the final, updated value. We loop until we see
    // the expected content.
    while (true) {
      metadata = await metadataSequence.next();
      authorTag = metadata.frameMetadata?.[0]?.metaTags?.find(
          tag => tag.name === 'author');
      if (authorTag?.content === 'Ruth') {
        break;
      }
      console.info(
          `Ignoring intermediate metadata: ${JSON.stringify(metadata)}`);
    }

    assertDefined(metadata);
    assertEquals(1, metadata.frameMetadata.length);
    authorTag =
        metadata.frameMetadata[0]!.metaTags.find(tag => tag.name === 'author');
    assertDefined(authorTag);
    assertEquals('Ruth', authorTag.content);
  }

  async testGetPageMetadataTabDestroyed() {
    assertDefined(this.host.getPageMetadata);
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getPinnedTabs);

    await observeSequence(this.host.getPinnedTabs())
        .waitFor(t => t.length === 2);
    const focus = await observeSequence(this.host.getFocusedTabStateV2())
                      .waitFor(f => !!f?.hasFocus?.tabData.tabId);
    const focusedTabId = checkDefined(focus.hasFocus?.tabData.tabId);

    let tabs = checkDefined(this.host.getPinnedTabs().getCurrentValue());
    tabs = tabs.filter(t => t.tabId !== focusedTabId);
    const otherTabId = checkDefined(tabs[0]?.tabId);

    const metadataObservable =
        this.host.getPageMetadata(otherTabId, ['author']);
    assertDefined(metadataObservable);
    const metadataSequence = observeSequence(metadataObservable);

    const metadata: PageMetadata = await metadataSequence.next();
    assertDefined(metadata);
    assertEquals(1, metadata.frameMetadata[0]!.metaTags.length);

    await this.browser.closeTab(otherTabId);

    // The observable should not emit any more values, and should complete.
    await waitFor(metadataSequence.completed);
    assertTrue(metadataSequence.isEmpty());
  }

  async testAdditionalContext() {
    const additionalContextPromise = new Promise<void>(resolve => {
      this.host.getAdditionalContext!().subscribe(async context => {
        assertEquals(context.name, 'part with everything');
        assertDefined(context.tabId);
        assertTrue(context.tabId!.length > 0);
        assertDefined(context.frameUrl);
        assertTrue(context.frameUrl!.length > 0);
        assertEquals(context.parts.length, 7);

        const part1 = context.parts[0]!;
        assertDefined(part1.data);
        assertEquals(part1.data!.type, 'text/plain');
        const data1 = new Uint8Array(await part1.data!.arrayBuffer());
        assertEquals(data1.length, 4);
        assertEquals(data1[0], 't'.charCodeAt(0));

        const part2 = context.parts[1]!;
        assertUndefined(part2.data);
        assertDefined(part2.screenshot);
        assertEquals(part2.screenshot!.widthPixels, 10);
        assertEquals(part2.screenshot!.heightPixels, 20);
        assertEquals(part2.screenshot!.mimeType, 'image/png');
        const data2 = new Uint8Array(part2.screenshot!.data);
        assertEquals(data2.length, 4);
        assertEquals(data2[0], 1);

        const part3 = context.parts[2]!;
        assertDefined(part3.webPageData);
        assertEquals(
            part3.webPageData!.mainDocument.innerText, 'some inner text');

        const part4 = context.parts[3]!;
        assertDefined(part4.annotatedPageData);

        const part5 = context.parts[4]!;
        assertDefined(part5.pdf);
        assertDefined(part5.pdf!.pdfData);
        const pdfText = await new Response(part5.pdf!.pdfData!).text();
        assertEquals(pdfText, 'pdf');

        const part6 = context.parts[5]!;
        assertDefined(part6.tabContext);
        assertDefined(part6.tabContext!.tabData);
        assertEquals(part6.tabContext!.tabData!.tabId, '1');
        assertEquals(part6.tabContext!.tabData!.windowId, '2');

        const part7 = context.parts[6]!;
        assertDefined(part7.region);
        assertDefined(part7.region!.rect);
        assertEquals(part7.region!.rect!.x, 10);
        assertEquals(part7.region!.rect!.y, 20);
        assertEquals(part7.region!.rect!.width, 30);
        assertEquals(part7.region!.rect!.height, 40);

        resolve();
      });
    });
    await this.advanceToNextStep();
    await additionalContextPromise;
  }

  async testDataTransferActionsBlockedNotices() {
    assertDefined(this.host.getDataTransferActionsBlockedNotices);
    const notices: DataTransferActionsBlockedNotice[] = [];
    this.host.getDataTransferActionsBlockedNotices().subscribe(notice => {
      notices.push(notice);
    });
    await this.advanceToNextStep();
    await runUntil(() => notices.length === 3);
    assertEquals(notices[0]!.action, DataTransferAction.PASTE);
    assertEquals(
        notices[0]!.reason,
        DataTransferActionsBlockedReason.INELIGIBLE_PAGE_CONTEXT);
    assertEquals(notices[1]!.action, DataTransferAction.PASTE);
    assertEquals(
        notices[1]!.reason, DataTransferActionsBlockedReason.CROSS_PROFILE);
    assertEquals(notices[2]!.action, DataTransferAction.DROP);
    assertEquals(
        notices[2]!.reason,
        DataTransferActionsBlockedReason.UNSUPPORTED_OR_EXPIRED_SOURCE);

    // Late subscribers must not replay already-emitted notices, and only
    // receive subsequent live emissions.
    const lateNotices: DataTransferActionsBlockedNotice[] = [];
    this.host.getDataTransferActionsBlockedNotices().subscribe(notice => {
      lateNotices.push(notice);
    });
    assertEquals(lateNotices.length, 0);

    await this.advanceToNextStep();
    await runUntil(() => lateNotices.length === 1);
    assertEquals(notices.length, 4);
    assertEquals(lateNotices[0]!.action, DataTransferAction.DROP);
    assertEquals(
        lateNotices[0]!.reason,
        DataTransferActionsBlockedReason.INELIGIBLE_PAGE_CONTEXT);
  }

  async testCancelActions() {
    assertDefined(this.host.cancelActions);
    // Task with id 12345 does not exist.
    assertEquals(
        await this.host.cancelActions(12345),
        CancelActionsResult.TASK_NOT_FOUND);
  }

  async testRegisterConversationWithEmptyId() {
    assertDefined(this.host.registerConversation);
    // Register an initial conversation with a valid ID.
    await this.host.registerConversation(
        {conversationId: '', conversationTitle: 'Empty Conversation'});
  }

  async testCallingApiWhileHiddenRecordsMetrics() {
    assertDefined(this.host.createTab);
    await this.advanceToNextStep();
    await observeSequence(this.host.panelActive())
        .waitFor(isActive => !isActive);
    try {
      await this.host.createTab(location.href, {openInBackground: true});
    } catch {
    }
  }

  async testNotifyActOnWebCapabilityChanged() {
    assertDefined(this.host.getActOnWebCapability);
    const actOnWebCapabilitySequence =
        observeSequence(this.host.getActOnWebCapability());
    await actOnWebCapabilitySequence.waitForValue(true);
    await this.advanceToNextStep();
    await actOnWebCapabilitySequence.waitForValue(false);
  }

  async testPageMetadataCrossProfile() {
    const otherTabId = this.testParams as string;
    assertDefined(this.host.getPageMetadata);
    const observable = this.host.getPageMetadata(otherTabId, ['title']);
    const sequence = observeSequence(observable);
    await sequence.waitForComplete();
    assertEquals(
        true, sequence.isEmpty(),
        'Expected no page metadata for cross-profile tab');
  }

  async testTabDataCrossProfile() {
    const otherTabId = this.testParams as string;
    assertDefined(this.host.getTabById);
    const observable = this.host.getTabById(otherTabId);
    const sequence = observeSequence(observable);
    await sequence.waitForComplete();
    assertEquals(
        true, sequence.isEmpty(), 'Expected no tab data for cross-profile tab');
  }

  async testTabFaviconCrossProfile() {
    const otherTabId = this.testParams as string;
    assertDefined(this.host.getTabFaviconById);
    const observable = this.host.getTabFaviconById(otherTabId);
    const sequence = observeSequence(observable);
    await sequence.waitForComplete();
    assertEquals(
        true, sequence.isEmpty(), 'Expected no favicon for cross-profile tab');
  }

  async testGetContextCrossProfile() {
    const otherTabId = this.testParams as string;
    assertDefined(this.host.getContextForActorFromTab);
    await assertRejects(this.host.getContextForActorFromTab(otherTabId, {}), {
      withErrorMessage: 'tabContext failed: profile mismatch',
    });
  }

  async testShowClientErrorDialog() {
    assertDefined(this.host.setErrorDialogState);
    this.host.setErrorDialogState!(1 /* kDisabledByOrganization */);
  }

  async testReportClientTransientError() {
    assertDefined(this.host.reportClientTransientError);
    this.host.reportClientTransientError!(16 /* kUnauthenticated */);
  }

  private async closePanelAndWaitUntilInactive() {
    assertDefined(this.host.closePanel);
    await this.host.closePanel();
    await observeSequence(this.host.panelActive()).waitForValue(false);
  }

  async testProcessCounterAbuseVerdict() {
    assertDefined(this.host.processCounterAbuseVerdict);
    assertDefined(this.host.getFocusedTabStateV2);
    const focus =
        await observeSequence(this.host.getFocusedTabStateV2()).next();
    const tabData = checkDefined(focus.hasFocus?.tabData);
    const url = tabData.url;

    const verdict: CounterAbuseVerdict = {
      sbVerdictResult: {
        url: url,
        threatType: SbThreatType.SOCIAL_ENGINEERING,
        showInterstitial: true,
      },
    };
    this.host.processCounterAbuseVerdict(tabData.tabId, verdict);

    await this.advanceToNextStep();
  }

  async testProcessCounterAbuseVerdictWhenSafeBrowsingDisabled() {
    await this.testProcessCounterAbuseVerdict();
  }

  async testProcessCounterAbuseVerdictWhenUrlAllowlistedByPolicy() {
    await this.testProcessCounterAbuseVerdict();
  }

  async testProcessCounterAbuseVerdictIsUndefinedWhenFeatureDisabled() {
    assertTrue(this.host.processCounterAbuseVerdict === undefined);
  }

  async testReportScriptToolRejections() {
    assertDefined(this.host.reportScriptToolRejections);
    const {tabId, documentId} = this.testParams;
    const doc =
        (toolNames: string[],
         overrides: Partial<ScriptToolRejectionDocument> = {}) => {
          return {
            tabId,
            documentId,
            toolNames,
            ...overrides,
          };
        };
    this.host.reportScriptToolRejections(
        null as unknown as ScriptToolRejection[]);
    this.host.reportScriptToolRejections([]);
    this.host.reportScriptToolRejections([
      null as unknown as ScriptToolRejection,
      // Out-of-range int32 reason must not wrap mod 2^32 in MojoJS.
      {
        reason: (2 ** 32 + 1) as ScriptToolRejectionReason,
        documents: [doc(['wrappedReason'])],
      },
      {
        reason: ScriptToolRejectionReason.SECURITY,
        documents: [
          // Malformed/all-zero tokens and invalid targeting must be dropped.
          doc(['malformedToken'], {documentId: 'not-a-valid-token'}),
          doc(['zeroToken'], {documentId: '0'.repeat(32)}),
          doc(['missingTabId'], {tabId: undefined}),
          doc(['wrongDocument'],
              {documentId: '112233445566778899AABBCCDDEEFF00'}),
          doc(['bookFlight', 'bookFlight', 'cancelOrder']),
        ],
      },
      {
        reason: ScriptToolRejectionReason.QUALITY,
        documents: [
          doc(['foo] were not used: spoofed', '\u202Eevil']),
          doc(['searchCatalog', 'bad\nname', 123 as unknown as string],
              {documentId: documentId.toLowerCase()}),
        ],
      },
      {
        reason: ScriptToolRejectionReason.THROTTLING,
        documents: [doc(['submitOrder'])],
      },
      {
        reason: ScriptToolRejectionReason.UNSPECIFIED,
        documents: [doc(['unspecifiedTool'])],
      },
      {
        reason: 99 as ScriptToolRejectionReason,
        documents: [doc(['unknownReasonTool'])],
      },
      {
        reason: ScriptToolRejectionReason.SCAN_PENDING,
        documents: [doc(['checkStatus'])],
      },
    ]);
    // Cross-call order-insensitive dedup + SCAN_PENDING -> SECURITY transition.
    this.host.reportScriptToolRejections([{
      reason: ScriptToolRejectionReason.SECURITY,
      documents: [
        doc(['cancelOrder', 'bookFlight']),
        doc(['checkStatus']),
      ],
    }]);
  }

  async testScrollToFindsText() {
    assertDefined(this.host.scrollTo);
    assertDefined(this.host.setTabContextPermissionState);
    assertDefined(this.host.setContextAccessIndicator);
    await this.host.setTabContextPermissionState(true);
    this.host.setContextAccessIndicator(true);
    await this.host.scrollTo({
      selector: {exactText: {text: 'Because of the table layout'}},
      highlight: true,
      documentId: this.testParams.documentId,
    });
  }

  async testScrollToFindsTextNoTabContextPermission() {
    assertDefined(this.host.scrollTo);
    try {
      await this.host.scrollTo({
        selector: {exactText: {text: 'Because of the table layout'}},
        highlight: true,
        documentId: this.testParams.documentId,
      });
    } catch (e) {
      assertEquals(
          ScrollToErrorReason.TAB_CONTEXT_PERMISSION_DISABLED,
          (e as ScrollToError).reason);
      return;
    }
    assertTrue(false, 'scrollTo should have thrown an error');
  }

  async testScrollToFailsWhenInactive() {
    assertDefined(this.host.scrollTo);
    assertDefined(this.host.closePanel);
    await this.closePanelAndWaitUntilInactive();
    try {
      await this.host.scrollTo({
        selector: {exactText: {text: 'Because of the table layout'}},
        highlight: true,
        documentId: this.testParams.documentId,
      });
    } catch (e) {
      assertEquals(
          ScrollToErrorReason.NO_FOCUSED_TAB, (e as ScrollToError).reason);
      return;
    }
    assertTrue(false, 'scrollTo should have thrown an error');
  }

  async testScrollToNoMatchFound() {
    assertDefined(this.host.scrollTo);
    assertDefined(this.host.setTabContextPermissionState);
    assertDefined(this.host.setContextAccessIndicator);
    await this.host.setTabContextPermissionState(true);
    this.host.setContextAccessIndicator(true);
    try {
      await this.host.scrollTo({
        selector: {exactText: {text: 'Abracadabra'}},
        highlight: true,
        documentId: this.testParams.documentId,
      });
    } catch (e) {
      assertEquals(
          ScrollToErrorReason.NO_MATCH_FOUND, (e as ScrollToError).reason);
      return;
    }
    assertTrue(false, 'scrollTo should have thrown an error');
  }

  async testGetImageBytesFromTab() {
    assertDefined(this.host.getImageBytesFromTab);

    const tabId = checkDefined(this.testParams.tabId);
    const documentId = checkDefined(this.testParams.documentId);
    const domNodeId = checkDefined(this.testParams.domNodeId);

    // Call from tab ID
    const result =
        await this.host.getImageBytesFromTab(tabId, documentId, domNodeId);
    assertDefined(result);
    assertDefined(result.bytes);
    assertTrue(result.bytes.byteLength > 0);
    assertDefined(result.imageInfo);
    assertEquals(result.imageInfo.mimeType, 'image/gif');
    assertEquals(result.imageInfo.caption, 'test_image_bytes');
    assertEquals(result.imageInfo.url, '');
    assertEquals(result.imageInfo.sourceOrigin, 'null');

    // Test failures.
    // 1. Invalid DOM node ID.
    await assertRejects(
        this.host.getImageBytesFromTab(tabId, documentId, 9999), {
          withErrorMessage:
              'getImageBytesFromTab failed: failed to get image bytes',
        });

    // 2. Invalid tab ID.
    await assertRejects(
        this.host.getImageBytesFromTab('99999', documentId, domNodeId),
        {withErrorMessage: 'getImageBytesFromTab failed: tab not found'});
  }

  async testGetImageBytesFromTabIneligiblePage() {
    await this.assertGetImageBytesFromTabNotEligible();
  }

  async testGetImageBytesFromTabIneligibleSubframe() {
    await this.assertGetImageBytesFromTabNotEligible();
  }

  private async assertGetImageBytesFromTabNotEligible() {
    assertDefined(this.host.getImageBytesFromTab);
    const tabId = checkDefined(this.testParams.tabId);
    const documentId = checkDefined(this.testParams.documentId);
    const domNodeId = checkDefined(this.testParams.domNodeId);

    await assertRejects(
        this.host.getImageBytesFromTab(tabId, documentId, domNodeId), {
          withErrorMessage:
              'getImageBytesFromTab failed: page context not eligible',
        });
  }

  // Test getPinCandidates() in some different scenarios where there is a single
  // browser tab.
  async testGetPinCandidatesSingleTab() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinCandidates);
    assertDefined(this.host.getHostCapabilities);

    // Gets pinned candidates and asserts that their comma-separated titles
    // equal `expected`.
    const getCandidatesEquals =
        async (options: GetPinCandidatesOptions, expected: string) => {
      const sequence = observeSequence(this.host.getPinCandidates!(options));
      const candidates = await sequence.next();
      sequence.unsubscribe();
      assertEquals(candidates.map(c => c.tabData.title).join(', '), expected);
    };

    await getCandidatesEquals({maxCandidates: 1}, 'Test Page');
    await getCandidatesEquals({maxCandidates: 1, query: 'zxyzyz'}, 'Test Page');
    await getCandidatesEquals(
        {maxCandidates: 1, query: 'Test Page'}, 'Test Page');
    await getCandidatesEquals({maxCandidates: 0}, '');

    // Test some races.

    // 1. Calling getPinCandidates a second time will reset the first
    // observable. We should receive nothing from it.
    let racedSequence =
        observeSequence(this.host.getPinCandidates!({maxCandidates: 1}));
    await getCandidatesEquals({maxCandidates: 1}, 'Test Page');
    assertTrue(racedSequence.isEmpty());
    racedSequence.unsubscribe();

    // 2. Unsubscribing the obsolete observable should do nothing to the new
    // one.
    racedSequence =
        observeSequence(this.host.getPinCandidates!({maxCandidates: 1}));
    const racedSequence2 =
        observeSequence(this.host.getPinCandidates!({maxCandidates: 1}));
    racedSequence.unsubscribe();
    assertEquals(1, (await racedSequence2.next()).length);

    // Pin the current focus. A pinned tab isn't a valid candidate.
    const focus =
        await observeSequence(this.host.getFocusedTabStateV2!()).next();
    // In multi-instance, only pinned tabs can be considered focused, but the
    // candidate does reveal the active tab.
    if (this.host.getHostCapabilities().has(HostCapability.MULTI_INSTANCE)) {
      await this.host.pinTabs(
          [checkDefined(focus.hasNoFocus?.tabFocusCandidateData?.tabId)]);
    } else {
      await this.host.pinTabs([checkDefined(focus.hasFocus?.tabData.tabId)]);
    }
    await getCandidatesEquals({maxCandidates: 1}, '');
  }

  async testGetPinCandidatesExcludeNonMatches() {
    assertDefined(this.host.getPinCandidates);
    assertDefined(this.host.getHostCapabilities);

    assertTrue(this.host.getHostCapabilities().has(
        HostCapability.PIN_CANDIDATE_SEARCH_FILTERING));

    const getCandidatesEquals =
        async (options: GetPinCandidatesOptions, expected: string) => {
      const sequence = observeSequence(this.host.getPinCandidates!(options));
      const candidates = await sequence.next();
      sequence.unsubscribe();
      assertEquals(candidates.map(c => c.tabData.title).join(', '), expected);
    };

    // Default (excludeNonMatches omitted or false) keeps non-matching tabs.
    await getCandidatesEquals(
        {maxCandidates: 10, query: 'Iframe'},
        'Test Page with Iframe, Test Page');
    await getCandidatesEquals(
        {maxCandidates: 10, query: 'zxyzyz', excludeNonMatches: false},
        'Test Page with Iframe, Test Page');

    // With excludeNonMatches: true, only matching tabs are returned.
    await getCandidatesEquals(
        {maxCandidates: 10, query: 'Iframe', excludeNonMatches: true},
        'Test Page with Iframe');
    await getCandidatesEquals(
        {maxCandidates: 10, query: 'Test Page', excludeNonMatches: true},
        'Test Page with Iframe, Test Page');

    // Zero matches returns an empty list.
    await getCandidatesEquals(
        {maxCandidates: 10, query: 'zxyzyz', excludeNonMatches: true}, '');

    // Unset, empty, and whitespace-only queries return all candidates ordered
    // by recency even with excludeNonMatches: true.
    await getCandidatesEquals(
        {maxCandidates: 10, excludeNonMatches: true},
        'Test Page with Iframe, Test Page');
    await getCandidatesEquals(
        {maxCandidates: 10, query: '', excludeNonMatches: true},
        'Test Page with Iframe, Test Page');
    await getCandidatesEquals(
        {maxCandidates: 10, query: '   ', excludeNonMatches: true},
        'Test Page with Iframe, Test Page');
  }

  async testGetPinCandidatesWithPanelClosed() {
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinCandidates);

    const sequence =
        observeSequence(this.host.getPinCandidates!({maxCandidates: 10}));
    sequence.waitFor(tabs => tabs.length === 1);
    this.host.closePanel!();

    // Open a tab. The client should not receive any updates.
    await this.advanceToNextStep();
    await sleep(500);
    while (!sequence.isEmpty()) {
      assertEquals((await sequence.next()).length, 1);
    }

    // Show the panel again. The client should receive an update.
    await this.advanceToNextStep();
    sequence.waitFor(tabs => tabs.length === 2);
  }

  async testGetFormFactor() {
    assertDefined(this.host.getFormFactor);
    const formFactor = this.host.getFormFactor();
    assertDefined(formFactor);
    if (navigator.userAgent.includes('Android')) {
      if (navigator.userAgent.includes('Mobile')) {
        assertEquals(formFactor, FormFactor.PHONE);
      } else {
        assertTrue(
            formFactor === FormFactor.TABLET ||
            formFactor === FormFactor.DESKTOP);
      }
    } else {
      assertEquals(formFactor, FormFactor.DESKTOP);
    }
  }

  async testGetFocusedTabStateV2() {
    assertDefined(this.host.getFocusedTabStateV2);
    const sequence =
        observeSequence<FocusedTabData>(this.host.getFocusedTabStateV2());
    const focus = await sequence.next();
    assertDefined(focus.hasFocus);
    assertEquals(
        new URL(focus.hasFocus.tabData.url).pathname,
        '/glic/browser_tests/test.html', `url=${focus.hasFocus.tabData.url}`);
    assertEquals('Test Page', focus.hasFocus.tabData.title);
    assertFalse(!!focus.hasNoFocus);
  }

  async testClosePanel() {
    assertDefined(this.host.closePanel);

    // Close the panel, and verify notifyPanelWasClosed is called.
    const closedPromise = Promise.withResolvers<void>();
    this.client.onNotifyPanelWasClosed = closedPromise.resolve;
    await this.host.closePanel();
    await waitFor(closedPromise.promise);
  }

  async testClosePanelAndShutdown() {
    assertDefined(this.host.closePanelAndShutdown);

    // Close the panel, and verify notifyPanelWasClosed is called.
    const closedPromise = Promise.withResolvers<void>();
    this.client.onNotifyPanelWasClosed = closedPromise.resolve;
    this.host.closePanelAndShutdown();
    await waitFor(closedPromise.promise);
  }

  async testShowProfilePicker() {
    assertDefined(this.host.showProfilePicker);
    this.host.showProfilePicker();
    // There is a problem with InProcessBrowserTest::QuitBrowsers(). Opening the
    // profile picker at the same time as exiting a test results in
    // QuitBrowsers() never exiting. This sleep avoids this problem.
    await sleep(500);
  }

  async testPanelActive() {
    assertDefined(this.host.panelActive);
    const activeSequence = observeSequence(this.host.panelActive());
    assertDefined(this.host.closePanel);
    await this.host.closePanel();
    assertTrue(await activeSequence.next());
    await this.advanceToNextStep();
    assertFalse(await activeSequence.next());
  }

  async testGetPanelStateAttached() {
    assertDefined(this.host.getPanelState);
    // getPanelState and notifyPanelWillOpen should signal the ATTACHED state.
    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);
    assertEquals(
        PanelStateKind.ATTACHED,
        this.client.panelOpenStateKind.getCurrentValue());
    await sleep(100);
    // It should remain in the attached state.
    assertEquals(
        PanelStateKind.ATTACHED,
        this.host.getPanelState().getCurrentValue()?.kind);
  }

  async testGetPanelStateAttachedHidden() {
    assertDefined(this.host.getPanelState);
    // getPanelState and notifyPanelWillOpen should signal the ATTACHED state.
    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    // Open and select a second tab.
    await this.advanceToNextStep();
    await panelStates.waitFor(state => state.kind === PanelStateKind.HIDDEN);

    // Select the first tab again.
    await this.advanceToNextStep();
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);
  }

  async testCanAttachPanelSidePanel() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.canAttachPanel);

    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    await observeSequence(this.host.canAttachPanel()).waitForValue(false);
  }

  async testCanAttachPanelDetached() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.canAttachPanel);

    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    this.host.detachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.DETACHED);

    await observeSequence(this.host.canAttachPanel()).waitForValue(true);
  }

  async testDetachPanel() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.attachPanel);
    // getPanelState and notifyPanelWillOpen should signal the ATTACHED state.
    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    this.host.detachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.DETACHED);

    // TODO(harringtond): Not implemented yet.
    // this.host.attachPanel();
    // await panelStates.waitFor(state => state.kind ===
    //    PanelStateKind.ATTACHED);
  }

  async testDetachPanelNoFloatyOrLiveMode() {
    assertDefined(this.host.getPanelState);
    // getPanelState and notifyPanelWillOpen should signal the ATTACHED state.
    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    assertRejects((async () => {
      this.host.detachPanel?.();
    })());
  }

  async testCanAttachPanelDetachedTabClosed() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.canAttachPanel);

    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    this.host.detachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.DETACHED);

    const canAttachSeq = observeSequence(this.host.canAttachPanel());
    await canAttachSeq.waitForValue(true);

    // Wait for C++ to close the tab.
    await this.advanceToNextStep();

    await canAttachSeq.waitForValue(false);
  }

  async testAttachPanel() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.attachPanel);

    const panelStates = observeSequence(this.host.getPanelState());
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);

    this.host.detachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.DETACHED);

    this.host.attachPanel();
    await panelStates.waitFor(state => state.kind === PanelStateKind.ATTACHED);
  }

  async testMultiplePanelsAttachedAndDetached() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);

    if (this.testParams === 'first') {
      const panelStates = observeSequence(this.host.getPanelState());
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.ATTACHED);
      await this.advanceToNextStep();
      // Ensure the panel state stays attached. Note that currently, we do see
      // the panel state go to hidden momentarily, so we only assert that the
      // state eventually transitions again to attached.
      await sleep(100);
      observeSequence(this.host.getPanelState())
          .waitFor(state => state.kind === PanelStateKind.ATTACHED);
    } else if (this.testParams === 'second') {
      this.host.detachPanel();
      const panelStates = observeSequence(this.host.getPanelState());
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.DETACHED);
    }
  }

  async testThereCanOnlyBeOneFloaty() {
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.detachPanel);

    if (this.testParams === 'first') {
      this.host.detachPanel();
      const panelStates = observeSequence(this.host.getPanelState());
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.DETACHED);
      await this.advanceToNextStep();

      observeSequence(this.host.getPanelState())
          .waitFor(state => state.kind === PanelStateKind.HIDDEN);

    } else if (this.testParams === 'second') {
      this.host.detachPanel();
      const panelStates = observeSequence(this.host.getPanelState());
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.DETACHED);
    }
  }

  async testSwitchConversationWithEmptyId() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.switchConversation);

    if (this.testParams === 'initiateSwitch') {
      // Register an initial conversation with a valid ID.
      await this.host.registerConversation(
          {conversationId: 'initial_id', conversationTitle: 'Initial Title'});

      // Attempt to switch to a conversation with an empty ID.
      // Wrap in a sleep to allow the current test's ExecuteJsTest() to complete
      // before the instance is potentially deleted during switchConversation.
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation({
          conversationId: '',
          conversationTitle: 'Empty Switched Title',
          clientData: 'test_client_data_from_ts',
        });
      });
    } else if (this.testParams === 'verifyNewInstance') {
      const openData = this.client.panelOpenData.getCurrentValue();
      assertDefined(openData);
      assertEquals(undefined, openData.conversationId);
      assertEquals('', openData.conversationInfo?.conversationId);
      assertEquals(
          'Empty Switched Title', openData.conversationInfo?.conversationTitle);
      assertEquals(
          'test_client_data_from_ts', openData.conversationInfo?.clientData);
    }
  }

  async testTabSwitchDoesNotLogActivationMetric() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.switchConversation);
    if (this.testParams === 'first') {
      await this.host.registerConversation(
          {conversationId: 'A', conversationTitle: 'Title A'});
      this.advanceToNextStep();
    } else if (this.testParams === 'second') {
      // Return and then switch conversation to ensure that ExecuteJsTest
      // completes before the instance is deleted. The instance is deleted
      // during the `switchConversation` call.
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation(
            {conversationId: 'A', conversationTitle: 'Title A'});
      });
    }
  }

  async testDetachDoesNotLogActivationMetric() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.detachPanel);
    assertDefined(this.host.getPanelState);

    if (this.testParams === 'registerAndDetach') {
      await this.host.registerConversation(
          {conversationId: 'A', conversationTitle: 'Title A'});
      const panelStates = observeSequence(this.host.getPanelState());
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.ATTACHED);

      this.host.detachPanel();
      await panelStates.waitFor(
          state => state.kind === PanelStateKind.DETACHED);
    }
  }

  async testActuationOnWebSetting() {
    assertDefined(this.host.getActuationOnWebSetting);
    assertDefined(this.host.setActuationOnWebSetting);
    const actuationOnWebState =
        observeSequence(this.host.getActuationOnWebSetting());
    assertFalse(await actuationOnWebState.next());
    await this.host.setActuationOnWebSetting(true);
    assertTrue(await actuationOnWebState.next());
  }

  async testSetContextAccessIndicator() {
    assertDefined(this.host.setContextAccessIndicator);
    await this.host.setContextAccessIndicator(true);
  }

  async testSetAudioDucking() {
    assertDefined(this.host.setAudioDucking);
    await this.host.setAudioDucking(true);
  }

  async testCaptureRegionError() {
    assertDefined(this.host.captureRegion);
    const observable = this.host.captureRegion({
      tabId: '999999',
      options: {},
    });
    assertDefined(observable);
    const sequence = observeSequence(observable);
    const err = await assertRejects(sequence.next());
    assertDefined(err);
  }

  async testGetDisplayMedia() {
    async function waitForFirstFrame(track: MediaStreamVideoTrack):
        Promise<boolean> {
      const processor = new MediaStreamTrackProcessor({track});
      const reader = processor.readable.getReader();

      try {
        const result = await reader.read();
        if (result.done) {
          throw new ApiTestError('Track ended before a frame could be read.');
        }
        const frame = result.value;  // This is a VideoFrame
        frame.close();
        return true;
      } finally {
        reader.releaseLock();
      }
    }

    // The client should be able to use getDisplayMedia() to capture the glic
    // window.
    const stream = await navigator.mediaDevices.getDisplayMedia({
      video: true,
      audio: false,
      preferCurrentTab: true,
    } as any);
    const videoTracks = stream.getVideoTracks();
    assertTrue(videoTracks.length > 0);
    const track = videoTracks[0] as MediaStreamVideoTrack;
    assertDefined(track);
    assertTrue(await waitForFirstFrame(track));
  }

  async testJournal() {
    assertDefined(this.host.getJournalHost);
    const journalHost = this.host.getJournalHost();
    assertDefined(journalHost);
    journalHost.start(64 * 1024 * 1024, true);
    let snapshot = await journalHost.snapshot(false);
    let lastJournalSize = snapshot.data.byteLength;
    assertTrue(lastJournalSize > 0);
    journalHost.instantEvent(23, 'instant_event', 'some_details');
    snapshot = await journalHost.snapshot(false);
    assertTrue(snapshot.data.byteLength > lastJournalSize);
    lastJournalSize = snapshot.data.byteLength;
    journalHost.clear();
    snapshot = await journalHost.snapshot(false);
    assertTrue(snapshot.data.byteLength < lastJournalSize);
    lastJournalSize = snapshot.data.byteLength;
    journalHost.beginAsyncEvent(10, 23, 'async_event', 'some_details');
    journalHost.endAsyncEvent(10, 'some_details_end');
    snapshot = await journalHost.snapshot(false);
    assertTrue(snapshot.data.byteLength > lastJournalSize);
    lastJournalSize = snapshot.data.byteLength;
    journalHost.stop();
  }

  async testStopMicrophone() {
    const stopMicrophonePromise = Promise.withResolvers<void>();
    this.client.onStopMicrophone = () => {
      stopMicrophonePromise.resolve();
    };

    await this.advanceToNextStep();
    await waitFor(stopMicrophonePromise.promise);
  }

  // Android only: the browser window loses focus.
  async testStopMicrophoneOnWindowDeactivated() {
    await this.testStopMicrophone();
  }

  // Android only: the bottom sheet closes.
  async testStopMicrophoneOnBottomSheetClosed() {
    await this.testStopMicrophone();
  }

  async testSetSyntheticExperimentState() {
    assertDefined(this.host.setSyntheticExperimentState);
    this.host.setSyntheticExperimentState('TestTrial', 'Enabled');
  }

  async testSetSyntheticExperimentStateMultiProfile() {
    assertDefined(this.host.setSyntheticExperimentState);
    this.host.setSyntheticExperimentState('TestTrial', 'Group1');
    this.host.setSyntheticExperimentState('TestTrial', 'Group2');
  }

  async testSwitchConversationToLastActiveConversation() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.switchConversation);
    if (this.testParams === 'step1') {
      await this.host.registerConversation(
          {conversationId: 'A', conversationTitle: 'Title A'});
      await this.advanceToNextStep();
    } else if (this.testParams === 'step2') {
      // Return and then switch conversation to ensure that ExecuteJsTest
      // completes before the instance is deleted. The instance is deleted
      // during the `switchConversation` call.
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation(
            {conversationId: 'A', conversationTitle: 'Title A'});
      });
    }
  }

  async testSwitchConversationToOldConversationInOldInstance() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.switchConversation);
    if (this.testParams === 'step1') {
      await this.host.registerConversation(
          {conversationId: 'A', conversationTitle: 'Title A'});
      await this.advanceToNextStep();
    } else if (this.testParams === 'step2') {
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation(
            {conversationId: 'B', conversationTitle: 'Title B'});
      });
    } else if (this.testParams === 'step3') {
      // Return and then switch conversation to ensure that ExecuteJsTest
      // completes before the instance is deleted. The instance is deleted
      // during the `switchConversation` call.
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation(
            {conversationId: 'A', conversationTitle: 'Title A'});
      });
    }
  }

  async testSwitchConversationToExistingInstance() {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.switchConversation);
    if (this.testParams === 'first') {
      await this.host.registerConversation(
          {conversationTitle: 'Hello', conversationId: 'id_hello'});
      await this.advanceToNextStep();
    } else if (this.testParams === 'second') {
      assertEquals(
          undefined,
          this.client.panelOpenData.getCurrentValue()?.conversationId);

      // Return and then switch conversation to ensure that ExecuteJsTest
      // completes before the instance is deleted. The instance is deleted
      // during the `switchConversation` call.
      sleep(100).then(() => {
        assertDefined(this.host.switchConversation);
        this.host.switchConversation(
            {conversationTitle: 'Hello', conversationId: 'id_hello'});
      });
    }
  }

  async testPanelWillOpenHasRecentlyActiveConversations() {
    assertDefined(this.host.registerConversation);

    if (this.testParams === 'instance1') {
      await this.host.registerConversation(
          {conversationTitle: 'Title 1', conversationId: 'convo1'});
    } else if (this.testParams === 'instance2') {
      await this.host.registerConversation(
          {conversationTitle: 'Title 2', conversationId: 'convo2'});
    } else if (this.testParams === 'instance3') {
      await this.host.registerConversation(
          {conversationTitle: 'Title 3', conversationId: 'convo3'});
    } else if (this.testParams === 'instance4') {
      await this.host.registerConversation(
          {conversationTitle: 'Title 4', conversationId: 'convo4'});
    } else if (this.testParams === 'verify') {
      const openData = await observeSequence(this.client.panelOpenData).next();
      assertDefined(openData.recentlyActiveConversations);
      // Expecting convo4, convo2, convo3 (based on activation order in C++
      // test)
      assertEquals(3, openData.recentlyActiveConversations.length);
      assertEquals(
          'convo4', openData.recentlyActiveConversations[0]?.conversationId);
      assertEquals(
          'Title 4',
          openData.recentlyActiveConversations[0]?.conversationTitle);
      assertEquals(
          'convo2', openData.recentlyActiveConversations[1]?.conversationId);
      assertEquals(
          'Title 2',
          openData.recentlyActiveConversations[1]?.conversationTitle);
      assertEquals(
          'convo3', openData.recentlyActiveConversations[2]?.conversationId);
      assertEquals(
          'Title 3',
          openData.recentlyActiveConversations[2]?.conversationTitle);
    }
  }

  async testPanelWillOpenHasPromptSuggestion() {
    const invokeOptions = await observeSequence(this.client.invokeData).next();
    assertEquals('Prompt Suggestion', invokeOptions.prompts?.[0]);
  }

  async testTabDataUpdateOnUrlChangeForPinnedTab() {
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.pinTabs);

    const tabId = (this.testParams as {tabId: string}).tabId;
    assertNotEquals(tabId, this.getActiveTabId());

    await this.host.pinTabs([tabId]);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());
    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.some(t => t.tabId === tabId));

    // Navigate to a different URL.
    await this.advanceToNextStep();

    // Make sure that the pinned tab is not focused.
    assertNotEquals(tabId, this.getActiveTabId());
    await pinnedTabsUpdates.waitFor(
        (tabs) =>
            tabs.some(t => t.tabId === tabId && t.url.includes('changed')));
  }

  async testTabDataUpdateOnFaviconChangeForPinnedTab() {
    assertDefined(this.host.getPinnedTabs);
    assertDefined(this.host.pinTabs);

    const tabId = (this.testParams as {tabId: string}).tabId;
    assertNotEquals(tabId, this.getActiveTabId());

    await this.host.pinTabs([tabId]);
    const pinnedTabsUpdates = observeSequence(this.host.getPinnedTabs());

    await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.some(t => t.tabId === tabId && t.favicon === undefined));

    // Update the favicon.
    await this.advanceToNextStep();

    const tabs = await pinnedTabsUpdates.waitFor(
        (tabs) => tabs.some(t => t.tabId === tabId && t.favicon !== undefined));

    const tabData = tabs.find(t => t.tabId === tabId);
    const blob = await tabData?.favicon?.();
    assertEquals(blob?.type, 'image/bmp');
    assertTrue(checkDefined(blob).size > 0);
  }

  async testMetrics() {
    assertDefined(this.host.getMetrics);
    const metrics = this.host.getMetrics();
    assertDefined(metrics);
    assertDefined(metrics.onResponseRated);
    assertDefined(metrics.onUserInputSubmitted);
    assertDefined(metrics.onReaction);
    assertDefined(metrics.onContextUploadStarted);
    assertDefined(metrics.onContextUploadCompleted);
    assertDefined(metrics.onResponseStarted);
    assertDefined(metrics.onResponseStopped);
    assertDefined(metrics.onSessionTerminated);
    assertDefined(metrics.onClosedCaptionsShown);
    assertDefined(metrics.onTooltipImpression);
    assertDefined(metrics.onTooltipHidden);
    metrics.onResponseRated(true);
    metrics.onUserInputSubmitted(WebClientMode.TEXT);
    metrics.onContextUploadStarted();
    metrics.onContextUploadCompleted();
    metrics.onReaction(MetricUserInputReactionType.MODEL);
    metrics.onResponseStarted();
    metrics.onResponseStopped({cause: ResponseStopCause.USER});
    metrics.onSessionTerminated();
    metrics.onClosedCaptionsShown();
    metrics.onTooltipImpression(TooltipImpressionType.TOOLTIP1);
    metrics.onTooltipHidden();
  }

  async testUserInputSubmittedPromptType() {
    assertDefined(this.host.getMetrics);
    const metrics = this.host.getMetrics();
    assertDefined(metrics);
    assertDefined(metrics.onUserInputSubmitted);
    metrics.onUserInputSubmitted(WebClientMode.TEXT, PromptType.TYPED_TEXT);
  }

  async fetchInactiveTabScreenshot(expectNoFocus: boolean = false) {
    assertDefined(this.host.getFocusedTabStateV2);
    assertDefined(this.host.getContextFromTab);
    assertDefined(this.host.pinTabs);
    assertDefined(this.host.getPinnedTabs);

    // Pin the focused tab.
    const focusSequence = observeSequence(this.host.getFocusedTabStateV2());
    let focus = await focusSequence.next();
    const tabId = checkDefined(focus?.hasFocus?.tabData.tabId);
    await this.host.pinTabs([tabId]);

    // Select the other tab.
    await this.advanceToNextStep();
    focus = await focusSequence.waitFor((f) => {
      return (!!f.hasFocus && f.hasFocus.tabData.tabId !== tabId) ||
          (expectNoFocus && !!f.hasNoFocus);
    });

    // Get context and verify we have a screenshot.
    const context = await this.host.getContextFromTab(tabId, {
      viewportScreenshot: true,
    });
    return context;
  }

  async testFetchInactiveTabScreenshot() {
    const context = await this.fetchInactiveTabScreenshot();
    const screenshot = checkDefined(context.viewportScreenshot);
    assertEquals(screenshot.mimeType, 'image/jpeg');
    assertTrue(screenshot.data.byteLength > 0);
    assertTrue(screenshot.widthPixels > 0);
    assertTrue(screenshot.heightPixels > 0);
  }

  async testFetchInactiveTabScreenshotWhileMinimized() {
    const shouldGetScreenshot = this.testParams;
    // Tests fetching the screenshot of a tab while the browser is minimized.
    // Ideally this would work, but it currently times out and provides no
    // screenshot on some platforms.
    const context = await this.fetchInactiveTabScreenshot(
        /*expectNoFocus=*/ true);

    if (shouldGetScreenshot) {
      assertDefined(context.viewportScreenshot);
    } else {
      // For platforms where screenshotting fails while minimized, it fails
      // randomly, so we don't assert anything here. This test at least confirms
      // this call does not crash.
    }
  }

  async testHibernateAllOnMemoryPressure() {}

  async testClientStorage() {
    assertDefined(this.host.getClientStorage);
    const storage = this.host.getClientStorage();
    assertDefined(storage);

    // 1. Verify initial state populated before opening Glic.
    assertEquals(1, storage.length);
    assertEquals('initial_val', storage.getItem('initial_key'));
    assertEquals('initial_key', storage.key(0));
    assertEquals(null, storage.key(1));
    assertEquals(null, storage.key(-1));
    assertEquals(null, storage.getItem('missing'));

    // 2. Test synchronous local mutations (setItem, removeItem).
    storage.setItem('k1', 'v1');
    storage.setItem('k2', 'v2');
    assertEquals(3, storage.length);
    assertEquals('v1', storage.getItem('k1'));
    assertEquals('v2', storage.getItem('k2'));

    storage.removeItem('initial_key');
    assertEquals(2, storage.length);
    assertEquals(null, storage.getItem('initial_key'));

    // Let C++ verify prefs::kGlicClientDataStorage and mutate it externally.
    await this.advanceToNextStep();

    // 3. Wait for NotifyClientStorageChanged from C++ pref update.
    await runUntil(() => storage.getItem('external_key') === 'ext_val');
    assertEquals('v1_updated', storage.getItem('k1'));
    assertEquals('v2', storage.getItem('k2'));
    assertEquals(3, storage.length);

    // 4. Test clear().
    storage.clear();
    assertEquals(0, storage.length);
    assertEquals(null, storage.getItem('k1'));
    assertEquals(null, storage.getItem('k2'));
    assertEquals(null, storage.getItem('external_key'));
  }

  async testSetGuestUrlQueryParam() {
    assertDefined(this.host.setGuestUrlQueryParam);
    const params = new URLSearchParams(window.location.search);

    if (this.testParams === 'set') {
      assertEquals(null, params.get('forced_rollout_stage'));
      await this.host.setGuestUrlQueryParam('forced_rollout_stage', 'dogfood');
    } else if (this.testParams === 'verify_and_clear') {
      assertEquals('dogfood', params.get('forced_rollout_stage'));
      await this.host.setGuestUrlQueryParam('forced_rollout_stage', null);
    } else if (this.testParams === 'verify_cleared') {
      assertEquals(null, params.get('forced_rollout_stage'));
    } else {
      assertTrue(false, 'Unexpected testParams');
    }
  }

  async testActionFirstSuggestionsUndefinedWhenFeatureDisabled() {
    assertUndefined(this.host.getActionFirstSuggestions);
  }

  async testGetActionFirstSuggestions() {
    assertDefined(this.host.getActionFirstSuggestions);
    const observable = this.host.getActionFirstSuggestions();
    // Subscribing makes Chrome send the current value, which is undefined.
    const first = observeSequence(observable);
    assertUndefined(await first.next());
    // A second subscriber shares the subscription.
    const second = observeSequence(observable);
    assertUndefined(await second.next());

    // Once everyone unsubscribes, a new subscriber waits for a fresh value.
    first.unsubscribe();
    second.unsubscribe();
    const third = observeSequence(observable);
    assertUndefined(await third.next());
  }
}

class DaisyChainApiTests extends ApiTestFixtureBase {
  async clickLinkInGlicUi() {
    const link = document.createElement('a');
    link.setAttribute('href', location.href);
    link.setAttribute('target', '_blank');
    document.body.appendChild(link);
    link.click();
  }

  // Helper to handle the daisy chain actions.
  async handleDaisyChainStep(action: string) {
    await this.client.waitForInitialize();
    await this.client.waitForFirstOpen();

    if (action === 'createTab') {
      await this.clickLinkInGlicUi();
    } else if (action === 'inputSubmitted') {
      assertDefined(this.host.getMetrics);
      const metrics = this.host.getMetrics();
      assertDefined(metrics);
      assertDefined(metrics.onUserInputSubmitted);
      metrics.onUserInputSubmitted(WebClientMode.TEXT);
    } else {
      assertTrue(false, `Unexpected daisy chain action: ${action}`);
    }
  }
  async testDaisyChainRecursiveAndInput() {
    await this.handleDaisyChainStep(this.testParams);
  }

  async testNewTabMetrics() {
    await this.handleDaisyChainStep(this.testParams);
  }
}

class FaviconTest extends ApiTests {
  async testFaviconLoadsWithGetTabById() {
    const fetchBlobForTab = (tabId: string): Observable<Blob|undefined> => {
      assertDefined(this.host.getTabById);
      return mapObservable(this.host.getTabById(tabId), (tabData: TabData) => {
        if (!tabData.favicon) {
          return undefined;
        }
        return tabData.favicon();
      });
    };
    await this.doFaviconTest(fetchBlobForTab);
  }

  async testFaviconLoadsWithGetTabFaviconById() {
    assertDefined(this.host.getTabFaviconById);
    await this.doFaviconTest((id) => this.host.getTabFaviconById!(id));
  }

  shortColor(r: number, g: number, b: number, a: number) {
    function shortHex(v: number) {
      return Math.floor(v / 16).toString(16);
    }
    return `#${shortHex(r)}${shortHex(g)}${shortHex(b)}${shortHex(a)}`;
  }

  async blobToImageData(blob: Blob): Promise<ImageData> {
    const url = URL.createObjectURL(blob);
    const img = new Image();
    await new Promise((resolve, reject) => {
      img.onload = resolve;
      img.onerror = reject;
      img.src = url;
    });

    const canvas = document.createElement('canvas');
    canvas.width = img.width;
    canvas.height = img.height;
    const ctx = canvas.getContext('2d')!;
    ctx.drawImage(img, 0, 0);

    const imageData = ctx.getImageData(0, 0, canvas.width, canvas.height);
    URL.revokeObjectURL(url);
    return imageData;
  }

  async getImageColors(image: Blob|undefined): Promise<string|undefined> {
    if (!image) {
      return undefined;
    }
    const imageData = await this.blobToImageData(image);
    const colors = new Set<string>();
    for (let i = 0; i < imageData.data.length; i += 4) {
      const r = imageData.data[i]!;
      const g = imageData.data[i + 1]!;
      const b = imageData.data[i + 2]!;
      if (r > 0 || g > 0 || b > 0) {
        colors.add(this.shortColor(r, g, b, 255));
      }
    }
    const colorArray = Array.from(colors);
    colorArray.sort();
    return colorArray.join(',');
  }

  observeFaviconColorsForTab(tabId: string): Observable<string|undefined> {
    assertDefined(this.host.getTabFaviconById);
    return mapObservable(
        this.host.getTabFaviconById(tabId), async (blob: Blob|undefined) => {
          return this.getImageColors(blob);
        });
  }

  async doFaviconTest(
      fetchFaviconForTab: (tabId: string) => Observable<Blob|undefined>) {
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 2);
    if (!tabs) {
      throw new Error('No tabs');
    }

    for (const tab of tabs) {
      const checkFaviconBlob =
          async(newBlob: Blob|undefined): Promise<boolean|Error> => {
        if (!newBlob) {
          return new Error('No blob');
        }

        const observedColors = await this.getImageColors(newBlob);

        const page1Colors = ['#00ff'];
        const page2Colors = ['#f00f'];

        let expectedColors;
        if (tab.url.indexOf('page.html') !== -1) {
          expectedColors = page1Colors;
        } else {
          expectedColors = page2Colors;
        }
        if (expectedColors.join(',') !== observedColors) {
          return new Error(`Color mismatch for ${tab.url}! Expected: ${
              expectedColors.join(',')} Observed: ${observedColors}`);
        }
        return true;
      };
      await observeSequence(fetchFaviconForTab(tab.tabId))
          .waitFor(f => checkFaviconBlob(f));
    }
  }

  async testFaviconIsUpdated() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;
    const faviconColors =
        observeSequence(this.observeFaviconColorsForTab(tab.tabId));
    await faviconColors.waitFor((colors) => colors === '#00ff');

    // Change the page's favicon to red.
    assertTrue(await this.browser.execJsInTab(tab.tabId, `
      var link = document.querySelector("link[rel~='icon']");
      link.href = "./red.ico";
    `));

    await faviconColors.waitFor((colors) => colors === '#f00f');
  }

  async testFaviconIsRemoved() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;
    const faviconColors =
        observeSequence(this.observeFaviconColorsForTab(tab.tabId));
    await faviconColors.waitFor((colors) => colors === '#00ff');

    // Navigate to a page without a favicon.
    assertTrue(await this.browser.navigateTab(
        tab.tabId,
        new URL(
            '/test_data/page_no_favicon.html',
            this.initData!.embeddedTestServerUrl)
            .href));

    // We should see the generic globe icon. Just assert there is a change.
    await faviconColors.waitFor((colors) => colors !== '#00ff');
  }

  async testTabFaviconObserverLifecycleAndCleanup() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;

    assertDefined(this.host.getTabFaviconById);
    const faviconObs = this.host.getTabFaviconById(tab.tabId);
    const subscription = faviconObs.subscribe(() => {});
    await runUntil(() => faviconObs.getCurrentValue() !== undefined);

    await this.advanceToNextStep();

    subscription.unsubscribe();
    await runUntil(() => faviconObs.getCurrentValue() === undefined);
  }

  async testTabFaviconObserverTabWillClose() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;

    assertDefined(this.host.getTabFaviconById);
    this.host.getTabFaviconById(tab.tabId).subscribe(() => {});
  }

  async testAndroidFaviconUpdatedViaObserver() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;
    const faviconColors =
        observeSequence(this.observeFaviconColorsForTab(tab.tabId));
    await faviconColors.waitFor((colors) => colors === '#00ff');

    await this.advanceToNextStep();

    await faviconColors.waitFor((colors) => colors === '#f00f');
  }

  async testWebClientReadyOnFullLoad() {}
}

class FaviconOmittedTest extends FaviconTest {
  override createWebClient() {
    const client = super.createWebClient();
    (client as GlicWebClient).getClientCapabilities = () => {
      return new Set([ClientCapabilities.IGNORES_TAB_DATA_FAVICONS]);
    };
    return client;
  }

  async testFaviconIsOmittedWithClientCapabilities() {
    assertDefined(this.host.getPinnedTabs);
    const tabs = await observeSequence(this.host.getPinnedTabs!())
                     .waitFor((tabs) => tabs.length === 1);
    const tab = tabs[0]!;

    assertUndefined(tab.favicon);
  }
}

class InvokeClient extends WebClient {
  calls: string[] = [];
  lastInvokeOptions: InvokeOptions|null = null;
  override async notifyPanelWillOpen(
      panelOpeningData: PanelOpeningData&PanelState): Promise<OpenPanelInfo> {
    this.calls.push('notifyPanelWillOpen');
    return super.notifyPanelWillOpen!(panelOpeningData);
  }

  override async invoke(options: InvokeOptions): Promise<void> {
    this.calls.push('invoke');
    this.lastInvokeOptions = options;
  }
}

class InvokeTest extends ApiTests {
  override createWebClient() {
    return new InvokeClient();
  }

  getInvokeClient(): InvokeClient {
    return this.client as InvokeClient;
  }

  async testInvokeWaitsForNotifyPanelWillOpen() {
    const client = this.getInvokeClient();
    await runUntil(() => {
      return client.calls.length === 2;
    });

    assertEquals('notifyPanelWillOpen,invoke', client.calls.join(','));
  }

  async testInvoke() {
    const client = this.getInvokeClient();
    await runUntil(() => {
      return client.lastInvokeOptions !== null;
    });
    assertDefined(client.lastInvokeOptions);
    assertEquals(
        client.lastInvokeOptions!.invocationSource,
        InvocationSource.TOP_CHROME_BUTTON);
    assertUndefined(client.lastInvokeOptions!.payload);
  }

  async testInvokeWithCaptureRegionHandoff() {
    const client = this.getInvokeClient();
    await runUntil(() => {
      return client.lastInvokeOptions !== null;
    });
    assertEquals(
        InvocationSource.CAPTURE_REGION_HOTKEY,
        client.lastInvokeOptions!.invocationSource);
    assertTrue(
        client.lastInvokeOptions!.payload?.captureRegion
            ?.captureRegionHandoff === true);
  }

  // Waits for the client's invoke() call and returns its options.
  async waitForInvokeOptions(): Promise<InvokeOptions> {
    const client = this.getInvokeClient();
    await runUntil(() => client.lastInvokeOptions !== null);
    assertDefined(client.lastInvokeOptions);
    return client.lastInvokeOptions;
  }

  async testInvokeWithActuationSurface() {
    const options = await this.waitForInvokeOptions();
    assertEquals(options.actuationTarget, ActuationTarget.TARGET_SURFACE);
    // `testParams` is the headless surface ID sent by the C++ side.
    assertEquals(options.actuationTabId, this.testParams);
  }

  async testInvokeWithTargetSurfaceSendsTabSurfaceId() {
    const options = await this.waitForInvokeOptions();
    assertEquals(options.actuationTarget, ActuationTarget.TARGET_SURFACE);
    // `testParams` is the invoked tab's surface ID sent by the C++ side.
    assertEquals(options.actuationTabId, this.testParams);
  }
}

class TriggeringUpdatesClient extends WebClient {
  triggeringUpdatesSubject = new Subject<ExperimentalTriggeringUpdate>();

  async getExperimentalTriggeringUpdates():
      Promise<Observable2<ExperimentalTriggeringUpdate>> {
    return this.triggeringUpdatesSubject;
  }
}

class TriggeringUpdatesTest extends ApiTests {
  override createWebClient() {
    return new TriggeringUpdatesClient();
  }

  async testGetExperimentalTriggeringUpdates() {
    const client = this.client as TriggeringUpdatesClient;

    // Step 1: Wait for C++ to trigger the request.
    await this.advanceToNextStep();

    // The host should have requested updates.
    await runUntil(
        () => client.triggeringUpdatesSubject.hasActiveSubscription());

    // Push a terminal update to trigger cleanup.
    client.triggeringUpdatesSubject.next({
      type: ExperimentalTriggeringUpdateType.TERMINAL_COMPLETION,
      data: '',
    });
    client.triggeringUpdatesSubject.complete();

    // Verify that the subscriber auto-unsubscribed on the client side.
    await runUntil(
        () => !client.triggeringUpdatesSubject.hasActiveSubscription());
  }

  async testGetExperimentalTriggeringUpdatesError() {
    const client = this.client as TriggeringUpdatesClient;

    // Step 1: Wait for C++ to trigger the request.
    await this.advanceToNextStep();

    // The host should have requested updates.
    await runUntil(
        () => client.triggeringUpdatesSubject.hasActiveSubscription());

    // Trigger error.
    client.triggeringUpdatesSubject.error(new Error('Error'));

    // Verify that the subscriber auto-unsubscribed on the client side.
    await runUntil(
        () => !client.triggeringUpdatesSubject.hasActiveSubscription());
  }
}

type InitFailureType = 'error'|'timeout'|'none'|'reloadAfterInitialize'|
    'navigateToSorryPageBeforeInitialize'|'navigateToSorryPageAfterInitialize';

class WebClientThatFailsInitialize extends WebClient {
  constructor(private failWith: InitFailureType = 'error') {
    super();
  }

  override initialize(glicBrowserHost: any): Promise<void> {
    if (this.failWith === 'error') {
      return Promise.reject(
          new ApiTestError('WebClientThatFailsInitialize.initialize'));
    }
    if (this.failWith === 'timeout') {
      return sleep(15000);
    }
    if (this.failWith === 'reloadAfterInitialize') {
      sleep(500).then(() => location.reload());
    }
    if (this.failWith === 'navigateToSorryPageBeforeInitialize') {
      location.href = '/sorry/index.html';
      return sleep(5000);
    }
    if (this.failWith === 'navigateToSorryPageAfterInitialize') {
      sleep(500).then(() => {
        location.href = '/sorry/index.html';
      });
    }
    return super.initialize(glicBrowserHost);
  }
}

class ApiTestFailsToInitialize extends ApiTestFixtureBase {
  getTestParams(): {failWith?: InitFailureType} {
    return this.testParams ?? {};
  }

  override createWebClient(): WebClient {
    return new WebClientThatFailsInitialize(
        this.getTestParams().failWith ?? 'error');
  }

  override async setUpClient() {}

  deferredSetUpClient() {
    sleep(100).then(() => super.setUpClient());
  }

  async testInitializeFailsWindowClosed() {
    this.deferredSetUpClient();
  }

  async testReload() {
    // First run.
    if (this.getTestParams().failWith === 'reloadAfterInitialize') {
      this.deferredSetUpClient();
      return;
    }

    // Second run. Client should initialize and be opened.
    await super.setUpClient();
    await this.client.waitForFirstOpen();
  }

  async testSorryPageBeforeInitialize() {
    if (this.getTestParams().failWith ===
        'navigateToSorryPageBeforeInitialize') {
      this.deferredSetUpClient();
    } else if (this.getTestParams().failWith === 'none') {
      await super.setUpClient();
    }
  }

  async testSorryPageAfterInitialize() {
    if (this.getTestParams().failWith ===
        'navigateToSorryPageAfterInitialize') {
      this.deferredSetUpClient();
    } else if (this.getTestParams().failWith === 'none') {
      await super.setUpClient();
    }
  }

  async testInitializeFailsAfterReload() {
    this.deferredSetUpClient();
  }

  // Skips the setup entirely.
  async testNoClientCreated() {}

  // Skips the bootstrap as well. The test name "testNoBootstrap" is handled
  // specially.
  async testNoBootstrap() {}

  async testInitializeFails() {
    await super.setUpClient();
  }

  // Tests notifyPanelWillOpen() returning after the panel is closed and then
  // reopened.
  async testCloseAndOpenWhileOpening() {
    const openSignal = Promise.withResolvers<void>();
    class WebClientThatOpensSlowly extends WebClient {
      override async notifyPanelWillOpen(): Promise<OpenPanelInfo> {
        this.panelOpenState.assignAndSignal(true);
        await openSignal.promise;
        return {
          startingMode: WebClientMode.TEXT,
        };
      }
    }
    await this.setUpWithClient(new WebClientThatOpensSlowly());
    const panelOpenState = observeSequence(this.client.panelOpenState);
    await panelOpenState.waitForValue(true);
    await this.host.closePanel!();
    await panelOpenState.waitForValue(false);
    await this.advanceToNextStep();
    openSignal.resolve();
    await panelOpenState.waitForValue(true);
  }
}

class DesktopOnlyApiTests extends ApiTests {
  async testDisableDragResize() {
    assertDefined(this.host.enableDragResize);
    await this.host.enableDragResize(false);
  }

  async testSetMinimumWidgetSize() {
    assertDefined(this.host.setMinimumWidgetSize);
    const minSize = {width: 200, height: 100};
    await this.host.setMinimumWidgetSize(minSize.width, minSize.height);
    await this.advanceToNextStep(minSize);
  }

  async testManualResizeChanged() {
    assertDefined(this.host.isManuallyResizing);
    const seq = observeSequence(this.host.isManuallyResizing());
    await seq.waitForValue(true);

    await this.advanceToNextStep();
    await seq.waitForValue(false);
    seq.unsubscribe();
  }

  async testResizeWindowTooSmall() {
    assertDefined(this.host.resizeWindow);
    await this.host.resizeWindow(0, 0);
  }

  async testResizeWindowTooLarge() {
    assertDefined(this.host.resizeWindow);
    await this.host.resizeWindow(20000, 20000);
  }

  async testResizeWindowWithinBounds() {
    assertDefined(this.host.resizeWindow);
    assertDefined(this.testParams);
    await this.host.resizeWindow(this.testParams.width, this.testParams.height);
  }

  async testGetActuationLocalityState() {
    assertDefined(this.host.getActuationLocalityState);
    assertDefined(this.host.getPanelState);
    assertDefined(this.host.activateTab);
    assertDefined(this.host.detachPanel);
    const params = this.testParams as {tabAId: string, tabBId: string};

    const localitySeq = observeSequence<ActuationLocalityState>(
        this.host.getActuationLocalityState());
    const panelStateSeq = observeSequence(this.host.getPanelState());
    try {
      // Step 0: Before RegisterConversation, locality is NOT_LOCAL even when an
      // ActorTask is running on tab A.
      const initial = await localitySeq.next();
      assertEquals(initial.locality, ActuationLocality.NOT_LOCAL);
      assertUndefined(initial.actuationTabId);

      // Step 1: C++ registers "conv-locality" on the instance; task1 on
      // unpinned tab A matches -> ADJACENT_TAB + tabAId.
      await this.advanceToNextStep();
      const adjacent = await localitySeq.next();
      assertEquals(adjacent.locality, ActuationLocality.ADJACENT_TAB);
      assertEquals(adjacent.actuationTabId, params.tabAId);

      // Step 2: C++ switches active tab to tab B -> OTHER_LOCAL_TAB.
      await this.advanceToNextStep();
      const otherTab = await localitySeq.next();
      assertEquals(otherTab.locality, ActuationLocality.OTHER_LOCAL_TAB);
      assertEquals(otherTab.actuationTabId, params.tabAId);

      // Calling activateTab(actuationTabId) restores ADJACENT_TAB.
      assertDefined(otherTab.actuationTabId);
      this.host.activateTab(otherTab.actuationTabId);
      const reActivated = await localitySeq.next();
      assertEquals(reActivated.locality, ActuationLocality.ADJACENT_TAB);
      assertEquals(reActivated.actuationTabId, params.tabAId);

      // Detaching into Floaty while tab A is active stays ADJACENT_TAB with no
      // transient OTHER_LOCAL_TAB emission.
      this.host.detachPanel();
      await panelStateSeq.waitFor(
          state =>
              state !== undefined && state.kind === PanelStateKind.DETACHED);
      const floatyCurrent =
          this.host.getActuationLocalityState().getCurrentValue();
      assertEquals(floatyCurrent?.locality, ActuationLocality.ADJACENT_TAB);
      assertEquals(floatyCurrent?.actuationTabId, params.tabAId);

      // Step 3: While in Floaty, C++ switches active tab to tab B ->
      // OTHER_LOCAL_TAB; activateTab(tabAId) restores ADJACENT_TAB.
      await this.advanceToNextStep();
      const floatyOther = await localitySeq.next();
      assertEquals(floatyOther.locality, ActuationLocality.OTHER_LOCAL_TAB);
      assertEquals(floatyOther.actuationTabId, params.tabAId);

      this.host.activateTab(params.tabAId);
      const floatyBack = await localitySeq.next();
      assertEquals(floatyBack.locality, ActuationLocality.ADJACENT_TAB);
      assertEquals(floatyBack.actuationTabId, params.tabAId);

      // Step 4: C++ starts task2 for the same conversation on background tab B
      // while task1 is still paused on active tab A; locality updates to
      // OTHER_LOCAL_TAB + tab B.
      await this.advanceToNextStep();
      const replaced = await localitySeq.next();
      assertEquals(replaced.locality, ActuationLocality.OTHER_LOCAL_TAB);
      assertEquals(replaced.actuationTabId, params.tabBId);

      // Step 5: C++ stops task1 and closes tab B -> NOT_LOCAL.
      await this.advanceToNextStep();
      const closed = await localitySeq.next();
      assertEquals(closed.locality, ActuationLocality.NOT_LOCAL);
      assertUndefined(closed.actuationTabId);
    } finally {
      localitySeq.unsubscribe();
      panelStateSeq.unsubscribe();
    }
  }
}

class ContextCapturingClient extends WebClient {
  capturedContext: AdditionalContext[] = [];
  calls: string[] = [];
  blockNextPanelWillOpen = false;
  panelWillOpenStarted: PromiseWithResolvers<void>|null = null;
  panelWillOpenGate: PromiseWithResolvers<void>|null = null;

  override async initialize(glicBrowserHost: GlicBrowserHost): Promise<void> {
    await super.initialize(glicBrowserHost);
    glicBrowserHost.getAdditionalContext!
        ().subscribe((context: AdditionalContext) => {
          this.calls.push('additionalContext');
          this.capturedContext.push(context);
        });
  }

  override async notifyPanelWillOpen(
      panelOpeningData: PanelOpeningData&PanelState): Promise<OpenPanelInfo> {
    this.calls.push('notifyPanelWillOpen');
    if (this.blockNextPanelWillOpen) {
      this.blockNextPanelWillOpen = false;
      this.panelWillOpenStarted?.resolve();
      await this.panelWillOpenGate!.promise;
    }
    return super.notifyPanelWillOpen!(panelOpeningData);
  }
}

class AdditionalContextQueuedTest extends ApiTestFixtureBase {
  override createWebClient(): WebClient {
    return new ContextCapturingClient();
  }

  async testAdditionalContextQueued() {
    const client = this.client as ContextCapturingClient;
    await runUntil(() => client.capturedContext.length > 0);
    assertEquals(
        'notifyPanelWillOpen,additionalContext', client.calls.join(','));
    const context = client.capturedContext[0];
    assertDefined(context);
    assertEquals(context.name, 'queued part');
    assertEquals(context.parts.length, 1);
    const part1 = context.parts[0]!;
    assertDefined(part1.data);
    assertEquals(part1.data!.type, 'text/plain');
    const data1 = new Uint8Array(await part1.data!.arrayBuffer());
    assertEquals(new TextDecoder().decode(data1), 'queued');
  }

  async testAdditionalContextClearedOnAbortedOpen() {
    const client = this.client as ContextCapturingClient;
    await client.waitForFirstOpen();

    // Step 1: Arm the client to pause the next notifyPanelWillOpen() call.
    client.blockNextPanelWillOpen = true;
    client.panelWillOpenStarted = Promise.withResolvers<void>();
    client.panelWillOpenGate = Promise.withResolvers<void>();
    await this.advanceToNextStep();

    // Step 2: Confirm the second notifyPanelWillOpen() is in flight.
    await client.panelWillOpenStarted.promise;
    await this.advanceToNextStep();

    // Step 3: Unblock the aborted notifyPanelWillOpen() after the panel has
    // already closed.
    client.panelWillOpenGate.resolve();
    await this.advanceToNextStep();

    // Step 4: Verify that stale contexts from the aborted open were not
    // delivered, and only the fresh context from the subsequent open arrived.
    await runUntil(() => client.capturedContext.length > 0);
    assertEquals(1, client.capturedContext.length);
    assertEquals('fresh context', client.capturedContext[0]!.name);
    assertEquals(
        'notifyPanelWillOpen,notifyPanelWillOpen,notifyPanelWillOpen,' +
            'additionalContext',
        client.calls.join(','));
  }
}

class InitiallyNotResizableWebClient extends WebClient {
  override async notifyPanelWillOpen(_panelOpeningData: PanelOpeningData):
      Promise<OpenPanelInfo> {
    return {startingMode: WebClientMode.TEXT, canUserResize: false};
  }
}

class InitiallyNotResizableTest extends ApiTestFixtureBase {
  override createWebClient(): WebClient {
    return new InitiallyNotResizableWebClient();
  }

  async testInitiallyNotResizable() {
    await sleep(100);
  }

  async testEnableDragResize() {
    assertDefined(this.host.enableDragResize);
    await this.host.enableDragResize(true);
  }
}

class ScreenshotTests extends ApiTestFixtureBase {
  async testCaptureAndUploadEncryptedScreenshot() {
    await runUntil(() => this.client.lastUploadedScreenshot !== null);
    assertDefined(this.client.lastUploadedScreenshot);
    assertTrue(this.client.lastUploadedScreenshot!.data.byteLength > 0);
    assertEquals(
        this.client.lastUploadedScreenshot!.encryptionScheme,
        ScreenshotEncryptionScheme.RFC8291);
  }
}

class ConfirmationResponseTests extends ApiTestFixtureBase {
  async testSubmitConfirmationResponse() {
    const payload =
        new Uint8Array(await this.client.waitForConfirmationResponse());
    // Must match kTestConfirmationResponsePayload in the .cc file.
    assertEquals(payload.length, 4);
    assertEquals(payload[0], 0xde);
    assertEquals(payload[1], 0xad);
    assertEquals(payload[2], 0xbe);
    assertEquals(payload[3], 0xef);
  }
}

// Uses a client which receives confirmation responses but never reports a
// result, so that the C++ side can verify the reply is still delivered when
// the client goes away with a request in flight.
class ConfirmationResponseDroppedTests extends ApiTestFixtureBase {
  override createWebClient(): WebClient {
    const client = new WebClient();
    client.completeConfirmationResponses = false;
    return client;
  }

  async testConfirmationResponseNotAppliedOnDisconnect() {
    await this.client.waitForConfirmationResponse();
  }
}

class WebClientThatOpensOnce extends WebClient {
  notifyPanelWillOpenCallCount = 0;
  override async notifyPanelWillOpen(panelOpeningData: PanelOpeningData):
      Promise<OpenPanelInfo> {
    this.notifyPanelWillOpenCallCount += 1;
    return super.notifyPanelWillOpen(panelOpeningData);
  }
}

class NotifyPanelWillOpenTest extends ApiTestFixtureBase {
  override createWebClient(): WebClient {
    return new WebClientThatOpensOnce();
  }

  async testNotifyPanelWillOpenIsCalledOnce() {
    const client = this.client as WebClientThatOpensOnce;
    await runUntil(() => client.notifyPanelWillOpenCallCount > 0);
    assertEquals(client.notifyPanelWillOpenCallCount, 1);
    client.notifyPanelWillOpenCallCount = 0;
    await this.advanceToNextStep();
    await runUntil(() => client.notifyPanelWillOpenCallCount > 0);
    assertEquals(client.notifyPanelWillOpenCallCount, 1);
  }
}

class WebAuthnWarmingTest extends ApiTestFixtureBase {
  override async setUpClient() {
    await super.setUpClient();
    if (window.location.hostname !== 'localhost') {
      const url = new URL(window.location.href);
      url.hostname = 'localhost';
      window.location.href = url.href;
      return;
    }
    navigator.credentials
        .get({
          publicKey: {
            challenge: new Uint8Array([1, 2, 3, 4]),
            rpId: 'localhost',
            allowCredentials: [],
          },
        })
        .catch(() => {});
  }

  async testWebAuthnInWarmedGuestCrash() {}
}

const TEST_FIXTURES: Array<typeof ApiTestFixtureBase> = [
  ApiTests,
  DaisyChainApiTests,
  AdditionalContextQueuedTest,
  FaviconTest,
  FaviconOmittedTest,
  InvokeTest,
  ApiTestFailsToInitialize,
  TriggeringUpdatesTest,
  ScreenshotTests,
  ConfirmationResponseTests,
  ConfirmationResponseDroppedTests,
  NotifyPanelWillOpenTest,
  WebAuthnWarmingTest,
];

// TODO(b/546606964): enable these tests on android.
if (!navigator.userAgent.includes('Android')) {
  TEST_FIXTURES.push(DesktopOnlyApiTests, InitiallyNotResizableTest);
}

testMain(TEST_FIXTURES);
