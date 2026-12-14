// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {CrButtonElement} from '//resources/cr_elements/cr_button/cr_button.js';
import type {CrCheckboxElement} from '//resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrTextareaElement} from '//resources/cr_elements/cr_textarea/cr_textarea.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {AiFeedbackDialogElement, AiFeedbackSubmittedDetail} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {AiNegativeFeedbackReason} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

import {setupTestEnvironment} from './common.js';

suite('AiFeedbackDialog', () => {
  let dialog: AiFeedbackDialogElement;
  let shadowRoot: ShadowRoot;

  function getCheckboxes(): NodeListOf<CrCheckboxElement> {
    return shadowRoot.querySelectorAll<CrCheckboxElement>('.reason-checkbox');
  }

  function getCheckbox(reason: AiNegativeFeedbackReason): CrCheckboxElement {
    return shadowRoot.querySelector<CrCheckboxElement>(
        `.reason-checkbox[data-reason="${reason}"]`)!;
  }

  function getSubmitButton(): CrButtonElement {
    return shadowRoot.querySelector<CrButtonElement>('#submitButton')!;
  }

  function getCancelButton(): CrButtonElement {
    return shadowRoot.querySelector<CrButtonElement>('#cancelButton')!;
  }

  async function setCheckbox(
      reason: AiNegativeFeedbackReason, checked: boolean) {
    const checkbox = getCheckbox(reason);
    checkbox.checked = checked;
    checkbox.dispatchEvent(new CustomEvent(
        'checked-changed', {detail: {value: checked}, bubbles: true}));
    await microtasksFinished();
  }

  function getOtherOptionRow(): HTMLButtonElement {
    return shadowRoot.querySelector<HTMLButtonElement>('#otherOptionRow')!;
  }

  function getOtherTextarea(): CrTextareaElement {
    return shadowRoot.querySelector<CrTextareaElement>('#otherFeedbackInput')!;
  }

  async function openOtherView() {
    getOtherOptionRow().click();
    await microtasksFinished();
  }

  async function goBackToChecklist() {
    shadowRoot.querySelector<CrIconButtonElement>('#backButton')!.click();
    await microtasksFinished();
  }

  async function setOtherText(value: string) {
    const textarea = getOtherTextarea();
    textarea.value = value;
    await microtasksFinished();
  }

  async function submitAndWait() {
    const whenSubmitted =
        eventToPromise<CustomEvent<AiFeedbackSubmittedDetail>>(
            'ai-feedback-submitted', dialog);
    getSubmitButton().click();
    return (await whenSubmitted).detail;
  }

  async function createDialog() {
    dialog = document.createElement('ai-feedback-dialog');
    document.body.appendChild(dialog);
    await microtasksFinished();
    assertTrue(!!dialog.shadowRoot);
    shadowRoot = dialog.shadowRoot;
  }

  async function closeDialog() {
    if (dialog && dialog.isConnected && dialog.$.aiFeedbackDialog.open) {
      const whenClosed = eventToPromise('close', dialog);
      dialog.$.aiFeedbackDialog.close();
      await whenClosed;
    }
  }

  async function enableOtherOption() {
    loadTimeData.overrideValues({aiPlaybackFeedbackOtherEnabled: true});
    await closeDialog();
    dialog.remove();
    await createDialog();
  }

  setup(async () => {
    setupTestEnvironment();
    loadTimeData.overrideValues({aiPlaybackFeedbackOtherEnabled: false});
    await createDialog();
  });

  teardown(async () => {
    await closeDialog();
    loadTimeData.overrideValues({aiPlaybackFeedbackOtherEnabled: false});
  });

  test('renders checklist view initially with disabled submit button', () => {
    assertTrue(dialog.$.aiFeedbackDialog.open);
    assertEquals(
        'What went wrong?',
        shadowRoot.querySelector('.dialog-title')?.textContent?.trim());

    const checkboxes = getCheckboxes();
    assertEquals(5, checkboxes.length);
    for (const checkbox of checkboxes) {
      assertFalse(checkbox.checked);
    }

    assertFalse(!!shadowRoot.querySelector('#otherOptionRow'));
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackDialogTitle'),
        dialog.$.aiFeedbackDialog.getNative().getAttribute('aria-label'));
    assertTrue(getSubmitButton().disabled);
  });

  test('renders other option row when feature flag is enabled', async () => {
    await enableOtherOption();
    assertTrue(!!getOtherOptionRow());
    assertEquals(
        'true',
        getOtherOptionRow().querySelector('cr-icon')?.getAttribute(
            'aria-hidden'));
  });

  test(
      'selecting and deselecting checkboxes toggles submit button and emits payload',
      async () => {
        await setCheckbox(AiNegativeFeedbackReason.BAD_VOICE, true);
        assertFalse(getSubmitButton().disabled);

        await setCheckbox(AiNegativeFeedbackReason.OFFENSIVE, true);
        await setCheckbox(AiNegativeFeedbackReason.BAD_VOICE, false);
        assertFalse(getSubmitButton().disabled);

        const detail = await submitAndWait();
        assertDeepEquals([AiNegativeFeedbackReason.OFFENSIVE], detail.reasons);
        assertEquals('', detail.otherText);
      });

  test(
      'submit button is disabled again when all checkboxes are unselected',
      async () => {
        await setCheckbox(AiNegativeFeedbackReason.BAD_VOICE, true);
        await setCheckbox(AiNegativeFeedbackReason.TECHNICAL_ISSUE, true);
        assertFalse(getSubmitButton().disabled);

        await setCheckbox(AiNegativeFeedbackReason.BAD_VOICE, false);
        assertFalse(getSubmitButton().disabled);

        await setCheckbox(AiNegativeFeedbackReason.TECHNICAL_ISSUE, false);
        assertTrue(getSubmitButton().disabled);
      });

  test(
      'navigates in-place between checklist and other view and preserves state',
      async () => {
        await enableOtherOption();
        await setCheckbox(AiNegativeFeedbackReason.NOT_FACTUALLY_CORRECT, true);
        await openOtherView();

        assertFalse(getSubmitButton().disabled);
        await setOtherText('   ');
        assertFalse(getSubmitButton().disabled);
        await setOtherText('  Audio cut off early  ');
        assertFalse(getSubmitButton().disabled);

        await goBackToChecklist();
        assertTrue(getCheckbox(AiNegativeFeedbackReason.NOT_FACTUALLY_CORRECT)
                       .checked);
        assertEquals(getOtherOptionRow(), shadowRoot.activeElement);

        await openOtherView();
        assertEquals('  Audio cut off early  ', getOtherTextarea().value);

        const detail = await submitAndWait();
        assertDeepEquals(
            [AiNegativeFeedbackReason.NOT_FACTUALLY_CORRECT], detail.reasons);
        assertEquals('Audio cut off early', detail.otherText);
      });

  test('other view labels the text input for assistive tech', async () => {
    await enableOtherOption();
    await openOtherView();
    const backButton =
        shadowRoot.querySelector<CrIconButtonElement>('#backButton');
    assertTrue(!!backButton);
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackBack'),
        backButton.getAttribute('aria-label'));
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackBack'),
        backButton.getAttribute('title'));
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackReasonOther'),
        dialog.$.aiFeedbackDialog.getNative().getAttribute('aria-label'));

    const subtitle = shadowRoot.querySelector<HTMLElement>('.dialog-subtitle');
    assertTrue(!!subtitle);
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackOtherSubtitle'),
        subtitle.textContent.trim());

    const input = getOtherTextarea().$.input;
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackOtherSubtitle'),
        input.getAttribute('aria-label'));
    assertEquals(input, getOtherTextarea().shadowRoot.activeElement);

    await goBackToChecklist();
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackDialogTitle'),
        dialog.$.aiFeedbackDialog.getNative().getAttribute('aria-label'));
    assertEquals(
        dialog.i18n('aiPlaybackFeedbackDialogSubtitle'),
        subtitle.textContent.trim());
  });

  test('trims whitespace-only text when a checkbox is selected', async () => {
    await enableOtherOption();
    await setCheckbox(AiNegativeFeedbackReason.BAD_VOICE, true);
    await openOtherView();
    await setOtherText('  \n\t ');

    const detail = await submitAndWait();
    assertDeepEquals([AiNegativeFeedbackReason.BAD_VOICE], detail.reasons);
    assertEquals('', detail.otherText);
  });

  test(
      'other view requires non-whitespace text and submits from checklist',
      async () => {
        await enableOtherOption();
        await openOtherView();
        assertTrue(getSubmitButton().disabled);

        await setOtherText(' \n ');
        assertTrue(getSubmitButton().disabled);

        await setOtherText('Voice cracked near the end');
        assertFalse(getSubmitButton().disabled);

        await setOtherText('   ');
        assertTrue(getSubmitButton().disabled);

        await setOtherText('Voice cracked near the end');
        assertFalse(getSubmitButton().disabled);

        await goBackToChecklist();
        assertFalse(getSubmitButton().disabled);

        const detail = await submitAndWait();
        assertDeepEquals([], detail.reasons);
        assertEquals('Voice cracked near the end', detail.otherText);
      });

  test(
      'consumes keydown events inside dialog so shortcuts do not bubble out',
      async () => {
        await enableOtherOption();
        assertTrue(dialog.$.aiFeedbackDialog.consumeKeydownEvent);

        let bubbledToDocument = false;
        const listener = () => {
          bubbledToDocument = true;
        };
        document.addEventListener('keydown', listener);
        try {
          const checkbox = getCheckbox(AiNegativeFeedbackReason.BAD_VOICE);
          checkbox.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'k', bubbles: true, composed: true}));
          assertFalse(bubbledToDocument);

          await openOtherView();
          const textarea = getOtherTextarea();
          textarea.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'k', bubbles: true, composed: true}));
          textarea.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'ArrowLeft', bubbles: true, composed: true}));
          assertFalse(bubbledToDocument);
        } finally {
          document.removeEventListener('keydown', listener);
        }
      });

  test('cancel button closes dialog and emits close event', async () => {
    const whenClosed = eventToPromise('close', dialog);
    getCancelButton().click();
    await whenClosed;
    assertFalse(dialog.$.aiFeedbackDialog.open);
  });

  test('escape closes dialog', async () => {
    // Synthetic key events do not trigger the native <dialog> behavior, so
    // dispatch the cancel event that pressing Escape produces.
    const whenCancelled = eventToPromise('cancel', dialog);
    dialog.$.aiFeedbackDialog.getNative().dispatchEvent(
        new CustomEvent('cancel', {cancelable: true}));
    await whenCancelled;
    assertFalse(dialog.$.aiFeedbackDialog.open);
  });
});
