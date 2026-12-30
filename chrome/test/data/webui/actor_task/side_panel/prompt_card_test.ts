// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-task-side-panel/prompt_card.js';

import type {UserRequest, UserResponse} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {MAX_USER_REPLY_TEXT_BYTES, UserRequestKind} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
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
    assertEquals(null, card.shadowRoot.querySelector('#replyForm'));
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

  test(
      'renders multi-option confirmation and submits chosen index',
      async () => {
        card.request = createUserRequest({
          id: 31,
          kind: UserRequestKind.kConfirmation,
          title: 'Choose delivery option',
          options: ['Standard', 'Express'],
        });
        await microtasksFinished();

        assertEquals(null, card.shadowRoot.querySelector('#approveButton'));
        const optionButtons =
            Array.from(card.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '.option-button'));
        assertDeepEquals(
            ['Standard', 'Express'],
            optionButtons.map(b => b.textContent.trim()));
        optionButtons[1]!.click();
        assertDeepEquals(
            [{
              requestId: 31,
              data: {
                confirmation: {approval: {selectedOptionIndex: 1}},
              },
            }],
            responses);
      });

  test('renders binary sign-in card and submits continue payload', async () => {
    card.request = createUserRequest({
      id: 32,
      kind: UserRequestKind.kSignIn,
      title: '',
      message: 'Sign in to continue.',
      options: [],
    });
    await microtasksFinished();

    assertEquals(
        loadTimeData.getString('promptSignInTitle'),
        card.shadowRoot.querySelector('#heading')?.textContent.trim());
    const continueButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
    assertTrue(!!continueButton);
    assertEquals(
        loadTimeData.getString('promptSignInApprove'),
        continueButton.textContent.trim());
    continueButton.click();
    assertDeepEquals(
        [{
          requestId: 32,
          data: {signIn: {approval: {selectedOptionIndex: null}}},
        }],
        responses);
  });

  test(
      'renders multi-option sign-in card and submits selected option',
      async () => {
        card.request = createUserRequest({
          id: 33,
          kind: UserRequestKind.kSignIn,
          title: 'Choose account',
          options: ['alex@example.com', 'alex.work@example.com'],
        });
        await microtasksFinished();

        const optionsGroup = card.shadowRoot.querySelector('#options');
        assertTrue(!!optionsGroup);
        assertEquals('group', optionsGroup.getAttribute('role'));
        const declineButton =
            card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
        assertTrue(!!declineButton);
        assertFalse(declineButton.classList.contains('tonal-button'));

        const optionButtons = Array.from(
            optionsGroup.querySelectorAll<HTMLButtonElement>('.option-button'));
        assertDeepEquals(
            ['alex@example.com', 'alex.work@example.com'],
            optionButtons.map(b => b.textContent.trim()));
        optionButtons[0]!.click();
        assertDeepEquals(
            [{
              requestId: 33,
              data: {signIn: {approval: {selectedOptionIndex: 0}}},
            }],
            responses);
      });

  test('submits decline on multi-option sign-in card', async () => {
    card.request = createUserRequest({
      id: 34,
      kind: UserRequestKind.kSignIn,
      options: ['alex@example.com'],
    });
    await microtasksFinished();

    card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton')!.click();
    assertDeepEquals(
        [{requestId: 34, data: {signIn: {approval: null}}}], responses);
  });

  test(
      'renders reply option pills without free-text input and submits option',
      async () => {
        card.request = createUserRequest({
          id: 41,
          kind: UserRequestKind.kReply,
          title: '',
          message: 'Which address?',
          options: ['Home', 'Work'],
          allowsFreeText: false,
        });
        await microtasksFinished();

        assertEquals(
            loadTimeData.getString('promptReplyTitle'),
            card.shadowRoot.querySelector('#heading')?.textContent.trim());
        assertEquals(null, card.shadowRoot.querySelector('#approveButton'));
        assertEquals(null, card.shadowRoot.querySelector('#replyForm'));

        const optionButtons =
            Array.from(card.shadowRoot.querySelectorAll<HTMLButtonElement>(
                '#options .option-button'));
        assertDeepEquals(
            ['Home', 'Work'], optionButtons.map(b => b.textContent.trim()));
        optionButtons[1]!.click();
        assertDeepEquals(
            [{
              requestId: 41,
              data: {reply: {payload: {selectedOptionIndex: 1}}},
            }],
            responses);
      });

  test('submits dismiss on reply card', async () => {
    card.request = createUserRequest({
      id: 42,
      kind: UserRequestKind.kReply,
      options: ['Home'],
      allowsFreeText: false,
    });
    await microtasksFinished();

    const dismissButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#declineButton');
    assertTrue(!!dismissButton);
    assertEquals(
        loadTimeData.getString('promptReplyDismiss'),
        dismissButton.textContent.trim());
    dismissButton.click();
    assertDeepEquals(
        [{requestId: 42, data: {reply: {payload: null}}}], responses);
  });

  test('disables send button initially on free-text reply card', async () => {
    card.request = createUserRequest({
      id: 50,
      kind: UserRequestKind.kReply,
      allowsFreeText: true,
    });
    await microtasksFinished();

    const sendButton =
        card.shadowRoot.querySelector<HTMLButtonElement>('#sendReplyButton');
    assertTrue(!!sendButton);
    assertTrue(sendButton.disabled);
  });

  test(
      'blocks whitespace-only and NUL-containing free-text replies',
      async () => {
        card.request = createUserRequest({
          id: 51,
          kind: UserRequestKind.kReply,
          allowsFreeText: true,
        });
        await microtasksFinished();

        const input =
            card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        const form =
            card.shadowRoot.querySelector<HTMLFormElement>('#replyForm');
        const sendButton = card.shadowRoot.querySelector<HTMLButtonElement>(
            '#sendReplyButton');
        assertTrue(!!input);
        assertTrue(!!form);
        assertTrue(!!sendButton);

        input.value = '   ';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();
        assertTrue(sendButton.disabled);
        form.dispatchEvent(new Event('submit', {cancelable: true}));
        assertEquals(0, responses.length);

        input.value = 'bad\0text';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();
        assertTrue(sendButton.disabled);
        form.dispatchEvent(new Event('submit', {cancelable: true}));
        assertEquals(0, responses.length);
      });

  test(
      'surfaces alert and blocks submit when reply exceeds UTF-8 byte limit',
      async () => {
        card.request = createUserRequest({
          id: 52,
          kind: UserRequestKind.kReply,
          allowsFreeText: true,
        });
        await microtasksFinished();

        const input =
            card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        const form =
            card.shadowRoot.querySelector<HTMLFormElement>('#replyForm');
        const sendButton = card.shadowRoot.querySelector<HTMLButtonElement>(
            '#sendReplyButton');
        assertTrue(!!input);
        assertTrue(!!form);
        assertTrue(!!sendButton);

        // Multi-byte emoji = 4 UTF-8 bytes each.
        input.value = '😀'.repeat(MAX_USER_REPLY_TEXT_BYTES / 4) + 'a';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();
        assertTrue(sendButton.disabled);
        assertEquals('true', input.getAttribute('aria-invalid'));
        assertEquals('replyError', input.getAttribute('aria-describedby'));
        assertTrue(!!card.shadowRoot.querySelector('#replyError'));
        form.dispatchEvent(new Event('submit', {cancelable: true}));
        assertEquals(0, responses.length);
      });

  test(
      'accepts exact UTF-8 byte limit reply and disables input after submit',
      async () => {
        card.request = createUserRequest({
          id: 53,
          kind: UserRequestKind.kReply,
          allowsFreeText: true,
        });
        await microtasksFinished();

        const input =
            card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        const sendButton = card.shadowRoot.querySelector<HTMLButtonElement>(
            '#sendReplyButton');
        assertTrue(!!input);
        assertTrue(!!sendButton);

        const maxUtf8 = '😀'.repeat(MAX_USER_REPLY_TEXT_BYTES / 4);
        input.value = maxUtf8;
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();
        assertFalse(sendButton.disabled);
        assertEquals('false', input.getAttribute('aria-invalid'));
        assertEquals(null, input.getAttribute('aria-describedby'));
        assertEquals(null, card.shadowRoot.querySelector('#replyError'));

        sendButton.click();
        assertDeepEquals(
            [{
              requestId: 53,
              data: {reply: {payload: {replyText: maxUtf8}}},
            }],
            responses);
        await microtasksFinished();
        assertTrue(input.disabled);
        assertTrue(sendButton.disabled);
      });

  test('preserves draft reply across same-ID snapshot refresh', async () => {
    card.request = createUserRequest({
      id: 54,
      kind: UserRequestKind.kReply,
      allowsFreeText: true,
    });
    await microtasksFinished();

    const input =
        card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
    assertTrue(!!input);
    input.value = '  Leave at front door  ';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();

    card.request = createUserRequest({
      id: 54,
      kind: UserRequestKind.kReply,
      allowsFreeText: true,
    });
    await microtasksFinished();
    assertEquals('  Leave at front door  ', input.value);
  });

  test('trims surrounding whitespace on reply form submit', async () => {
    card.request = createUserRequest({
      id: 55,
      kind: UserRequestKind.kReply,
      allowsFreeText: true,
    });
    await microtasksFinished();

    const input =
        card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
    assertTrue(!!input);
    input.value = '  Leave at front door  ';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();

    card.shadowRoot.querySelector<HTMLFormElement>('#replyForm')!.dispatchEvent(
        new Event('submit', {cancelable: true}));
    assertDeepEquals(
        [{
          requestId: 55,
          data: {reply: {payload: {replyText: 'Leave at front door'}}},
        }],
        responses);
  });

  test(
      'resets draft reply and re-enables input on new request ID', async () => {
        card.request = createUserRequest({
          id: 56,
          kind: UserRequestKind.kReply,
          allowsFreeText: true,
        });
        await microtasksFinished();

        const input =
            card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        assertTrue(!!input);
        input.value = 'Leave at front door';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();
        card.shadowRoot.querySelector<HTMLFormElement>('#replyForm')!
            .dispatchEvent(new Event('submit', {cancelable: true}));
        await microtasksFinished();
        assertTrue(input.disabled);

        card.request = createUserRequest({
          id: 57,
          kind: UserRequestKind.kReply,
          allowsFreeText: true,
        });
        await microtasksFinished();
        assertEquals('', input.value);
        assertFalse(input.disabled);
      });

  test('renders nothing when request is null', () => {
    assertEquals(null, card.shadowRoot.querySelector('#card'));
  });

  test(
      'isSupportedPromptRequest filters passive and non-answerable requests',
      () => {
        assertTrue(isSupportedPromptRequest(createUserRequest({id: 1})));
        assertTrue(isSupportedPromptRequest(
            createUserRequest({id: 1, options: ['A', 'B']})));
        assertTrue(isSupportedPromptRequest(
            createUserRequest({id: 2, kind: UserRequestKind.kSignIn})));
        assertTrue(isSupportedPromptRequest(createUserRequest(
            {id: 3, kind: UserRequestKind.kReply, options: ['Home']})));
        assertTrue(isSupportedPromptRequest(createUserRequest(
            {id: 4, kind: UserRequestKind.kReply, allowsFreeText: true})));

        assertFalse(isSupportedPromptRequest(null));
        assertFalse(isSupportedPromptRequest(undefined));
        assertFalse(isSupportedPromptRequest(createUserRequest({id: 0})));
        assertFalse(isSupportedPromptRequest(
            createUserRequest({id: 0, kind: UserRequestKind.kSignIn})));
        assertFalse(isSupportedPromptRequest(createUserRequest(
            {id: 0, kind: UserRequestKind.kReply, allowsFreeText: true})));
        assertFalse(isSupportedPromptRequest(createUserRequest({
          id: 5,
          kind: UserRequestKind.kReply,
          options: [],
          allowsFreeText: false,
        })));
        assertFalse(isSupportedPromptRequest(
            createUserRequest({id: 6, kind: UserRequestKind.kActOnPage})));
        assertFalse(isSupportedPromptRequest(
            createUserRequest({id: 7, kind: UserRequestKind.kOther})));
      });
});
