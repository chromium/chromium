// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';
import type {Skill} from 'chrome://skills/skill.mojom-webui.js';
import {SkillSource} from 'chrome://skills/skill.mojom-webui.js';
import type {PendingEditorData} from 'chrome://skills/skills.mojom-webui.js';
import {SkillsWebview} from 'chrome://skills/v2/skills_webview.js';
import type {SkillsWebviewBridgeDelegate} from 'chrome://skills/v2/skills_webview_bridge.js';
import {SkillsWebviewBridge} from 'chrome://skills/v2/skills_webview_bridge.js';
import {getChromePathForRemoteUrl, getLoadingStageHistogramName, getPrimarySkillsOrigin, getRemoteUrlForChromePath, getSkillsRemoteUrl, HANDSHAKE_TIMEOUT_MS, HISTOGRAM_HANDSHAKE_RESULT, LoadingStage, SKILLS_DIALOG_INFO_TYPE, SKILLS_GET_PROVIDED_SKILL, SKILLS_HANDSHAKE_ACK, SKILLS_HANDSHAKE_TYPE, SKILLS_INVOKE_SKILL, SKILLS_LOG_METRIC, SKILLS_LOG_UMA_ENUM, SKILLS_OPEN_FULL_PAGE_EDITOR, SKILLS_OPEN_URL, SKILLS_PROVIDED_SKILL_INFO_TYPE, SKILLS_SEND_PROMPT, SKILLS_SEND_PROVIDED_SKILLS_TYPE, SKILLS_SHOW_TOAST, SKILLS_TOAST_CLOSED_TYPE, SKILLS_UNDO_TYPE, SKILLS_UPDATED_TYPE} from 'chrome://skills/v2/skills_webview_bridge_constants.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';

import {createSkillsHostProxyOnLoad} from './api_boot.js';


interface RecordedHistogram {
  name: string;
  value: number|boolean;
  type: string;
}

