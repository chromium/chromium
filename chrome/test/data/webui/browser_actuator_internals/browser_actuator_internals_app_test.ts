// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://browser-actuator-internals/app.js';

import type {BrowserActuatorInternalsAppElement} from 'chrome://browser-actuator-internals/app.js';
import type {BrowserActuatorInternalsPageRemote, ClientSessionStartSummary, RecordedEvent, SessionSummary} from 'chrome://browser-actuator-internals/browser_actuator_internals.mojom-webui.js';
import {browserProxyFactory, ClientSessionStartStatus, DownstreamDeliveryStatus, MessageDirection, TaskIngressExecutionMode} from 'chrome://browser-actuator-internals/browser_actuator_internals.mojom-webui.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrInputElement} from 'chrome://resources/cr_elements/cr_input/cr_input.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {
  assertDeepEquals,
  assertEquals,
  assertFalse,
  assertTrue,
} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestBrowserActuatorInternalsUiHandler} from './test_browser_actuator_internals_ui_handler.js';

function makeEvent(overrides: Partial<RecordedEvent> = {}): RecordedEvent {
  return {
    timestamp: new Date('2026-09-22T01:00:00.000Z'),
    direction: MessageDirection.kDownstream,
    payloadTypes: ['payload.TypeA'],
    message: '{}',
    messageTruncated: false,
    httpResponseCode: 0,
    downstreamStatus: DownstreamDeliveryStatus.kUnknown,
    ...overrides,
  };
}

function makeClientStart(
  overrides: Partial<ClientSessionStartSummary> = {},
): ClientSessionStartSummary {
  return {
    sessionId: 'start-1',
    status: ClientSessionStartStatus.kPending,
    httpResponseCode: 0,
    createdWallTime: new Date('2026-09-22T01:00:00.000Z'),
    completedWallTime: null,
    events: [makeEvent({direction: MessageDirection.kUpstream})],
    ...overrides,
  };
}

function makeSession(overrides: Partial<SessionSummary> = {}): SessionSummary {
  return {
    sessionId: 'session-1',
    startWallTime: new Date('2026-09-22T01:00:00.000Z'),
    endWallTime: null,
    totalDownstreamMessages: 1,
    totalUpstreamMessages: 0,
    totalEvents: 1,
    events: [makeEvent()],
    ...overrides,
  };
}

