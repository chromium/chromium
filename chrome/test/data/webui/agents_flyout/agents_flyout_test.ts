// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://agents-flyout/app.js';

import type {Agent, Conversation, Notification, PageRemote} from 'chrome://agents-flyout/agents_flyout.mojom-webui.js';
import {browserProxyFactory, ConversationStatus} from 'chrome://agents-flyout/agents_flyout.mojom-webui.js';
import type {AgentsFlyoutAppElement} from 'chrome://agents-flyout/app.js';
import {formatConversationTime, getFlyoutConversations} from 'chrome://agents-flyout/conversation_utils.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPageHandler} from './test_page_handler.js';

function createConversation(overrides: Partial<Conversation> = {}):
    Conversation {
  return {
    id: 'conversation',
    lastActivityTime: new Date(2026, 0, 1),
    title: 'Title',
    subtitle: 'Subtitle',
    status: ConversationStatus.kOngoing,
    unseen: false,
    ...overrides,
  };
}

function createNotification(overrides: Partial<Notification> = {}):
    Notification {
  return {
    id: 'notification',
    timestamp: new Date(2026, 0, 1),
    title: 'Notification title',
    body: '',
    status: ConversationStatus.kFinished,
    ...overrides,
  };
}

function createAgent(overrides: Partial<Agent> = {}): Agent {
  return {
    extensionId: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
    conversations: [createConversation()],
    shortcuts: [{id: 'shortcut', title: 'Shortcut'}],
    notifications: [],
    ...overrides,
  };
}

