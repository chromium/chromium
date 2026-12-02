// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/taskbox/todo_item.js';

import {browserProxyFactory, PageHandlerRemote} from 'chrome://context-hub/context_hub.mojom-webui.js';
import {browserProxyFactory as launchpadBrowserProxyFactory, PageHandlerRemote as LaunchpadPageHandlerRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import {TaskStatus} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
import type {SourceReference} from 'chrome://context-hub/launchpad_types.mojom-webui.js';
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

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
  });

  async function createItem(
      sourceReferences: SourceReference[], heading = 'Plan trip') {
    item = document.createElement('todo-item');
    item.heading = heading;
    item.sourceReferences = sourceReferences;
    document.body.appendChild(item);
    await microtasksFinished();
  }

  function query<T extends HTMLElement = HTMLElement>(selector: string): T|
      null {
    return item.shadowRoot.querySelector<T>(selector);
  }

  test('open tab opens web source references in tab group', async () => {
    await createItem([
      createHistoryRef('https://example.com/a', 'A'),
      createHistoryRef('chrome://settings', 'Settings'),
      createGmailRef('http://example.com/b', 'B'),
      createHistoryRef('file:///etc/passwd', 'File'),
    ]);

    const openTabButton = query<CrButtonElement>('#openTabButton')!;
    assertFalse(openTabButton.disabled);

    openTabButton.click();

    const [label, urls] =
        await launchpadHandler.whenCalled('openUrlsInTabGroup');
    assertEquals('Plan trip', label);
    assertDeepEquals(['https://example.com/a', 'http://example.com/b'], urls);
    assertEquals(0, openWindowProxy.getCallCount('openUrl'));
  });

  test('open tab uses fallback group label when heading is empty', async () => {
    await createItem(
        [createHistoryRef('https://example.com/a')], /*heading=*/ '');

    query<CrButtonElement>('#openTabButton')!.click();

    const [label, urls] =
        await launchpadHandler.whenCalled('openUrlsInTabGroup');
    assertEquals('Related Tabs', label);
    assertDeepEquals(['https://example.com/a'], urls);
  });

  test(
      'open tab falls back to opening individual tabs on failure', async () => {
        launchpadHandler.setResultFor(
            'openUrlsInTabGroup', Promise.resolve({success: false}));
        const refs: SourceReference[] = [];
        for (let i = 0; i < 12; i++) {
          refs.push(createHistoryRef(`https://example.com/${i}`));
        }
        await createItem(refs);

        query<CrButtonElement>('#openTabButton')!.click();

        await launchpadHandler.whenCalled('openUrlsInTabGroup');
        await microtasksFinished();

        assertEquals(10, openWindowProxy.getCallCount('openUrl'));
        assertDeepEquals(
            Array.from({length: 10}, (_, i) => `https://example.com/${i}`),
            openWindowProxy.getArgs('openUrl'));
      });

  test(
      'open tab falls back to individual tabs without calling launchpad when ' +
          'kLaunchpad is disabled',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: false, can_act_on_web: false});
        await createItem([
          createHistoryRef('https://example.com/a'),
          createGmailRef('http://example.com/b'),
        ]);

        query<CrButtonElement>('#openTabButton')!.click();
        await microtasksFinished();

        assertEquals(0, launchpadHandler.getCallCount('openUrlsInTabGroup'));
        assertDeepEquals(
            ['https://example.com/a', 'http://example.com/b'],
            openWindowProxy.getArgs('openUrl'));
      });

  test(
      'open tab is disabled when there are no actionableUrl or web references',
      async () => {
        await createItem([
          createHistoryRef('chrome://history'),
          createHistoryRef('file:///tmp/a'),
        ]);

        const openTabButton = query<CrButtonElement>('#openTabButton')!;
        assertTrue(openTabButton.disabled);
      });

  test('feedback mode toggles thumbs and score visibility', async () => {
    await createItem([createGmailRef('https://mail.google.com/1')]);
    item.score = 0.85;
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
    item.score = undefined;
    await microtasksFinished();
    assertNull(query('.score-badge'));

    // Score of 0 should still render.
    item.score = 0;
    await microtasksFinished();
    assertEquals('Score: 0.00', query('.score-badge')!.textContent.trim());
  });

  test('check circle reflects active and completed status', async () => {
    await createItem([createHistoryRef('https://example.com/a')]);

    const checkCircle = query<CrIconButtonElement>('#check-circle')!;
    assertEquals(
        'context-hub:radio-button-unchecked',
        checkCircle.getAttribute('iron-icon'));
    assertFalse(checkCircle.classList.contains('completed'));

    item.status = TaskStatus.kCompleted;
    await microtasksFinished();

    assertEquals('cr:check-circle', checkCircle.getAttribute('iron-icon'));
    assertTrue(checkCircle.classList.contains('completed'));
  });

  test('renders inline reference links without expansion', async () => {
    await createItem([]);
    assertNull(query('.todo-metadata'));

    await createItem([
      createHistoryRef('chrome://settings', 'Settings'),
      createHistoryRef('file:///etc/passwd', 'File'),
      createGmailRef('', 'Empty Gmail'),
      createHistoryRef('javascript:alert(1)', 'Script'),
    ]);
    assertNull(query('.todo-metadata'));

    await createItem([
      createGmailRef('https://mail.google.com/1', 'Flight itinerary'),
      createHistoryRef('https://example.com/hotel', '  '),
      createHistoryRef('chrome://history', 'History'),
    ]);

    const links = item.shadowRoot.querySelectorAll<HTMLAnchorElement>(
        '.todo-metadata .reference-link');
    assertEquals(2, links.length);
    assertEquals('https://mail.google.com/1', links[0]!.getAttribute('href'));
    assertEquals('Flight itinerary', links[0]!.textContent.trim());
    assertEquals('https://example.com/hotel', links[1]!.getAttribute('href'));
    assertEquals('https://example.com/hotel', links[1]!.textContent.trim());
  });

  test('more menu opens and closes on dismiss or mark active', async () => {
    await createItem([createHistoryRef('https://example.com/a')]);

    const moreButton = query<CrIconButtonElement>('#moreButton')!;
    assertEquals('menu', moreButton.getAttribute('aria-haspopup'));
    assertFalse(moreButton.disabled);

    moreButton.click();
    await microtasksFinished();

    const menu = query<CrActionMenuElement>('#menu')!;
    assertTrue(menu.open);

    query<HTMLButtonElement>('#dismissButton')!.click();
    await microtasksFinished();
    assertFalse(menu.open);

    item.status = TaskStatus.kDismissed;
    await microtasksFinished();

    assertNull(query('#check-circle'));

    moreButton.click();
    await microtasksFinished();
    assertTrue(menu.open);
    assertNull(query('#dismissButton'));

    query<HTMLButtonElement>('#menuMarkActiveButton')!.click();
    await microtasksFinished();
    assertFalse(menu.open);
  });

  test('hides run task button when kLaunchpad is disabled', async () => {
    loadTimeData.overrideValues({kLaunchpad: false, can_act_on_web: true});
    await createItem(
        [createHistoryRef('https://example.com/a')], 'Book apartment tour');

    assertNull(query('#runTaskButton'));
  });

  test(
      'run task button renders on left of open tab and invokes runTask',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        await createItem(
            [createHistoryRef('https://example.com/a')], 'Book apartment tour');

        const actions = query('.todo-actions')!;
        const buttons = actions.querySelectorAll('cr-button');
        assertEquals(2, buttons.length);
        assertEquals('runTaskButton', buttons[0]!.id);
        assertEquals('openTabButton', buttons[1]!.id);
        assertEquals('Open tab', buttons[1]!.textContent.trim());
        assertNull(buttons[1]!.querySelector('cr-icon'));

        const icon = buttons[0]!.querySelector('cr-icon')!;
        assertEquals('context-hub:cursor-spark', icon.getAttribute('icon'));

        buttons[0]!.click();
        const prompt = await launchpadHandler.whenCalled('runTask');
        assertEquals(
            'Book apartment tour https://example.com/a If you need more ' +
                'information to complete your task or if you have any ' +
                'questions, ask.',
            prompt);
      });

  test(
      'run task button disables while in flight and when disableRunTask is set',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        const resolver = new PromiseResolver<{success: boolean}>();
        launchpadHandler.setResultFor('runTask', resolver.promise);
        await createItem(
            [createHistoryRef('https://example.com/a')], 'Book tour');

        const runTaskButton = query<CrButtonElement>('#runTaskButton')!;
        assertFalse(runTaskButton.disabled);

        runTaskButton.click();
        await microtasksFinished();
        assertTrue(runTaskButton.disabled);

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
      });

  test(
      'run task button is disabled and skips runTask when heading and url ' +
          'are empty',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true, can_act_on_web: true});
        await createItem([], /*heading=*/ '   ');

        const runTaskButton = query<CrButtonElement>('#runTaskButton')!;
        assertTrue(runTaskButton.disabled);

        runTaskButton.click();
        await microtasksFinished();
        assertEquals(0, launchpadHandler.getCallCount('runTask'));
      });

  test(
      'disable_state_mgmt disables check-circle and more actions', async () => {
        await createItem([createHistoryRef('https://example.com/a')]);
        item.disable_state_mgmt = true;
        await microtasksFinished();

        assertTrue(query<CrIconButtonElement>('#check-circle')!.disabled);
        assertTrue(query<CrIconButtonElement>('#moreButton')!.disabled);
        assertTrue(query<HTMLButtonElement>('#dismissButton')!.disabled);

        item.status = TaskStatus.kDismissed;
        await microtasksFinished();
        assertTrue(query<HTMLButtonElement>('#menuMarkActiveButton')!.disabled);
      });

  test('disable_feedback disables thumb buttons', async () => {
    item = document.createElement('todo-item');
    item.id = 'task-1';
    item.heading = 'Review doc';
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
      item.id = 'task-1';
      item.heading = 'Review doc';
      item.description = 'Read Q4 summary';
      item.actionableUrl = 'https://docs.google.com/doc/1';
      item.score = 0.85;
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
});