suite('BrowserActuatorInternalsAppTest', () => {
  let app: BrowserActuatorInternalsAppElement;
  let handler: TestBrowserActuatorInternalsUiHandler;
  let pageRemote: BrowserActuatorInternalsPageRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({actorTaskUiSupported: true});
    handler = new TestBrowserActuatorInternalsUiHandler();
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    pageRemote = remote;
    browserProxyFactory.setInstance(instance);
  });

  async function render(
    sessions: SessionSummary[] = [],
    starts: ClientSessionStartSummary[] = [],
  ): Promise<BrowserActuatorInternalsAppElement> {
    handler.setSessions(sessions);
    handler.setClientSessionStarts(starts);
    app = document.createElement('browser-actuator-internals-app');
    document.body.appendChild(app);
    await Promise.all([
      handler.whenCalled('getSessionHistory'),
      handler.whenCalled('getClientSessionStarts'),
      handler.whenCalled('getTaskIngressState'),
    ]);
    await microtasksFinished();
    return app;
  }

  function getText(parent: Element | ShadowRoot, selector: string): string {
    const element = parent.querySelector<HTMLElement>(selector);
    assertTrue(!!element, `Missing element: ${selector}`);
    return element.textContent.trim().replace(/\s+/g, ' ');
  }

  test('LoadsOnceAndRendersCards', async () => {
    await render([
      makeSession({
        sessionId: 'session-act',
        totalDownstreamMessages: 10,
        totalUpstreamMessages: 5,
      }),
      makeSession({
        sessionId: 'session-cls',
        endWallTime: new Date('2026-09-22T02:00:00.000Z'),
        totalDownstreamMessages: 20,
        totalUpstreamMessages: 15,
        events: [],
      }),
    ]);

    assertEquals(1, handler.getCallCount('getSessionHistory'));
    const cards = app.shadowRoot.querySelectorAll('.session-card');
    assertEquals(2, cards.length);

    // Active session
    const card1 = cards[0]!;
    assertTrue(getText(card1, '.session-id').includes('session-act'));
    assertEquals('Active', getText(card1, '.badge'));
    assertTrue(card1.querySelector('.badge')!.classList.contains('active'));
    assertEquals('10', getText(card1, '.downstream-count'));
    assertEquals('5', getText(card1, '.upstream-count'));
    assertEquals(null, card1.querySelector('.end-time'));
    assertTrue(getText(card1, '.stat-grid').includes('—'));

    // Closed session (with empty events)
    const card2 = cards[1]!;
    assertTrue(getText(card2, '.session-id').includes('session-cls'));
    assertEquals('Closed', getText(card2, '.badge'));
    assertTrue(card2.querySelector('.badge')!.classList.contains('closed'));
    assertEquals('20', getText(card2, '.downstream-count'));
    assertEquals('15', getText(card2, '.upstream-count'));
    assertEquals('2026-09-22T02:00:00.000Z', getText(card2, '.end-time'));
    assertEquals(null, card2.querySelector('details.events'));
  });

  test('EventsDetailsAndRows', async () => {
    const events = [
      makeEvent({
        direction: MessageDirection.kDownstream,
        payloadTypes: ['TypeA'],
      }),
      makeEvent({
        direction: MessageDirection.kUpstream,
        payloadTypes: ['TypeB', 'TypeC'],
      }),
      makeEvent({
        direction: MessageDirection.kDownstream,
        downstreamStatus: DownstreamDeliveryStatus.kSuccess,
        payloadTypes: ['TypeD'],
      }),
      makeEvent({
        direction: MessageDirection.kDownstream,
        downstreamStatus: DownstreamDeliveryStatus.kFailure,
        payloadTypes: ['TypeE'],
      }),
      makeEvent({
        direction: MessageDirection.kUpstream,
        httpResponseCode: 200,
        payloadTypes: ['TypeF'],
      }),
      makeEvent({
        direction: MessageDirection.kUpstream,
        httpResponseCode: -1,
        payloadTypes: ['TypeG'],
      }),
    ];
    await render([makeSession({events, totalEvents: 6})]);

    const card = app.shadowRoot.querySelector('.session-card')!;
    const details = card.querySelector<HTMLDetailsElement>('details.events')!;
    assertFalse(details.open);

    const rows = card.querySelectorAll('.event-row');
    assertEquals(6, rows.length);
    assertEquals('Downstream', getText(rows[0]!, '.event-direction'));
    assertEquals('TypeA', getText(rows[0]!, '.event-payload-types'));
    assertEquals('Unknown', getText(rows[0]!, '.event-status'));
    assertEquals('Upstream', getText(rows[1]!, '.event-direction'));
    assertEquals('TypeB, TypeC', getText(rows[1]!, '.event-payload-types'));
    assertEquals('Pending/Unknown', getText(rows[1]!, '.event-status'));
    assertEquals('Downstream', getText(rows[2]!, '.event-direction'));
    assertEquals('TypeD', getText(rows[2]!, '.event-payload-types'));
    assertEquals('Success', getText(rows[2]!, '.event-status'));
    assertEquals('Downstream', getText(rows[3]!, '.event-direction'));
    assertEquals('TypeE', getText(rows[3]!, '.event-payload-types'));
    assertEquals('Failure', getText(rows[3]!, '.event-status'));
    assertEquals('Upstream', getText(rows[4]!, '.event-direction'));
    assertEquals('TypeF', getText(rows[4]!, '.event-payload-types'));
    assertEquals('HTTP 200', getText(rows[4]!, '.event-status'));
    assertEquals('Upstream', getText(rows[5]!, '.event-direction'));
    assertEquals('TypeG', getText(rows[5]!, '.event-payload-types'));
    assertEquals('Error (-1)', getText(rows[5]!, '.event-status'));

    const content = app.shadowRoot.textContent || '';
    assertFalse(content.includes('↓'));
    assertFalse(content.includes('↑'));
  });

  test('EventsSummaryCappedAndUncapped', async () => {
    await render([
      makeSession({totalEvents: 100}),
      makeSession({totalEvents: 1}),
    ]);

    const summaries =
      app.shadowRoot.querySelectorAll<HTMLElement>('.events-summary');
    assertEquals(2, summaries.length);
    assertEquals('Events (showing 1 of 100)', summaries[0]!.textContent.trim());
    assertEquals('Events (1)', summaries[1]!.textContent.trim());
  });

  test('MessageTextRendersAsLiteralText', async () => {
    await render([makeSession({events: [makeEvent({message: '<b>x</b>'})]})]);

    const card = app.shadowRoot.querySelector('.session-card')!;
    assertEquals('<b>x</b>', getText(card, '.message-text'));
    assertEquals(0, card.querySelectorAll('b').length);
  });

  test('MessageTruncationAndCollapsiblePreview', async () => {
    const longMsg = 'A'.repeat(81);
    const shortMsg = 'B'.repeat(80);
    const events = [
      makeEvent({message: longMsg, messageTruncated: true}),
      makeEvent({message: longMsg, messageTruncated: false}),
      makeEvent({message: shortMsg, messageTruncated: true}),
    ];
    await render([makeSession({events, totalEvents: 3})]);

    const rows = app.shadowRoot.querySelectorAll('.event-row');
    assertEquals(3, rows.length);

    // 1. Long truncated (81 chars): collapsible, "(truncated at 8 KB)", and
    // note
    const row0 = rows[0]!;
    const details0 = row0.querySelector<HTMLDetailsElement>(
      'details.message-details',
    )!;
    assertFalse(details0.open);
    assertEquals(longMsg.slice(0, 80) + '...', getText(row0, '.message-text'));
    assertEquals('(truncated at 8 KB)', getText(row0, '.truncated-marker'));
    assertEquals(longMsg, getText(row0, '.message-full'));
    assertTrue(getText(row0, '.truncated-note').includes('at 8 KB'));

    // 2. Long non-truncated (81 chars): collapsible preview, no marker or note
    const row1 = rows[1]!;
    const details1 = row1.querySelector<HTMLDetailsElement>(
      'details.message-details',
    )!;
    assertFalse(details1.open);
    assertEquals(longMsg.slice(0, 80) + '...', getText(row1, '.message-text'));
    assertEquals(null, row1.querySelector('.truncated-marker'));
    assertEquals(longMsg, getText(row1, '.message-full'));
    assertEquals(null, row1.querySelector('.truncated-note'));

    // 3. Short truncated (80 chars): not collapsible, inline marker, no note
    const row2 = rows[2]!;
    assertEquals(null, row2.querySelector('details.message-details'));
    assertEquals(shortMsg, getText(row2, '.message-text'));
    assertEquals('(truncated at 8 KB)', getText(row2, '.truncated-marker'));
    assertEquals(null, row2.querySelector('.truncated-note'));
  });

  test('EmptyStateAndNoLegacyConnection', async () => {
    await render([]);

    assertEquals(
      'No sessions recorded yet. A session is recorded from the moment it ' +
        'is created, which is usually its first FCM wake-up message.',
      getText(app.shadowRoot, '#empty-state'),
    );
    assertEquals(
      'Total Sessions: 0',
      getText(app.shadowRoot, '.session-count'),
    );
    assertEquals(0, app.shadowRoot.querySelectorAll('.session-card').length);

    const exportBtn =
      app.shadowRoot.querySelector<CrButtonElement>('#export-btn')!;
    const copyBtn = app.shadowRoot.querySelector<CrButtonElement>('#copy-btn')!;
    assertTrue(exportBtn.disabled);
    assertTrue(copyBtn.disabled);

    const content = app.shadowRoot.textContent || '';
    assertFalse(content.includes('Disconnected'));
    assertFalse(content.includes('Downstream Transport Connection'));
    assertEquals(null, app.shadowRoot.querySelector('.badge.disconnected'));
  });

  test('ExportAndCopyJsonButtons', async () => {
    const expectedJson = '{"sessions":[{"session_id":"session-1"}]}';
    handler.setExportedJson(expectedJson);
    await render([makeSession()]);

    const exportBtn =
      app.shadowRoot.querySelector<CrButtonElement>('#export-btn')!;
    const copyBtn = app.shadowRoot.querySelector<CrButtonElement>('#copy-btn')!;
    assertFalse(exportBtn.disabled);
    assertFalse(copyBtn.disabled);

    let downloadedFilename = '';
    let downloadedHref = '';
    const origClick = HTMLAnchorElement.prototype.click;
    HTMLAnchorElement.prototype.click = function () {
      downloadedFilename = this.download;
      downloadedHref = this.href;
    };

    try {
      exportBtn.click();
      const exportedIds = await handler.whenCalled('exportSessionHistory');
      await microtasksFinished();

      assertDeepEquals(['session-1'], exportedIds);
      assertTrue(downloadedFilename.startsWith('browser-actuator-sessions-'));
      assertTrue(downloadedFilename.endsWith('.json'));
      assertTrue(downloadedHref.startsWith('blob:'));
    } finally {
      HTMLAnchorElement.prototype.click = origClick;
    }

    handler.resetResolver('exportSessionHistory');
    const copyToast = app.$.copyToast;
    assertFalse(copyToast.open);

    let copiedText = '';
    const origWriteText = navigator.clipboard.writeText;
    navigator.clipboard.writeText = (text: string) => {
      copiedText = text;
      return Promise.resolve();
    };

    try {
      copyBtn.click();
      const copiedIds = await handler.whenCalled('exportSessionHistory');
      await microtasksFinished();

      assertDeepEquals(['session-1'], copiedIds);
      assertEquals(expectedJson, copiedText);
      assertTrue(copyToast.open);
    } finally {
      navigator.clipboard.writeText = origWriteText;
    }
  });

  test('ExportAndCopyNoOpWhenExportReturnsEmptyJson', async () => {
    handler.setExportedJson('');
    await render([makeSession()]);

    const exportBtn =
      app.shadowRoot.querySelector<CrButtonElement>('#export-btn')!;
    const copyBtn = app.shadowRoot.querySelector<CrButtonElement>('#copy-btn')!;
    const copyToast = app.$.copyToast;

    let downloadClicked = false;
    const origClick = HTMLAnchorElement.prototype.click;
    HTMLAnchorElement.prototype.click = () => {
      downloadClicked = true;
    };
    try {
      exportBtn.click();
      await handler.whenCalled('exportSessionHistory');
      await microtasksFinished();
      assertFalse(downloadClicked);
    } finally {
      HTMLAnchorElement.prototype.click = origClick;
    }

    handler.resetResolver('exportSessionHistory');
    let clipboardCalled = false;
    const origWriteText = navigator.clipboard.writeText;
    navigator.clipboard.writeText = () => {
      clipboardCalled = true;
      return Promise.resolve();
    };
    try {
      copyBtn.click();
      await handler.whenCalled('exportSessionHistory');
      await microtasksFinished();
      assertFalse(clipboardCalled);
      assertFalse(copyToast.open);
    } finally {
      navigator.clipboard.writeText = origWriteText;
    }
  });

  test('ActorTaskUiButtons', async () => {
    await render();

    app.shadowRoot
      .querySelector<HTMLButtonElement>('#show-actor-task-ui-btn')!
      .click();
    await handler.whenCalled('showActorTaskUi');

    app.shadowRoot
      .querySelector<HTMLButtonElement>('#hide-actor-task-ui-btn')!
      .click();
    await handler.whenCalled('hideActorTaskUi');
  });

  test('ActorTaskUiButtonsHiddenWhenDisabled', async () => {
    loadTimeData.overrideValues({actorTaskUiSupported: false});
    await render();

    assertFalse(!!app.shadowRoot.querySelector('#show-actor-task-ui-btn'));
    assertFalse(!!app.shadowRoot.querySelector('#hide-actor-task-ui-btn'));
  });

  test('TaskIngressUnavailableHidesForm', async () => {
    handler.setTaskIngressState(null);
    await render();

    const badge = app.shadowRoot.querySelector('#task-ingress-status-badge')!;
    assertEquals('Unavailable', badge.textContent.trim());
    assertTrue(badge.classList.contains('unavailable'));
    assertEquals(
        'Task ingress is unavailable for this profile.',
        getText(app.shadowRoot, '#task-ingress-unavailable'),
    );
    assertEquals(null, app.shadowRoot.querySelector('#task-ingress-form'));
    assertEquals(null, app.shadowRoot.querySelector('#start-task-btn'));
    assertEquals(null, app.shadowRoot.querySelector('#cancel-task-btn'));
    assertEquals(null, app.shadowRoot.querySelector('#task-ingress-worklog'));
  });

  test('InvalidChangePasswordUrlDoesNotCallStartTaskIngress', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    const urlInput = app.shadowRoot.querySelector<CrInputElement>(
        '#change-password-url-input',
        )!;
    const domainInput =
        app.shadowRoot.querySelector<CrInputElement>('#domain-input')!;
    const startBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#start-task-btn')!;

    domainInput.inputElement.value = 'example.com';
    domainInput.inputElement.dispatchEvent(new Event('input'));
    await microtasksFinished();

    const invalidCases = [
      {
        url: '',
        expectedError: 'Change password URL must be a valid HTTPS URL.',
      },
      {
        url: 'example.com/change',
        expectedError: 'Change password URL must be a valid HTTPS URL.',
      },
      {
        url: 'http://example.com/change',
        expectedError: 'Change password URL must be a valid HTTPS URL.',
      },
      {
        url: 'https://user:pass@example.com/change',
        expectedError:
            'Change password URL must not contain embedded credentials.',
      },
      {
        url: 'https://user@example.com/change',
        expectedError:
            'Change password URL must not contain embedded credentials.',
      },
    ];
    for (const {url, expectedError} of invalidCases) {
      urlInput.inputElement.value = url;
      urlInput.inputElement.dispatchEvent(new Event('input'));
      await microtasksFinished();

      startBtn.click();
      await microtasksFinished();

      assertEquals(0, handler.getCallCount('startTaskIngress'));
      assertFalse(startBtn.disabled);
      assertEquals(
          expectedError,
          getText(app.shadowRoot, '#task-ingress-error'),
      );
      assertEquals(1, handler.getCallCount('getSessionHistory'));
    }
  });

  test('TaskIngressFormSubmitsPayloadAndShowsLaunchErrors', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    const badge = app.shadowRoot.querySelector('#task-ingress-status-badge')!;
    assertEquals('Idle', badge.textContent.trim());
    assertTrue(badge.classList.contains('idle'));
    const startBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#start-task-btn')!;
    const cancelBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#cancel-task-btn')!;
    assertFalse(startBtn.disabled);
    assertTrue(cancelBtn.disabled);

    const useCaseSelect =
        app.shadowRoot.querySelector<HTMLSelectElement>('#use-case-select')!;
    const executionModeSelect = app.shadowRoot.querySelector<HTMLSelectElement>(
        '#execution-mode-select',
        )!;
    const urlInput = app.shadowRoot.querySelector<CrInputElement>(
        '#change-password-url-input',
        )!;
    const domainInput =
        app.shadowRoot.querySelector<CrInputElement>('#domain-input')!;

    assertEquals('autoPasswordChange', useCaseSelect.value);
    assertEquals(
        String(TaskIngressExecutionMode.kUnspecified),
        executionModeSelect.value,
    );

    // Validation error returned by StartTaskIngress is surfaced in the banner
    // without firing a redundant GetSessionHistory() call.
    urlInput.inputElement.value = 'https://example.com/change-password';
    urlInput.inputElement.dispatchEvent(new Event('input'));
    await microtasksFinished();

    handler.setStartTaskIngressError('Domain must not be empty.');
    startBtn.click();
    await handler.whenCalled('startTaskIngress');
    await microtasksFinished();

    assertEquals(
        'Domain must not be empty.',
        getText(app.shadowRoot, '#task-ingress-error'),
    );
    assertFalse(startBtn.disabled);
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    // Successful submission clears error banner and sends trimmed form values
    // without firing a redundant GetSessionHistory() call.
    handler.resetResolver('startTaskIngress');
    handler.setStartTaskIngressError(null);

    urlInput.inputElement.value = '  https://example.com/change-password  ';
    urlInput.inputElement.dispatchEvent(new Event('input'));
    domainInput.inputElement.value = '  example.com  ';
    domainInput.inputElement.dispatchEvent(new Event('input'));
    executionModeSelect.value = String(TaskIngressExecutionMode.kHeadless);
    executionModeSelect.dispatchEvent(new Event('change'));
    await microtasksFinished();

    startBtn.click();
    const request = await handler.whenCalled('startTaskIngress');
    await microtasksFinished();

    assertDeepEquals(
        {
          params: {
            autoPasswordChange: {
              changePasswordUrl: 'https://example.com/change-password',
              domain: 'example.com',
            },
          },
          executionMode: TaskIngressExecutionMode.kHeadless,
        },
        request,
    );
    assertEquals(null, app.shadowRoot.querySelector('#task-ingress-error'));
    assertEquals(1, handler.getCallCount('getSessionHistory'));
  });

  test('TaskIngressLiveUpdatesWorklogCancelAndAutoRefresh', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render([makeSession({sessionId: 'session-1'})]);
    assertEquals(1, app.shadowRoot.querySelectorAll('.session-card').length);
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    const startBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#start-task-btn')!;
    const cancelBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#cancel-task-btn')!;

    // Push starting update and verify sessions auto-refresh + buttons toggle.
    handler.resetResolver('getSessionHistory');
    handler.setSessions([
      makeSession({sessionId: 'session-2'}),
      makeSession({sessionId: 'session-1'}),
    ]);
    pageRemote.onTaskIngressStatusChanged({
      state: {starting: {}},
      worklogSteps: ['Connecting to browser session'],
    });
    await pageRemote.$.flushForTesting();
    await handler.whenCalled('getSessionHistory');
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    assertEquals(
        'Starting',
        getText(app.shadowRoot, '#task-ingress-status-badge'),
    );
    assertTrue(startBtn.disabled);
    assertFalse(cancelBtn.disabled);
    assertEquals(2, app.shadowRoot.querySelectorAll('.session-card').length);

    let worklogItems = app.shadowRoot.querySelectorAll(
        '#task-ingress-worklog li',
    );
    assertEquals(1, worklogItems.length);
    assertEquals(
        'Connecting to browser session',
        worklogItems[0]!.textContent.trim(),
    );

    // Push running with HTML-like step text and verify plain-text escaping.
    handler.resetResolver('getSessionHistory');
    pageRemote.onTaskIngressStatusChanged({
      state: {running: {}},
      worklogSteps: ['Connecting to browser session', '<b>Injected</b>'],
    });
    await pageRemote.$.flushForTesting();
    await handler.whenCalled('getSessionHistory');
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    // Same-state worklog step push (running -> running) must NOT trigger an
    // extra GetSessionHistory() call.
    pageRemote.onTaskIngressStatusChanged({
      state: {running: {}},
      worklogSteps: [
        'Connecting to browser session',
        '<b>Injected</b>',
        'Submitting form',
      ],
    });
    await pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    assertEquals(
        'Running',
        getText(app.shadowRoot, '#task-ingress-status-badge'),
    );
    assertTrue(startBtn.disabled);
    assertFalse(cancelBtn.disabled);
    worklogItems = app.shadowRoot.querySelectorAll('#task-ingress-worklog li');
    assertEquals(3, worklogItems.length);
    assertEquals('<b>Injected</b>', worklogItems[1]!.textContent.trim());
    assertEquals(
        0,
        app.shadowRoot.querySelectorAll('#task-ingress-worklog b').length,
    );

    // Click Cancel Task while running; cancel itself does not fire a redundant
    // GetSessionHistory() call.
    cancelBtn.click();
    await handler.whenCalled('cancelTaskIngress');
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    // Push terminal failed status with diagnostic error banner.
    handler.resetResolver('getSessionHistory');
    pageRemote.onTaskIngressStatusChanged({
      state: {failed: 'Navigation timed out'},
      worklogSteps: ['Connecting to browser session', 'Task failed'],
    });
    await pageRemote.$.flushForTesting();
    await handler.whenCalled('getSessionHistory');
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    assertEquals(
        'Failed',
        getText(app.shadowRoot, '#task-ingress-status-badge'),
    );
    assertFalse(startBtn.disabled);
    assertTrue(cancelBtn.disabled);
    assertEquals(
        'Navigation timed out',
        getText(app.shadowRoot, '#task-ingress-error'),
    );

    // Verify Succeeded and Cancelled status labels.
    pageRemote.onTaskIngressStatusChanged({
      state: {succeeded: {}},
      worklogSteps: ['Done'],
    });
    await pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        'Succeeded',
        getText(app.shadowRoot, '#task-ingress-status-badge'),
    );
    assertEquals(null, app.shadowRoot.querySelector('#task-ingress-error'));
    assertEquals(2, handler.getCallCount('getSessionHistory'));

    pageRemote.onTaskIngressStatusChanged({
      state: {cancelled: {}},
      worklogSteps: ['Cancelled by user'],
    });
    await pageRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        'Cancelled',
        getText(app.shadowRoot, '#task-ingress-status-badge'),
    );
    assertEquals(3, handler.getCallCount('getSessionHistory'));
  });

  test('FailedErrorMessageRendersAsPlainText', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render();

    const untrustedError = '<img src=x onerror="window.__xss=1"><b>boom</b>';
    pageRemote.onTaskIngressStatusChanged({
      state: {failed: untrustedError},
      worklogSteps: ['Step before failure'],
    });
    await pageRemote.$.flushForTesting();
    await microtasksFinished();

    const errorEl = app.shadowRoot.querySelector<HTMLElement>(
        '#task-ingress-error',
        )!;
    assertTrue(!!errorEl);
    assertEquals(untrustedError, errorEl.textContent.trim());
    assertEquals(0, errorEl.children.length);
    assertEquals(undefined, (window as unknown as {__xss?: number}).__xss);
  });

  test('StatusPushDuringInitialLoadNotOverwrittenBySnapshot', async () => {
    const stateResolver = handler.deferTaskIngressState();
    app = document.createElement('browser-actuator-internals-app');
    document.body.appendChild(app);
    await Promise.all([
      handler.whenCalled('getSessionHistory'),
      handler.whenCalled('getTaskIngressState'),
    ]);
    await microtasksFinished();

    assertEquals(
        'Loading task ingress availability...',
        getText(app.shadowRoot, '#task-ingress-loading'),
    );
    assertEquals(
        null,
        app.shadowRoot.querySelector('#task-ingress-status-badge'),
    );

    handler.resetResolver('getSessionHistory');
    pageRemote.onTaskIngressStatusChanged({
      state: {running: {}},
      worklogSteps: ['Live running step'],
    });
    await pageRemote.$.flushForTesting();
    await handler.whenCalled('getSessionHistory');
    await microtasksFinished();

    stateResolver.resolve({
      status: {
        state: {idle: {}},
        worklogSteps: [],
      },
    });
    await microtasksFinished();

    assertEquals(null, app.shadowRoot.querySelector('#task-ingress-loading'));
    const badge = app.shadowRoot.querySelector('#task-ingress-status-badge')!;
    assertEquals('Running', badge.textContent.trim());
    assertTrue(badge.classList.contains('running'));
    const worklogItems = app.shadowRoot.querySelectorAll(
        '#task-ingress-worklog li',
    );
    assertEquals(1, worklogItems.length);
    assertEquals('Live running step', worklogItems[0]!.textContent.trim());
    const startBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#start-task-btn')!;
    const cancelBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#cancel-task-btn')!;
    assertTrue(startBtn.disabled);
    assertFalse(cancelBtn.disabled);
  });

  test('RefreshSessionsButtonReloadsSessions', async () => {
    await render([]);
    assertEquals(0, app.shadowRoot.querySelectorAll('.session-card').length);

    handler.resetResolver('getSessionHistory');
    handler.setSessions([makeSession({sessionId: 'session-refreshed'})]);
    const refreshBtn =
        app.shadowRoot.querySelector<CrButtonElement>('#refresh-btn')!;
    refreshBtn.click();
    await handler.whenCalled('getSessionHistory');
    await microtasksFinished();

    const cards = app.shadowRoot.querySelectorAll('.session-card');
    assertEquals(1, cards.length);
    assertTrue(getText(cards[0]!, '.session-id').includes('session-refreshed'));
  });

  test('DisconnectRemovesStatusListener', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render([]);
    assertEquals(1, handler.getCallCount('getSessionHistory'));

    app.remove();
    pageRemote.onTaskIngressStatusChanged({
      state: {running: {}},
      worklogSteps: ['After disconnect'],
    });
    await pageRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('getSessionHistory'));
    assertEquals(1, handler.getCallCount('getClientSessionStarts'));
  });

  test('RendersEmptyClientSessionStartsState', async () => {
    await render([], []);
    assertEquals(
        'Client-Initiated Starts (0)',
        getText(app.shadowRoot, '.client-starts-title'),
    );
    assertTrue(!!app.shadowRoot.querySelector('#client-starts-empty-state'));
    assertEquals(
        0,
        app.shadowRoot.querySelectorAll('.client-start-card').length,
    );
    assertEquals(
        'Session History (0)',
        getText(app.shadowRoot, '.sessions-title'),
    );
  });

  test('RendersClientSessionStartsCards', async () => {
    await render([], [
      makeClientStart({
        sessionId: 'start-pend',
        status: ClientSessionStartStatus.kPending,
        httpResponseCode: 0,
        completedWallTime: null,
        events: [makeEvent({
          direction: MessageDirection.kUpstream,
          payloadTypes: ['TaskIngress'],
          message: '{"client_sequence_number":"1"}',
        })],
      }),
      makeClientStart({
        sessionId: 'start-grad',
        status: ClientSessionStartStatus.kGraduated,
        httpResponseCode: 200,
        completedWallTime: new Date('2026-09-22T01:00:05.000Z'),
        events: [],
      }),
      makeClientStart({
        sessionId: 'start-abort',
        status: ClientSessionStartStatus.kAborted,
        httpResponseCode: -106,
        completedWallTime: new Date('2026-09-22T01:00:10.000Z'),
      }),
    ]);

    assertEquals(
        'Client-Initiated Starts (3)',
        getText(app.shadowRoot, '.client-starts-title'),
    );
    assertEquals(
        null, app.shadowRoot.querySelector('#client-starts-empty-state'));
    const cards = app.shadowRoot.querySelectorAll('.client-start-card');
    assertEquals(3, cards.length);
    assertEquals(0, app.shadowRoot.querySelectorAll('.session-card').length);

    // Pending
    assertTrue(getText(cards[0]!, '.session-id').includes('start-pend'));
    assertEquals('Pending', getText(cards[0]!, '.badge'));
    assertTrue(
        cards[0]!.querySelector('.badge')!.classList.contains('pending'));
    assertEquals('Pending/Unknown', getText(cards[0]!, '.http-status'));
    assertEquals(null, cards[0]!.querySelector('.completed-time'));
    assertEquals('Events (1)', getText(cards[0]!, '.events-summary'));
    assertEquals('TaskIngress', getText(cards[0]!, '.event-payload-types'));

    // Graduated
    assertTrue(getText(cards[1]!, '.session-id').includes('start-grad'));
    assertEquals('Graduated', getText(cards[1]!, '.badge'));
    assertTrue(
        cards[1]!.querySelector('.badge')!.classList.contains('graduated'),
    );
    assertEquals('HTTP 200', getText(cards[1]!, '.http-status'));
    assertTrue(!!cards[1]!.querySelector('.completed-time'));
    assertEquals(null, cards[1]!.querySelector('details.events'));

    // Aborted with negative error code
    assertTrue(getText(cards[2]!, '.session-id').includes('start-abort'));
    assertEquals('Aborted', getText(cards[2]!, '.badge'));
    assertTrue(
        cards[2]!.querySelector('.badge')!.classList.contains('aborted'));
    assertEquals('Error (-106)', getText(cards[2]!, '.http-status'));
  });

  test('RefreshAndStatusChangeReloadClientSessionStarts', async () => {
    handler.setTaskIngressState({
      state: {idle: {}},
      worklogSteps: [],
    });
    await render([], []);
    assertEquals(
        0,
        app.shadowRoot.querySelectorAll('.client-start-card').length,
    );

    handler.resetResolver('getSessionHistory');
    handler.resetResolver('getClientSessionStarts');
    handler.setClientSessionStarts([
      makeClientStart({sessionId: 'start-after-refresh'}),
    ]);
    app.shadowRoot.querySelector<CrButtonElement>('#refresh-btn')!.click();
    await Promise.all([
      handler.whenCalled('getSessionHistory'),
      handler.whenCalled('getClientSessionStarts'),
    ]);
    await microtasksFinished();
    assertEquals(
        1,
        app.shadowRoot.querySelectorAll('.client-start-card').length,
    );

    handler.resetResolver('getSessionHistory');
    handler.resetResolver('getClientSessionStarts');
    handler.setClientSessionStarts([
      makeClientStart({sessionId: 'start-after-push-2'}),
      makeClientStart({sessionId: 'start-after-refresh'}),
    ]);
    pageRemote.onTaskIngressStatusChanged({
      state: {starting: {}},
      worklogSteps: [],
    });
    await pageRemote.$.flushForTesting();
    await Promise.all([
      handler.whenCalled('getSessionHistory'),
      handler.whenCalled('getClientSessionStarts'),
    ]);
    await microtasksFinished();
    assertEquals(
        2,
        app.shadowRoot.querySelectorAll('.client-start-card').length,
    );
  });
});