suite('AgentsFlyoutApp', function() {
  const originalUrl = window.location.href;
  let handler: TestPageHandler;
  let page: PageRemote;
  let app: AgentsFlyoutAppElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = new TestPageHandler();
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    page = remote;
  });

  teardown(function() {
    window.history.replaceState(null, '', originalUrl);
  });

  function setExtensionId(extensionId: string) {
    const url = new URL(window.location.href);
    url.searchParams.set('extension_id', extensionId);
    window.history.replaceState(null, '', url.href);
  }

  function getTitles(): string[] {
    return Array.from(
        app.shadowRoot.querySelectorAll('.title'),
        title => title.textContent.trim());
  }

  async function createApp(agents: Agent[]) {
    handler.setAgents(agents);
    app = document.createElement('agents-flyout-app');
    document.body.appendChild(app);
    await handler.whenCalled('getAgents');
    await microtasksFinished();
  }

  test('NoAgents', async function() {
    await createApp([]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    const emptyState = app.shadowRoot.querySelector('#emptyState');
    assertTrue(!!emptyState);
    assertEquals(
        loadTimeData.getString('emptyTitle'),
        emptyState.querySelector('.empty-title')!.textContent.trim());
    assertEquals(
        loadTimeData.getString('emptySubtitle'),
        emptyState.querySelector('.empty-subtitle')!.textContent.trim());
  });

  function createConversationsWithEveryStatus(): Conversation[] {
    return [
      createConversation({status: ConversationStatus.kOngoing}),
      createConversation({status: ConversationStatus.kNeedsHumanInput}),
      createConversation({status: ConversationStatus.kFinished, unseen: true}),
      createConversation({status: ConversationStatus.kFailed, unseen: true}),
    ];
  }

  test('RendersStatusIcons', async function() {
    await createApp(
        [createAgent({conversations: createConversationsWithEveryStatus()})]);
    assertDeepEquals(
        [
          'spinner status ongoing',
          'status needs-human-input',
          'status finished',
          'status needs-human-input',
        ],
        Array.from(
            app.shadowRoot.querySelectorAll('.conversation .status'),
            status => status.getAttribute('class')));
  });

  test('RendersStatusIconNames', async function() {
    await createApp(
        [createAgent({conversations: createConversationsWithEveryStatus()})]);
    assertDeepEquals(
        [
          null,
          'cr:error-filled',
          'agents-flyout:check-circle-filled',
          'cr:error-filled',
        ],
        Array.from(
            app.shadowRoot.querySelectorAll('.conversation .status'),
            status => status.getAttribute('icon')));
  });

  test('RendersStatusLabels', async function() {
    await createApp(
        [createAgent({conversations: createConversationsWithEveryStatus()})]);
    assertDeepEquals(
        [
          loadTimeData.getString('statusOngoing'),
          loadTimeData.getString('statusNeedsHumanInput'),
          loadTimeData.getString('statusFinished'),
          loadTimeData.getString('statusNeedsHumanInput'),
        ],
        Array.from(
            app.shadowRoot.querySelectorAll('.conversation .label'),
            label => label.textContent.trim()));
  });

  test('HidesStatusIconsFromAccessibility', async function() {
    await createApp([createAgent()]);
    assertEquals(
        'true',
        app.shadowRoot.querySelector('.conversation .status')!.getAttribute(
            'aria-hidden'));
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

    const appRect = app.getBoundingClientRect();
    assertTrue(list.getBoundingClientRect().bottom <= appRect.bottom);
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
    await createApp(
        [createAgent({conversations: [createConversation({title: 'Old'})]})]);
    await handler.whenCalled('showUI');
    assertDeepEquals(['Old'], getTitles());

    handler.reset();
    handler.setAgents(
        [createAgent({conversations: [createConversation({title: 'New'})]})]);
    document.dispatchEvent(new Event('visibilitychange'));
    await handler.whenCalled('getAgents');
    await handler.whenCalled('showUI');
    assertDeepEquals(['New'], getTitles());
  });

  test('ShowsNoAgentForUnknownExtensionId', async function() {
    setExtensionId('cccccccccccccccccccccccccccccccc');

    await createApp([
      createAgent(),
      createAgent({extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb'}),
    ]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertTrue(!!app.shadowRoot.querySelector('#emptyState'));
  });

  test('ShowsOnlySelectedAgentConversations', async function() {
    setExtensionId('bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb');
    await createApp([
      createAgent({conversations: [createConversation({title: 'A'})]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [createConversation({title: 'B'})],
      }),
    ]);
    assertDeepEquals(['B'], getTitles());
  });

  test('ShowsConversationsOfAllAgentsWithoutExtensionId', async function() {
    await createApp([
      createAgent({conversations: [createConversation({title: 'A'})]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [createConversation({title: 'B'})],
      }),
    ]);
    assertDeepEquals(['A', 'B'], getTitles());
  });

  test('UpdatesConversationsWhenAgentsChange', async function() {
    await createApp(
        [createAgent({conversations: [createConversation({title: 'Old'})]})]);

    page.onAgentsChanged(
        [createAgent({conversations: [createConversation({title: 'New'})]})]);
    await page.$.flushForTesting();
    await microtasksFinished();
    assertDeepEquals(['New'], getTitles());
  });

  test('DoesNotShowUIWhenAgentsChange', async function() {
    await createApp([createAgent()]);
    await handler.whenCalled('showUI');

    page.onAgentsChanged([createAgent()]);
    await page.$.flushForTesting();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('showUI'));
  });

  test('KeepsChangedAgentsOverOlderFetchReply', async function() {
    handler.setAgents(
        [createAgent({conversations: [createConversation({title: 'Old'})]})]);
    handler.deferGetAgents();
    app = document.createElement('agents-flyout-app');
    document.body.appendChild(app);
    await handler.whenCalled('getAgents');

    page.onAgentsChanged(
        [createAgent({conversations: [createConversation({title: 'New'})]})]);
    await page.$.flushForTesting();
    handler.resolveGetAgents();
    await handler.whenCalled('showUI');
    assertDeepEquals(['New'], getTitles());
  });

  test('FiltersChangedAgentsBySelectedExtensionId', async function() {
    setExtensionId('bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb');
    await createApp([]);

    page.onAgentsChanged([
      createAgent({conversations: [createConversation({title: 'A'})]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [createConversation({title: 'B'})],
      }),
    ]);
    await page.$.flushForTesting();
    await microtasksFinished();
    assertDeepEquals(['B'], getTitles());
  });

  test('StopsUpdatingConversationsWhenDisconnected', async function() {
    await createApp(
        [createAgent({conversations: [createConversation({title: 'Old'})]})]);
    app.remove();

    page.onAgentsChanged(
        [createAgent({conversations: [createConversation({title: 'New'})]})]);
    await page.$.flushForTesting();
    await microtasksFinished();
    assertDeepEquals(['Old'], getTitles());
  });

  test('HidesSeenFinishedAndFailedConversations', async function() {
    await createApp([createAgent({
      conversations: [
        createConversation(
            {title: 'Seen finished', status: ConversationStatus.kFinished}),
        createConversation(
            {title: 'Seen failed', status: ConversationStatus.kFailed}),
        createConversation({
          title: 'Unseen finished',
          status: ConversationStatus.kFinished,
          unseen: true,
        }),
        createConversation({
          title: 'Unseen failed',
          status: ConversationStatus.kFailed,
          unseen: true,
        }),
        createConversation(
            {title: 'Ongoing', status: ConversationStatus.kOngoing}),
        createConversation({
          title: 'Needs input',
          status: ConversationStatus.kNeedsHumanInput,
        }),
      ],
    })]);
    assertDeepEquals(
        ['Unseen finished', 'Unseen failed', 'Ongoing', 'Needs input'],
        getTitles());
  });

  test('SortsConversationsByNewestActivity', async function() {
    await createApp([
      createAgent({
        conversations: [
          createConversation({
            title: 'Needs input',
            status: ConversationStatus.kNeedsHumanInput,
            lastActivityTime: new Date(2026, 0),
          }),
          createConversation({
            title: 'Finished',
            status: ConversationStatus.kFinished,
            unseen: true,
            lastActivityTime: new Date(2026, 2),
          }),
        ],
      }),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [
          createConversation({
            title: 'Failed',
            status: ConversationStatus.kFailed,
            unseen: true,
            lastActivityTime: new Date(2026, 1),
          }),
          createConversation({
            title: 'Ongoing',
            status: ConversationStatus.kOngoing,
            lastActivityTime: new Date(2026, 3),
          }),
        ],
      }),
    ]);
    assertDeepEquals(
        ['Ongoing', 'Finished', 'Failed', 'Needs input'], getTitles());
  });

  test('SortsConversationsWithoutValidDatesLast', async function() {
    await createApp([createAgent({
      conversations: [
        createConversation({title: 'No date', lastActivityTime: null}),
        createConversation({title: 'Old', lastActivityTime: new Date(2020, 0)}),
        createConversation(
            {title: 'Invalid date', lastActivityTime: new Date(NaN)}),
        createConversation({title: 'New', lastActivityTime: new Date(2026, 0)}),
        createConversation(
            {title: 'Also new', lastActivityTime: new Date(2026, 0)}),
      ],
    })]);
    assertDeepEquals(
        ['New', 'Also new', 'Old', 'No date', 'Invalid date'], getTitles());
  });

  test('ShowsEmptyStateWhenNoConversationsAreShown', async function() {
    setExtensionId('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa');
    await createApp([createAgent({
      conversations: [
        createConversation(
            {title: 'Seen finished', status: ConversationStatus.kFinished}),
        createConversation(
            {title: 'Seen failed', status: ConversationStatus.kFailed}),
      ],
    })]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertTrue(!!app.shadowRoot.querySelector('#emptyState'));
  });

  test('DoesNotShowEmptyStateBeforeAgentsLoad', async function() {
    handler.setAgents([createAgent()]);
    handler.deferGetAgents();
    app = document.createElement('agents-flyout-app');
    document.body.appendChild(app);
    await handler.whenCalled('getAgents');
    await microtasksFinished();

    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertFalse(!!app.shadowRoot.querySelector('#emptyState'));

    handler.resolveGetAgents();
    await handler.whenCalled('showUI');
    assertTrue(!!app.shadowRoot.querySelector('#conversations'));
    assertFalse(!!app.shadowRoot.querySelector('#emptyState'));
  });

  test('OmitsEmptyConversationList', async function() {
    await createApp([createAgent({conversations: []})]);
    assertFalse(!!app.shadowRoot.querySelector('#conversations'));
    assertTrue(!!app.shadowRoot.querySelector('#emptyState'));
  });

  test('ClickingConversationNotifiesHandler', async function() {
    setExtensionId('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa');
    await createApp([createAgent({
      conversations: [
        createConversation({id: 'c1'}),
        createConversation({id: 'c2'}),
      ],
    })]);
    app.shadowRoot.querySelectorAll<HTMLElement>('.conversation')[1]!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', 'c2'],
        await handler.whenCalled('openConversation'));
  });

  test('ClickingConversationNotifiesHandlerWithItsAgent', async function() {
    await createApp([
      createAgent({conversations: [createConversation({id: 'a1'})]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [createConversation({
          id: 'b1',
          lastActivityTime: new Date(2026, 1),
        })],
      }),
    ]);
    app.shadowRoot.querySelectorAll<HTMLElement>('.conversation')[0]!.click();
    assertDeepEquals(
        ['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb', 'b1'],
        await handler.whenCalled('openConversation'));
  });

  test('RendersUntrustedStringsAsText', async function() {
    const markup = '<img src="x" onerror="alert(1)">';
    await createApp(
        [createAgent({conversations: [createConversation({title: markup})]})]);
    assertEquals(
        markup, app.shadowRoot.querySelector('.title')!.textContent.trim());
    assertFalse(!!app.shadowRoot.querySelector('.title img'));
  });

  test('ShowsAgentIconWithoutExtensionId', async function() {
    await createApp([createAgent()]);
    assertEquals(
        'chrome://extension-icon/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/24/1',
        app.shadowRoot.querySelector('.agent-icon')!.getAttribute('src'));
  });

  test('ShowsHighResolutionAgentIconWithoutExtensionId', async function() {
    await createApp([createAgent()]);
    assertEquals(
        'chrome://extension-icon/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/24/1 1x, ' +
            'chrome://extension-icon/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/48/1 2x',
        app.shadowRoot.querySelector('.agent-icon')!.getAttribute('srcset'));
  });

  test('BadgesAgentIconWithStatus', async function() {
    await createApp([createAgent()]);
    assertTrue(!!app.shadowRoot.querySelector('.icon-container .status'));
  });

  test('ShowsAgentIconWithExtensionId', async function() {
    setExtensionId('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa');
    await createApp([createAgent()]);
    assertEquals(
        'chrome://extension-icon/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/24/1',
        app.shadowRoot.querySelector('.agent-icon')!.getAttribute('src'));
  });

  test('ShowsStatusIconWithExtensionId', async function() {
    setExtensionId('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa');
    await createApp([createAgent()]);
    assertTrue(!!app.shadowRoot.querySelector('.conversation .status'));
  });

  test('ShowsIconOfEachConversationAgent', async function() {
    await createApp([
      createAgent({conversations: [createConversation({id: 'a1'})]}),
      createAgent({
        extensionId: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        conversations: [createConversation({
          id: 'b1',
          lastActivityTime: new Date(2026, 1),
        })],
      }),
    ]);
    assertDeepEquals(
        [
          'chrome://extension-icon/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/24/1',
          'chrome://extension-icon/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/24/1',
        ],
        Array.from(
            app.shadowRoot.querySelectorAll('.agent-icon'),
            icon => icon.getAttribute('src')));
  });

  test('ShowsTimeOfFinishedConversation', async function() {
    await createApp([createAgent({
      conversations: [createConversation({
        status: ConversationStatus.kFinished,
        unseen: true,
        lastActivityTime: new Date(2020, 0, 15),
      })],
    })]);
    assertEquals(
        'Jan 15', app.shadowRoot.querySelector('.time')!.textContent.trim());
  });

  test('HidesTimeOfOngoingConversation', async function() {
    await createApp([createAgent({
      conversations: [createConversation({
        lastActivityTime: new Date(2020, 0, 15),
      })],
    })]);
    assertFalse(!!app.shadowRoot.querySelector('.time'));
  });

  test('RendersAndClicksDeliveredNotifications', async function() {
    await createApp([createAgent({
      conversations: [],
      notifications: [
        createNotification({
          id: 'notif-with-body',
          title: 'Flight booked',
          body: 'Confirmation #42',
          status: ConversationStatus.kFinished,
          timestamp: new Date(2026, 0, 2),
        }),
        createNotification({
          id: 'notif-no-body',
          title: 'Needs approval',
          body: '',
          status: ConversationStatus.kNeedsHumanInput,
          timestamp: new Date(2026, 0, 1),
        }),
        createNotification({
          id: 'notif-no-type',
          title: 'Flight delayed',
          body: '',
          status: null,
          timestamp: new Date(2025, 11, 31),
        }),
      ],
    })]);

    assertDeepEquals(
        ['Flight booked', 'Needs approval', 'Flight delayed'], getTitles());
    const rows = app.shadowRoot.querySelectorAll('.conversation');
    assertEquals(3, rows.length);
    assertTrue(!!rows[0]!.querySelector('.status'));
    assertTrue(!!rows[1]!.querySelector('.status'));
    assertFalse(!!rows[2]!.querySelector('.status'));
    assertFalse(!!rows[2]!.querySelector('.label'));
    assertDeepEquals(
        ['Confirmation #42', loadTimeData.getString('statusNeedsHumanInput')],
        Array.from(
            app.shadowRoot.querySelectorAll('.conversation .label'),
            label => label.textContent.trim()));

    app.shadowRoot.querySelector<HTMLElement>('.conversation')!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', 'notif-with-body'],
        await handler.whenCalled('clickNotification'));
    assertEquals(0, handler.getCallCount('openConversation'));
  });
});

