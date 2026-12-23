// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/taskbox/todo_item.js';

import {browserProxyFactory as launchpadBrowserProxyFactory, MAX_URLS_TO_OPEN_IN_TAB_GROUP, PageHandlerRemote as LaunchpadPageHandlerRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import {TaskStatus} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {LaunchpadAction, LaunchpadTask, SourceReference} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {TodoItemElement} from 'chrome://context-hub/taskbox/todo_item.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createHistoryRef(url: string, title = 'Page'): SourceReference {
  return {
    chromeHistoryEntry: {
      url,
      title,
      visitTimestamp: {internalValue: 0n},
    },
  };
}

function createGmailRef(messageUrl: string, subject = 'Mail'): SourceReference {
  return {
    gmail: {
      messageUrl,
      subject,
    },
  };
}

function createHumanAction(targetUrl: string, label = ''): LaunchpadAction {
  return {
    label,
    payload: {
      humanAction: {targetUrl},
    },
  };
}

function createViewReferencesAction(
    references: SourceReference[], label = ''): LaunchpadAction {
  return {
    label,
    payload: {
      viewReferencesAction: {references},
    },
  };
}

function createBrowserTaskAction(
    targetUrl: string, actionPrompt: string, label = ''): LaunchpadAction {
  return {
    label,
    payload: {
      browserTaskAction: {targetUrl, actionPrompt},
    },
  };
}

