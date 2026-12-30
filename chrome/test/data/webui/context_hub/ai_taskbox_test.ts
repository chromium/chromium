// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/taskbox/ai_taskbox.js';

import {browserProxyFactory, PageHandlerRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import type {PageRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import {TaskStatus} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {LaunchpadAction, LaunchpadTask, SourceReference, TaskFeedback, TasksGenerationMetadata} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {AiTaskboxElement} from 'chrome://context-hub/taskbox/ai_taskbox.js';
import type {TodoItemElement} from 'chrome://context-hub/taskbox/todo_item.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrCollapseElement} from 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createGmailRef(messageUrl: string, subject = 'Mail'): SourceReference {
  return {
    gmail: {
      messageUrl,
      subject,
    },
  };
}

function createHistoryRef(url: string, title = 'Page'): SourceReference {
  return {
    chromeHistoryEntry: {
      url,
      title,
      visitTimestamp: {internalValue: 0n},
    },
  };
}

function createNowMojoTime(offsetMs = 0) {
  return {
    internalValue: BigInt(Date.now() + offsetMs) * 1000n + 11644473600000000n,
  };
}

function createMetadata(overrides: Partial<TasksGenerationMetadata> = {}):
    TasksGenerationMetadata {
  return {
    isGenerating: false,
    lastGenerationTime: null,
    hasError: false,
    ...overrides,
  };
}

function createHumanAction(
    targetUrl: string, label = 'Open link'): LaunchpadAction {
  return {
    label,
    payload: {
      humanAction: {targetUrl},
    },
  };
}

function createLaunchpadTask(overrides: Partial<LaunchpadTask>): LaunchpadTask {
  return {
    id: 'task-1',
    title: 'Default Task',
    description: 'Description',
    status: TaskStatus.kActive,
    score: 0.5,
    sourceReferences: [],
    actions: [createHumanAction('https://example.com/action')],
    deadlineLabel: '',
    ...overrides,
  };
}

suite('AiTaskboxLaunchpad', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let callbackRemote: PageRemote;
  let taskbox: AiTaskboxElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.setProperty('--todo-item-animations-disabled', '1');
    loadTimeData.overrideValues({
      kLaunchpad: true,
      can_act_on_web: false,
      userGivenName: '',
    });
    handler = TestMock.fromClass(PageHandlerRemote);
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    callbackRemote = remote;
    browserProxyFactory.setInstance(instance);
    handler.setResultFor(
        'getTasks', Promise.resolve({tasks: [], metadata: createMetadata()}));
    handler.setResultFor('updateTaskStatus', Promise.resolve({success: true}));
    handler.setResultFor('getTaskFeedbacks', Promise.resolve({feedbacks: []}));
    handler.setResultFor('setTaskFeedback', Promise.resolve({success: true}));
    handler.setResultFor(
        'deleteTaskFeedback', Promise.resolve({success: true}));
  });

  teardown(() => {
    document.body.style.removeProperty('--todo-item-animations-disabled');
  });

  async function createTaskbox() {
    taskbox = document.createElement('ai-taskbox');
    document.body.appendChild(taskbox);
    await microtasksFinished();
  }

  function $<T extends HTMLElement = HTMLElement>(selector: string): T|null {
    return taskbox.shadowRoot.querySelector<T>(selector);
  }

  function activeItems(): TodoItemElement[] {
    const activeList =
        taskbox.shadowRoot.querySelector('.todo-column > .todo-list');
    return activeList ?
        Array.from(activeList.querySelectorAll<TodoItemElement>('todo-item')) :
        [];
  }

  test('loads cached Launchpad tasks sorted by score', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [
        createLaunchpadTask({
          id: 'ws-low',
          title: 'Low Priority Mail',
          score: 0.4,
          sourceReferences: [createGmailRef('https://mail.google.com/1')],
        }),
        createLaunchpadTask({
          id: 'ws-high',
          title: 'High Priority Mail',
          score: 0.9,
          sourceReferences: [createGmailRef('https://mail.google.com/2')],
        }),
        createLaunchpadTask({
          id: 'ws-completed',
          title: 'Done Mail',
          status: TaskStatus.kCompleted,
          score: 0.8,
        }),
        createLaunchpadTask({
          id: 'ws-dismissed',
          title: 'Dismissed Mail',
          status: TaskStatus.kDismissed,
          score: 0.6,
          actions: [createHumanAction(
              'https://example.com/dismissed', 'Open dismissed')],
        }),
        createLaunchpadTask({
          id: 'hist-active',
          title: 'Resume Trip Research',
          score: 0.7,
          actions: [{
            label: 'Open research tabs',
            payload: {
              viewReferencesAction: {
                references: [createHistoryRef('https://example.com/trip')],
              },
            },
          }],
          sourceReferences: [createHistoryRef('https://example.com/trip')],
        }),
      ],
      metadata: createMetadata(),
    }));

    await createTaskbox();

    assertEquals(1, handler.getCallCount('getTasks'));

    const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
    assertFalse(refreshButton.disabled);

    // Active Workspace and History tasks render in one list sorted by score.
    const items = activeItems();
    assertDeepEquals(
        ['High Priority Mail', 'Resume Trip Research', 'Low Priority Mail'],
        items.map(el => el.model.title));
    for (const item of items) {
      assertFalse(item.disable_state_mgmt);
      assertFalse(item.disableRunTask);
      assertFalse(item.disable_feedback);
      assertEquals(1, item.model.actions.length);
    }
    assertEquals(
        'Open link',
        items[0]!.shadowRoot.querySelector(
                                '#openTabButton')!.textContent.trim());
    assertEquals(
        'Open research tabs',
        items[1]!.shadowRoot.querySelector(
                                '#openTabButton')!.textContent.trim());

    // Completed and dismissed sections also bind actions onto todo-item.
    const completedHeading = $('.completed-section .section-header-button')!;
    assertEquals('Completed', completedHeading.querySelector('.section-label')!.textContent.trim());
    assertEquals('1', completedHeading.querySelector('.section-count')!.textContent.trim());
    const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
        '.completed-todo-list todo-item')!;
    assertFalse(completedItem.disable_state_mgmt);
    assertEquals(1, completedItem.model.actions.length);
    assertTrue(!!completedItem.shadowRoot.querySelector('#undoButton'));

    const dismissedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
        '.dismissed-todo-list todo-item')!;
    assertFalse(dismissedItem.disable_state_mgmt);
    assertEquals(1, dismissedItem.model.actions.length);
    assertTrue(!!dismissedItem.shadowRoot.querySelector('#undoButton'));
  });

  test('clicking refresh calls generateTasks and updates list', async () => {
    await createTaskbox();

    const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
    const statusText = $('.last-updated-text')!;
    assertFalse(refreshButton.disabled);
    assertEquals(
        'Not updated yet', statusText.textContent.trim());
    assertEquals('No to-dos yet', $('.empty-title')!.textContent.trim());

    const resolver = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('generateTasks', resolver.promise);

    refreshButton.click();
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('generateTasks'));
    assertTrue(refreshButton.disabled);
    assertTrue(refreshButton.hidden);
    assertEquals('none', getComputedStyle(refreshButton).display);
    assertTrue(!!$('.spinner'));
    assertEquals('Refreshing...', statusText.textContent.trim());

    callbackRemote.onTasksGenerationStateChanged(
        createMetadata({isGenerating: true}));
    callbackRemote.onTasksChanged([
      createLaunchpadTask({
        id: 'generated-1',
        title: 'Generated Task',
        score: 0.95,
      }),
    ]);
    callbackRemote.onTasksGenerationStateChanged(
        createMetadata({lastGenerationTime: createNowMojoTime()}));
    await callbackRemote.$.flushForTesting();
    resolver.resolve({success: true});
    await microtasksFinished();

    assertFalse(refreshButton.disabled);
    assertFalse(refreshButton.hidden);
    assertNotEquals('none', getComputedStyle(refreshButton).display);
    assertFalse(!!$('.spinner'));
    assertEquals('Updated just now', statusText.textContent.trim());
    assertDeepEquals(
        ['Generated Task'], activeItems().map(el => el.model.title));
  });

  test(
      'disables run task and state management on cached items while refresh ' +
          'is in flight',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'cached-1',
              title: 'Cached Task',
              score: 0.8,
            }),
          ],
          metadata: createMetadata(),
        }));
        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', resolver.promise);

        await createTaskbox();

        assertEquals(1, activeItems().length);
        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertFalse(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);

        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        assertFalse(!!$('.skeleton-list'));
        assertTrue(!!$('.spinner'));
        assertTrue($<CrIconButtonElement>('#refreshButton')!.hidden);
        assertEquals(
            'You have 1 to-do to catch up on',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());
        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertTrue(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: createNowMojoTime()}));
        await callbackRemote.$.flushForTesting();
        resolver.resolve({success: true});
        await microtasksFinished();

        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertFalse(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);
      });

  test('clicking refresh shows error state on failure', async () => {
    await createTaskbox();
    handler.setResultFor('generateTasks', Promise.resolve({success: false}));

    $<CrIconButtonElement>('#refreshButton')!.click();
    await microtasksFinished();

    const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
    assertFalse(refreshButton.disabled);
    assertTrue(refreshButton.classList.contains('icon-refresh'));
    assertEquals('Refresh to-dos', refreshButton.getAttribute('title'));
    assertEquals('Refresh to-dos', refreshButton.getAttribute('aria-label'));
    assertEquals('Your to-dos', $('.greeting-title')!.textContent.trim());
    assertTrue(!!$('.empty-icon-circle.error'));
    assertNull($('.empty-clover-bg'));
    assertEquals(
        'cr:error',
        $('.empty-icon-circle.error cr-icon')!.getAttribute('icon'));
    assertEquals(
        'Couldn\'t update', $('.last-updated-text')!.textContent.trim());
    assertEquals(
        'Couldn\'t load your to-dos',
        $('.empty-title')!.textContent.trim());
    assertEquals(
        'Check your connection or try refreshing again in a moment.',
        $('.empty-subtitle')!.textContent.trim());

    const errorRefreshButton = $<CrButtonElement>('.empty-refresh-button')!;
    assertTrue(!!errorRefreshButton);
    assertTrue(!!errorRefreshButton.querySelector('.icon-refresh'));
    handler.setResultFor('generateTasks', Promise.resolve({success: true}));
    errorRefreshButton.click();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('generateTasks'));
  });

  test(
      'ignores stale getTasks when refresh starts before load resolves',
      async () => {
        const getTasksResolver = new PromiseResolver<
            {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        assertEquals(1, handler.getCallCount('getTasks'));

        // User triggers refresh before initial `getTasks()` resolves.
        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'fresh-1',
            title: 'Freshly Generated Task',
            score: 0.9,
          }),
        ]);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: createNowMojoTime()}));
        await callbackRemote.$.flushForTesting();
        generateResolver.resolve({success: true});
        await microtasksFinished();
        assertDeepEquals(
            ['Freshly Generated Task'],
            activeItems().map(el => el.model.title));

        // Late resolution of initial `getTasks()` must not clobber fresh tasks.
        getTasksResolver.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'stale-1',
              title: 'Stale Cached Task',
              score: 0.5,
            }),
          ],
          metadata: createMetadata(),
        });
        await microtasksFinished();

        assertDeepEquals(
            ['Freshly Generated Task'],
            activeItems().map(el => el.model.title));
      });

  test(
      'cached load with only completed tasks keeps placeholder consistent ' +
          'with unset generation time',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'done-1',
              title: 'Completed Cached Task',
              status: TaskStatus.kCompleted,
              score: 0.8,
            }),
          ],
          metadata: createMetadata(),
        }));

        await createTaskbox();

        assertEquals(0, activeItems().length);
        assertEquals(
            'Completed 1',
            $('.completed-section .section-header-button')!.textContent.replace(/\s+/g, ' ').trim());
        assertEquals(
            'Not updated yet',
            $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'No to-dos yet', $('.empty-title')!.textContent.trim());
        assertNull($('.empty-clover-bg'));

        // After an explicit generation returning no active tasks with a server
        // generation timestamp, both the timestamp and "You're all caught up!"
        // state update together.
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);
        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksChanged([]);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: createNowMojoTime()}));
        await callbackRemote.$.flushForTesting();
        generateResolver.resolve({success: true});
        await microtasksFinished();

        assertEquals(
            'Updated just now',
            $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'You\'re all caught up', $('.empty-title')!.textContent.trim());
        assertEquals(
            'New to-dos from your apps and tabs will show up here.',
            $('.empty-subtitle')!.textContent.trim());
        assertTrue(!!$('.empty-icon-circle.caught-up'));
        const cloverBg = $('.empty-clover-bg');
        assertTrue(!!cloverBg);
        assertEquals('context-hub:cookie', cloverBg.getAttribute('icon'));
        assertNull($('.empty-refresh-button'));
      });

  test('ignores stale getTasks across disconnect and reconnect', async () => {
    const firstLoadResolver = new PromiseResolver<
        {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
    handler.setResultFor('getTasks', firstLoadResolver.promise);

    await createTaskbox();
    assertEquals(1, handler.getCallCount('getTasks'));

    // Disconnect while the first `getTasks()` call is still in flight.
    taskbox.remove();

    const secondLoadResolver = new PromiseResolver<
        {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
    handler.setResultFor('getTasks', secondLoadResolver.promise);
    document.body.appendChild(taskbox);
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('getTasks'));

    secondLoadResolver.resolve({
      tasks: [
        createLaunchpadTask({
          id: 'reconnected-1',
          title: 'Reconnected Task',
          score: 0.9,
        }),
      ],
      metadata: createMetadata(),
    });
    await microtasksFinished();
    assertDeepEquals(
        ['Reconnected Task'], activeItems().map(el => el.model.title));

    // Late resolution from the prior connection must not overwrite tasks.
    firstLoadResolver.resolve({
      tasks: [
        createLaunchpadTask({
          id: 'stale-disconnected-1',
          title: 'Stale Disconnected Task',
          score: 0.5,
        }),
      ],
      metadata: createMetadata(),
    });
    await microtasksFinished();
    assertDeepEquals(
        ['Reconnected Task'], activeItems().map(el => el.model.title));
  });

  test(
      'ignores stale generateTasks across disconnect and reconnect',
      async () => {
        await createTaskbox();

        const firstGenerateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', firstGenerateResolver.promise);

        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertEquals(1, handler.getCallCount('generateTasks'));
        assertTrue(refreshButton.disabled);

        // Disconnect while generation is in flight, then reconnect.
        taskbox.remove();
        document.body.appendChild(taskbox);
        await microtasksFinished();
        assertFalse(refreshButton.disabled);

        // Start a new generation after reconnecting.
        const secondGenerateResolver =
            new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', secondGenerateResolver.promise);
        refreshButton.click();
        await microtasksFinished();
        assertEquals(2, handler.getCallCount('generateTasks'));
        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());

        // Stale failure from the disconnected generation must not clear the
        // new in-flight generation or surface an error.
        firstGenerateResolver.resolve({success: false});
        await microtasksFinished();
        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'fresh-reconnected-1',
            title: 'Fresh Reconnected Task',
            score: 0.95,
          }),
        ]);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: createNowMojoTime()}));
        await callbackRemote.$.flushForTesting();
        secondGenerateResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
        assertEquals(
            'Updated just now',
            $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Fresh Reconnected Task'],
            activeItems().map(el => el.model.title));
      });

  test(
      'disables refresh and skips getTasks when kLaunchpad is disabled',
      async () => {
        loadTimeData.overrideValues({
          kLaunchpad: false,
          can_act_on_web: false,
        });

        await createTaskbox();

        assertEquals(0, handler.getCallCount('getTasks'));
        assertEquals(0, handler.getCallCount('getTaskFeedbacks'));
        assertTrue($<CrIconButtonElement>('#refreshButton')!.disabled);
        assertTrue($<CrButtonElement>('.empty-refresh-button')!.disabled);
      });

  test(
      'disables refresh button on load when generation is already in flight',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({isGenerating: true}),
        }));

        await createTaskbox();

        assertEquals(1, handler.getCallCount('getTasks'));
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());

        refreshButton.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('generateTasks'));
      });

  test(
      'restores last generation time and error state from getTasks metadata',
      async () => {
        const nowMojoTime = createNowMojoTime();
        handler.setResultFor('getTasks', Promise.resolve({
          tasks:
              [createLaunchpadTask({id: 'lp-1', title: 'Launchpad 1P Task'})],
          metadata: createMetadata({lastGenerationTime: nowMojoTime}),
        }));

        await createTaskbox();
        assertEquals(
            'Updated just now',
            $('.last-updated-text')!.textContent.trim());

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({lastGenerationTime: nowMojoTime}),
        }));

        await createTaskbox();
        assertEquals(
            'Updated just now',
            $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'You\'re all caught up',
            $('.empty-title')!.textContent.trim());

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        handler.setResultFor('getTasks', Promise.resolve({
          tasks:
              [createLaunchpadTask({id: 'lp-1', title: 'Launchpad 1P Task'})],
          metadata: createMetadata({
            lastGenerationTime: nowMojoTime,
            hasError: true,
          }),
        }));

        await createTaskbox();
        assertEquals(
            'Couldn\'t update', $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'You have 1 to-do to catch up on',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());
      });

  test(
      'updates buttons and tasks from observer notifications across tabs',
      async () => {
        await createTaskbox();

        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        const statusText = $('.last-updated-text')!;
        assertFalse(refreshButton.disabled);

        // Another tab starts generating.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(refreshButton.disabled);
        assertEquals('Refreshing...', statusText.textContent.trim());

        // Another tab finishes generating with new tasks.
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'remote-1',
            title: 'Remote Generated Task',
            score: 0.9,
          }),
        ]);
        callbackRemote.onTasksGenerationStateChanged(createMetadata({
          lastGenerationTime: createNowMojoTime(),
        }));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertEquals('Updated just now', statusText.textContent.trim());
        assertDeepEquals(
            ['Remote Generated Task'], activeItems().map(el => el.model.title));
        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertFalse(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);

        // If another tab's generation fails, button re-enables without wiping
        // tasks.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);
        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertTrue(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({hasError: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
        assertFalse(activeItems()[0]!.disable_state_mgmt);
        assertFalse(activeItems()[0]!.disableRunTask);
        assertFalse(activeItems()[0]!.disable_feedback);
        assertEquals('Couldn\'t update', statusText.textContent.trim());
        assertDeepEquals(
            ['Remote Generated Task'], activeItems().map(el => el.model.title));
      });

  test('removes observer listeners on disconnect', async () => {
    await createTaskbox();

    const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
    const statusText = $('.last-updated-text')!;

    callbackRemote.onTasksChanged([
      createLaunchpadTask({
        id: 'before-disconnect-1',
        title: 'Before Disconnect Task',
        score: 0.9,
      }),
    ]);
    callbackRemote.onTasksGenerationStateChanged(createMetadata({
      lastGenerationTime: createNowMojoTime(),
    }));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(refreshButton.disabled);
    assertFalse(refreshButton.hidden);
    assertNotEquals('none', getComputedStyle(refreshButton).display);
    assertFalse(!!$('.spinner'));
    assertEquals('Updated just now', statusText.textContent.trim());
    assertDeepEquals(
        ['Before Disconnect Task'], activeItems().map(el => el.model.title));

    taskbox.remove();
    callbackRemote.onTasksChanged([
      createLaunchpadTask({
        id: 'after-disconnect-1',
        title: 'After Disconnect Task',
        score: 0.99,
      }),
    ]);
    callbackRemote.onTasksGenerationStateChanged(
        createMetadata({isGenerating: true}));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    assertFalse(refreshButton.disabled);
    assertFalse(refreshButton.hidden);
    assertNotEquals('none', getComputedStyle(refreshButton).display);
    assertFalse(!!$('.spinner'));
    assertEquals('Updated just now', statusText.textContent.trim());
    assertDeepEquals(
        ['Before Disconnect Task'], activeItems().map(el => el.model.title));
  });

  test(
      'ignores stale getTasks metadata when observer event arrives first',
      async () => {
        const getTasksResolver = new PromiseResolver<
            {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
        handler.setResultFor('getTasks', getTasksResolver.promise);

        await createTaskbox();

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        assertTrue(refreshButton.disabled);

        getTasksResolver.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'cached-1',
              title: 'Cached Task',
              score: 0.8,
            }),
          ],
          metadata: createMetadata(),
        });
        await microtasksFinished();

        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Cached Task'], activeItems().map(el => el.model.title));
      });

  test(
      'ignores stale getTasks metadata when refresh starts before load ' +
          'resolves',
      async () => {
        const getTasksResolver = new PromiseResolver<
            {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();

        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        getTasksResolver.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'cached-1',
              title: 'Cached Task',
              score: 0.8,
            }),
          ],
          metadata: createMetadata(),
        });
        await microtasksFinished();

        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Cached Task'], activeItems().map(el => el.model.title));

        generateResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
      });

  test(
      'ignores stale getTasks when onTasksChanged arrives before load resolves',
      async () => {
        const getTasksResolver = new PromiseResolver<
            {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
        handler.setResultFor('getTasks', getTasksResolver.promise);

        await createTaskbox();

        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'fresh-1',
            title: 'Fresh Observer Task',
            score: 0.9,
          }),
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertDeepEquals(
            ['Fresh Observer Task'], activeItems().map(el => el.model.title));

        getTasksResolver.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'stale-1',
              title: 'Stale Cached Task',
              score: 0.5,
            }),
          ],
          metadata: createMetadata(),
        });
        await microtasksFinished();

        assertDeepEquals(
            ['Fresh Observer Task'], activeItems().map(el => el.model.title));
      });

  test(
      'preserves cached tasks when refresh starts before load resolves and ' +
          'fails',
      async () => {
        const getTasksResolver = new PromiseResolver<
            {tasks: LaunchpadTask[], metadata: TasksGenerationMetadata}>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Failed refresh should not discard the pending cached getTasks() load.
        generateResolver.resolve({success: false});
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
        assertEquals(
            'Couldn\'t update', $('.last-updated-text')!.textContent.trim());

        getTasksResolver.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'cached-1',
              title: 'Cached Task',
              score: 0.8,
            }),
          ],
          metadata: createMetadata(),
        });
        await microtasksFinished();

        assertDeepEquals(
            ['Cached Task'], activeItems().map(el => el.model.title));
        assertEquals(
            'Couldn\'t update', $('.last-updated-text')!.textContent.trim());
      });

  test(
      'ignores delayed false generation state while generateTasks is pending',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Simulate a delayed false notification arriving over the Page pipe
        // while the PageHandler.generateTasks() call is still in flight.
        callbackRemote.onTasksGenerationStateChanged(createMetadata());
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());

        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'fresh-1',
            title: 'Generated Task',
            score: 0.9,
          }),
        ]);
        await callbackRemote.$.flushForTesting();
        generateResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
        assertDeepEquals(
            ['Generated Task'], activeItems().map(el => el.model.title));
      });

  test(
      'keeps refresh disabled when remote generation starts before local ' +
          'generateTasks resolves',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Generation 1 finishes in the browser and Generation 2 immediately
        // starts remotely before the Generation 1 RPC reply arrives.
        callbackRemote.onTasksGenerationStateChanged(createMetadata());
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Generation 1 reply settling must not re-enable controls while
        // Generation 2 is still active remotely.
        generateResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(refreshButton.disabled);
        assertEquals(
            'Refreshing...', $('.last-updated-text')!.textContent.trim());

        // Controls re-enable once Generation 2 finishes.
        callbackRemote.onTasksGenerationStateChanged(createMetadata());
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(refreshButton.disabled);
      });

  test(
      'ignores stale generateTasks reply when remote Generation 2 fails ' +
          'first',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Generation 1 completes over the observer pipe, then Generation 2
        // starts and fails remotely before Generation 1's RPC reply settles.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksGenerationStateChanged(createMetadata());
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({hasError: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Generation 1's late success reply must not overwrite Generation 2's
        // remote error.
        generateResolver.resolve({success: true});
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertEquals(
            'Couldn\'t update', $('.last-updated-text')!.textContent.trim());
        assertEquals(0, activeItems().length);
      });

  test(
      'ignores stale generateTasks failure when remote Generation 2 ' +
          'succeeds first',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Generation 1 fails over the observer pipe, then Generation 2 starts
        // and succeeds remotely before Generation 1's RPC reply settles.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({hasError: true}));
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'gen2-1',
            title: 'Generation 2 Task',
            score: 0.95,
          }),
        ]);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: createNowMojoTime()}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Generation 1's late failure reply must not overwrite Generation 2's
        // tasks or surface an error.
        generateResolver.resolve({success: false});
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertEquals(
            'Updated just now',
            $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Generation 2 Task'], activeItems().map(el => el.model.title));
      });

  test(
      'preserves browser-authoritative timestamp when observer completes ' +
          'before generateTasks resolves',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Normal LaunchpadService ordering: observer updates arrive before the
        // `generateTasks()` RPC callback settles.
        const fiveMinutesAgoMojoTime = createNowMojoTime(-5 * 60 * 1000);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'observer-1',
            title: 'Observer Task',
            score: 0.9,
          }),
        ]);
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: fiveMinutesAgoMojoTime}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Resolving `generateTasks()` must not overwrite the browser timestamp
        // with renderer `new Date()`.
        generateResolver.resolve({success: true});
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertEquals(
            'Updated 5m ago',
            $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Observer Task'], activeItems().map(el => el.model.title));
      });

  test(
      'does not fabricate last updated time when server omits ' +
          'lastGenerationTime',
      async () => {
        const generateResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', generateResolver.promise);

        await createTaskbox();
        const refreshButton = $<CrIconButtonElement>('#refreshButton')!;
        refreshButton.click();
        await microtasksFinished();
        assertTrue(refreshButton.disabled);

        // Even if `generateTasks()` succeeds without an observer timestamp, the
        // UI must not fabricate a client-side `new Date()` timestamp.
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'no-timestamp-1',
            title: 'Task Without Timestamp',
            score: 0.9,
          }),
        ]);
        await callbackRemote.$.flushForTesting();
        generateResolver.resolve({success: true});
        await microtasksFinished();

        assertFalse(refreshButton.disabled);
        assertEquals(
            'Not updated yet',
            $('.last-updated-text')!.textContent.trim());
        assertDeepEquals(
            ['Task Without Timestamp'],
            activeItems().map(el => el.model.title));

        // When an observer update arrives with `lastGenerationTime: null`, the
        // status remains unset.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: null}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(
            'Not updated yet',
            $('.last-updated-text')!.textContent.trim());
      });

  test(
      'clears existing last updated time and placeholder when server omits ' +
          'lastGenerationTime',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({
            lastGenerationTime: createNowMojoTime(-5 * 60 * 1000),
          }),
        }));

        await createTaskbox();
        assertEquals(
            'Updated 5m ago',
            $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'You\'re all caught up',
            $('.empty-title')!.textContent.trim());

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({lastGenerationTime: null}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertEquals(
            'Not updated yet',
            $('.last-updated-text')!.textContent.trim());
        assertEquals(
            'No to-dos yet', $('.empty-title')!.textContent.trim());
        assertNull($('.empty-clover-bg'));
      });

  test('treats invalid lastGenerationTime values as absent', async () => {
    for (const invalidTime
             of [{internalValue: 0n},
                 {internalValue: -1n},
                 {internalValue: 9223372036854775807n},
    ]) {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      handler.setResultFor('getTasks', Promise.resolve({
        tasks: [],
        metadata: createMetadata({lastGenerationTime: invalidTime}),
      }));

      await createTaskbox();
      assertEquals(
          'Not updated yet',
          $('.last-updated-text')!.textContent.trim());
      assertEquals(
          'No to-dos yet', $('.empty-title')!.textContent.trim());
    }
  });

  test('renders header count with plural and singular to-do text', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [
        createLaunchpadTask({id: 'task-1', title: 'Task 1'}),
        createLaunchpadTask({id: 'task-2', title: 'Task 2'}),
      ],
      metadata: createMetadata(),
    }));
    const generateResolver = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('generateTasks', generateResolver.promise);

    await createTaskbox();

    const header = $('h1')!;
    const normalize = (s: string) => s.replace(/\s+/g, ' ').trim();
    assertEquals(
        'You have 2 to-dos to catch up on', normalize(header.textContent));

    $<CrIconButtonElement>('#refreshButton')!.click();
    await microtasksFinished();
    callbackRemote.onTasksChanged([
      createLaunchpadTask({id: 'task-1', title: 'Task 1'}),
    ]);
    await callbackRemote.$.flushForTesting();
    generateResolver.resolve({success: true});
    await microtasksFinished();
    assertEquals(
        'You have 1 to-do to catch up on', normalize(header.textContent));

    callbackRemote.onTasksChanged([]);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('You have 0 to-dos', normalize(header.textContent));
  });

  test('formats last updated time in hours and days', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [],
      metadata: createMetadata({
        lastGenerationTime: createNowMojoTime(-3 * 60 * 60 * 1000),
      }),
    }));
    await createTaskbox();
    assertEquals(
        'Updated 3h ago', $('.last-updated-text')!.textContent.trim());

    callbackRemote.onTasksGenerationStateChanged(createMetadata({
      lastGenerationTime: createNowMojoTime(-2 * 24 * 60 * 60 * 1000),
    }));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        'Updated 2d ago', $('.last-updated-text')!.textContent.trim());
  });

  test('feedback mode is enabled by default and toggleable', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [createLaunchpadTask({id: 'task-1', title: 'Task 1'})],
      metadata: createMetadata(),
    }));
    await createTaskbox();

    assertTrue(taskbox.feedbackModeEnabled);

    const firstItem = activeItems()[0]!;
    assertTrue(firstItem.feedbackMode);
    assertTrue(!!firstItem.shadowRoot.querySelector('.thumb-group'));

    taskbox.feedbackModeEnabled = false;
    await microtasksFinished();

    assertFalse(firstItem.feedbackMode);
    assertNull(firstItem.shadowRoot.querySelector('.thumb-group'));

    taskbox.feedbackModeEnabled = true;
    await microtasksFinished();

    assertTrue(firstItem.feedbackMode);
    assertTrue(!!firstItem.shadowRoot.querySelector('.thumb-group'));
  });

  test('feedback-changed event updates item liked state', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [createLaunchpadTask({id: 'task-1', title: 'Task 1'})],
      metadata: createMetadata(),
    }));
    await createTaskbox();

    const firstItem = activeItems()[0]!;
    assertNull(firstItem.liked);

    firstItem.fire('feedback-changed', {todoId: 'task-1', liked: true});
    await microtasksFinished();
    assertEquals(true, firstItem.liked);

    firstItem.fire('feedback-changed', {todoId: 'task-1', liked: null});
    await microtasksFinished();
    assertNull(firstItem.liked);
  });
  test(
      'status actions call updateTaskStatus and move items on onTasksChanged',
      async () => {
        const task1 =
            createLaunchpadTask({id: 'task-1', title: 'Task 1', score: 0.9});
        const task2 =
            createLaunchpadTask({id: 'task-2', title: 'Task 2', score: 0.8});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1, task2],
          metadata: createMetadata(),
        }));
        await createTaskbox();

        // Mark task-1 completed via check-circle.
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));

        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kCompleted},
          task2,
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertDeepEquals(['Task 2'], activeItems().map(el => el.model.title));
        assertEquals(
            'Completed 1',
            $('.completed-section .section-header-button')!.textContent.replace(/\s+/g, ' ').trim());

        // Mark task-1 active again from Completed section.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.completed-todo-list todo-item')!;
        completedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kActive],
            await handler.whenCalled('updateTaskStatus'));

        callbackRemote.onTasksChanged([task1, task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertDeepEquals(
            ['Task 1', 'Task 2'], activeItems().map(el => el.model.title));
        assertEquals(
            'Completed 0',
            $('.completed-section .section-header-button')!.textContent.replace(/\s+/g, ' ').trim());

        // Dismiss task-2 via more menu.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const task2Item = activeItems()[1]!;
        task2Item.shadowRoot.querySelector<CrIconButtonElement>(
                                '#moreButton')!.click();
        await microtasksFinished();
        task2Item.shadowRoot.querySelector<HTMLButtonElement>(
                                '#dismissButton')!.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kDismissed],
            await handler.whenCalled('updateTaskStatus'));

        callbackRemote.onTasksChanged([
          task1,
          {...task2, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertDeepEquals(['Task 1'], activeItems().map(el => el.model.title));
        assertEquals(
            'Dismissed 1',
            $('.dismissed-section .section-header-button')!.textContent.replace(/\s+/g, ' ').trim());

        // Mark task-2 active again from Dismissed section.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const dismissedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.dismissed-todo-list todo-item')!;
        dismissedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        dismissedItem.shadowRoot
            .querySelector<HTMLButtonElement>('#menuMarkActiveButton')!.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kActive],
            await handler.whenCalled('updateTaskStatus'));

        callbackRemote.onTasksChanged([task1, task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        assertDeepEquals(
            ['Task 1', 'Task 2'], activeItems().map(el => el.model.title));
        assertEquals(
            'Dismissed 0',
            $('.dismissed-section .section-header-button')!.textContent.replace(/\s+/g, ' ').trim());
      });
  test(
      'renders active deadlineLabel chip and updates via onTasksChanged',
      async () => {
        const taskWithDeadline = createLaunchpadTask({
          id: 'task-with-deadline',
          title: 'Task With Deadline',
          deadlineLabel: 'Due today',
        });
        const taskWithoutDeadline = createLaunchpadTask({
          id: 'task-without-deadline',
          title: 'Task Without Deadline',
          deadlineLabel: '',
        });
        const completedTask = createLaunchpadTask({
          id: 'completed-task',
          title: 'Completed Task',
          status: TaskStatus.kCompleted,
          deadlineLabel: '',
        });

        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [taskWithDeadline, taskWithoutDeadline, completedTask],
          metadata: createMetadata(),
        }));
        await createTaskbox();

        const items = activeItems();
        assertEquals(2, items.length);
        const firstChip = items[0]!.shadowRoot.querySelector('.deadline-chip');
        assertTrue(!!firstChip);
        assertEquals('Due today', firstChip.textContent.trim());
        assertNull(items[1]!.shadowRoot.querySelector('.deadline-chip'));

        const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.completed-todo-list todo-item');
        assertTrue(!!completedItem);
        assertNull(completedItem.shadowRoot.querySelector('.deadline-chip'));

        // Backend pushes updated label and drops expired tasks via
        // onTasksChanged.
        callbackRemote.onTasksChanged([
          createLaunchpadTask({
            id: 'task-with-deadline',
            title: 'Task With Deadline',
            deadlineLabel: 'Due in 1 min',
          }),
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        const updatedItems = activeItems();
        assertEquals(1, updatedItems.length);
        assertEquals(
            'Due in 1 min',
            updatedItems[0]!.shadowRoot.querySelector('.deadline-chip')!
                .textContent.trim());
      });


  test(
      'clears feedbacks on regeneration and preserves them on failure or ' +
          'status updates',
      async () => {
        const task1 = createLaunchpadTask({id: 'task-1', title: 'Task 1'});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1],
          metadata: createMetadata(),
        }));
        handler.setResultFor('getTaskFeedbacks', Promise.resolve({
          feedbacks: [{taskId: 'task-1', liked: true}],
        }));

        await createTaskbox();
        assertEquals(true, activeItems()[0]!.liked);

        // Status updates emit onTasksChanged without clearing cached
        // feedbacks across completed and dismissed sections too.
        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kCompleted},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.completed-todo-list todo-item')!;
        assertEquals(true, completedItem.liked);
        assertFalse(completedItem.disable_feedback);

        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        const dismissedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.dismissed-todo-list todo-item')!;
        assertEquals(true, dismissedItem.liked);
        assertFalse(dismissedItem.disable_feedback);

        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(true, activeItems()[0]!.liked);

        // Failed regeneration preserves cached feedbacks.
        handler.setResultFor(
            'generateTasks', Promise.resolve({success: false}));
        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        assertEquals(true, activeItems()[0]!.liked);

        // Successful regeneration clears feedbacks in the browser before
        // onTasksChanged fires.
        handler.setResultFor(
            'getTaskFeedbacks', Promise.resolve({feedbacks: []}));
        handler.setResultFor('generateTasks', Promise.resolve({success: true}));
        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertNull(activeItems()[0]!.liked);

        // Feedback set on new task is cleared when onTasksChanged fires from
        // another tab's regeneration.
        activeItems()[0]!.fire(
            'feedback-changed', {todoId: 'task-1', liked: false});
        await microtasksFinished();
        assertEquals(false, activeItems()[0]!.liked);

        handler.setResultFor(
            'getTaskFeedbacks', Promise.resolve({feedbacks: []}));
        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertNull(activeItems()[0]!.liked);
      });

  test('preserves cached feedbacks when getTaskFeedbacks rejects', async () => {
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [createLaunchpadTask({id: 'task-1', title: 'Task 1'})],
      metadata: createMetadata(),
    }));
    handler.setResultFor('getTaskFeedbacks', Promise.resolve({
      feedbacks: [{taskId: 'task-1', liked: true}],
    }));

    await createTaskbox();
    assertEquals(true, activeItems()[0]!.liked);

    const rejectResolver = new PromiseResolver<{feedbacks: TaskFeedback[]}>();
    handler.setResultFor('getTaskFeedbacks', rejectResolver.promise);
    callbackRemote.onTasksChanged([
      createLaunchpadTask({id: 'task-1', title: 'Task 1'}),
    ]);
    await callbackRemote.$.flushForTesting();
    await handler.whenCalled('getTaskFeedbacks');
    rejectResolver.reject(new Error('IPC failure'));
    await microtasksFinished();

    assertEquals(true, activeItems()[0]!.liked);
  });

  test(
      'onTaskFeedbacksChanged syncs feedback across active, completed, and ' +
          'dismissed sections without reload',
      async () => {
        const task1 =
            createLaunchpadTask({id: 'task-1', title: 'Task 1', score: 0.9});
        const task2 = createLaunchpadTask({
          id: 'task-2',
          title: 'Task 2',
          status: TaskStatus.kCompleted,
          score: 0.6,
        });
        const task3 = createLaunchpadTask({
          id: 'task-3',
          title: 'Task 3',
          status: TaskStatus.kDismissed,
          score: 0.3,
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1, task2, task3],
          metadata: createMetadata(),
        }));
        await createTaskbox();

        const completedItem = () => {
          return taskbox.shadowRoot.querySelector<TodoItemElement>(
              '.completed-todo-list todo-item')!;
        };
        const dismissedItem = () => {
          return taskbox.shadowRoot.querySelector<TodoItemElement>(
              '.dismissed-todo-list todo-item')!;
        };

        assertNull(activeItems()[0]!.liked);
        assertNull(completedItem().liked);
        assertNull(dismissedItem().liked);

        // Remote tab sets ratings across sections without onTasksChanged.
        callbackRemote.onTaskFeedbacksChanged([
          {taskId: 'task-1', liked: true},
          {taskId: 'task-2', liked: false},
          {taskId: 'task-3', liked: true},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(true, activeItems()[0]!.liked);
        assertEquals(false, completedItem().liked);
        assertEquals(true, dismissedItem().liked);

        // Remote tab deletes task-1 rating and updates task-2 rating.
        callbackRemote.onTaskFeedbacksChanged([
          {taskId: 'task-2', liked: true},
          {taskId: 'task-3', liked: true},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertNull(activeItems()[0]!.liked);
        assertEquals(true, completedItem().liked);
        assertEquals(true, dismissedItem().liked);

        // Remote regeneration clears feedback cache.
        callbackRemote.onTaskFeedbacksChanged([]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertNull(activeItems()[0]!.liked);
        assertNull(completedItem().liked);
        assertNull(dismissedItem().liked);
      });

  test(
      'first-run empty refresh button triggers generateTasks and shows ' +
          'skeleton while generating',
      async () => {
        await createTaskbox();

        const emptyRefreshButton = $<CrButtonElement>('.empty-refresh-button')!;
        assertTrue(!!emptyRefreshButton);
        assertFalse(emptyRefreshButton.disabled);

        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', resolver.promise);

        emptyRefreshButton.click();
        await microtasksFinished();

        assertEquals(1, handler.getCallCount('generateTasks'));
        assertTrue(!!$('.skeleton-list'));
        assertEquals(
            3, taskbox.shadowRoot.querySelectorAll('.skeleton-card').length);
        assertEquals(
            'Finding your to-dos...',
            $('.greeting-title')!.textContent.trim());

        resolver.resolve({success: true});
        await microtasksFinished();

        const restoredButton = $<CrButtonElement>('.empty-refresh-button')!;
        assertTrue(!!restoredButton);
        assertFalse(restoredButton.disabled);
      });

  test(
      'empty completed and dismissed sections toggle aria-expanded and ' +
          'reveal helper copy',
      async () => {
        await createTaskbox();

        const completedBtn =
            $<HTMLButtonElement>('.completed-section .section-header-button')!;
        const completedCollapse =
            $<CrCollapseElement>('.completed-section cr-collapse')!;
        const dismissedBtn =
            $<HTMLButtonElement>('.dismissed-section .section-header-button')!;
        const dismissedCollapse =
            $<CrCollapseElement>('.dismissed-section cr-collapse')!;

        assertEquals('false', completedBtn.getAttribute('aria-expanded'));
        assertFalse(completedCollapse.opened);
        assertEquals('false', dismissedBtn.getAttribute('aria-expanded'));
        assertFalse(dismissedCollapse.opened);

        completedBtn.click();
        await microtasksFinished();
        assertEquals('true', completedBtn.getAttribute('aria-expanded'));
        assertTrue(completedCollapse.opened);
        assertEquals(
            'To-dos you finish show up here.',
            $('.completed-section .empty-section-copy')!.textContent.trim());

        completedBtn.click();
        await microtasksFinished();
        assertEquals('false', completedBtn.getAttribute('aria-expanded'));
        assertFalse(completedCollapse.opened);

        dismissedBtn.click();
        await microtasksFinished();
        assertEquals('true', dismissedBtn.getAttribute('aria-expanded'));
        assertTrue(dismissedCollapse.opened);
        assertEquals(
            'To-dos you dismiss show up here.',
            $('.dismissed-section .empty-section-copy')!.textContent.trim());

        dismissedBtn.click();
        await microtasksFinished();
        assertEquals('false', dismissedBtn.getAttribute('aria-expanded'));
        assertFalse(dismissedCollapse.opened);
      });

  test(
      'non-empty completed and dismissed sections toggle cleanly', async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [
            createLaunchpadTask({
              id: 'done-1',
              title: 'Done Task',
              status: TaskStatus.kCompleted,
            }),
            createLaunchpadTask({
              id: 'dismissed-1',
              title: 'Dismissed Task',
              status: TaskStatus.kDismissed,
            }),
          ],
          metadata: createMetadata(),
        }));
        await createTaskbox();

        const completedBtn =
            $<HTMLButtonElement>('.completed-section .section-header-button')!;
        const completedCollapse =
            $<CrCollapseElement>('.completed-section cr-collapse')!;
        const dismissedBtn =
            $<HTMLButtonElement>('.dismissed-section .section-header-button')!;
        const dismissedCollapse =
            $<CrCollapseElement>('.dismissed-section cr-collapse')!;

        assertEquals('false', completedBtn.getAttribute('aria-expanded'));
        assertFalse(completedCollapse.opened);
        assertEquals('false', dismissedBtn.getAttribute('aria-expanded'));
        assertFalse(dismissedCollapse.opened);

        completedBtn.click();
        await microtasksFinished();
        assertEquals('true', completedBtn.getAttribute('aria-expanded'));
        assertTrue(completedCollapse.opened);
        assertEquals(
            1,
            taskbox.shadowRoot
                .querySelectorAll('.completed-todo-list todo-item')
                .length);

        dismissedBtn.click();
        await microtasksFinished();
        assertEquals('true', dismissedBtn.getAttribute('aria-expanded'));
        assertTrue(dismissedCollapse.opened);
        assertEquals(
            1,
            taskbox.shadowRoot
                .querySelectorAll('.dismissed-todo-list todo-item')
                .length);
      });

  test(
      'shows undo toast on complete or dismiss and restores previous status',
      async () => {
        const task1 = createLaunchpadTask({
          id: 'task-1',
          title: 'Task 1',
          status: TaskStatus.kActive,
          score: 0.9,
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1],
          metadata: createMetadata(),
        }));
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        await createTaskbox();

        const toast = $<CrToastElement>('#undoToast')!;
        const undoBtn = $<CrButtonElement>('#undoToastButton')!;
        assertFalse(toast.open);

        // Completing a task opens the undo toast.
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do marked as done',
            $('.undo-toast-message')!.textContent.trim());

        // Clicking Undo restores previous status and hides the toast.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        undoBtn.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kActive],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertFalse(toast.open);

        // Simulate backend status update returning task-1 to active.
        callbackRemote.onTasksChanged([{...task1}]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        // Dismissing a task opens the undo toast with dismiss copy.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        activeItems()[0]!.shadowRoot
            .querySelector<HTMLButtonElement>('#dismissButton')!.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kDismissed],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        // Failed undo keeps toast open and re-enables the button.
        handler.resetResolver('updateTaskStatus');
        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', resolver.promise);
        undoBtn.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kActive],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertTrue(undoBtn.disabled);

        resolver.resolve({success: false});
        await microtasksFinished();
        assertFalse(undoBtn.disabled);
        assertTrue(toast.open);

        // Rejected undo also re-enables button and keeps toast open.
        handler.resetResolver('updateTaskStatus');
        const rejectResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', rejectResolver.promise);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(undoBtn.disabled);

        rejectResolver.reject(new Error('undo failed'));
        await microtasksFinished();
        assertFalse(undoBtn.disabled);
        assertTrue(toast.open);

        // isGeneratingGmailTodos_ keeps #undoToastButton enabled so undo works
        // during generation.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(undoBtn.disabled);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertFalse(toast.open);

        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: false}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(undoBtn.disabled);

        // Failed or rejected status update keeps undo toast closed.
        toast.hide();
        await microtasksFinished();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: false}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertFalse(toast.open);

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.reject(new Error('ipc failed')));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertFalse(toast.open);
      });

  test(
      'undo toast handles dismissed completed item, stale undo epoch, and ' +
          'item unmount mid-IPC',
      async () => {
        const task1 = createLaunchpadTask({
          id: 'task-1',
          title: 'Task 1',
          status: TaskStatus.kActive,
          score: 0.9,
        });
        const task2 = createLaunchpadTask({
          id: 'task-2',
          title: 'Task 2',
          status: TaskStatus.kCompleted,
          score: 0.8,
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1, task2],
          metadata: createMetadata(),
        }));
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        await createTaskbox();

        const toast = $<CrToastElement>('#undoToast')!;
        const undoBtn = $<CrButtonElement>('#undoToastButton')!;

        // 1. Dismissing a completed item and clicking Undo restores kCompleted.
        const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.completed-todo-list todo-item')!;
        completedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        completedItem.shadowRoot
            .querySelector<HTMLButtonElement>('#dismissButton')!.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kDismissed],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        undoBtn.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertFalse(toast.open);

        // 2. Completing task-1 while an earlier undo IPC is in flight: stale
        // undo resolution must not clear or hide the newer toast.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        handler.resetResolver('updateTaskStatus');
        const staleUndoResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', staleUndoResolver.promise);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(undoBtn.disabled);

        // Now dismiss task-2 (completed) while stale undo is still pending.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        completedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        completedItem.shadowRoot
            .querySelector<HTMLButtonElement>('#dismissButton')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);
        assertFalse(undoBtn.disabled);
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        // Resolving stale undo must not hide task-2's toast or clear its undo.
        staleUndoResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        // 3. Item unmounted by onTasksChanged before updateTaskStatus resolves
        // still opens the undo toast.
        callbackRemote.onTasksChanged([{...task1}, task2]);
        await callbackRemote.$.flushForTesting();
        toast.hide();
        await microtasksFinished();
        handler.resetResolver('updateTaskStatus');
        const detachedResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', detachedResolver.promise);
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');

        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kCompleted},
          task2,
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(0, activeItems().length);

        detachedResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do marked as done',
            $('.undo-toast-message')!.textContent.trim());

        // 4. Failed status update while an earlier undo is in flight does not
        // prevent the in-flight undo from clearing/hiding the toast.
        handler.resetResolver('updateTaskStatus');
        const inFlightUndo = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', inFlightUndo.promise);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(undoBtn.disabled);

        handler.resetResolver('updateTaskStatus');
        const failedUpdate = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', failedUpdate.promise);
        completedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        completedItem.shadowRoot
            .querySelector<HTMLButtonElement>('#dismissButton')!.click();
        await handler.whenCalled('updateTaskStatus');

        inFlightUndo.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);

        failedUpdate.resolve({success: false});
        await microtasksFinished();
        assertFalse(toast.open);

        // 5. Completing a dismissed item via #check-circle and undoing
        // restores TaskStatus.kDismissed.
        callbackRemote.onTasksChanged([
          task1,
          {...task2, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        const dismissedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.dismissed-todo-list todo-item')!;
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        dismissedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertTrue(toast.open);

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        undoBtn.click();
        assertDeepEquals(
            ['task-2', TaskStatus.kDismissed],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertFalse(toast.open);

        // 6. Disconnecting AiTaskboxElement mid-IPC hides the toast and cancels
        // pending toast updates.
        handler.resetResolver('updateTaskStatus');
        const disconnectResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', disconnectResolver.promise);
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');

        taskbox.remove();
        disconnectResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);
        assertEquals('', $('.undo-toast-message')!.textContent.trim());
      });

  test(
      'undo toast ignores stale overlapping updates and clears when target ' +
          'is restored or removed',
      async () => {
        const task1 = createLaunchpadTask({
          id: 'task-1',
          title: 'Task 1',
          status: TaskStatus.kActive,
          score: 0.9,
        });
        const task2 = createLaunchpadTask({
          id: 'task-2',
          title: 'Task 2',
          status: TaskStatus.kCompleted,
          score: 0.8,
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1, task2],
          metadata: createMetadata(),
        }));
        await createTaskbox();

        const toast = $<CrToastElement>('#undoToast')!;
        assertEquals(5000, toast.duration);

        // 1. Overlapping task-status-updating events: older resolution is
        // ignored by taskStatusUpdateEpoch_.
        const firstUpdate = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', firstUpdate.promise);
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const completedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.completed-todo-list todo-item')!;
        completedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#moreButton')!.click();
        await microtasksFinished();
        completedItem.shadowRoot
            .querySelector<HTMLButtonElement>('#dismissButton')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        firstUpdate.resolve({success: true});
        await microtasksFinished();
        assertEquals(
            '1 to-do dismissed', $('.undo-toast-message')!.textContent.trim());

        // 2. Manually restoring the pending undo task to kActive hides toast.
        callbackRemote.onTasksChanged([
          task1,
          {...task2, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        const dismissedItem = taskbox.shadowRoot.querySelector<TodoItemElement>(
            '.dismissed-todo-list todo-item')!;
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        dismissedItem.shadowRoot
            .querySelector<CrIconButtonElement>('#undoButton')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertFalse(toast.open);

        // 3. Removing the pending undo task via onTasksChanged hides toast.
        callbackRemote.onTasksChanged([
          {...task1},
          {...task2, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        callbackRemote.onTasksChanged([task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(toast.open);

        // 3b. Externally restoring the pending undo task to previousStatus via
        // onTasksChanged hides the toast.
        callbackRemote.onTasksChanged([task1, task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kActive},
          task2,
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(toast.open);

        // 3c. Deleting the task via onTasksChanged while updateTaskStatus is in
        // flight prevents the undo toast from opening when it resolves.
        handler.resetResolver('updateTaskStatus');
        const removedResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', removedResolver.promise);
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');

        callbackRemote.onTasksChanged([task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        removedResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);

        // 4. Removing the pending undo task while an undo IPC is in flight
        // hides the toast and ignores the stale undo resolution.
        callbackRemote.onTasksChanged([task1, task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        const inFlightUndo = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', inFlightUndo.promise);
        const undoBtn = $<CrButtonElement>('#undoToastButton')!;
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        assertTrue(undoBtn.disabled);

        callbackRemote.onTasksChanged([task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(toast.open);
        assertFalse(undoBtn.disabled);

        inFlightUndo.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);
        assertFalse(undoBtn.disabled);

        // 5. Disconnecting AiTaskboxElement while an undo IPC is in flight
        // hides the toast and ignores the stale undo resolution.
        callbackRemote.onTasksChanged([task1, task2]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        const disconnectUndo = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', disconnectUndo.promise);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        assertTrue(undoBtn.disabled);

        taskbox.remove();
        disconnectUndo.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);
        assertFalse(undoBtn.disabled);
      });

  test(
      'undo toast preserves retry on optimistic onTasksChanged and ignores ' +
          'stale completion when another tab reverts status',
      async () => {
        const task1 = createLaunchpadTask({
          id: 'task-1',
          title: 'Task 1',
          status: TaskStatus.kActive,
          score: 0.9,
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1],
          metadata: createMetadata(),
        }));
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        await createTaskbox();

        const toast = $<CrToastElement>('#undoToast')!;
        const undoBtn = $<CrButtonElement>('#undoToastButton')!;

        // 1. Complete task-1 and simulate optimistic onTasksChanged to kActive
        // while Undo IPC is in flight; failed Undo keeps toast open for retry.
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        const undoResolver = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', undoResolver.promise);
        undoBtn.click();
        await handler.whenCalled('updateTaskStatus');
        assertTrue(undoBtn.disabled);

        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertTrue(toast.open);

        undoResolver.resolve({success: false});
        await microtasksFinished();
        assertTrue(toast.open);
        assertFalse(undoBtn.disabled);

        // Retrying Undo succeeds.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        undoBtn.click();
        assertDeepEquals(
            ['task-1', TaskStatus.kActive],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertFalse(toast.open);

        // 2. External kCompleted -> kDismissed change clears the completion
        // toast.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');
        await microtasksFinished();
        assertTrue(toast.open);

        callbackRemote.onTasksChanged([
          {...task1, status: TaskStatus.kDismissed},
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertFalse(toast.open);

        // 3. If another tab reverts task-1 to kActive via onTasksChanged while
        // completion IPC is in flight, settling true does not open the toast.
        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        const completeResolver = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', completeResolver.promise);
        activeItems()[0]!.shadowRoot
            .querySelector<CrIconButtonElement>('#check-circle')!.click();
        await handler.whenCalled('updateTaskStatus');

        callbackRemote.onTasksChanged([task1]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();

        completeResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(toast.open);
      });

  test(
      'undo toast waits for completion animationend before opening',
      async () => {
        document.body.style.removeProperty('--todo-item-animations-disabled');
        try {
          const task1 = createLaunchpadTask({
            id: 'task-1',
            title: 'Task 1',
            status: TaskStatus.kActive,
            score: 0.9,
          });
          handler.setResultFor('getTasks', Promise.resolve({
            tasks: [task1],
            metadata: createMetadata(),
          }));
          handler.setResultFor(
              'updateTaskStatus', Promise.resolve({success: true}));
          await createTaskbox();

          const toast = $<CrToastElement>('#undoToast')!;
          const checkCircle =
              activeItems()[0]!.shadowRoot.querySelector<CrIconButtonElement>(
                  '#check-circle')!;
          checkCircle.click();
          await microtasksFinished();
          assertFalse(toast.open);
          assertEquals(0, handler.getCallCount('updateTaskStatus'));

          checkCircle.dispatchEvent(new AnimationEvent(
              'animationend', {animationName: 'todo-check-pop'}));
          assertDeepEquals(
              ['task-1', TaskStatus.kCompleted],
              await handler.whenCalled('updateTaskStatus'));
          await microtasksFinished();
          assertTrue(toast.open);
          assertEquals(
              '1 to-do marked as done',
              $('.undo-toast-message')!.textContent.trim());
        } finally {
          document.body.style.setProperty(
              '--todo-item-animations-disabled', '1');
        }
      });

  test(
      'personalizes greeting with trimmed userGivenName across states',
      async () => {
        loadTimeData.overrideValues({userGivenName: '  Alex  '});
        const resolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: TasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', resolver.promise);

        await createTaskbox();

        // Initial generating state.
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: true}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            'Hi Alex! Finding your to-dos...',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());

        // 0 to-dos without error.
        resolver.resolve({tasks: [], metadata: createMetadata()});
        callbackRemote.onTasksGenerationStateChanged(
            createMetadata({isGenerating: false}));
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            'Hi Alex! You have 0 to-dos',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());

        // 0 to-dos with generation error.
        handler.setResultFor(
            'generateTasks', Promise.resolve({success: false}));
        $<CrIconButtonElement>('#refreshButton')!.click();
        await microtasksFinished();
        assertEquals(
            'Hi Alex!',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());

        // Singular and plural non-zero to-dos.
        callbackRemote.onTasksChanged([createLaunchpadTask({id: 'task-1'})]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            'Hi Alex! You have 1 to-do to catch up on',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());

        callbackRemote.onTasksChanged([
          createLaunchpadTask({id: 'task-1'}),
          createLaunchpadTask({id: 'task-2'}),
        ]);
        await callbackRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            'Hi Alex! You have 2 to-dos to catch up on',
            $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());
      });

  test('ignores whitespace-only userGivenName in greeting', async () => {
    loadTimeData.overrideValues({userGivenName: '   '});
    await createTaskbox();

    assertEquals(
        'You have 0 to-dos',
        $('.greeting-title')!.textContent.replace(/\s+/g, ' ').trim());
  });

  test('prunes stale feedback when tasks change', async () => {
    const task1 = createLaunchpadTask({
      id: 'task-1',
      title: 'Task 1',
      status: TaskStatus.kActive,
      score: 0.9,
    });
    const task2 = createLaunchpadTask({
      id: 'task-2',
      title: 'Task 2',
      status: TaskStatus.kActive,
      score: 0.8,
    });
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [task1, task2],
      metadata: createMetadata(),
    }));
    handler.setResultFor('getTaskFeedbacks', Promise.resolve({
      feedbacks: [{taskId: 'task-1', liked: true}],
    }));
    await createTaskbox();
    assertEquals(true, activeItems()[0]!.liked);

    handler.setResultFor('getTaskFeedbacks', new Promise(() => {}));
    callbackRemote.onTasksChanged([task2]);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();

    callbackRemote.onTasksChanged([task1, task2]);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(null, activeItems()[0]!.liked);
  });
});
