// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://agents-flyout.top-chrome/app.js';

import type {Agent, Conversation} from 'chrome://agents-flyout.top-chrome/agents_flyout.mojom-webui.js';
import {browserProxyFactory, ConversationStatus} from 'chrome://agents-flyout.top-chrome/agents_flyout.mojom-webui.js';
import type {AgentsFlyoutAppElement} from 'chrome://agents-flyout.top-chrome/app.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPageHandler} from './test_page_handler.js';

function createConversation(overrides: Partial<Conversation> = {}):
    Conversation {
  return {
    id: 'conversation',
    lastActivityTime: new Date(),
    title: 'Title',
    subtitle: 'Subtitle',
    status: ConversationStatus.kOngoing,
    ...overrides,
  };
}

function createAgent(overrides: Partial<Agent> = {}): Agent {
  return {
    extensionId: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
    conversations: [createConversation()],
    shortcuts: [{id: 'shortcut', title: 'Shortcut'}],
    ...overrides,
  };
}

suite('AgentsFlyoutApp', function() {
  const originalUrl = window.location.href;
  let handler: TestPageHandler;
  let app: AgentsFlyoutAppElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestPageHandler();
    browserProxyFactory.setInstance({handler});
  });

  teardown(function() {
    window.history.replaceState(null, '', originalUrl);
  });

  async function createApp(agents: Agent[]) {
    handler.setAgents(agents);
    app = document.createElement('agents-flyout-app');
    document.body.appendChild(app);
    await handler.whenCalled('getAgents');
    await microtasksFinished();
  }

  test('NoAgents', async function() {
    await createApp([]);
    assertTrue(!!app.shadowRoot.querySelector('#header'));
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertFalse(!!app.shadowRoot.querySelector('#shortcuts'));
  });

  test('RendersConversationsAndShortcuts', async function() {
    await createApp([createAgent({
      conversations: [
        createConversation({status: ConversationStatus.kOngoing}),
        createConversation({status: ConversationStatus.kNeedsHumanInput}),
        createConversation({status: ConversationStatus.kFinished}),
        createConversation({status: ConversationStatus.kFailed}),
      ],
      shortcuts:
          [{id: 'first', title: 'First'}, {id: 'second', title: 'Second'}],
    })]);

    const statuses = app.shadowRoot.querySelectorAll('.conversation .status');
    assertEquals(4, statuses.length);
    const expected: Array<[string, string]> = [
      ['ongoing', 'statusOngoing'],
      ['needs-human-input', 'statusNeedsHumanInput'],
      ['finished', 'statusFinished'],
      ['failed', 'statusFailed'],
    ];
    for (const [i, [className, label]] of expected.entries()) {
      assertTrue(statuses[i]!.classList.contains(className));
      assertEquals(
          loadTimeData.getString(label),
          statuses[i]!.getAttribute('aria-label'));
    }

    const shortcuts = app.shadowRoot.querySelectorAll('.shortcut');
    assertEquals(2, shortcuts.length);
    assertEquals('First', shortcuts[0]!.textContent.trim());
    assertEquals('Second', shortcuts[1]!.textContent.trim());
  });

  test('ScrollsLongConversationList', async function() {
    const conversations: Conversation[] = [];
    for (let i = 0; i < 30; i++) {
      conversations.push(createConversation({id: `conversation${i}`}));
    }
    await createApp([createAgent({conversations})]);

    const list = app.shadowRoot.querySelector<HTMLElement>('#conversations');
    assertTrue(!!list);
    assertEquals(30, app.shadowRoot.querySelectorAll('.conversation').length);
    // The list is capped and scrolls, so that the flyout doesn't grow with the
    // number of conversations.
    assertTrue(list.scrollHeight > list.clientHeight);
    assertEquals('auto', getComputedStyle(list).overflowY);

    // The header and the shortcuts stay within the flyout, around the list.
    const appRect = app.getBoundingClientRect();
    const header = app.shadowRoot.querySelector<HTMLElement>('#header');
    const shortcuts = app.shadowRoot.querySelector<HTMLElement>('#shortcuts');
    assertTrue(!!header);
    assertTrue(!!shortcuts);
    assertTrue(
        header.getBoundingClientRect().bottom <=
        list.getBoundingClientRect().top);
    assertTrue(
        list.getBoundingClientRect().bottom <=
        shortcuts.getBoundingClientRect().top);
    assertTrue(shortcuts.getBoundingClientRect().bottom <= appRect.bottom);
    assertTrue(appRect.height < 30 * list.firstElementChild!.clientHeight);
  });

  test('DoesNotScrollShortConversationList', async function() {
    await createApp([createAgent()]);
    const list = app.shadowRoot.querySelector<HTMLElement>('#conversations');
    assertTrue(!!list);
    assertEquals(list.scrollHeight, list.clientHeight);
  });

  test('ShowsUIAfterRendering', async function() {
    handler.setAgents([createAgent()]);
    handler.deferGetAgents();
    let renderedWhenShown = false;
    handler.onShowUI = () => {
      renderedWhenShown = !!app.shadowRoot.querySelector('#conversations');
    };
    app = document.createElement('agents-flyout-app');
    document.body.appendChild(app);
    await handler.whenCalled('getAgents');
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('showUI'));

    handler.resolveGetAgents();
    await handler.whenCalled('showUI');
    assertTrue(renderedWhenShown);
  });

  test('RefetchesAndShowsUIWhenVisible', async function() {
    await createApp([createAgent({shortcuts: [{id: 'old', title: 'Old'}]})]);
    await handler.whenCalled('showUI');
    assertEquals(
        'Old', app.shadowRoot.querySelector('.shortcut')!.textContent.trim());

    handler.reset();
    handler.setAgents([createAgent({shortcuts: [{id: 'new', title: 'New'}]})]);
    document.dispatchEvent(new Event('visibilitychange'));
    await handler.whenCalled('getAgents');
    await handler.whenCalled('showUI');
    assertEquals(
        'New', app.shadowRoot.querySelector('.shortcut')!.textContent.trim());
  });

  test('SelectsAgentByExtensionId', async function() {
    const url = new URL(window.location.href);
    url.searchParams.set('extension_id', 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb');
    window.history.replaceState(null, '', url.href);

    await createApp([
      createAgent({shortcuts: [{id: 'a', title: 'A'}]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        shortcuts: [{id: 'b', title: 'B'}],
      }),
    ]);
    assertEquals(
        'B', app.shadowRoot.querySelector('.shortcut')!.textContent.trim());
  });

  test('ShowsNoAgentForUnknownExtensionId', async function() {
    const url = new URL(window.location.href);
    url.searchParams.set('extension_id', 'cccccccccccccccccccccccccccccccc');
    window.history.replaceState(null, '', url.href);

    await createApp([
      createAgent(),
      createAgent({extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb'}),
    ]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertFalse(!!app.shadowRoot.querySelector('#shortcuts'));
  });

  test('FallsBackToFirstAgent', async function() {
    await createApp([
      createAgent({shortcuts: [{id: 'a', title: 'A'}]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        shortcuts: [{id: 'b', title: 'B'}],
      }),
    ]);
    assertEquals(
        'A', app.shadowRoot.querySelector('.shortcut')!.textContent.trim());
  });

  test('OmitsEmptyLists', async function() {
    await createApp([createAgent({shortcuts: []})]);
    assertTrue(!!app.shadowRoot.querySelector('#conversations'));
    assertFalse(!!app.shadowRoot.querySelector('#shortcuts'));

    app.remove();
    handler.reset();
    await createApp([createAgent({conversations: []})]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertTrue(!!app.shadowRoot.querySelector('#shortcuts'));
  });

  test('FormatsDates', async function() {
    const today = new Date();
    const otherDay = new Date(2020, 0, 15, 10, 30);
    await createApp([createAgent({
      conversations: [
        createConversation({lastActivityTime: today}),
        createConversation({lastActivityTime: otherDay}),
      ],
    })]);

    const dates = app.shadowRoot.querySelectorAll('.date');
    assertEquals(2, dates.length);
    assertEquals(
        today.toLocaleTimeString(
            undefined, {hour: 'numeric', minute: '2-digit'}),
        dates[0]!.textContent.trim());
    assertEquals(
        otherDay.toLocaleDateString(
            undefined, {month: 'short', day: 'numeric'}),
        dates[1]!.textContent.trim());
  });

  test('HidesInvalidDates', async function() {
    await createApp([createAgent({
      conversations: [
        // The browser leaves the time unset if it is null or infinite.
        createConversation({lastActivityTime: null}),
        // An invalid Date.
        createConversation({lastActivityTime: new Date(NaN)}),
      ],
    })]);
    assertEquals(2, app.shadowRoot.querySelectorAll('.conversation').length);
    assertEquals(0, app.shadowRoot.querySelectorAll('.date').length);
  });

  test('ClickingHeaderButtonsNotifiesHandler', async function() {
    await createApp([createAgent()]);
    app.shadowRoot.querySelector<HTMLElement>('#newConversation')!.click();
    assertEquals(
        'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        await handler.whenCalled('newConversation'));
    app.shadowRoot.querySelector<HTMLElement>('#chatAboutTab')!.click();
    assertEquals(
        'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        await handler.whenCalled('chatAboutTab'));
  });

  test('ClickingItemsNotifiesHandler', async function() {
    await createApp([createAgent({
      conversations: [
        createConversation({id: 'c1'}),
        createConversation({id: 'c2'}),
      ],
      shortcuts: [{id: 's1', title: 'S1'}, {id: 's2', title: 'S2'}],
    })]);
    app.shadowRoot.querySelectorAll<HTMLElement>('.conversation')[1]!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', 'c2'],
        await handler.whenCalled('openConversation'));
    app.shadowRoot.querySelectorAll<HTMLElement>('.shortcut')[0]!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', 's1'],
        await handler.whenCalled('openShortcut'));
  });

  test('ClickingWithoutAgentDoesNothing', async function() {
    await createApp([]);
    app.shadowRoot.querySelector<HTMLElement>('#newConversation')!.click();
    app.shadowRoot.querySelector<HTMLElement>('#chatAboutTab')!.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('newConversation'));
    assertEquals(0, handler.getCallCount('chatAboutTab'));
  });

  test('RendersUntrustedStringsAsText', async function() {
    const markup = '<img src="x" onerror="alert(1)">';
    await createApp([createAgent({
      conversations: [createConversation({title: markup, subtitle: markup})],
      shortcuts: [{id: 'markup', title: markup}],
    })]);
    assertEquals(
        markup, app.shadowRoot.querySelector('.title')!.textContent.trim());
    assertEquals(
        markup, app.shadowRoot.querySelector('.subtitle')!.textContent.trim());
    assertEquals(
        markup, app.shadowRoot.querySelector('.shortcut')!.textContent.trim());
    assertFalse(!!app.shadowRoot.querySelector('img'));
  });
});
