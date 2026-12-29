// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-task-side-panel/prompt_card.js';

import type {UserRequest, UserResponse} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {UserRequestKind} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import type {ActorTaskPromptCardElement} from 'chrome://actor-task-side-panel/prompt_card.js';
import {isSupportedPromptRequest} from 'chrome://actor-task-side-panel/prompt_card.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createUserRequest(overrides: Partial<UserRequest> = {}): UserRequest {
  return {
    id: 1,
    kind: UserRequestKind.kConfirmation,
    title: '',
    message: 'Approve submitting the updated password?',
    options: [],
    allowsFreeText: false,
    ...overrides,
  };
}

suite('ActorTaskPromptCardTest', () => {
  let card: ActorTaskPromptCardElement;
  let responses: UserResponse[];

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    responses = [];
    card = document.createElement('actor-task-prompt-card');
    card.addEventListener('answer-request', (e: Event) => {
      responses.push((e as CustomEvent<UserResponse>).detail);
    });
    document.body.appendChild(card);
    await microtasksFinished();
  });

  test('renders confirmation title, message, and button labels', async () => {
    card.request = createUserRequest({
      id: 11,
      title: 'Save DNS changes?',
      message: 'Replace 2 TXT records on example.com.',
    });
    await microtasksFinished();

    assertEquals(
        'Save DNS changes?',
        card.shadowRoot.querySelector('#heading')?.textContent.trim());
    assertEquals(
        'Replace 2 TXT records on example.com.',
        card.shadowRoot.querySelector('#message')?.textContent.trim());
    assertEquals(
        loadTimeData.getString('promptConfirmApprove'),
        card.shadowRoot.querySelector('#approveButton')?.textContent.trim());
    assertEquals(
        loadTimeData.getString('promptConfirmDecline'),
        card.shadowRoot.querySelector('#declineButton')?.textContent.trim());
  });

  test('falls back to default heading and omits blank message', async () => {
    card.request = createUserRequest({id: 12, title: '   ', message: '  '});
    await microtasksFinished();

    assertEquals(
        loadTimeData.getString('promptConfirmTitle'),
        card.shadowRoot.querySelector('#heading')?.textContent.trim());
    assertEquals(null, card.shadowRoot.querySelector('#message'));
  });

  test('submits approve payload and deduplicates synchronous clicks',
       async () => {
         card.request = createUserRequest({id: 13});
         await microtasksFinished();

         const approveButton =
             card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
         const declineButton =
             card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
         assertTrue(!!approveButton);
         assertTrue(!!declineButton);

         approveButton.click();
         // Synchronous second click before Lit flushes `[disabled]` is ignored.
         declineButton.click();
         assertDeepEquals(
             [{
               requestId: 13,
               data: {
                 confirmation: {
                   approval: {selectedOptionIndex: null},
                 },
               },
             }],
             responses);

         await microtasksFinished();
         assertTrue(approveButton.disabled);
         assertTrue(declineButton.disabled);
       });

  test('preserves submitted state across refreshes and task switches',
       async () => {
         card.request = createUserRequest({id: 14});
         await microtasksFinished();
         const approveButton =
             card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
         const declineButton =
             card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
         assertTrue(!!approveButton);
         assertTrue(!!declineButton);

         approveButton.click();
         await microtasksFinished();
         assertTrue(approveButton.disabled);

         // Same request ID delivered in a fresh snapshot stays disabled.
         card.request = createUserRequest({id: 14});
         await microtasksFinished();
         assertTrue(approveButton.disabled);

         // New request ID is enabled and can also be submitted.
         card.request = createUserRequest({id: 15});
         await microtasksFinished();
         assertFalse(approveButton.disabled);
         assertFalse(declineButton.disabled);
         declineButton.click();
         await microtasksFinished();
         assertTrue(declineButton.disabled);

         // Switching back to the previously answered ID keeps buttons disabled.
         card.request = createUserRequest({id: 14});
         await microtasksFinished();
         assertTrue(approveButton.disabled);
         assertTrue(declineButton.disabled);
         approveButton.click();
         assertEquals(2, responses.length);
       });

  test('respects external disabled property', async () => {
    card.request = createUserRequest({id: 16});
    card.disabled = true;
    await microtasksFinished();

    const approveButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
    const declineButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
    assertTrue(!!approveButton);
    assertTrue(!!declineButton);
    assertTrue(approveButton.disabled);
    assertTrue(declineButton.disabled);
    approveButton.click();
    assertEquals(0, responses.length);
  });

  test('submits decline payload', async () => {
    card.request = createUserRequest({id: 21});
    await microtasksFinished();

    const declineButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
    assertTrue(!!declineButton);
    declineButton.click();

    assertDeepEquals(
        [{
          requestId: 21,
          data: {
            confirmation: {
              approval: null,
            },
          },
        }],
        responses);
  });

  test('renders nothing when request is null', () => {
    assertEquals(null, card.shadowRoot.querySelector('#card'));
  });

  test('isSupportedPromptRequest filters passive and unsupported requests',
       () => {
         assertTrue(isSupportedPromptRequest(createUserRequest({id: 1})));
         assertFalse(isSupportedPromptRequest(null));
         assertFalse(isSupportedPromptRequest(undefined));
         assertFalse(isSupportedPromptRequest(createUserRequest({id: 0})));
         assertFalse(isSupportedPromptRequest(
             createUserRequest({id: 1, options: ['Option A']})));
         assertFalse(isSupportedPromptRequest(
             createUserRequest({id: 2, kind: UserRequestKind.kSignIn})));
         assertFalse(isSupportedPromptRequest(
             createUserRequest({id: 3, kind: UserRequestKind.kReply})));
         assertFalse(isSupportedPromptRequest(
             createUserRequest({id: 4, kind: UserRequestKind.kActOnPage})));
         assertFalse(isSupportedPromptRequest(
             createUserRequest({id: 5, kind: UserRequestKind.kOther})));
       });
});