suite('SkillsWebviewBridgeTest', () => {
  let bridge: SkillsWebviewBridge;
  let webview: chrome.webviewTag.WebView;
  let postedMessages: Array<{type?: string}> = [];
  let originalPostMessage: Function;
  let onPostMessage: (message: {type?: string}) => void;
  let recordedHistograms: RecordedHistogram[] = [];

  function createSkill(overrides: Partial<Skill> = {}): Skill {
    return {
      id: '1',
      sourceSkillId: null,
      name: 'Default Skill',
      icon: '',
      prompt: '',
      description: '',
      curatedBy: '',
      imageUrl: '',
      source: SkillSource.kEnterprise,
      enabled: true,
      creationTime: {internalValue: 0n},
      lastUpdateTime: {internalValue: 0n},
      category: '',
      ...overrides,
    };
  }

  const MOCK_ENTERPRISE_SKILL = createSkill({
    id: 'skill-1',
    name: 'Enterprise Skill 1',
    icon: '🏢',
    prompt: 'Summarize internal doc',
    description: 'Enterprise skill description',
    curatedBy: 'Admin',
  });

  function createMockDelegate(overrides?: Partial<SkillsWebviewBridgeDelegate>):
      SkillsWebviewBridgeDelegate {
    return {
      onError: () => {},
      onShowSaveToast: () => {},
      onShowSaveAndInvokeToast: () => {},
      onShowDeleteToast: (_skillId: string) =>
          Promise.resolve({actionClicked: false}),
      onInvokeSkill: () => {},
      onUrlChanged: () => {},
      onCloseDialog: () => {},
      onCloseDialogAndOpenEditor: (_data: PendingEditorData) => {},
      onHandshakeStarted: () => {},
      onHandshakeComplete: () => {},
      onSendPrompt: (_prompt: string, _newConversation: boolean) => {},
      onGetProvidedSkill: (_skillId: string) => {},
      ...overrides,
    };
  }

  function triggerLoadCommit(url: string = getSkillsRemoteUrl()) {
    const event = new CustomEvent('loadcommit');
    Object.defineProperty(event, 'isTopLevel', {value: true});
    Object.defineProperty(event, 'url', {value: url});
    webview.dispatchEvent(event);
  }

  function triggerLoadStart(
      url: string = getSkillsRemoteUrl(), isTopLevel: boolean = true) {
    const event = new CustomEvent('loadstart');
    Object.defineProperty(event, 'isTopLevel', {value: isTopLevel});
    Object.defineProperty(event, 'url', {value: url});
    webview.dispatchEvent(event);
  }

  function triggerLoadAbort(url: string = getSkillsRemoteUrl()) {
    const event = new CustomEvent('loadabort');
    Object.defineProperty(event, 'isTopLevel', {value: true});
    Object.defineProperty(event, 'url', {value: url});
    webview.dispatchEvent(event);
  }

  function countHandshakePings(): number {
    return postedMessages.filter(m => m.type === SKILLS_HANDSHAKE_TYPE).length;
  }

  function sendMockMessage(data: unknown) {
    const messageEvent = new MessageEvent('message', {
      data,
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(messageEvent);
  }

  function sendHandshakeAck() {
    sendMockMessage({type: SKILLS_HANDSHAKE_ACK});
  }

  function establishHandshake() {
    triggerLoadCommit();
    sendHandshakeAck();
    assertTrue(bridge.isConnected());
  }

  setup(() => {
    if (!loadTimeData.isInitialized()) {
      loadTimeData.data = {};
    }
    loadTimeData.overrideValues({
      devMode: true,
      isSkillsWebViewV2Enabled: true,
      skillsPrimaryOrigin: 'https://clients5.google.com',
      languageCode: null,
    });
    postedMessages = [];
    recordedHistograms = [];
    onPostMessage = () => {};
    originalPostMessage = window.postMessage;

    interface WindowWithChrome extends Window {
      chrome?: {
        histograms?: {
          recordMediumTime: (name: string, value: number) => void,
          recordLongTime: (name: string, value: number) => void,
          recordBoolean: (name: string, value: boolean) => void,
          recordEnumerationValue: (
              name: string, sample: number, boundary: number) => void,
        },
      };
    }
    const windowWithChrome = window as unknown as WindowWithChrome;
    windowWithChrome.chrome = windowWithChrome.chrome || {};
    windowWithChrome.chrome.histograms = {
      recordMediumTime: (name: string, value: number) => {
        recordedHistograms.push({name, value, type: 'medium-time'});
      },
      recordLongTime: (name: string, value: number) => {
        recordedHistograms.push({name, value, type: 'long-time'});
      },
      recordBoolean: (name: string, value: boolean) => {
        recordedHistograms.push({name, value, type: 'boolean'});
      },
      recordEnumerationValue:
          (name: string, sample: number, _boundary: number) => {
            recordedHistograms.push({name, value: sample, type: 'enumeration'});
          },
    };

    Object.defineProperty(window, 'postMessage', {
      value: function(
          message: {type?: string}, targetOrigin: string,
          transfer?: unknown[]) {
        if (message) {
          postedMessages.push(message);
          onPostMessage(message);
        }
        if (targetOrigin !== '*' && targetOrigin !== window.location.origin) {
          return;
        }
        return originalPostMessage.call(
            window, message, targetOrigin, transfer);
      },
      configurable: true,
    });

    // We must use a div element mocked as a WebView here. An actual WebView
    // element's `contentWindow` property is non-configurable and cannot be
    // redefined via Object.defineProperty.
    const div = document.createElement('div');
    div.setAttribute('autosize', 'on');
    div.setAttribute('minheight', '200');
    div.setAttribute('maxheight', '710');
    Object.assign(div, {
      contentWindow: window,
    });
    webview = div as unknown as chrome.webviewTag.WebView;
  });

  function findHistogram(name: string): RecordedHistogram|undefined {
    return recordedHistograms.find(h => h.name === name);
  }

  teardown(() => {
    onPostMessage = () => {};
    if (originalPostMessage) {
      Object.defineProperty(window, 'postMessage', {
        value: originalPostMessage,
        configurable: true,
      });
    }
    if (bridge) {
      bridge.destroy();
    }
  });

  test('HostInitiatesHandshakeAndReceivesAck', async () => {
    const delegate = createMockDelegate();
    bridge = new SkillsWebviewBridge(webview, delegate);

    assertFalse(bridge.isConnected());

    // Set up a promise to resolve when the handshake ping is posted.
    const pingPromise = new Promise<{type?: string}>(resolve => {
      onPostMessage = (message) => {
        if (message.type === SKILLS_HANDSHAKE_TYPE) {
          resolve(message);
        }
      };
    });

    triggerLoadCommit();

    // Verify ping was sent.
    await pingPromise;
    assertTrue(postedMessages.length > 0);
    assertEquals(SKILLS_HANDSHAKE_TYPE, postedMessages[0]!.type);

    // Set up a promise to resolve when the handshake ACK is processed.
    const ackPromise = new Promise<void>(resolve => {
      const handler = (e: MessageEvent) => {
        if (e.data && e.data.type === SKILLS_HANDSHAKE_ACK) {
          resolve();
        }
      };
      window.addEventListener('message', handler);
    });

    sendHandshakeAck();

    await ackPromise;
    assertTrue(bridge.isConnected());
  });

  test('GuestApiBootPerformsHandshake', async () => {
    const bootPromise = createSkillsHostProxyOnLoad(window.location.origin);

    // Send Chrome ping to guest boot listener via real window.postMessage.
    window.postMessage(
        {
          type: SKILLS_HANDSHAKE_TYPE,
        },
        '*');

    await bootPromise;

    // Verify ACK was sent to Chrome host.
    const ackMessage =
        postedMessages.find(m => m.type === SKILLS_HANDSHAKE_ACK);
    assertTrue(!!ackMessage);
  });

  test('HandshakeTimesOut', () => {
    let errorCalled = false;
    const delegate = createMockDelegate({
      onError: () => {
        errorCalled = true;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    const mockTimer = new MockTimer();
    mockTimer.install();

    triggerLoadCommit();

    // The error callback should not be called immediately.
    assertFalse(errorCalled);

    // Fast-forward time to trigger handshake timeout.
    mockTimer.tick(HANDSHAKE_TIMEOUT_MS);

    assertTrue(errorCalled);
    assertFalse(bridge.isConnected());

    mockTimer.uninstall();
  });

  test('NewDocumentRestartsHandshake', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    establishHandshake();
    postedMessages = [];

    // Back and Forward set the webview's src, which loads a new document.
    const url = getRemoteUrlForChromePath('/yourSkills');
    triggerLoadStart(url);
    triggerLoadCommit(url);

    assertFalse(bridge.isConnected());
    assertEquals(1, countHandshakePings());

    sendHandshakeAck();
    assertTrue(bridge.isConnected());
  });

  test('NewDocumentDoesNotRecordInitialHandshakeMetricsAgain', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    establishHandshake();
    recordedHistograms = [];

    const url = getRemoteUrlForChromePath('/yourSkills');
    triggerLoadStart(url);
    triggerLoadCommit(url);
    sendHandshakeAck();

    assertTrue(bridge.isConnected());
    assertEquals(0, recordedHistograms.length);
  });

  test('SameDocumentNavigationKeepsConnection', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    establishHandshake();
    postedMessages = [];

    // Route changes in the guest commit without a loadstart.
    triggerLoadCommit(getRemoteUrlForChromePath('/yourSkills'));

    assertTrue(bridge.isConnected());
    assertEquals(0, countHandshakePings());
  });

  test('AbortedLoadKeepsConnection', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    establishHandshake();
    postedMessages = [];

    const url = getRemoteUrlForChromePath('/yourSkills');
    triggerLoadStart(url);
    triggerLoadAbort(url);
    triggerLoadCommit(getRemoteUrlForChromePath('/editor'));

    assertTrue(bridge.isConnected());
    assertEquals(0, countHandshakePings());
  });

  test('MailtoAndSubframeLoadsKeepConnection', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    establishHandshake();
    postedMessages = [];

    triggerLoadStart('mailto:someone@example.com');
    triggerLoadStart(getSkillsRemoteUrl(), /*isTopLevel=*/ false);
    triggerLoadCommit(getRemoteUrlForChromePath('/yourSkills'));

    assertTrue(bridge.isConnected());
    assertEquals(0, countHandshakePings());
  });

  test('HostReceivesShowToastMessage_Save', () => {
    let saveToastCalled = false;
    const delegate = createMockDelegate({
      onShowSaveToast: () => {
        saveToastCalled = true;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    sendMockMessage({
      type: SKILLS_SHOW_TOAST,
      toastType: 'save',
    });

    assertTrue(saveToastCalled);
  });

  test('HostReceivesShowToastMessage_SaveAndInvoke', () => {
    let receivedSkillId = '';
    let receivedSkillName = '';
    let receivedSkillIcon = '';
    const delegate = createMockDelegate({
      onShowSaveAndInvokeToast:
          (skillId: string, skillName: string, skillIcon: string) => {
            receivedSkillId = skillId;
            receivedSkillName = skillName;
            receivedSkillIcon = skillIcon;
          },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    sendMockMessage({
      type: SKILLS_SHOW_TOAST,
      toastType: 'save_and_invoke',
      skillId: 'some_id',
      skillName: 'some_name',
      skillIcon: 'some_icon',
    });

    assertEquals('some_id', receivedSkillId);
    assertEquals('some_name', receivedSkillName);
    assertEquals('some_icon', receivedSkillIcon);
  });

  test('HostReceivesShowToastMessage_Delete', async () => {
    let receivedSkillId = '';
    const delegate = createMockDelegate({
      onShowDeleteToast: (skillId: string) => {
        receivedSkillId = skillId;
        return Promise.resolve({actionClicked: false});
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    const toastClosedPromise =
        new Promise<{type?: string, skillId?: string}>(resolve => {
          onPostMessage = (message) => {
            if (message.type === SKILLS_TOAST_CLOSED_TYPE) {
              resolve(message as {type?: string, skillId?: string});
            }
          };
        });

    sendMockMessage({
      type: SKILLS_SHOW_TOAST,
      toastType: 'delete',
      skillId: 'some_deleted_id',
    });

    const message = await toastClosedPromise;
    assertEquals('some_deleted_id', receivedSkillId);
    assertEquals('some_deleted_id', message['skillId']);
  });

  test('HostReceivesShowToastMessage_Delete_Undo', async () => {
    let receivedSkillId = '';
    const delegate = createMockDelegate({
      onShowDeleteToast: (skillId: string) => {
        receivedSkillId = skillId;
        return Promise.resolve({actionClicked: true});
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    const undoPromise =
        new Promise<{type?: string, skillId?: string}>(resolve => {
          onPostMessage = (message) => {
            if (message.type === SKILLS_UNDO_TYPE) {
              resolve(message as {type?: string, skillId?: string});
            }
          };
        });

    sendMockMessage({
      type: SKILLS_SHOW_TOAST,
      toastType: 'delete',
      skillId: 'some_undone_id',
    });

    const message = await undoPromise;
    assertEquals('some_undone_id', receivedSkillId);
    assertEquals('some_undone_id', message['skillId']);
  });

  test('HostReceivesInvokeSkillMessage', () => {
    let receivedSkillId: string|null = null;
    let receivedSkillName: string|null = null;
    let receivedSkillIcon: string|null = null;
    const delegate = createMockDelegate({
      onInvokeSkill:
          (skillId: string, skillName: string, skillIcon: string) => {
            receivedSkillId = skillId;
            receivedSkillName = skillName;
            receivedSkillIcon = skillIcon;
          },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    sendMockMessage({
      type: SKILLS_INVOKE_SKILL,
      skillId: 'some_skill_id',
      skillName: 'some_name',
      skillIcon: 'some_icon',
    });

    assertEquals('some_skill_id', receivedSkillId);
    assertEquals('some_name', receivedSkillName);
    assertEquals('some_icon', receivedSkillIcon);
  });

  test('HostReceivesUrlChangedEvent', () => {
    const received = {url: null as URL | null};
    const delegate = createMockDelegate({
      onUrlChanged: (url: URL) => {
        received.url = url;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    // Trigger loadcommit with specific URL.
    triggerLoadCommit(`${getPrimarySkillsOrigin()}/chromeskills/yourSkills`);

    assertEquals(
        getRemoteUrlForChromePath('/yourSkills'), received.url?.href ?? '');
  });

  test('GetRemoteUrlForChromePath_IncludesLanguageCode', () => {
    loadTimeData.overrideValues({languageCode: 'ja'});
    const url = new URL(getRemoteUrlForChromePath('/yourSkills'));
    assertEquals('ja', url.searchParams.get('hl'));
  });

  test('GetRemoteUrlForChromePath_OmitHlWhenEmpty', () => {
    loadTimeData.overrideValues({languageCode: ''});
    const url = new URL(getRemoteUrlForChromePath('/yourSkills'));
    assertEquals(null, url.searchParams.get('hl'));
  });

  test('GetRemoteUrlForChromePath_OmitHlWhenNull', () => {
    loadTimeData.overrideValues({languageCode: null});
    const url = new URL(getRemoteUrlForChromePath('/yourSkills'));
    assertEquals(null, url.searchParams.get('hl'));
  });

  test('GetChromePathForRemoteUrl_ValidPath', () => {
    const url = new URL(getRemoteUrlForChromePath('/yourSkills'));
    assertEquals('/yourSkills', getChromePathForRemoteUrl(url));
  });

  test('GetChromePathForRemoteUrl_InvalidOriginDefaultsToBrowse', () => {
    const url = new URL('https://invalidorigin.com/chromeskills/yourSkills');
    assertEquals('/browse', getChromePathForRemoteUrl(url));
  });

  test('GetChromePathForRemoteUrl_InvalidPathDefaultsToBrowse', () => {
    const url = new URL(`${getPrimarySkillsOrigin()}/invalidpath/yourSkills`);
    assertEquals('/browse', getChromePathForRemoteUrl(url));
  });
  test('HandshakeLogsMetricsOnSuccess', () => {
    let handshakeCompleteCalled = false;
    const delegate = createMockDelegate({
      onHandshakeComplete: () => {
        handshakeCompleteCalled = true;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    // Trigger loadcommit to start handshake.
    const event = new CustomEvent('loadcommit');
    Object.defineProperty(event, 'isTopLevel', {value: true});
    Object.defineProperty(event, 'url', {value: getSkillsRemoteUrl()});
    webview.dispatchEvent(event);

    // Send matching ACK to simulate success.
    const messageEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(messageEvent);

    assertTrue(bridge.isConnected());
    assertTrue(handshakeCompleteCalled);

    // Verify histograms
    const handshakeMetric = recordedHistograms.find(
        h => h.name === getLoadingStageHistogramName(LoadingStage.HANDSHAKE));
    assertTrue(!!handshakeMetric);
    assertEquals('medium-time', handshakeMetric.type);
    assertTrue((handshakeMetric.value as number) >= 0);

    const resultMetric =
        recordedHistograms.find(h => h.name === HISTOGRAM_HANDSHAKE_RESULT);
    assertTrue(!!resultMetric);
    assertEquals('boolean', resultMetric.type);
    assertTrue(resultMetric.value as boolean);
  });

  test('HandshakeLogsMetricsOnTimeout', () => {
    const delegate = createMockDelegate();
    bridge = new SkillsWebviewBridge(webview, delegate);

    const mockTimer = new MockTimer();
    mockTimer.install();

    // Trigger loadcommit to start handshake.
    const event = new CustomEvent('loadcommit');
    Object.defineProperty(event, 'isTopLevel', {value: true});
    Object.defineProperty(event, 'url', {value: getSkillsRemoteUrl()});
    webview.dispatchEvent(event);

    // Fast-forward time to trigger handshake timeout.
    mockTimer.tick(HANDSHAKE_TIMEOUT_MS);

    assertFalse(bridge.isConnected());

    const resultMetric =
        recordedHistograms.find(h => h.name === HISTOGRAM_HANDSHAKE_RESULT);
    assertTrue(!!resultMetric);
    assertEquals('boolean', resultMetric.type);
    assertFalse(resultMetric.value as boolean);

    mockTimer.uninstall();
  });

  test('HostLogsGuestMetrics', () => {
    const delegate = createMockDelegate();
    bridge = new SkillsWebviewBridge(webview, delegate);

    // Trigger loadcommit to start handshake.
    const loadEvent = new CustomEvent('loadcommit');
    Object.defineProperty(loadEvent, 'isTopLevel', {value: true});
    Object.defineProperty(loadEvent, 'url', {value: getSkillsRemoteUrl()});
    webview.dispatchEvent(loadEvent);

    // Send mock ACK to complete handshake.
    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    // Send guest metric 'framework-load-time'
    const frameworkEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_METRIC,
        metricName: 'framework-load-time',
        valueMs: 123,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(frameworkEvent);

    // Send guest metric 'web-client-load-time'
    const webClientEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_METRIC,
        metricName: 'web-client-load-time',
        valueMs: 456,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(webClientEvent);

    // Send guest metric 'guest-data-fetch-time' (as float)
    const dataFetchEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_METRIC,
        metricName: 'guest-data-fetch-time',
        valueMs: 789.6,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(dataFetchEvent);

    // Send guest metric 'guest-data-save-time' (as float)
    const dataSaveEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_METRIC,
        metricName: 'guest-data-save-time',
        valueMs: 1011.2,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(dataSaveEvent);

    // Verify histograms
    const frameworkMetric = recordedHistograms.find(h => {
      return h.name ===
          getLoadingStageHistogramName(LoadingStage.GUEST_FRAMEWORK);
    });
    assertTrue(!!frameworkMetric);
    assertEquals(123, frameworkMetric.value);

    const webClientMetric = recordedHistograms.find(h => {
      return h.name ===
          getLoadingStageHistogramName(LoadingStage.GUEST_WEB_CLIENT);
    });
    assertTrue(!!webClientMetric);
    assertEquals(456, webClientMetric.value);

    const dataFetchMetric = recordedHistograms.find(
        h => h.name === 'Skills.Webview.LoadingStageDuration.GUEST_DATA_FETCH');
    assertTrue(!!dataFetchMetric);
    assertEquals(789, dataFetchMetric.value);

    const dataSaveMetric =
        recordedHistograms.find(h => h.name === 'Skills.Webview.WriteLatency');
    assertTrue(!!dataSaveMetric);
    assertEquals(1011, dataSaveMetric.value);
  });

  test('HostReceivesLogUmaEnumMessage', () => {
    const delegate = createMockDelegate();
    bridge = new SkillsWebviewBridge(webview, delegate);
    establishHandshake();

    assertTrue(bridge.isConnected());

    const creationActionEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_UMA_ENUM,
        histogramName: 'Skills.Dialog.Creation.Action',
        value: 1,
        enumSize: 5,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(creationActionEvent);

    const saveResultEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_UMA_ENUM,
        histogramName: 'Skills.Save.Result',
        value: 0,
        enumSize: 4,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    });
    window.dispatchEvent(saveResultEvent);

    const creationMetric = recordedHistograms.find(
        h => h.name === 'Skills.Dialog.Creation.Action');
    assertTrue(!!creationMetric);
    assertEquals(1, creationMetric.value);
    assertEquals('enumeration', creationMetric.type);

    const saveMetric =
        recordedHistograms.find(h => h.name === 'Skills.Save.Result');
    assertTrue(!!saveMetric);
    assertEquals(0, saveMetric.value);
    assertEquals('enumeration', saveMetric.type);

    // Test invalid payloads (out of bounds, non-integer, wrong prefix)
    const initialRecordedCount = recordedHistograms.length;

    // Out of bounds: value >= enumSize
    window.dispatchEvent(new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_UMA_ENUM,
        histogramName: 'Skills.Dialog.Creation.Action',
        value: 5,
        enumSize: 5,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    }));

    // Negative value
    window.dispatchEvent(new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_UMA_ENUM,
        histogramName: 'Skills.Dialog.Creation.Action',
        value: -1,
        enumSize: 5,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    }));

    // Non-Skills histogram prefix
    window.dispatchEvent(new MessageEvent('message', {
      data: {
        type: SKILLS_LOG_UMA_ENUM,
        histogramName: 'Omnibox.Action',
        value: 1,
        enumSize: 5,
      },
      origin: getPrimarySkillsOrigin(),
      source: window,
    }));

    // None of the invalid payloads should be recorded
    assertEquals(initialRecordedCount, recordedHistograms.length);
  });

  test('SkillsWebview_GetInitStartTime', () => {
    const webviewApp = new SkillsWebview();

    // Test with openStartTime
    const timeOrigin = performance.timeOrigin;
    const openStartTimeMs = timeOrigin + 5000;
    const params = new URLSearchParams(`?openStartTime=${openStartTimeMs}`);

    const startTime = webviewApp.getInitStartTimeForTesting(params);
    assertEquals(5000, startTime);

    // Test without openStartTime
    const paramsEmpty = new URLSearchParams('');
    const beforeEmpty = performance.now();
    const startTimeEmpty = webviewApp.getInitStartTimeForTesting(paramsEmpty);
    const afterEmpty = performance.now();
    assertTrue(startTimeEmpty >= beforeEmpty && startTimeEmpty <= afterEmpty);

    // A malformed value must fall back to "now" rather than yielding NaN,
    // which would otherwise be misreported as clock skew.
    const paramsMalformed = new URLSearchParams('?openStartTime=not-a-number');
    const beforeMalformed = performance.now();
    const startTimeMalformed =
        webviewApp.getInitStartTimeForTesting(paramsMalformed);
    const afterMalformed = performance.now();
    assertTrue(
        startTimeMalformed >= beforeMalformed &&
        startTimeMalformed <= afterMalformed);

    // Non-positive values (e.g. 0 or negative epoch) must also fall back to
    // "now" rather than calculating multi-decade durations.
    const paramsZero = new URLSearchParams('?openStartTime=0');
    const beforeZero = performance.now();
    const startTimeZero = webviewApp.getInitStartTimeForTesting(paramsZero);
    const afterZero = performance.now();
    assertTrue(startTimeZero >= beforeZero && startTimeZero <= afterZero);
  });

  test('SkillsWebview_HostLoadMetric', () => {
    const webviewApp = new SkillsWebview();
    webviewApp.beginInitMeasurementForTesting(
        new URLSearchParams(`?openStartTime=${performance.timeOrigin - 5000}`));

    const hostLoad =
        findHistogram(getLoadingStageHistogramName(LoadingStage.HOST_LOAD));
    assertTrue(!!hostLoad);
    assertEquals('long-time', hostLoad.type);
    assertTrue((hostLoad.value as number) >= 5000);

    // Omitted or future openStartTime must not emit HOST_LOAD.
    recordedHistograms = [];
    webviewApp.beginInitMeasurementForTesting(new URLSearchParams(''));
    webviewApp.beginInitMeasurementForTesting(new URLSearchParams(
        `?openStartTime=${performance.timeOrigin + 60000}`));
    assertFalse(
        !!findHistogram(getLoadingStageHistogramName(LoadingStage.HOST_LOAD)));
  });

  test('SkillsWebview_HostDataFetchMetric', async () => {
    webview.id = 'webview';
    document.body.appendChild(webview);
    const webviewApp = new SkillsWebview();
    try {
      Object.assign(webviewApp, {
        handler: {
          setPage: () => {},
          syncCookies: () => Promise.resolve({success: true}),
          getPendingEditorData: () => Promise.resolve({data: null}),
          getProvidedSkills: () => Promise.resolve({skills: []}),
        },
      });

      await webviewApp.init();

      const hostDataFetch = findHistogram(
          getLoadingStageHistogramName(LoadingStage.HOST_DATA_FETCH));
      assertTrue(!!hostDataFetch);
      assertEquals('long-time', hostDataFetch.type);

      // The refactor to recordStageDuration() must not migrate pre-existing
      // stages off medium-time, which would break their historical continuity.
      const cookieSync =
          findHistogram(getLoadingStageHistogramName(LoadingStage.COOKIE_SYNC));
      assertTrue(!!cookieSync);
      assertEquals('medium-time', cookieSync.type);
    } finally {
      (webviewApp as unknown as {
        bridge?: SkillsWebviewBridge,
      }).bridge?.destroy();
      webview.remove();
    }
  });

  test('SkillsWebview_HostDataFetchMetric_RecordsOnRejection', async () => {
    webview.id = 'webview';
    document.body.appendChild(webview);
    const webviewApp = new SkillsWebview();
    try {
      Object.assign(webviewApp, {
        handler: {
          setPage: () => {},
          syncCookies: () => Promise.resolve({success: true}),
          getPendingEditorData: () => Promise.resolve({data: null}),
          getProvidedSkills: () => Promise.reject(new Error('pipe closed')),
        },
      });

      let rejected = false;
      try {
        await webviewApp.init();
      } catch (e) {
        rejected = true;
      }
      assertTrue(rejected);

      // The `finally` must still report, so the histogram is not biased
      // towards fetches that happened to succeed quickly.
      const hostDataFetch = findHistogram(
          getLoadingStageHistogramName(LoadingStage.HOST_DATA_FETCH));
      assertTrue(!!hostDataFetch);
      assertEquals('long-time', hostDataFetch.type);
    } finally {
      (webviewApp as unknown as {
        bridge?: SkillsWebviewBridge,
      }).bridge?.destroy();
      webview.remove();
    }
  });

  test('HostReceivesOpenUrlMessage', () => {
    let openedUrl: string|null = null;
    let openedTarget: string|null = null;
    const originalOpen = window.open;
    window.open = (url?: string|URL, target?: string) => {
      openedUrl = url ? url.toString() : null;
      openedTarget = target || null;
      return null;
    };

    try {
      const delegate = createMockDelegate();
      bridge = new SkillsWebviewBridge(webview, delegate);

      // Trigger loadcommit to start handshake.
      const loadEvent = new CustomEvent('loadcommit');
      Object.defineProperty(loadEvent, 'isTopLevel', {value: true});
      Object.defineProperty(loadEvent, 'url', {value: getSkillsRemoteUrl()});
      webview.dispatchEvent(loadEvent);

      // Send mock ACK to complete handshake.
      const ackEvent = new MessageEvent('message', {
        data: {type: SKILLS_HANDSHAKE_ACK},
        origin: getPrimarySkillsOrigin(),
        source: window,
      });
      window.dispatchEvent(ackEvent);

      assertTrue(bridge.isConnected());

      // Send open-url message via mock MessageEvent to match origin.
      const openUrlEvent = new MessageEvent('message', {
        data: {
          type: SKILLS_OPEN_URL,
          url: 'https://example.com/foo',
        },
        origin: getPrimarySkillsOrigin(),
        source: window,
      });
      window.dispatchEvent(openUrlEvent);

      assertEquals('https://example.com/foo', openedUrl);
      assertEquals('_blank', openedTarget);
    } finally {
      window.open = originalOpen;
    }
  });

  test('HostReceivesSendPromptMessage', () => {
    let receivedPrompt: string|null = null;
    let receivedNewConversation: boolean|null = null;
    const delegate = createMockDelegate({
      onSendPrompt: (prompt: string, newConversation: boolean) => {
        receivedPrompt = prompt;
        receivedNewConversation = newConversation;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    // Trigger loadcommit to start handshake.
    const loadEvent = new CustomEvent('loadcommit');
    Object.defineProperty(loadEvent, 'isTopLevel', {value: true});
    Object.defineProperty(loadEvent, 'url', {value: getSkillsRemoteUrl()});
    webview.dispatchEvent(loadEvent);

    // Send mock ACK to complete handshake.
    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    // Send send-prompt message via mock MessageEvent to match origin.
    const promptEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_SEND_PROMPT,
        prompt: 'test prompt content',
      },
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(promptEvent);

    assertEquals('test prompt content', receivedPrompt);
    assertFalse(receivedNewConversation!);

    // Send send-prompt message with newConversation set to true.
    const newConvEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_SEND_PROMPT,
        prompt: 'Create a skill',
        newConversation: true,
      },
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(newConvEvent);

    assertEquals('Create a skill', receivedPrompt);
    assertTrue(receivedNewConversation!);
  });

  test('HostReceivesOpenFullPageEditorMessage', () => {
    let receivedData: PendingEditorData = {
      name: '',
      description: '',
      instructions: '',
      icon: '',
      url: '',
    };
    const delegate = createMockDelegate({
      onCloseDialogAndOpenEditor: (data: PendingEditorData) => {
        receivedData = data;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    // Send open-full-page-editor message.
    sendMockMessage({
      type: SKILLS_OPEN_FULL_PAGE_EDITOR,
      url: '/chromeskills/yourSkills',
      skillName: 'test name',
      skillDescription: 'test description',
      skillInstructions: 'test instructions',
      skillIcon: 'test icon',
    });

    assertEquals('test name', receivedData.name);
    assertEquals('test description', receivedData.description);
    assertEquals('test instructions', receivedData.instructions);
    assertEquals('test icon', receivedData.icon);
    assertEquals(getRemoteUrlForChromePath('/yourSkills'), receivedData.url);
  });

  test('SendSkillDialogInfo', async () => {
    const delegate = createMockDelegate();
    bridge = new SkillsWebviewBridge(webview, delegate);

    establishHandshake();

    interface DialogInfoMessage {
      type?: string;
      skillName?: string;
      skillDescription?: string;
      skillInstructions?: string;
      skillIcon?: string;
    }

    const infoPromise = new Promise<DialogInfoMessage>(resolve => {
      onPostMessage = (message) => {
        if (message.type === SKILLS_DIALOG_INFO_TYPE) {
          resolve(message as unknown as DialogInfoMessage);
        }
      };
    });

    bridge.sendSkillDialogInfo({
      skillName: 'test name',
      skillDescription: 'test description',
      skillInstructions: 'test instructions',
      skillIcon: 'test icon',
    });

    const msg = await infoPromise;
    assertEquals('test name', msg.skillName);
    assertEquals('test description', msg.skillDescription);
    assertEquals('test instructions', msg.skillInstructions);
    assertEquals('test icon', msg.skillIcon);
  });

  test('HostReceivesGetProvidedSkillMessage', () => {
    let requestedSkillId: string|null = null;
    const delegate = createMockDelegate({
      onGetProvidedSkill: (skillId: string) => {
        requestedSkillId = skillId;
      },
    });
    bridge = new SkillsWebviewBridge(webview, delegate);

    triggerLoadCommit();

    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    const getSkillEvent = new MessageEvent('message', {
      data: {
        type: SKILLS_GET_PROVIDED_SKILL,
        skillId: 'enterprise-skill-123',
      },
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(getSkillEvent);

    assertEquals('enterprise-skill-123', requestedSkillId);
  });

  test('HostSendsProvidedSkills', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    triggerLoadCommit();

    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    bridge.sendProvidedSkills([MOCK_ENTERPRISE_SKILL]);

    const sentMessage = postedMessages.find(
        msg => msg.type === SKILLS_SEND_PROVIDED_SKILLS_TYPE);
    assertTrue(!!sentMessage);
  });

  test('HostSendsProvidedSkillInfo', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    triggerLoadCommit();

    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    bridge.sendProvidedSkillInfo(MOCK_ENTERPRISE_SKILL);

    const sentMessage = postedMessages.find(
        msg => msg.type === SKILLS_PROVIDED_SKILL_INFO_TYPE);
    assertTrue(!!sentMessage);
  });

  test('HostSendsSkillsUpdated', () => {
    bridge = new SkillsWebviewBridge(webview, createMockDelegate());
    triggerLoadCommit();

    const ackEvent = new MessageEvent('message', {
      data: {type: SKILLS_HANDSHAKE_ACK},
      origin: new URL(getSkillsRemoteUrl()).origin,
      source: window,
    });
    window.dispatchEvent(ackEvent);

    assertTrue(bridge.isConnected());

    bridge.sendSkillsUpdated();

    const sentMessage =
        postedMessages.find(msg => msg.type === SKILLS_UPDATED_TYPE);
    assertTrue(!!sentMessage);
  });
});
