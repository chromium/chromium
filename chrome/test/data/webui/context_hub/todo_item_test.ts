// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/taskbox/todo_item.js';

import {browserProxyFactory, PageHandlerRemote} from 'chrome://context-hub/context_hub.mojom-webui.js';
import {browserProxyFactory as launchpadBrowserProxyFactory, PageHandlerRemote as LaunchpadPageHandlerRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import {TaskStatus} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {LaunchpadAction, LaunchpadTask, SourceReference} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {TodoItemElement} from 'chrome://context-hub/taskbox/todo_item.js';
import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrCollapseElement} from 'chrome://resources/cr_elements/cr_collapse/cr_collapse.js';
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
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let launchpadHandler: TestMock<LaunchpadPageHandlerRemote>&
      LaunchpadPageHandlerRemote;
  let openWindowProxy: TestOpenWindowProxy;
  let item: TodoItemElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: false});
    handler = TestMock.fromClass(PageHandlerRemote);
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    handler.setResultFor('setTodoFeedback', Promise.resolve());
    handler.setResultFor('deleteTodoFeedback', Promise.resolve());

    launchpadHandler = TestMock.fromClass(LaunchpadPageHandlerRemote);
    const {instance: launchpadInstance} =
        launchpadBrowserProxyFactory.createForTest(launchpadHandler);
    launchpadBrowserProxyFactory.setInstance(launchpadInstance);
    launchpadHandler.setResultFor(
        'openUrlsInTabGroup', Promise.resolve({success: true}));
    launchpadHandler.setResultFor('runTask', Promise.resolve({success: true}));
    launchpadHandler.setResultFor(
        'updateTaskStatus', Promise.resolve({success: true}));

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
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

        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: false});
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
      'empty or invalid actions hide action buttons while keeping inline ' +
          'references',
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

        const links = item.shadowRoot.querySelectorAll<HTMLAnchorElement>(
            '.todo-metadata .reference-link');
        assertEquals(1, links.length);
        assertEquals('Memo', links[0]!.textContent.trim());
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
      'renders collapsible sources collapsed by default and toggles on click',
      async () => {
        await createItem({sourceReferences: []});
        assertNull(query('.todo-metadata'));

        await createItem({
          sourceReferences: [
            createHistoryRef('chrome://settings', 'Settings'),
            createHistoryRef('file:///etc/passwd', 'File'),
            createGmailRef('', 'Empty Gmail'),
            createHistoryRef('javascript:alert(1)', 'Script'),
          ],
        });
        assertNull(query('.todo-metadata'));

        await createItem({
          sourceReferences: [
            createGmailRef(
                'https://mail.google.com/1',
                'Flight itinerary and confirmation'),
            createHistoryRef('https://example.com/hotel', '  '),
            createHistoryRef('chrome://history', 'History'),
          ],
        });

        const toggle = query<HTMLButtonElement>('.references-toggle')!;
        const collapse = query<CrCollapseElement>('#referencesCollapse')!;
        assertEquals('Sources (2)', toggle.textContent.trim());
        assertEquals('false', toggle.getAttribute('aria-expanded'));
        assertFalse(collapse.opened);
        assertEquals('true', collapse.getAttribute('aria-hidden'));

        const links = item.shadowRoot.querySelectorAll<HTMLAnchorElement>(
            '.todo-metadata .reference-link');
        assertEquals(2, links.length);
        assertEquals(
            'https://mail.google.com/1', links[0]!.getAttribute('href'));
        assertEquals(
            'Flight itinerary and confirmation', links[0]!.textContent.trim());
        assertEquals(
            'https://example.com/hotel', links[1]!.getAttribute('href'));
        assertEquals('https://example.com/hotel', links[1]!.textContent.trim());
        assertEquals('From:', query('.references-label')!.textContent.trim());

        let parentClicks = 0;
        item.addEventListener('click', () => {
          parentClicks++;
        });

        toggle.click();
        await microtasksFinished();
        assertEquals(0, parentClicks);
        assertEquals('true', toggle.getAttribute('aria-expanded'));
        assertTrue(collapse.opened);
        assertEquals('false', collapse.getAttribute('aria-hidden'));

        // Blink serializes `align-items: flex-start` as `'flow-start'`.
        assertEquals(
            'flow-start',
            getComputedStyle(query('.references-section')!).alignItems);

        toggle.click();
        await microtasksFinished();
        assertEquals('false', toggle.getAttribute('aria-expanded'));
        assertFalse(collapse.opened);
        assertEquals('true', collapse.getAttribute('aria-hidden'));
      });

  test(
      'resets expanded sources when task id or references change',
      async () => {
        await createItem({
          id: 'task-1',
          sourceReferences: [
            createGmailRef('https://mail.google.com/1', 'Flight itinerary'),
          ],
        });

        query<HTMLButtonElement>('.references-toggle')!.click();
        await microtasksFinished();
        assertTrue(query<CrCollapseElement>('#referencesCollapse')!.opened);

        // Passing a new array with identical reference URLs and labels under
        // the same id preserves the expanded state.
        updateModel({
          sourceReferences: [
            createGmailRef('https://mail.google.com/1', 'Flight itinerary'),
          ],
        });
        await microtasksFinished();
        assertTrue(query<CrCollapseElement>('#referencesCollapse')!.opened);

        // Changing a reference label or URL under the same id collapses the
        // section.
        updateModel({
          sourceReferences: [
            createGmailRef('https://mail.google.com/1', 'Updated itinerary'),
          ],
        });
        await microtasksFinished();
        assertFalse(query<CrCollapseElement>('#referencesCollapse')!.opened);

        query<HTMLButtonElement>('.references-toggle')!.click();
        await microtasksFinished();
        assertTrue(query<CrCollapseElement>('#referencesCollapse')!.opened);

        updateModel({
          sourceReferences: [
            createHistoryRef('https://example.com/flight', 'Flight itinerary'),
          ],
        });
        await microtasksFinished();
        assertFalse(query<CrCollapseElement>('#referencesCollapse')!.opened);

        query<HTMLButtonElement>('.references-toggle')!.click();
        await microtasksFinished();
        assertTrue(query<CrCollapseElement>('#referencesCollapse')!.opened);

        updateModel({id: 'task-2'});
        await microtasksFinished();
        assertFalse(query<CrCollapseElement>('#referencesCollapse')!.opened);
        assertEquals(
            'false',
            query<HTMLButtonElement>('.references-toggle')!.getAttribute(
                'aria-expanded'));

        query<HTMLButtonElement>('.references-toggle')!.click();
        await microtasksFinished();
        assertTrue(query<CrCollapseElement>('#referencesCollapse')!.opened);

        updateModel({sourceReferences: []});
        await microtasksFinished();
        assertNull(query('.todo-metadata'));

        updateModel({
          sourceReferences: [
            createHistoryRef('https://example.com/hotel', 'Hotel'),
          ],
        });
        await microtasksFinished();
        assertFalse(query<CrCollapseElement>('#referencesCollapse')!.opened);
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

    assertNull(query('#check-circle'));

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
        assertTrue(moreButton.disabled);
        assertTrue(dismissButton.disabled);
        assertFalse(openTabButton.disabled);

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
        assertFalse(menu.open);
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
        assertTrue(query<CrIconButtonElement>('#moreButton')!.disabled);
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

    assertEquals(0, handler.getCallCount('setTodoFeedback'));
    assertEquals(0, handler.getCallCount('deleteTodoFeedback'));
    assertEquals(0, feedbackChangedCount);
  });

  test('thumbs up and down record feedback and open form', async () => {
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

      // Clicking thumbs up records positive feedback and opens pre-filled form.
      thumbsUp.click();
      const firstFeedback = await handler.whenCalled('setTodoFeedback');
      await microtasksFinished();
      assertDeepEquals({todoId: 'task-1', liked: true}, firstFeedback);
      assertEquals(true, item.liked);
      assertEquals('cr:thumb-up-filled', thumbsUp.getAttribute('iron-icon'));
      assertEquals(1, openedUrls.length);
      assertEquals('_blank', openedUrls[0]!.target);
      const likedUrl = new URL(openedUrls[0]!.url);
      assertEquals('Liked', likedUrl.searchParams.get('entry.1262687224'));
      assertEquals(
          'Review doc / Read Q4 summary / https://docs.google.com/doc/1 / 0.85',
          likedUrl.searchParams.get('entry.809272442'));

      // Clicking thumbs up again clears feedback without opening form.
      handler.resetResolver('setTodoFeedback');
      thumbsUp.click();
      const deletedId = await handler.whenCalled('deleteTodoFeedback');
      await microtasksFinished();
      assertEquals('task-1', deletedId);
      assertNull(item.liked);
      assertEquals('cr:thumb-up', thumbsUp.getAttribute('iron-icon'));
      assertEquals(1, openedUrls.length);

      // Clicking thumbs down records negative feedback and opens form.
      thumbsDown.click();
      const secondFeedback = await handler.whenCalled('setTodoFeedback');
      await microtasksFinished();
      assertDeepEquals({todoId: 'task-1', liked: false}, secondFeedback);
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
});