suite('FormatConversationTime', function() {
  const now = new Date(2026, 11, 17, 12, 0);

  test('HidesTimeOfOngoingConversation', function() {
    assertEquals(
        null,
        formatConversationTime(
            new Date(2026, 11, 17, 11, 55), ConversationStatus.kOngoing, now));
  });

  test('HidesMissingTime', function() {
    assertEquals(
        null, formatConversationTime(null, ConversationStatus.kFinished, now));
  });

  test('HidesInvalidTime', function() {
    assertEquals(
        null,
        formatConversationTime(
            new Date(NaN), ConversationStatus.kFinished, now));
  });

  test('HidesFutureTime', function() {
    assertEquals(
        null,
        formatConversationTime(
            new Date(2026, 11, 17, 12, 5), ConversationStatus.kFinished, now));
  });

  test('ShowsMinutesAgoWithinAnHour', function() {
    assertEquals(
        '59m ago',
        formatConversationTime(
            new Date(2026, 11, 17, 11, 0, 30), ConversationStatus.kFailed,
            now));
  });

  test('ShowsOneMinuteAgoForLessThanAMinute', function() {
    assertEquals(
        '1m ago',
        formatConversationTime(
            new Date(2026, 11, 17, 11, 59, 30),
            ConversationStatus.kNeedsHumanInput, now));
  });

  test('ShowsOneMinuteAgoForNow', function() {
    assertEquals(
        '1m ago',
        formatConversationTime(
            new Date(now.getTime()), ConversationStatus.kFinished, now));
  });

  test('ShowsMinutesAgoAcrossMidnight', function() {
    assertEquals(
        '30m ago',
        formatConversationTime(
            new Date(2026, 11, 16, 23, 45), ConversationStatus.kFinished,
            new Date(2026, 11, 17, 0, 15)));
  });

  test('ShowsDayForYesterdayWithinADay', function() {
    assertEquals(
        'Dec 16',
        formatConversationTime(
            new Date(2026, 11, 16, 23, 0), ConversationStatus.kFinished,
            new Date(2026, 11, 17, 0, 30)));
  });

  test('ShowsTimeOfDayEarlierToday', function() {
    const date = new Date(2026, 11, 17, 11, 0);
    assertEquals(
        date.toLocaleTimeString(
            undefined, {hour: 'numeric', minute: '2-digit'}),
        formatConversationTime(date, ConversationStatus.kFinished, now));
  });

  test('ShowsDayBeforeToday', function() {
    assertEquals(
        'Dec 15',
        formatConversationTime(
            new Date(2026, 11, 15, 23, 0), ConversationStatus.kFinished, now));
  });
});

suite('GetFlyoutConversations', function() {
  test('FormatsTimesAgainstGivenNow', function() {
    const now = new Date(2026, 11, 17, 12, 0);
    const conversations = getFlyoutConversations(
        [createAgent({
          conversations: [
            createConversation({
              status: ConversationStatus.kFinished,
              unseen: true,
              lastActivityTime: new Date(2026, 11, 17, 11, 55),
            }),
            createConversation({
              status: ConversationStatus.kOngoing,
              lastActivityTime: new Date(2026, 11, 17, 11, 50),
            }),
            createConversation({
              status: ConversationStatus.kFailed,
              unseen: true,
              lastActivityTime: new Date(2026, 11, 15, 23, 0),
            }),
          ],
        })],
        now);
    assertDeepEquals(
        ['5m ago', null, 'Dec 15'],
        conversations.map(item => item.formattedTime));
  });
});