suite('TodoItem', () => {
  let launchpadHandler: TestMock<LaunchpadPageHandlerRemote>&
      LaunchpadPageHandlerRemote;
  let openWindowProxy: TestOpenWindowProxy;
  let item: TodoItemElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.setProperty('--todo-item-animations-disabled', '1');
    loadTimeData.overrideValues({
      kLaunchpad: true,
      can_act_on_web: false,
      kBugReportUrl: '',
      kTaskLevelFeedbackFormUrl: '',
    });
    launchpadHandler = TestMock.fromClass(LaunchpadPageHandlerRemote);
    const {instance: launchpadInstance} =
        launchpadBrowserProxyFactory.createForTest(launchpadHandler);
    launchpadBrowserProxyFactory.setInstance(launchpadInstance);
    launchpadHandler.setResultFor(
        'openUrlsInTabGroup', Promise.resolve({success: true}));
    launchpadHandler.setResultFor('runTask', Promise.resolve({success: true}));
    launchpadHandler.setResultFor(
        'updateTaskStatus', Promise.resolve({success: true}));
    launchpadHandler.setResultFor(
        'setTaskFeedback', Promise.resolve({success: true}));
    launchpadHandler.setResultFor(
        'deleteTaskFeedback', Promise.resolve({success: true}));
    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
  });

  teardown(() => {
    document.body.style.removeProperty('--todo-item-animations-disabled');
  });

  async function createItem(overrides: Partial<LaunchpadTask> = {}) {
    item = document.createElement('todo-item');
    item.model = {
      id: 'task-1',
      title: 'Plan trip',
      description: '',
      status: TaskStatus.kActive,
      score: 0,
      sourceReferences: [],
      actions: [],
      deadlineLabel: '',
      ...overrides,
    };
    document.body.appendChild(item);
    await microtasksFinished();
  }

  function updateModel(overrides: Partial<LaunchpadTask>) {
    item.model = {...item.model, ...overrides};
  }

  function query<T extends HTMLElement = HTMLElement>(selector: string): T|
      null {
    return item.shadowRoot.querySelector<T>(selector);
  }

  test(
      'human action renders open tab pill with custom or fallback label and ' +
          'opens URL',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        await createItem({
          title: 'Utility bill',
          actions: [createHumanAction('https://example.com/pay', 'Pay bill')],
        });

        assertNull(query('#runTaskButton'));
        const openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertEquals('Pay bill', openTabButton.textContent.trim());
        assertNull(openTabButton.querySelector('cr-icon'));

        openTabButton.click();
        assertDeepEquals(
            ['https://example.com/pay'], openWindowProxy.getArgs('openUrl'));
        assertEquals(0, launchpadHandler.getCallCount('openUrlsInTabGroup'));

        // Empty label falls back to 'Open tab'.
        updateModel(
            {actions: [createHumanAction('https://example.com/default')]});
        await microtasksFinished();
        assertEquals('Open tab', openTabButton.textContent.trim());
      });

  test(
      'view references action opens web references in tab group with custom ' +
          'or fallback label',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        await createItem({
          actions: [createViewReferencesAction(
              [
                createHistoryRef('https://example.com/a', 'A'),
                createHistoryRef('chrome://settings', 'Settings'),
                createGmailRef('http://example.com/b', 'B'),
                createHistoryRef('file:///etc/passwd', 'File'),
              ],
              'Review docs')],
        });

        assertNull(query('#runTaskButton'));
        const openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertEquals('Review docs', openTabButton.textContent.trim());

        openTabButton.click();

        const [label, urls] =
            await launchpadHandler.whenCalled('openUrlsInTabGroup');
        assertEquals('Plan trip', label);
        assertDeepEquals(
            ['https://example.com/a', 'http://example.com/b'], urls);
        assertEquals(0, openWindowProxy.getCallCount('openUrl'));

        // Empty label falls back to 'Open tab' for 1 URL and 'Open tabs' for
        // multiple URLs.
        updateModel({
          actions: [createViewReferencesAction(
              [createHistoryRef('https://example.com/a')])],
        });
        await microtasksFinished();
        assertEquals('Open tab', openTabButton.textContent.trim());

        updateModel({
          actions: [createViewReferencesAction([
            createHistoryRef('https://example.com/a'),
            createHistoryRef('https://example.com/b'),
          ])],
        });
        await microtasksFinished();
        assertEquals('Open tabs', openTabButton.textContent.trim());
      });

  test(
      'view references action uses fallback group label when heading is empty',
      async () => {
        await createItem({
          title: '',
          actions: [createViewReferencesAction(
              [createHistoryRef('https://example.com/a')])],
        });

        query<CrButtonElement>('#openTabButton')!.click();

        const [label, urls] =
            await launchpadHandler.whenCalled('openUrlsInTabGroup');
        assertEquals('Related Tabs', label);
        assertDeepEquals(['https://example.com/a'], urls);
      });

  test(
      'view references action falls back to opening individual tabs on failure',
      async () => {
        launchpadHandler.setResultFor(
            'openUrlsInTabGroup', Promise.resolve({success: false}));
        const refs: SourceReference[] = [];
        for (let i = 0; i < 12; i++) {
          refs.push(createHistoryRef(`https://example.com/${i}`));
        }
        await createItem({actions: [createViewReferencesAction(refs)]});

        query<CrButtonElement>('#openTabButton')!.click();

        await launchpadHandler.whenCalled('openUrlsInTabGroup');
        await microtasksFinished();

        assertEquals(10, openWindowProxy.getCallCount('openUrl'));
        assertDeepEquals(
            Array.from({length: 10}, (_, i) => `https://example.com/${i}`),
            openWindowProxy.getArgs('openUrl'));
      });

  test(
      'view references action falls back to individual tabs without calling ' +
          'launchpad when kLaunchpad is disabled',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: false, can_act_on_web: false});
        await createItem({
          actions: [createViewReferencesAction([
            createHistoryRef('https://example.com/a'),
            createGmailRef('http://example.com/b'),
          ])],
        });

        query<CrButtonElement>('#openTabButton')!.click();
        await microtasksFinished();

        assertEquals(0, launchpadHandler.getCallCount('openUrlsInTabGroup'));
        assertDeepEquals(
            ['https://example.com/a', 'http://example.com/b'],
            openWindowProxy.getArgs('openUrl'));
      });

  test(
      'browser task action renders run task on left of open tab and invokes ' +
          'runTask or opens targetUrl',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        await createItem({
          title: 'RSVP',
          actions: [createBrowserTaskAction(
              'https://example.com/rsvp', 'Complete the RSVP form.',
              'Fill RSVP')],
        });

        const actionsEl = query('.todo-actions')!;
        const buttons = actionsEl.querySelectorAll('cr-button');
        assertEquals(2, buttons.length);
        assertEquals('runTaskButton', buttons[0]!.id);
        assertEquals('openTabButton', buttons[1]!.id);
        assertEquals('Run task: Fill RSVP', buttons[0]!.getAttribute('title'));
        assertEquals(
            'Run task: Fill RSVP', buttons[0]!.getAttribute('aria-label'));
        assertEquals(
            'context-hub:cursor-spark',
            buttons[0]!.querySelector('cr-icon')!.getAttribute('icon'));
        assertEquals('Fill RSVP', buttons[1]!.textContent.trim());
        assertEquals('Fill RSVP', buttons[1]!.getAttribute('title'));
        assertNull(buttons[1]!.querySelector('cr-icon'));

        buttons[0]!.click();
        const firstPrompt = await launchpadHandler.whenCalled('runTask');
        assertEquals(
            'Complete the RSVP form. https://example.com/rsvp', firstPrompt);

        buttons[1]!.click();
        assertDeepEquals(
            ['https://example.com/rsvp'], openWindowProxy.getArgs('openUrl'));

        // Empty label falls back to 'Run task' / 'Open tab', and prompt
        // already containing targetUrl is not duplicated.
        launchpadHandler.resetResolver('runTask');
        launchpadHandler.setResultFor(
            'runTask', Promise.resolve({success: true}));
        updateModel({
          actions: [createBrowserTaskAction(
              'https://example.com/confirm',
              'Confirm at https://example.com/confirm.')],
        });
        await microtasksFinished();

        const runTaskButton = query<CrButtonElement>('#runTaskButton')!;
        const openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertEquals('Run task', runTaskButton.getAttribute('title'));
        assertEquals('Run task', runTaskButton.getAttribute('aria-label'));
        assertEquals('Open tab', openTabButton.textContent.trim());
        runTaskButton.click();
        const secondPrompt = await launchpadHandler.whenCalled('runTask');
        assertEquals('Confirm at https://example.com/confirm.', secondPrompt);
      });

  test(
      'run task button disables while in flight and when disableRunTask is set',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        const resolver = new PromiseResolver<{success: boolean}>();
        launchpadHandler.setResultFor('runTask', resolver.promise);
        await createItem({
          title: 'Book tour',
          actions: [
            createBrowserTaskAction('https://example.com/a', 'Book tour.'),
          ],
        });

        const runTaskButton = query<CrButtonElement>('#runTaskButton')!;
        const openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertFalse(runTaskButton.disabled);
        assertFalse(openTabButton.disabled);

        runTaskButton.click();
        await microtasksFinished();
        assertTrue(runTaskButton.disabled);
        assertFalse(openTabButton.disabled);

        // Clicking again while in flight should not trigger a duplicate call.
        runTaskButton.click();
        await microtasksFinished();
        assertEquals(1, launchpadHandler.getCallCount('runTask'));

        resolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(runTaskButton.disabled);

        // `disable_state_mgmt` disables status actions without disabling Run
        // task.
        item.disable_state_mgmt = true;
        await microtasksFinished();
        assertFalse(runTaskButton.disabled);

        item.disableRunTask = true;
        await microtasksFinished();
        assertTrue(runTaskButton.disabled);
        assertFalse(openTabButton.disabled);
      });

  test(
      'browser task action hides run task button when can_act_on_web or ' +
          'kLaunchpad is disabled while keeping open tab pill',
      async () => {
        const actions = [createBrowserTaskAction(
            'https://example.com/rsvp', 'Complete the RSVP form.',
            'Fill RSVP')];

        loadTimeData.overrideValues({
          kLaunchpad: true,
          can_act_on_web: false,
          kTaskLevelFeedbackFormUrl:
              'https://docs.google.com/forms/d/e/test/viewform',
        });
        await createItem({title: 'RSVP', actions});
        assertNull(query('#runTaskButton'));
        let openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertEquals('Fill RSVP', openTabButton.textContent.trim());
        openTabButton.click();
        assertDeepEquals(
            ['https://example.com/rsvp'], openWindowProxy.getArgs('openUrl'));

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        openWindowProxy.reset();
        loadTimeData.overrideValues({kLaunchpad: false, can_act_on_web: true});
        await createItem({title: 'RSVP', actions});
        assertNull(query('#runTaskButton'));
        openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertEquals('Fill RSVP', openTabButton.textContent.trim());
        openTabButton.click();
        assertDeepEquals(
            ['https://example.com/rsvp'], openWindowProxy.getArgs('openUrl'));
      });

  test(
      'empty or invalid actions hide action buttons while keeping menu view ' +
          'source',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        const validActions = [createBrowserTaskAction(
            'https://example.com/ok', 'Run task', 'Do it')];
        await createItem({
          title: 'Read memo',
          sourceReferences:
              [createGmailRef('https://mail.google.com/1', 'Memo')],
          actions: validActions,
        });

        const invalidActionLists: LaunchpadAction[][] = [
          [],
          [createHumanAction('javascript:alert(1)', 'Bad URL')],
          [createViewReferencesAction(
              [createHistoryRef('chrome://settings')], 'Bad refs')],
          [createBrowserTaskAction(
              'https://example.com/ok', '   ', 'Empty prompt')],
          [createBrowserTaskAction(
              'javascript:alert(1)', 'Run task', 'Bad URL')],
        ];
        for (const actions of invalidActionLists) {
          updateModel({actions: validActions});
          await microtasksFinished();
          assertTrue(!!query('#openTabButton'));
          assertTrue(!!query('#runTaskButton'));

          updateModel({actions: actions});
          await microtasksFinished();
          assertNull(query('#openTabButton'));
          assertNull(query('#runTaskButton'));
        }

        assertNull(query('.todo-metadata'));
        query<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        const viewSourceButton = query('#menuViewSourceButton');
        assertTrue(!!viewSourceButton);
        assertEquals('View source', viewSourceButton.textContent.trim());
      });

  test('feedback mode toggles thumbs and score visibility', async () => {
    await createItem(
        {sourceReferences: [createGmailRef('https://mail.google.com/1')]});
    updateModel({score: 0.85});
    await microtasksFinished();

    assertNull(query('.thumb-group'));
    assertNull(query('.score-badge'));

    item.feedbackMode = true;
    await microtasksFinished();

    assertTrue(!!query('.thumb-group'));
    assertTrue(!!query('#thumbsUp'));
    assertTrue(!!query('#thumbsDown'));
    assertEquals('Score: 0.85', query('.score-badge')!.textContent.trim());

    // Undefined score should not render a score badge or throw during render.
    updateModel({score: undefined!});
    await microtasksFinished();
    assertNull(query('.score-badge'));

    // Score of 0 should still render.
    updateModel({score: 0});
    await microtasksFinished();
    assertEquals('Score: 0.00', query('.score-badge')!.textContent.trim());
  });

  test('check circle reflects active and completed status', async () => {
    await createItem(
        {sourceReferences: [createHistoryRef('https://example.com/a')]});

    const checkCircle = query<CrIconButtonElement>('#check-circle')!;
    assertEquals(
        'context-hub:radio-button-unchecked',
        checkCircle.getAttribute('iron-icon'));
    assertFalse(checkCircle.classList.contains('completed'));

    updateModel({status: TaskStatus.kCompleted});
    await microtasksFinished();

    assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));
    assertTrue(checkCircle.classList.contains('completed'));
  });

  test(
      'check circle shows outline check icon on hover when active',
      async () => {
        await createItem({id: 'task-hover', status: TaskStatus.kActive});
        const checkCircle = query<CrIconButtonElement>('#check-circle')!;
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        checkCircle.dispatchEvent(new MouseEvent('mouseleave'));
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        // Hover state resets when model.status changes without a prior
        // mouseleave.
        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        updateModel({status: TaskStatus.kCompleted});
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        updateModel({status: TaskStatus.kActive});
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        // Hover state resets when disable_state_mgmt becomes true,
        // isUpdatingStatus_ becomes true and rolls back on failure, or
        // model.id changes.
        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        item.disable_state_mgmt = true;
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        item.disable_state_mgmt = false;
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));
        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        const resolver = new PromiseResolver<{success: boolean}>();
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor('updateTaskStatus', resolver.promise);
        checkCircle.click();
        await launchpadHandler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(checkCircle.disabled);
        resolver.resolve({success: false});
        await microtasksFinished();
        assertFalse(checkCircle.disabled);
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        updateModel({id: 'task-hover-2'});
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));

        // Hover state resets when the element disconnects and reconnects.
        checkCircle.dispatchEvent(new MouseEvent('mouseenter'));
        await microtasksFinished();
        assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));

        item.remove();
        document.body.appendChild(item);
        await microtasksFinished();
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));
      });

  test('does not render sources section on card', async () => {
    await createItem({
      sourceReferences: [
        createGmailRef(
            'https://mail.google.com/1', 'Flight itinerary and confirmation'),
        createHistoryRef('https://example.com/hotel', 'Hotel'),
      ],
    });

    assertNull(query('.references-toggle'));
    assertNull(query('#referencesCollapse'));
    assertNull(query('.todo-metadata'));
  });

  test('more menu opens and closes on dismiss or mark active', async () => {
    await createItem({
      id: 'task-menu',
      sourceReferences: [createHistoryRef('https://example.com/a')],
    });

    const moreButton = query<CrIconButtonElement>('#moreButton')!;
    assertEquals('menu', moreButton.getAttribute('aria-haspopup'));
    assertFalse(moreButton.disabled);

    moreButton.click();
    await microtasksFinished();

    const menu = query<CrActionMenuElement>('#menu')!;
    assertTrue(menu.open);
    const moreButtonRect = moreButton.getBoundingClientRect();
    const menuRect = menu.$.dialog.getBoundingClientRect();
    assertTrue(menuRect.top >= moreButtonRect.bottom);

    query<HTMLButtonElement>('#dismissButton')!.click();
    const dismissArgs = await launchpadHandler.whenCalled('updateTaskStatus');
    await microtasksFinished();
    assertFalse(menu.open);
    assertDeepEquals(['task-menu', TaskStatus.kDismissed], dismissArgs);

    launchpadHandler.resetResolver('updateTaskStatus');
    launchpadHandler.setResultFor(
        'updateTaskStatus', Promise.resolve({success: true}));

    updateModel({status: TaskStatus.kDismissed});
    await microtasksFinished();

    const checkCircle = query<CrIconButtonElement>('#check-circle')!;
    assertTrue(!!checkCircle);
    assertEquals(
        'context-hub:radio-button-unchecked',
        checkCircle.getAttribute('iron-icon'));
    assertTrue(!!query('#undoButton'));

    moreButton.click();
    await microtasksFinished();
    assertTrue(menu.open);
    assertNull(query('#dismissButton'));

    query<HTMLButtonElement>('#menuMarkActiveButton')!.click();
    const activeArgs = await launchpadHandler.whenCalled('updateTaskStatus');
    await microtasksFinished();
    assertFalse(menu.open);
    assertDeepEquals(['task-menu', TaskStatus.kActive], activeArgs);
  });

  test(
      'check circle toggles active and completed via updateTaskStatus',
      async () => {
        await createItem({id: 'task-toggle', status: TaskStatus.kActive});

        const checkCircle = query<CrIconButtonElement>('#check-circle')!;
        checkCircle.click();
        const completeArgs =
            await launchpadHandler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertDeepEquals(['task-toggle', TaskStatus.kCompleted], completeArgs);

        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));

        updateModel({status: TaskStatus.kCompleted});
        await microtasksFinished();

        checkCircle.click();
        const reactivateArgs =
            await launchpadHandler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertDeepEquals(['task-toggle', TaskStatus.kActive], reactivateArgs);
      });

  test(
      'status controls disable while updateTaskStatus is in flight',
      async () => {
        const resolver = new PromiseResolver<{success: boolean}>();
        launchpadHandler.setResultFor('updateTaskStatus', resolver.promise);
        await createItem({
          id: 'task-inflight',
          actions: [createHumanAction('https://example.com/a')],
        });

        const checkCircle = query<CrIconButtonElement>('#check-circle')!;
        const moreButton = query<CrIconButtonElement>('#moreButton')!;
        const dismissButton = query<HTMLButtonElement>('#dismissButton')!;
        const openTabButton = query<CrButtonElement>('#openTabButton')!;

        checkCircle.click();
        await microtasksFinished();

        assertTrue(checkCircle.disabled);
        assertFalse(moreButton.disabled);
        assertTrue(dismissButton.disabled);
        assertTrue(openTabButton.disabled);

        // Duplicate clicks while in flight should not issue another RPC.
        checkCircle.click();
        dismissButton.click();
        await microtasksFinished();
        assertEquals(1, launchpadHandler.getCallCount('updateTaskStatus'));

        resolver.resolve({success: false});
        await microtasksFinished();

        assertFalse(checkCircle.disabled);
        assertFalse(moreButton.disabled);
        assertFalse(dismissButton.disabled);
        assertFalse(openTabButton.disabled);
      });

  test(
      'completion animation sets completing class, waits for animationend, ' +
          'flushes on disconnect/reassignment, and rolls back on failure',
      async () => {
        for (const mode of ['false', 'reject'] as const) {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const resolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor('updateTaskStatus', resolver.promise);

          await createItem({id: `task-anim-${mode}`});
          const content = query('.todo-content')!;
          const checkCircle = query<CrIconButtonElement>('#check-circle')!;
          assertFalse(content.classList.contains('completing'));
          assertEquals(
              'context-hub:radio-button-unchecked',
              checkCircle.getAttribute('iron-icon'));

          checkCircle.click();
          await launchpadHandler.whenCalled('updateTaskStatus');
          await microtasksFinished();
          assertTrue(content.classList.contains('completing'));
          assertEquals(
              'cr:check-circle', checkCircle.getAttribute('iron-icon'));

          if (mode === 'reject') {
            resolver.reject(new Error('rpc error'));
          } else {
            resolver.resolve({success: false});
          }
          await microtasksFinished();
          assertFalse(content.classList.contains('completing'));
          assertEquals(
              'context-hub:radio-button-unchecked',
              checkCircle.getAttribute('iron-icon'));
        }

        // With animations enabled, updateTaskStatus waits for animationend.
        document.body.style.removeProperty('--todo-item-animations-disabled');
        try {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor(
              'updateTaskStatus', Promise.resolve({success: true}));
          await createItem({
            id: 'task-anim-wait',
            actions: [
              createBrowserTaskAction(
                  'https://example.com/run', 'Run prompt', 'Run'),
              createHumanAction('https://example.com/open', 'Open'),
            ],
          });
          const content = query('.todo-content')!;
          const checkCircle = query<CrIconButtonElement>('#check-circle')!;
          const runTaskButton = query<CrButtonElement>('#runTaskButton')!;
          const openTabButton = query<CrButtonElement>('#openTabButton')!;
          assertFalse(runTaskButton.disabled);
          assertFalse(openTabButton.disabled);

          checkCircle.click();
          await microtasksFinished();
          assertTrue(content.classList.contains('completing'));
          assertTrue(checkCircle.disabled);
          assertTrue(runTaskButton.disabled);
          assertTrue(openTabButton.disabled);
          assertTrue(query<HTMLButtonElement>('#dismissButton')!.disabled);
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

          // Duplicate clicks while completing and unrelated animationend events
          // are ignored.
          checkCircle.click();
          runTaskButton.click();
          openTabButton.click();
          assertEquals(0, launchpadHandler.getCallCount('runTask'));
          assertEquals(0, openWindowProxy.getCallCount('openUrl'));
          checkCircle.dispatchEvent(
              new AnimationEvent('animationend', {animationName: 'other'}));
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

          checkCircle.dispatchEvent(new AnimationEvent(
              'animationend', {animationName: 'todo-check-pop'}));
          assertDeepEquals(
              ['task-anim-wait', TaskStatus.kCompleted],
              await launchpadHandler.whenCalled('updateTaskStatus'));
          await microtasksFinished();
          assertTrue(content.classList.contains('completing'));
          assertTrue(checkCircle.disabled);
          assertTrue(runTaskButton.disabled);
          assertTrue(openTabButton.disabled);

          // Re-assigning model with kActive after completion resets
          // 'completed' state.
          updateModel({status: TaskStatus.kActive});
          await microtasksFinished();
          assertFalse(content.classList.contains('completing'));
          assertFalse(checkCircle.disabled);
          assertFalse(runTaskButton.disabled);
          assertFalse(openTabButton.disabled);

          // Changing model.status mid-animation cancels without flushing
          // updateTaskStatus and resets completing state.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor(
              'updateTaskStatus', Promise.resolve({success: true}));
          await createItem({id: 'task-anim-status-change'});
          let canceledPromise: Promise<boolean>|null = null;
          item.addEventListener('task-status-updating', (e: Event) => {
            canceledPromise =
                (e as CustomEvent<{promise: Promise<boolean>}>).detail.promise;
          });
          query<CrIconButtonElement>('#check-circle')!.click();
          await microtasksFinished();
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

          updateModel({status: TaskStatus.kDismissed});
          await microtasksFinished();
          assertFalse(await canceledPromise!);
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));
          assertFalse(query('.todo-content')!.classList.contains('completing'));

          // Timeout fallback triggers updateTaskStatus when animationend does
          // not fire.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor(
              'updateTaskStatus', Promise.resolve({success: true}));
          await createItem({id: 'task-anim-timeout'});
          const timeoutCheckCircle =
              query<CrIconButtonElement>('#check-circle')!;
          timeoutCheckCircle.style.animation = 'none';
          timeoutCheckCircle.click();
          await microtasksFinished();
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));
          assertDeepEquals(
              ['task-anim-timeout', TaskStatus.kCompleted],
              await launchpadHandler.whenCalled('updateTaskStatus'));

          // prefers-reduced-motion: reduce bypasses the animation wait.
          const origMatchMedia = window.matchMedia;
          window.matchMedia =
              ((queryStr: string) => {
                return {
                  matches: queryStr === '(prefers-reduced-motion: reduce)',
                  media: queryStr,
                  onchange: null,
                  addListener: () => {},
                  removeListener: () => {},
                  addEventListener: () => {},
                  removeEventListener: () => {},
                  dispatchEvent: () => false,
                };
              }) as typeof window.matchMedia;
          try {
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            launchpadHandler.resetResolver('updateTaskStatus');
            launchpadHandler.setResultFor(
                'updateTaskStatus', Promise.resolve({success: true}));
            await createItem({id: 'task-anim-reduced'});
            query<CrIconButtonElement>('#check-circle')!.click();
            await microtasksFinished();
            assertEquals(1, launchpadHandler.getCallCount('updateTaskStatus'));
            assertDeepEquals(
                ['task-anim-reduced', TaskStatus.kCompleted],
                await launchpadHandler.whenCalled('updateTaskStatus'));
          } finally {
            window.matchMedia = origMatchMedia;
          }

          // Disconnecting mid-animation flushes updateTaskStatus immediately,
          // and a rejected flushed RPC resolves task-status-updating to false.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor(
              'updateTaskStatus', Promise.reject(new Error('flush error')));
          await createItem({id: 'task-anim-disconnect'});
          let disconnectPromise: Promise<boolean>|null = null;
          item.addEventListener('task-status-updating', (e: Event) => {
            disconnectPromise =
                (e as CustomEvent<{promise: Promise<boolean>}>).detail.promise;
          });
          query<CrIconButtonElement>('#check-circle')!.click();
          await microtasksFinished();
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

          item.remove();
          assertDeepEquals(
              ['task-anim-disconnect', TaskStatus.kCompleted],
              await launchpadHandler.whenCalled('updateTaskStatus'));
          assertFalse(await disconnectPromise!);

          // Reassigning model.id mid-animation flushes updateTaskStatus,
          // forwards {success: false} via task-status-updating, and resets
          // completing state for the new task.
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          launchpadHandler.resetResolver('updateTaskStatus');
          launchpadHandler.setResultFor(
              'updateTaskStatus', Promise.resolve({success: false}));
          await createItem({id: 'task-anim-reassign'});
          let reassignPromise: Promise<boolean>|null = null;
          item.addEventListener('task-status-updating', (e: Event) => {
            reassignPromise =
                (e as CustomEvent<{promise: Promise<boolean>}>).detail.promise;
          });
          query<CrIconButtonElement>('#check-circle')!.click();
          await microtasksFinished();
          assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

          updateModel({id: 'task-anim-next'});
          await microtasksFinished();
          assertDeepEquals(
              ['task-anim-reassign', TaskStatus.kCompleted],
              await launchpadHandler.whenCalled('updateTaskStatus'));
          assertFalse(await reassignPromise!);
          assertFalse(query('.todo-content')!.classList.contains('completing'));
          assertEquals(
              'context-hub:radio-button-unchecked',
              query<CrIconButtonElement>('#check-circle')!.getAttribute(
                  'iron-icon'));
        } finally {
          document.body.style.setProperty(
              '--todo-item-animations-disabled', '1');
        }
      });

  test(
      'completion animation flushes when disconnected before updateComplete',
      async () => {
        document.body.style.removeProperty('--todo-item-animations-disabled');
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        await createItem({id: 'task-anim-pre-update-disconnect'});
        let flushPromise: Promise<boolean>|null = null;
        item.addEventListener('task-status-updating', (e: Event) => {
          flushPromise =
              (e as CustomEvent<{promise: Promise<boolean>}>).detail.promise;
        });

        query<CrIconButtonElement>('#check-circle')!.click();
        item.remove();
        assertDeepEquals(
            ['task-anim-pre-update-disconnect', TaskStatus.kCompleted],
            await launchpadHandler.whenCalled('updateTaskStatus'));
        assertTrue(await flushPromise!);
      });

  test(
      'completion animation rolls back when RPC fails after animationend',
      async () => {
        document.body.style.removeProperty('--todo-item-animations-disabled');
        const resolver = new PromiseResolver<{success: boolean}>();
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor('updateTaskStatus', resolver.promise);
        await createItem({id: 'task-anim-post-end-fail'});
        const content = query('.todo-content')!;
        const checkCircle = query<CrIconButtonElement>('#check-circle')!;

        checkCircle.click();
        await microtasksFinished();
        assertTrue(content.classList.contains('completing'));
        checkCircle.dispatchEvent(new AnimationEvent(
            'animationend', {animationName: 'todo-check-pop'}));
        await launchpadHandler.whenCalled('updateTaskStatus');

        resolver.resolve({success: false});
        await microtasksFinished();
        assertFalse(content.classList.contains('completing'));
        assertFalse(checkCircle.disabled);
      });

  test(
      'status updates skip Mojo when disabled, id is empty, or kLaunchpad is ' +
          'disabled',
      async () => {
        await createItem({id: 'task-guarded'});
        const checkCircle = query<CrIconButtonElement>('#check-circle')!;
        const moreButton = query<CrIconButtonElement>('#moreButton')!;
        const menu = query<CrActionMenuElement>('#menu')!;

        // Setting `disable_state_mgmt` guards handlers immediately, even before
        // Lit flushes `disabled` onto the controls.
        item.disable_state_mgmt = true;
        checkCircle.click();
        moreButton.click();
        query<HTMLButtonElement>('#dismissButton')!.click();
        await microtasksFinished();
        assertTrue(menu.open);
        assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

        // Empty id skips Mojo calls.
        item.disable_state_mgmt = false;
        updateModel({id: ''});
        await microtasksFinished();
        checkCircle.click();
        query<HTMLButtonElement>('#dismissButton')!.click();
        await microtasksFinished();
        assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));

        // Disabled `kLaunchpad` flag skips Mojo calls.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({kLaunchpad: false, can_act_on_web: false});
        await createItem({id: 'task-flag-off'});
        query<CrIconButtonElement>('#check-circle')!.click();
        query<HTMLButtonElement>('#dismissButton')!.click();
        await microtasksFinished();
        assertEquals(0, launchpadHandler.getCallCount('updateTaskStatus'));
      });

  test(
      'disable_state_mgmt disables check-circle and more actions', async () => {
        await createItem(
            {sourceReferences: [createHistoryRef('https://example.com/a')]});
        item.disable_state_mgmt = true;
        await microtasksFinished();

        assertTrue(query<CrIconButtonElement>('#check-circle')!.disabled);
        assertFalse(query<CrIconButtonElement>('#moreButton')!.disabled);
        assertTrue(query<HTMLButtonElement>('#dismissButton')!.disabled);

        updateModel({status: TaskStatus.kDismissed});
        await microtasksFinished();
        assertTrue(query<HTMLButtonElement>('#menuMarkActiveButton')!.disabled);
      });

  test('disable_feedback disables thumb buttons', async () => {
    item = document.createElement('todo-item');
    updateModel({id: 'task-1', title: 'Review doc'});
    item.feedbackMode = true;
    let feedbackChangedCount = 0;
    item.addEventListener('feedback-changed', () => {
      feedbackChangedCount++;
    });
    document.body.appendChild(item);
    await microtasksFinished();

    const thumbsUp = query<CrIconButtonElement>('#thumbsUp')!;
    const thumbsDown = query<CrIconButtonElement>('#thumbsDown')!;

    // Setting `disable_feedback` guards `onThumbClick_()` immediately, even
    // before Lit flushes `disabled` onto `<cr-icon-button>`.
    item.disable_feedback = true;
    thumbsUp.click();
    thumbsDown.click();
    await microtasksFinished();

    assertTrue(thumbsUp.disabled);
    assertTrue(thumbsDown.disabled);
    assertEquals('none', getComputedStyle(thumbsUp).pointerEvents);
    assertEquals('none', getComputedStyle(thumbsDown).pointerEvents);

    thumbsUp.click();
    thumbsDown.click();
    await microtasksFinished();

    assertEquals(0, launchpadHandler.getCallCount('setTaskFeedback'));
    assertEquals(0, launchpadHandler.getCallCount('deleteTaskFeedback'));
    assertEquals(0, feedbackChangedCount);
  });

  test('thumbs up and down record feedback and open form', async () => {
    loadTimeData.overrideValues({
      kTaskLevelFeedbackFormUrl:
          '  https://docs.google.com/forms/d/e/test/viewform  ',
    });
    const openedUrls: Array<{url: string, target?: string}> = [];
    const origOpen = window.open;
    window.open = ((url?: string|URL, target?: string) => {
                    openedUrls.push({url: String(url), target});
                    return null;
                  }) as typeof window.open;

    try {
      item = document.createElement('todo-item');
      updateModel({
        id: 'task-1',
        title: 'Review doc',
        description: 'Read Q4 summary',
        actions: [createHumanAction('https://docs.google.com/doc/1')],
        score: 0.85,
      });
      item.feedbackMode = true;
      const events: Array<{todoId: string, liked: boolean | null}> = [];
      item.addEventListener('feedback-changed', (e: Event) => {
        events.push(
            (e as CustomEvent<{todoId: string, liked: boolean | null}>).detail);
      });
      document.body.appendChild(item);
      await microtasksFinished();

      const thumbsUp = query<CrIconButtonElement>('#thumbsUp')!;
      const thumbsDown = query<CrIconButtonElement>('#thumbsDown')!;

      thumbsUp.click();
      const firstFeedback =
          await launchpadHandler.whenCalled('setTaskFeedback');
      await microtasksFinished();
      assertDeepEquals({taskId: 'task-1', liked: true}, firstFeedback);
      assertEquals(true, item.liked);
      assertEquals('cr:thumb-up-filled', thumbsUp.getAttribute('iron-icon'));
      assertEquals(1, openedUrls.length);
      assertEquals('_blank', openedUrls[0]!.target);
      const likedUrl = new URL(openedUrls[0]!.url);
      assertEquals(
          'https://docs.google.com/forms/d/e/test/viewform',
          `${likedUrl.origin}${likedUrl.pathname}`);
      assertEquals('pp_url', likedUrl.searchParams.get('usp'));
      assertEquals('Liked', likedUrl.searchParams.get('entry.1262687224'));
      assertEquals(
          'Review doc / Read Q4 summary / https://docs.google.com/doc/1 / 0.85',
          likedUrl.searchParams.get('entry.809272442'));

      launchpadHandler.resetResolver('setTaskFeedback');
      launchpadHandler.setResultFor(
          'setTaskFeedback', Promise.resolve({success: true}));
      thumbsUp.click();
      const deletedId = await launchpadHandler.whenCalled('deleteTaskFeedback');
      await microtasksFinished();
      assertEquals('task-1', deletedId);
      assertNull(item.liked);
      assertEquals('cr:thumb-up', thumbsUp.getAttribute('iron-icon'));
      assertEquals(1, openedUrls.length);

      thumbsDown.click();
      const secondFeedback =
          await launchpadHandler.whenCalled('setTaskFeedback');
      await microtasksFinished();
      assertDeepEquals({taskId: 'task-1', liked: false}, secondFeedback);
      assertEquals(false, item.liked);
      assertEquals(
          'cr:thumb-down-filled', thumbsDown.getAttribute('iron-icon'));
      assertEquals(2, openedUrls.length);
      const dislikedUrl = new URL(openedUrls[1]!.url);
      assertEquals(
          'Disliked', dislikedUrl.searchParams.get('entry.1262687224'));
      assertDeepEquals(
          [
            {todoId: 'task-1', liked: true},
            {todoId: 'task-1', liked: null},
            {todoId: 'task-1', liked: false},
          ],
          events);
    } finally {
      window.open = origOpen;
    }
  });

  test(
      'thumbs up records feedback without opening form when kTaskLevelFeedbackFormUrl is empty or invalid',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          for (const url of ['', '   ', 'javascript:alert(1)']) {
            loadTimeData.overrideValues({kTaskLevelFeedbackFormUrl: url});
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            launchpadHandler.resetResolver('setTaskFeedback');
            launchpadHandler.setResultFor(
                'setTaskFeedback', Promise.resolve({success: true}));

            item = document.createElement('todo-item');
            updateModel({id: 'task-no-form', title: 'No form URL'});
            item.feedbackMode = true;
            document.body.appendChild(item);
            await microtasksFinished();

            query<CrIconButtonElement>('#thumbsUp')!.click();
            await launchpadHandler.whenCalled('setTaskFeedback');
            await microtasksFinished();

            assertEquals(true, item.liked);
            assertEquals(0, openedUrls.length);
          }
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'menu feedback item opens trimmed kBugReportUrl when configured',
      async () => {
        try {
          loadTimeData.overrideValues({
            kBugReportUrl: '  https://issues.example.com/new  ',
          });
          await createItem({id: 'task-1', title: 'Review doc'});
          item.feedbackMode = true;
          await microtasksFinished();

          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          query<HTMLButtonElement>('#menuFeedbackButton')!.click();
          await microtasksFinished();
          assertDeepEquals(
              ['https://issues.example.com/new'],
              openWindowProxy.getArgs('openUrl'));

          // Whitespace-only kBugReportUrl hides the feedback menu item.
          loadTimeData.overrideValues({kBugReportUrl: '   '});
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          await createItem({id: 'task-2', title: 'Blank URL'});
          item.feedbackMode = true;
          await microtasksFinished();

          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          assertNull(query('#menuFeedbackButton'));
        } finally {
          loadTimeData.overrideValues({kBugReportUrl: ''});
        }
      });

  test(
      'completed item renders undo button, strikethrough title, and menu actions',
      async () => {
        await createItem({
          id: 'task-done',
          title: 'Done task',
          status: TaskStatus.kCompleted,
          sourceReferences: [createHistoryRef('https://example.com/source')],
          actions: [createHumanAction('https://example.com/done', 'Open')],
        });

        assertTrue(query('h3')!.classList.contains('completed-title'));
        assertNull(query('#openTabButton'));
        const undoButton = query<CrIconButtonElement>('#undoButton')!;
        assertTrue(!!undoButton);

        undoButton.click();
        assertDeepEquals(
            ['task-done', TaskStatus.kActive],
            await launchpadHandler.whenCalled('updateTaskStatus'));

        query<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        assertTrue(!!query('#menuMarkActiveButton'));
        assertTrue(!!query('#menuViewSourceButton'));
        assertTrue(!!query('#dismissButton'));
        assertNull(query('#menuMarkCompleteButton'));
      });

  test(
      'dismissed item renders unchecked circle and undo button that marks active',
      async () => {
        await createItem({
          id: 'task-dismissed',
          title: 'Dismissed task',
          status: TaskStatus.kDismissed,
          actions: [createHumanAction('https://example.com/dismissed', 'Open')],
        });

        assertFalse(query('h3')!.classList.contains('completed-title'));
        assertNull(query('#openTabButton'));
        const checkCircle = query<CrIconButtonElement>('#check-circle')!;
        assertTrue(!!checkCircle);
        assertEquals(
            'context-hub:radio-button-unchecked',
            checkCircle.getAttribute('iron-icon'));
        const undoButton = query<CrIconButtonElement>('#undoButton')!;
        assertTrue(!!undoButton);

        undoButton.click();
        assertDeepEquals(
            ['task-dismissed', TaskStatus.kActive],
            await launchpadHandler.whenCalled('updateTaskStatus'));
        await microtasksFinished();

        launchpadHandler.resetResolver('updateTaskStatus');
        checkCircle.click();
        assertDeepEquals(
            ['task-dismissed', TaskStatus.kCompleted],
            await launchpadHandler.whenCalled('updateTaskStatus'));
      });

  test('renders deadline chip when deadlineLabel is set', async () => {
    await createItem();
    assertNull(item.shadowRoot.querySelector('.deadline-chip'));

    updateModel({deadlineLabel: 'Due today'});
    await microtasksFinished();
    const todayChip = item.shadowRoot.querySelector('.deadline-chip');
    assertTrue(!!todayChip);
    assertEquals('Due today', todayChip.textContent.trim());
    assertEquals('Due today', todayChip.getAttribute('title'));

    updateModel({deadlineLabel: 'Due in 2 hours'});
    await microtasksFinished();
    const updatedChip = item.shadowRoot.querySelector('.deadline-chip')!;
    assertEquals('Due in 2 hours', updatedChip.textContent.trim());
    assertEquals('Due in 2 hours', updatedChip.getAttribute('title'));

    updateModel({deadlineLabel: ''});
    await microtasksFinished();
    assertNull(item.shadowRoot.querySelector('.deadline-chip'));
  });

  test(
      'menu mark complete, view source, feedback guards, and deadline chip ' +
          'visibility',
      async () => {
        try {
          loadTimeData.overrideValues({kBugReportUrl: 'javascript:alert(1)'});
          await createItem({
            id: 'task-menu-guards',
            status: TaskStatus.kActive,
            deadlineLabel: 'Due today',
            sourceReferences: [
              createHistoryRef('chrome://settings', 'Settings'),
            ],
          });
          item.feedbackMode = true;
          await microtasksFinished();

          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          assertNull(query('#menuViewSourceButton'));
          assertNull(query('#menuFeedbackButton'));

          // Valid single reference falls back to OpenWindowProxyImpl.openUrl.
          updateModel({
            sourceReferences: [
              createHistoryRef('chrome://settings', 'Settings'),
              createHistoryRef('https://example.com/ref-1', 'Ref 1'),
            ],
          });
          await microtasksFinished();
          query<HTMLButtonElement>('#menuViewSourceButton')!.click();
          await microtasksFinished();
          assertFalse(query<CrActionMenuElement>('#menu')!.open);
          assertDeepEquals(
              ['https://example.com/ref-1'],
              openWindowProxy.getArgs('openUrl'));

          // Multiple references open each URL individually (without tab group).
          updateModel({
            title: 'Multi source',
            sourceReferences: [
              createHistoryRef('https://example.com/ref-1', 'Ref 1'),
              createHistoryRef('https://example.com/ref-2', 'Ref 2'),
            ],
          });
          await microtasksFinished();
          openWindowProxy.reset();
          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          query<HTMLButtonElement>('#menuViewSourceButton')!.click();
          await microtasksFinished();
          assertDeepEquals(
              ['https://example.com/ref-1', 'https://example.com/ref-2'],
              openWindowProxy.getArgs('openUrl'));
          assertEquals(0, launchpadHandler.getCallCount('openUrlsInTabGroup'));

          // View source(s) always opens sourceReferences even when
          // openTabAction_ is set.
          updateModel({
            actions: [createHumanAction('https://example.com/action', 'Open')],
          });
          await microtasksFinished();
          openWindowProxy.reset();
          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          query<HTMLButtonElement>('#menuViewSourceButton')!.click();
          await microtasksFinished();
          assertDeepEquals(
              ['https://example.com/ref-1', 'https://example.com/ref-2'],
              openWindowProxy.getArgs('openUrl'));

          // Exceeding MAX_URLS_TO_OPEN_IN_TAB_GROUP caps opened URLs.
          const manyRefs = Array.from(
              {length: MAX_URLS_TO_OPEN_IN_TAB_GROUP + 3},
              (_, i) =>
                  createHistoryRef(`https://example.com/ref-${i}`, `Ref ${i}`));
          updateModel({sourceReferences: manyRefs});
          await microtasksFinished();
          openWindowProxy.reset();
          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          query<HTMLButtonElement>('#menuViewSourceButton')!.click();
          await microtasksFinished();
          assertEquals(
              MAX_URLS_TO_OPEN_IN_TAB_GROUP,
              openWindowProxy.getCallCount('openUrl'));

          // Mark complete menu item updates status; deadline chip hides on
          // completed and dismissed items.
          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          query<HTMLButtonElement>('#menuMarkCompleteButton')!.click();
          assertDeepEquals(
              ['task-menu-guards', TaskStatus.kCompleted],
              await launchpadHandler.whenCalled('updateTaskStatus'));
          updateModel({status: TaskStatus.kCompleted});
          await microtasksFinished();
          assertNull(query('.deadline-chip'));
          updateModel({status: TaskStatus.kDismissed});
          await microtasksFinished();
          assertNull(query('.deadline-chip'));

          // Feedback menu item is hidden when feedbackMode is false and
          // disabled when disable_feedback is true (and clicking does not
          // open URL).
          loadTimeData.overrideValues({
            kBugReportUrl: 'https://issues.example.com/new',
          });
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          await createItem({id: 'task-fb-guards'});
          item.feedbackMode = false;
          await microtasksFinished();
          query<CrIconButtonElement>('#moreButton')!.click();
          await microtasksFinished();
          assertNull(query('#menuFeedbackButton'));

          item.feedbackMode = true;
          item.disable_feedback = true;
          await microtasksFinished();
          const feedbackBtn = query<HTMLButtonElement>('#menuFeedbackButton')!;
          assertTrue(feedbackBtn.disabled);
          openWindowProxy.reset();
          feedbackBtn.click();
          await microtasksFinished();
          assertEquals(0, openWindowProxy.getCallCount('openUrl'));
        } finally {
          loadTimeData.overrideValues({kBugReportUrl: ''});
        }
      });

  test(
      'feedback skips Mojo when id is empty or kLaunchpad is disabled',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          item = document.createElement('todo-item');
          updateModel({id: '', title: 'Missing id'});
          item.feedbackMode = true;
          let feedbackChangedCount = 0;
          item.addEventListener('feedback-changed', () => {
            feedbackChangedCount++;
          });
          document.body.appendChild(item);
          await microtasksFinished();

          query<CrIconButtonElement>('#thumbsUp')!.click();
          query<CrIconButtonElement>('#thumbsDown')!.click();
          await microtasksFinished();

          assertNull(item.liked);
          assertEquals(0, launchpadHandler.getCallCount('setTaskFeedback'));
          assertEquals(0, feedbackChangedCount);
          assertEquals(0, openedUrls.length);

          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          loadTimeData.overrideValues(
              {kLaunchpad: false, can_act_on_web: false});
          item = document.createElement('todo-item');
          updateModel({id: 'task-flag-off', title: 'Flag off'});
          item.feedbackMode = true;
          item.addEventListener('feedback-changed', () => {
            feedbackChangedCount++;
          });
          document.body.appendChild(item);
          await microtasksFinished();

          query<CrIconButtonElement>('#thumbsUp')!.click();
          await microtasksFinished();

          assertNull(item.liked);
          assertEquals(0, launchpadHandler.getCallCount('setTaskFeedback'));
          assertEquals(0, feedbackChangedCount);
          assertEquals(0, openedUrls.length);
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'thumb controls disable and reject duplicate clicks while updating',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          loadTimeData.overrideValues({
            kTaskLevelFeedbackFormUrl:
                'https://docs.google.com/forms/d/e/test/viewform',
          });
          const setResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.setResultFor('setTaskFeedback', setResolver.promise);
          const deleteResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.setResultFor(
              'deleteTaskFeedback', deleteResolver.promise);

          item = document.createElement('todo-item');
          updateModel({id: 'task-inflight-fb', title: 'Review doc'});
          item.feedbackMode = true;
          const events: Array<{todoId: string, liked: boolean | null}> = [];
          item.addEventListener('feedback-changed', (e: Event) => {
            events.push(
                (e as CustomEvent<{todoId: string, liked: boolean | null}>)
                    .detail);
          });
          document.body.appendChild(item);
          await microtasksFinished();

          const thumbsUp = query<CrIconButtonElement>('#thumbsUp')!;
          const thumbsDown = query<CrIconButtonElement>('#thumbsDown')!;

          thumbsUp.click();
          // Duplicate clicks while IPC is pending must be ignored.
          thumbsUp.click();
          thumbsDown.click();
          await microtasksFinished();

          assertTrue(thumbsUp.disabled);
          assertTrue(thumbsDown.disabled);
          assertEquals(1, launchpadHandler.getCallCount('setTaskFeedback'));
          assertEquals(0, launchpadHandler.getCallCount('deleteTaskFeedback'));
          assertEquals(true, item.liked);
          assertDeepEquals([{todoId: 'task-inflight-fb', liked: true}], events);
          assertEquals(0, openedUrls.length);

          setResolver.resolve({success: true});
          await microtasksFinished();

          assertFalse(thumbsUp.disabled);
          assertFalse(thumbsDown.disabled);
          assertEquals(1, openedUrls.length);

          thumbsUp.click();
          thumbsDown.click();
          await microtasksFinished();

          assertTrue(thumbsUp.disabled);
          assertTrue(thumbsDown.disabled);
          assertEquals(1, launchpadHandler.getCallCount('deleteTaskFeedback'));
          assertNull(item.liked);

          deleteResolver.resolve({success: true});
          await microtasksFinished();

          assertFalse(thumbsUp.disabled);
          assertFalse(thumbsDown.disabled);
          assertEquals(1, openedUrls.length);
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'setTaskFeedback and deleteTaskFeedback failures or rejections roll ' +
          'back feedback without opening form',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          loadTimeData.overrideValues({
            kTaskLevelFeedbackFormUrl:
                'https://docs.google.com/forms/d/e/test/viewform',
          });
          for (const mode of ['reject', 'false'] as const) {
            document.body.innerHTML = window.trustedTypes!.emptyHTML;
            const setResolver = new PromiseResolver<{success: boolean}>();
            launchpadHandler.resetResolver('setTaskFeedback');
            launchpadHandler.setResultFor(
                'setTaskFeedback', setResolver.promise);
            const deleteResolver = new PromiseResolver<{success: boolean}>();
            launchpadHandler.resetResolver('deleteTaskFeedback');
            launchpadHandler.setResultFor(
                'deleteTaskFeedback', deleteResolver.promise);

            item = document.createElement('todo-item');
            updateModel({id: `task-${mode}`, title: 'Review doc'});
            item.feedbackMode = true;
            const events: Array<{todoId: string, liked: boolean | null}> = [];
            item.addEventListener('feedback-changed', (e: Event) => {
              events.push(
                  (e as CustomEvent<{todoId: string, liked: boolean | null}>)
                      .detail);
            });
            document.body.appendChild(item);
            await microtasksFinished();

            query<CrIconButtonElement>('#thumbsUp')!.click();
            await launchpadHandler.whenCalled('setTaskFeedback');
            assertEquals(true, item.liked);

            if (mode === 'reject') {
              setResolver.reject(new Error('set failed'));
            } else {
              setResolver.resolve({success: false});
            }
            await microtasksFinished();
            assertNull(item.liked);
            assertEquals(0, openedUrls.length);

            // Simulate a pre-liked item whose delete RPC fails or rejects.
            item.liked = true;
            await microtasksFinished();
            query<CrIconButtonElement>('#thumbsUp')!.click();
            await launchpadHandler.whenCalled('deleteTaskFeedback');
            assertNull(item.liked);

            if (mode === 'reject') {
              deleteResolver.reject(new Error('delete failed'));
            } else {
              deleteResolver.resolve({success: false});
            }
            await microtasksFinished();
            assertTrue(item.liked);
            assertEquals(0, openedUrls.length);

            assertDeepEquals(
                [
                  {todoId: item.model.id, liked: true},
                  {todoId: item.model.id, liked: null},
                  {todoId: item.model.id, liked: null},
                  {todoId: item.model.id, liked: true},
                ],
                events);
          }
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'detached item mid-feedback IPC does not open feedback form',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          loadTimeData.overrideValues({
            kTaskLevelFeedbackFormUrl:
                'https://docs.google.com/forms/d/e/test/viewform',
          });
          const setResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.setResultFor('setTaskFeedback', setResolver.promise);

          item = document.createElement('todo-item');
          updateModel({id: 'task-detach', title: 'Review doc'});
          item.feedbackMode = true;
          document.body.appendChild(item);
          await microtasksFinished();

          query<CrIconButtonElement>('#thumbsUp')!.click();
          await launchpadHandler.whenCalled('setTaskFeedback');

          item.remove();
          setResolver.resolve({success: true});
          await microtasksFinished();

          assertEquals(0, openedUrls.length);
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'reusing or reattaching item resets feedback lock and ignores stale ' +
          'IPC settlement',
      async () => {
        const openedUrls: Array<{url: string, target?: string}> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
                        openedUrls.push({url: String(url), target});
                        return null;
                      }) as typeof window.open;

        try {
          loadTimeData.overrideValues({
            kTaskLevelFeedbackFormUrl:
                'https://docs.google.com/forms/d/e/test/viewform',
          });
          // Part 1: Reusing element for a new task ID while IPC is in flight.
          const firstResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.setResultFor(
              'setTaskFeedback', firstResolver.promise);

          item = document.createElement('todo-item');
          updateModel({id: 'task-old', title: 'Old task'});
          item.feedbackMode = true;
          const events: Array<{todoId: string, liked: boolean | null}> = [];
          item.addEventListener('feedback-changed', (e: Event) => {
            events.push(
                (e as CustomEvent<{todoId: string, liked: boolean | null}>)
                    .detail);
          });
          document.body.appendChild(item);
          await microtasksFinished();

          const thumbsUp = query<CrIconButtonElement>('#thumbsUp')!;
          const thumbsDown = query<CrIconButtonElement>('#thumbsDown')!;
          thumbsUp.click();
          await launchpadHandler.whenCalled('setTaskFeedback');
          assertTrue(thumbsUp.disabled);
          assertTrue(thumbsDown.disabled);

          // Changing `model.id` unlocks thumb controls immediately.
          updateModel({id: 'task-new', title: 'New task'});
          item.liked = null;
          await microtasksFinished();
          assertFalse(thumbsUp.disabled);
          assertFalse(thumbsDown.disabled);

          // Start a second IPC on the new task before the stale IPC settles.
          const secondResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.resetResolver('setTaskFeedback');
          launchpadHandler.setResultFor(
              'setTaskFeedback', secondResolver.promise);
          thumbsDown.click();
          await launchpadHandler.whenCalled('setTaskFeedback');
          assertTrue(thumbsUp.disabled);
          assertTrue(thumbsDown.disabled);

          // Stale failure/settlement from task-old must not unlock task-new or
          // roll back its rating or open the form.
          firstResolver.resolve({success: false});
          await microtasksFinished();
          assertTrue(thumbsUp.disabled);
          assertTrue(thumbsDown.disabled);
          assertEquals(false, item.liked);
          assertEquals(0, openedUrls.length);

          secondResolver.resolve({success: true});
          await microtasksFinished();
          assertFalse(thumbsUp.disabled);
          assertFalse(thumbsDown.disabled);
          assertEquals(1, openedUrls.length);

          // Part 2: Detaching and reattaching same task while IPC is pending.
          const thirdResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.resetResolver('setTaskFeedback');
          launchpadHandler.setResultFor(
              'setTaskFeedback', thirdResolver.promise);
          item.liked = null;
          await microtasksFinished();

          thumbsUp.click();
          await launchpadHandler.whenCalled('setTaskFeedback');
          assertTrue(thumbsUp.disabled);

          item.remove();
          document.body.appendChild(item);
          item.liked = null;
          await microtasksFinished();
          assertFalse(thumbsUp.disabled);
          assertFalse(thumbsDown.disabled);

          // Click again after reattach; pre-detach failure must not clear the
          // active lock or roll back the post-reattach rating.
          const fourthResolver = new PromiseResolver<{success: boolean}>();
          launchpadHandler.resetResolver('setTaskFeedback');
          launchpadHandler.setResultFor(
              'setTaskFeedback', fourthResolver.promise);
          thumbsDown.click();
          await launchpadHandler.whenCalled('setTaskFeedback');
          assertTrue(thumbsUp.disabled);

          thirdResolver.reject(new Error('stale failure'));
          await microtasksFinished();
          assertTrue(thumbsUp.disabled);
          assertEquals(false, item.liked);

          fourthResolver.resolve({success: true});
          await microtasksFinished();
          assertFalse(thumbsUp.disabled);
          assertEquals(2, openedUrls.length);
          assertDeepEquals(
              [
                {todoId: 'task-old', liked: true},
                {todoId: 'task-new', liked: false},
                {todoId: 'task-new', liked: true},
                {todoId: 'task-new', liked: false},
              ],
              events);
        } finally {
          window.open = origOpen;
        }
      });

  test(
      'fires task-status-updating synchronously for complete or dismiss',
      async () => {
        await createItem({id: 'task-toast', status: TaskStatus.kActive});
        const events: Array<{
          taskId: string,
          previousStatus: TaskStatus,
          newStatus: TaskStatus,
          promise: Promise<boolean>,
        }> = [];
        item.addEventListener('task-status-updating', (e: Event) => {
          events.push((e as CustomEvent<{
                         taskId: string,
                         previousStatus: TaskStatus,
                         newStatus: TaskStatus,
                         promise: Promise<boolean>,
                       }>).detail);
        });

        // Failure emits task-status-updating whose promise resolves to false.
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: false}));
        query<CrIconButtonElement>('#check-circle')!.click();
        assertEquals(1, events.length);
        assertFalse(await events[0]!.promise);
        await microtasksFinished();

        // Completing emits task-status-updating whose promise resolves to true.
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        query<CrIconButtonElement>('#check-circle')!.click();
        assertEquals(2, events.length);
        assertEquals('task-toast', events[1]!.taskId);
        assertEquals(TaskStatus.kActive, events[1]!.previousStatus);
        assertEquals(TaskStatus.kCompleted, events[1]!.newStatus);
        assertTrue(await events[1]!.promise);
        await microtasksFinished();

        // Dismissing emits task-status-updating.
        updateModel({status: TaskStatus.kActive});
        await microtasksFinished();
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        query<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        query<HTMLButtonElement>('#dismissButton')!.click();
        assertEquals(3, events.length);
        assertEquals(TaskStatus.kDismissed, events[2]!.newStatus);
        assertTrue(await events[2]!.promise);
        await microtasksFinished();

        // Marking active also emits task-status-updating.
        updateModel({status: TaskStatus.kCompleted});
        await microtasksFinished();
        launchpadHandler.resetResolver('updateTaskStatus');
        launchpadHandler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        query<CrIconButtonElement>('#undoButton')!.click();
        assertEquals(4, events.length);
        assertEquals(TaskStatus.kActive, events[3]!.newStatus);
        assertTrue(await events[3]!.promise);
        await microtasksFinished();
      });
});
