// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/tab_groups/tab_groups.js';

import {browserProxyFactory, ChatRole, PageHandlerRemote, PreferencesChangeSource} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {PageRemote, TabGroup, TabInfo} from 'chrome://context-hub/context_hub.mojom-webui.js';
import type {TabGroupsElement} from 'chrome://context-hub/tab_groups/tab_groups.js';
import {GROUPING_FAILED_MESSAGE, MAX_PREFERENCES_WORDS, NOT_ENOUGH_TABS_MESSAGE, PREFERENCES_SAVE_FAILED_MESSAGE, PREFERENCES_TOO_LONG_MESSAGE, PREFERENCES_TOO_MANY_WORDS_MESSAGE} from 'chrome://context-hub/tab_groups/tab_groups.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrInputElement} from 'chrome://resources/cr_elements/cr_input/cr_input.js';
import type {CrTextareaElement} from 'chrome://resources/cr_elements/cr_textarea/cr_textarea.js';
import type {CrToastElement} from 'chrome://resources/cr_elements/cr_toast/cr_toast.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createTab(id: number, title: string): TabInfo {
  return {id: BigInt(id), title, url: `https://example.com/${id}`};
}

function createGroup(label: string, ...tabs: TabInfo[]): TabGroup {
  return {label, tabs, savedGuid: null};
}

const TAB_1 = createTab(1, 'Tab 1');
const TAB_2 = createTab(2, 'Tab 2');
const TAB_3 = createTab(3, 'Tab 3');
const TAB_4 = createTab(4, 'Tab 4');

function groupingResult(groups: TabGroup[], ungroupedTabs: TabInfo[] = []) {
  return {groups, ungroupedTabs, llmResponse: null};
}

const DEFAULT_PREFERENCES = '- Group tabs by task.\n- Keep names short.';

suite('TabGroups', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let pageRemote: PageRemote;
  let view: TabGroupsElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      kAutoTabGroups: true,
      kMaxTabGroupChatHistoryTurns: 20,
    });
    handler = TestMock.fromClass(PageHandlerRemote);
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    pageRemote = remote;

    handler.setResultFor(
        'getExistingTabGroupsAndChats',
        Promise.resolve({groups: [], ungroupedTabs: [], history: []}));
    handler.setResultFor(
        'getConfirmedTabGroups', Promise.resolve({groups: []}));
    handler.setResultFor(
        'getTabs', Promise.resolve({tabs: [TAB_1, TAB_2, TAB_3]}));
    handler.setResultFor('replaceTabGroups', Promise.resolve());
    handler.setResultFor('clearTabGroups', Promise.resolve());
    handler.setResultFor('clearTabGroupChatHistory', Promise.resolve());
    handler.setResultFor(
        'confirmAllTabGroups', Promise.resolve({success: true}));
    handler.setResultFor(
        'getAutoTabGroupsPreferences',
        Promise.resolve({text: DEFAULT_PREFERENCES}));
    handler.setResultFor(
        'setAutoTabGroupsPreferences', Promise.resolve({success: true}));
  });

  async function createView() {
    view = document.createElement('tab-groups');
    document.body.appendChild(view);
    await microtasksFinished();
  }

  function $<E extends HTMLElement = HTMLElement>(selector: string): E|null {
    return view.shadowRoot.querySelector<E>(selector);
  }

  function $all(selector: string): HTMLElement[] {
    return Array.from(view.shadowRoot.querySelectorAll<HTMLElement>(selector));
  }

  function groupLabels(): string[] {
    return $all('.group-label').map(el => el.textContent.trim());
  }

  function primaryButton(): CrButtonElement {
    return $<CrButtonElement>('#primary-button')!;
  }

  async function click(selector: string) {
    $(selector)!.click();
    await microtasksFinished();
  }

  // Lands on the suggestions view with TAB_1/TAB_2 grouped and TAB_3 left
  // ungrouped.
  async function checkNow() {
    handler.setResultFor(
        'retrieveAndGroupTabs',
        Promise.resolve(
            groupingResult([createGroup('Work', TAB_1, TAB_2)], [TAB_3])));
    await createView();
    await click('#check-now-button');
  }

  async function typePrompt(text: string) {
    const input = $<CrTextareaElement>('#change-input')!;
    input.value = text;
    input.dispatchEvent(
        new CustomEvent('value-changed', {detail: {value: text}}));
    await microtasksFinished();
  }

  test('landing card requests the default grouping', async () => {
    const resolver = new PromiseResolver<ReturnType<typeof groupingResult>>();
    handler.setResultFor('retrieveAndGroupTabs', resolver.promise);
    await createView();

    assertTrue(!!$('#landing-card'));
    assertFalse(!!$('#prompt-card'));
    assertDeepEquals(
        ['Tab 1', 'Tab 2', 'Tab 3'],
        $all('#landing-card .tab-title').map(el => el.textContent.trim()));

    await click('#check-now-button');
    assertEquals('', handler.getArgs('retrieveAndGroupTabs')[0]);
    assertTrue(!!$('.skeleton-card'));
    assertFalse(!!$('#landing-card'));

    resolver.resolve(groupingResult([createGroup('Work', TAB_1, TAB_2)]));
    await microtasksFinished();
    assertFalse(!!$('.skeleton-card'));
    assertDeepEquals(['Work'], groupLabels());
    assertEquals(
        '1 tab groups suggested', $('.card-title')!.textContent.trim());
    assertEquals('Create groups', primaryButton().textContent.trim());
    assertTrue($<CrButtonElement>('#undo-button')!.disabled);
  });

  test('landing is disabled when the feature is off', async () => {
    loadTimeData.overrideValues({kAutoTabGroups: false});
    await createView();
    assertTrue($<CrButtonElement>('#check-now-button')!.disabled);
    assertEquals(0, handler.getCallCount('getExistingTabGroupsAndChats'));
    assertEquals(0, handler.getCallCount('getAutoTabGroupsPreferences'));
    assertFalse(!!$('#preferences-toast'));
  });

  test('shows status when grouping yields nothing', async () => {
    handler.setResultFor(
        'retrieveAndGroupTabs', Promise.resolve(groupingResult([], [TAB_1])));
    await createView();
    await click('#check-now-button');
    assertEquals(NOT_ENOUGH_TABS_MESSAGE, $('.status')!.textContent.trim());
    assertTrue(!!$('#landing-card'));
  });

  test('restores stored suggestions on load', async () => {
    handler.setResultFor('getExistingTabGroupsAndChats', Promise.resolve({
      groups: [createGroup('Saved', TAB_1, TAB_2)],
      ungroupedTabs: [],
      history: [{role: ChatRole.kUser, content: 'hi'}],
    }));
    await createView();
    assertDeepEquals(['Saved'], groupLabels());
    assertTrue(!!$('#prompt-card'));
  });

  test('create groups confirms and returns to landing', async () => {
    await checkNow();
    handler.resetResolver('getConfirmedTabGroups');
    await click('#primary-button');
    assertEquals(1, handler.getCallCount('confirmAllTabGroups'));
    assertEquals(0, handler.getCallCount('clearTabGroupChatHistory'));
    await handler.whenCalled('getConfirmedTabGroups');
    await microtasksFinished();
    assertTrue(!!$('#landing-card'));
    assertFalse(!!$('#prompt-card'));
  });

  test('typing a prompt turns the primary action into Update', async () => {
    await checkNow();
    await typePrompt('Split by task');
    assertEquals('Update', primaryButton().textContent.trim());

    handler.setResultFor(
        'retrieveAndGroupTabs',
        Promise.resolve(groupingResult(
            [createGroup('A', TAB_1), createGroup('B', TAB_2, TAB_3)])));
    await click('#primary-button');
    assertEquals('Split by task', handler.getArgs('retrieveAndGroupTabs')[1]);
    assertEquals(0, handler.getCallCount('confirmAllTabGroups'));
    assertDeepEquals(['A', 'B'], groupLabels());
    assertEquals('', $<CrTextareaElement>('#change-input')!.value);
    assertFalse($<CrButtonElement>('#undo-button')!.disabled);

    // Undo restores the previous suggestions and syncs them to the browser.
    await click('#undo-button');
    assertDeepEquals(['Work'], groupLabels());
    assertEquals(1, handler.getCallCount('replaceTabGroups'));
    assertDeepEquals(
        ['Work'],
        handler.getArgs('replaceTabGroups')[0].map((g: TabGroup) => g.label));
    assertTrue($<CrButtonElement>('#undo-button')!.disabled);
  });

  test('failed update keeps the current suggestions', async () => {
    await checkNow();
    await typePrompt('Nope');
    handler.setResultFor(
        'retrieveAndGroupTabs', Promise.reject(new Error('failed')));
    await click('#primary-button');
    assertDeepEquals(['Work'], groupLabels());
    assertEquals(GROUPING_FAILED_MESSAGE, $('.status')!.textContent.trim());
    assertTrue($<CrButtonElement>('#undo-button')!.disabled);
  });

  test('rename updates the label and is undoable', async () => {
    await checkNow();
    await click('.edit-group-btn');
    const input = $<CrInputElement>('#rename-input')!;
    input.value = 'Renamed';
    input.dispatchEvent(
        new CustomEvent('value-changed', {detail: {value: 'Renamed'}}));
    input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));
    await microtasksFinished();

    assertDeepEquals(['Renamed'], groupLabels());
    assertEquals('Renamed', handler.getArgs('replaceTabGroups')[0][0].label);
    await click('#undo-button');
    assertDeepEquals(['Work'], groupLabels());
  });

  test('dismissing the last group keeps the session active', async () => {
    await checkNow();
    await click('.dismiss-group-btn');
    assertDeepEquals([], groupLabels());
    assertDeepEquals([], handler.getArgs('replaceTabGroups')[0]);
    assertEquals(
        'No suggested groups left', $('.card-title')!.textContent.trim());
    assertEquals(
        'Not grouped (3)',
        $('#ungrouped-card .card-title')!.textContent.trim());
    assertTrue(primaryButton().disabled);
    assertFalse($<CrButtonElement>('#undo-button')!.disabled);
  });

  test('shows the model response with the suggestions', async () => {
    handler.setResultFor('retrieveAndGroupTabs', Promise.resolve({
      ...groupingResult([createGroup('Work', TAB_1, TAB_2)], [TAB_3]),
      llmResponse: {role: ChatRole.kAssistant, content: 'Grouped by task.'},
    }));
    await createView();
    await click('#check-now-button');
    assertEquals('Grouped by task.', $('.response-text')!.textContent.trim());

    // A follow-up replaces the note; Undo brings the previous one back.
    await typePrompt('Split it');
    handler.setResultFor('retrieveAndGroupTabs', Promise.resolve({
      ...groupingResult([createGroup('A', TAB_1), createGroup('B', TAB_2)]),
      llmResponse: {role: ChatRole.kAssistant, content: 'Split in two.'},
    }));
    await click('#primary-button');
    assertEquals('Split in two.', $('.response-text')!.textContent.trim());
    await click('#undo-button');
    assertEquals('Grouped by task.', $('.response-text')!.textContent.trim());

    await click('#clear-button');
    assertFalse(!!$('.response-text'));
  });

  test('clear discards suggestions and chat context', async () => {
    await checkNow();
    await click('#clear-button');
    assertEquals(1, handler.getCallCount('clearTabGroups'));
    assertEquals(1, handler.getCallCount('clearTabGroupChatHistory'));
    assertTrue(!!$('#landing-card'));
    assertFalse(!!$('#prompt-card'));
  });

  test('clicking a tab switches to it', async () => {
    await checkNow();
    await click('.tab-row');
    assertEquals(TAB_1.id, handler.getArgs('switchToTab')[0]);
  });

  test('confirmed groups keep their actions', async () => {
    handler.setResultFor('getConfirmedTabGroups', Promise.resolve({
      groups: [{
        label: 'Done',
        tabs: [TAB_4],
        savedGuid: {value: 'guid-1'},
      }],
    }));
    handler.setResultFor('removeConfirmedTabGroup', Promise.resolve());
    handler.setResultFor('removeAllConfirmedTabGroups', Promise.resolve());
    await createView();
    assertEquals(
        'Your tab groups (1)',
        $('#confirmed-card .card-title')!.textContent.trim());
    assertTrue(!!$('#confirmed-card .readonly-tab .favicon'));

    await click('.ungroup-one-group-btn');
    assertDeepEquals(
        {value: 'guid-1'}, handler.getArgs('removeConfirmedTabGroup')[0]);
    await click('#ungroup-all-confirmed-groups-button');
    assertEquals(1, handler.getCallCount('removeAllConfirmedTabGroups'));
  });

  // Lands on the suggestions view with "Work" (TAB_1, TAB_2), "Solo" (TAB_4)
  // and TAB_3 left ungrouped.
  async function checkNowWithTwoGroups() {
    handler.setResultFor(
        'retrieveAndGroupTabs',
        Promise.resolve(groupingResult(
            [createGroup('Work', TAB_1, TAB_2), createGroup('Solo', TAB_4)],
            [TAB_3])));
    await createView();
    await click('#check-now-button');
  }

  function groupTabTitles(groupIndex: number): string[] {
    return Array
        .from(
            $all('#suggestions-card .group-card')[groupIndex]!.querySelectorAll(
                '.tab-title'))
        .map(el => el.textContent.trim());
  }

  async function drag(sourceSelector: string, targetSelector: string) {
    const source = $(sourceSelector)!;
    const target = $(targetSelector)!;
    const dataTransfer = new DataTransfer();
    source.dispatchEvent(
        new DragEvent('dragstart', {bubbles: true, dataTransfer}));
    target.dispatchEvent(new DragEvent(
        'dragover', {bubbles: true, cancelable: true, dataTransfer}));
    await microtasksFinished();
    assertTrue(target.classList.contains('drop-target'));
    target.dispatchEvent(
        new DragEvent('drop', {bubbles: true, cancelable: true, dataTransfer}));
    source.dispatchEvent(
        new DragEvent('dragend', {bubbles: true, dataTransfer}));
    await microtasksFinished();
    assertFalse(target.classList.contains('drop-target'));
  }

  test('dragging a tab to another group moves it', async () => {
    await checkNowWithTwoGroups();
    await drag('.tab-item[data-id="1"]', '.group-card[data-group="1"]');
    assertDeepEquals(['Tab 2'], groupTabTitles(0));
    assertDeepEquals(['Tab 4', 'Tab 1'], groupTabTitles(1));
    assertEquals(1, handler.getCallCount('replaceTabGroups'));

    await click('#undo-button');
    assertDeepEquals(['Tab 1', 'Tab 2'], groupTabTitles(0));
    assertDeepEquals(['Tab 4'], groupTabTitles(1));
  });

  test('moving the last tab out removes its group', async () => {
    await checkNowWithTwoGroups();
    await drag('.tab-item[data-id="4"]', '#ungrouped-card');
    assertDeepEquals(['Work'], groupLabels());
    assertEquals(
        'Not grouped (2)',
        $('#ungrouped-card .card-title')!.textContent.trim());
  });

  test('dropping a tab on its own group is a no-op', async () => {
    await checkNowWithTwoGroups();
    await drag('.tab-item[data-id="1"]', '.group-card[data-group="0"]');
    assertDeepEquals(['Tab 1', 'Tab 2'], groupTabTitles(0));
    assertEquals(0, handler.getCallCount('replaceTabGroups'));
    assertTrue($<CrButtonElement>('#undo-button')!.disabled);
  });

  test('dragging a group header reorders the groups', async () => {
    await checkNowWithTwoGroups();
    await drag('.group-header[data-group="1"]', '.group-card[data-group="0"]');
    assertDeepEquals(['Solo', 'Work'], groupLabels());
    assertDeepEquals(
        ['Solo', 'Work'],
        handler.getArgs('replaceTabGroups')[0].map((g: TabGroup) => g.label));
  });

  test('group header is not draggable while renaming', async () => {
    await checkNowWithTwoGroups();
    const firstHeader = $('.group-header[data-group="0"]')!;
    const secondHeader = $('.group-header[data-group="1"]')!;
    assertEquals('true', firstHeader.getAttribute('draggable'));

    await click('.edit-group-btn[data-index="0"]');
    assertEquals('false', firstHeader.getAttribute('draggable'));
    assertEquals('true', secondHeader.getAttribute('draggable'));

    const input = $<CrInputElement>('#rename-input')!;
    input.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape'}));
    await microtasksFinished();
    assertEquals('true', firstHeader.getAttribute('draggable'));
  });

  test('ungrouped move button hides when no groups remain', async () => {
    await checkNow();
    assertTrue(!!$('#ungrouped-card .move-tab-btn'));

    await click('#ungrouped-card .move-tab-btn');
    assertTrue(view.$.moveMenu.open);
    assertDeepEquals(
        ['Work'],
        $all('#moveMenu .dropdown-item').map(el => el.textContent.trim()));
    view.$.moveMenu.close();
    await microtasksFinished();

    await click('.dismiss-group-btn');
    assertEquals(0, $all('#suggestions-card .group-card').length);
    assertFalse(!!$('#ungrouped-card .move-tab-btn'));
  });

  test('move menu offers the other destinations', async () => {
    await checkNowWithTwoGroups();
    await click('.tab-item[data-id="1"] .move-tab-btn');
    assertTrue(view.$.moveMenu.open);
    const items = $all('#moveMenu .dropdown-item');
    assertDeepEquals(
        ['Solo', 'Not grouped'], items.map(el => el.textContent.trim()));

    items[1]!.click();
    await microtasksFinished();
    assertFalse(view.$.moveMenu.open);
    assertDeepEquals(['Tab 2'], groupTabTitles(0));
    assertEquals(
        'Not grouped (2)',
        $('#ungrouped-card .card-title')!.textContent.trim());
  });

  // Preferences editor.

  function preferencesInput(): CrTextareaElement {
    return $<CrTextareaElement>('#preferences-input')!;
  }

  function preferencesToast(): CrToastElement {
    return $<CrToastElement>('#preferences-toast')!;
  }

  async function typePreferences(text: string) {
    const input = preferencesInput();
    input.value = text;
    input.dispatchEvent(
        new CustomEvent('value-changed', {detail: {value: text}}));
    await microtasksFinished();
  }

  async function pushPreferences(
      text: string, source = PreferencesChangeSource.kUser) {
    pageRemote.onAutoTabGroupsPreferencesChanged(text, source);
    await pageRemote.$.flushForTesting();
    await microtasksFinished();
  }

  // Lands on the suggestions view and opens the editor from the pill.
  async function openEditor() {
    await checkNow();
    await click('#preferences-toggle-button');
  }

  test('pill swaps the changes body for the editor and back', async () => {
    await createView();
    assertEquals(1, handler.getCallCount('getAutoTabGroupsPreferences'));
    assertFalse(!!$('#preferences-toggle-button'));
    assertFalse(!!$('#preferences-editor'));

    handler.setResultFor(
        'retrieveAndGroupTabs',
        Promise.resolve(
            groupingResult([createGroup('Work', TAB_1, TAB_2)], [TAB_3])));
    await click('#check-now-button');
    assertEquals(1, handler.getCallCount('getAutoTabGroupsPreferences'));
    assertTrue(!!$('#preferences-toggle-button'));
    assertTrue(!!$('#change-input'));

    await click('#preferences-toggle-button');
    assertTrue(!!$('#preferences-editor'));
    assertFalse(!!$('#prompt-card'));
    assertEquals(DEFAULT_PREFERENCES, preferencesInput().value);
    assertEquals(preferencesInput(), view.shadowRoot.activeElement);
    assertEquals(
        `9 / ${MAX_PREFERENCES_WORDS} words`,
        $('#preferences-word-count')!.textContent.trim());
    assertTrue($<CrButtonElement>('#discard-preferences-button')!.disabled);
    assertTrue($<CrButtonElement>('#save-preferences-button')!.disabled);

    // Back arrow returns to the changes body; focus lands on the pill.
    await click('#preferences-back-button');
    assertFalse(!!$('#preferences-editor'));
    assertTrue(!!$('#change-input'));
    assertEquals(
        $('#preferences-toggle-button'), view.shadowRoot.activeElement);

    // Close button and Escape from anywhere in the editor also return.
    await click('#preferences-toggle-button');
    await click('#preferences-close-button');
    assertFalse(!!$('#preferences-editor'));
    await click('#preferences-toggle-button');
    const saveButton = $('#save-preferences-button')!;
    saveButton.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    await microtasksFinished();
    assertFalse(!!$('#preferences-editor'));
  });

  test('closing keeps a dirty draft; discard drops it', async () => {
    await openEditor();
    await typePreferences('- Group by project.');
    assertFalse($<CrButtonElement>('#discard-preferences-button')!.disabled);
    await click('#preferences-back-button');
    assertFalse(!!$('#preferences-editor'));

    await click('#preferences-toggle-button');
    assertEquals('- Group by project.', preferencesInput().value);
    await click('#discard-preferences-button');
    assertEquals(DEFAULT_PREFERENCES, preferencesInput().value);
    assertTrue($<CrButtonElement>('#discard-preferences-button')!.disabled);
    // Discard keeps the editor open with focus in the textarea.
    assertTrue(!!$('#preferences-editor'));
    assertEquals(preferencesInput(), view.shadowRoot.activeElement);
  });

  test('saving sends the trimmed text and closes the editor', async () => {
    await openEditor();
    await typePreferences('  - Group by project.  \n');
    await click('#save-preferences-button');
    assertEquals(
        '- Group by project.',
        handler.getArgs('setAutoTabGroupsPreferences')[0]);
    assertFalse(!!$('#preferences-editor'));
    assertEquals(
        $('#preferences-toggle-button'), view.shadowRoot.activeElement);

    // The browser confirms with a push from the user; no toast.
    await pushPreferences('- Group by project.');
    assertFalse(preferencesToast().open);
    await click('#preferences-toggle-button');
    assertEquals('- Group by project.', preferencesInput().value);
    assertTrue($<CrButtonElement>('#save-preferences-button')!.disabled);

    // Ctrl+Enter also saves.
    await typePreferences('- Group by task.');
    preferencesInput().dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Enter', ctrlKey: true, bubbles: true}));
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('setAutoTabGroupsPreferences'));
    assertEquals(
        '- Group by task.', handler.getArgs('setAutoTabGroupsPreferences')[1]);
    assertFalse(!!$('#preferences-editor'));
  });

  test('a rejected save keeps the editor open and says so', async () => {
    await openEditor();
    const pendingSave = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('setAutoTabGroupsPreferences', pendingSave.promise);
    await typePreferences('- Group by project.');
    await click('#save-preferences-button');
    // A push arriving mid-save must not clobber the draft if the save fails.
    await pushPreferences('- Saved elsewhere.');
    pendingSave.resolve({success: false});
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAutoTabGroupsPreferences'));
    // The stored document is re-fetched, but the user's draft survives so
    // they can retry.
    assertEquals(2, handler.getCallCount('getAutoTabGroupsPreferences'));
    assertTrue(!!$('#preferences-editor'));
    assertEquals('- Group by project.', preferencesInput().value);
    assertTrue(preferencesInput().invalid);
    assertEquals(
        PREFERENCES_SAVE_FAILED_MESSAGE, preferencesInput().firstFooter);
    assertFalse($<CrButtonElement>('#save-preferences-button')!.disabled);

    // Rejected whitespace-only save also preserves the draft and stays
    // retryable.
    handler.setResultFor(
        'setAutoTabGroupsPreferences', Promise.resolve({success: false}));
    await typePreferences('   ');
    assertFalse(preferencesInput().invalid);
    assertEquals('', preferencesInput().firstFooter);
    await click('#save-preferences-button');
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('setAutoTabGroupsPreferences'));
    assertEquals('   ', preferencesInput().value);
    assertTrue(preferencesInput().invalid);
    assertFalse($<CrButtonElement>('#save-preferences-button')!.disabled);
  });

  test('word and byte limits block saving', async () => {
    await openEditor();
    await typePreferences(Array(MAX_PREFERENCES_WORDS + 1).fill('w').join(' '));
    assertTrue(preferencesInput().invalid);
    assertEquals(
        PREFERENCES_TOO_MANY_WORDS_MESSAGE, preferencesInput().firstFooter);
    assertTrue($('#preferences-word-count')!.classList.contains('over'));
    assertTrue($<CrButtonElement>('#save-preferences-button')!.disabled);

    await typePreferences(Array(MAX_PREFERENCES_WORDS).fill('w').join(' '));
    assertFalse(preferencesInput().invalid);
    assertFalse($<CrButtonElement>('#save-preferences-button')!.disabled);

    // Multi-byte text over the 4,000-byte browser cap (even as 1 word) must be
    // blocked before sending to avoid a Mojo bad-message termination.
    const cjk = '\u65e5';  // 3 UTF-8 bytes.
    await typePreferences(cjk.repeat(1400));
    assertTrue(preferencesInput().invalid);
    assertEquals(PREFERENCES_TOO_LONG_MESSAGE, preferencesInput().firstFooter);
    assertTrue($<CrButtonElement>('#save-preferences-button')!.disabled);
    preferencesInput().dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Enter', ctrlKey: true, bubbles: true}));
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('setAutoTabGroupsPreferences'));

    const justFits = cjk.repeat(1300);  // 3,900 UTF-8 bytes.
    await typePreferences(justFits);
    assertFalse(preferencesInput().invalid);
    await click('#save-preferences-button');
    assertEquals(1, handler.getCallCount('setAutoTabGroupsPreferences'));
    assertEquals(justFits, handler.getArgs('setAutoTabGroupsPreferences')[0]);
  });

  test('reset and saving an empty draft restore defaults', async () => {
    await openEditor();
    await pushPreferences('- Custom.');
    await typePreferences('- Dirty.');
    await click('#reset-preferences-button');
    assertEquals('', handler.getArgs('setAutoTabGroupsPreferences')[0]);
    // Reset keeps the editor open and refreshes on the browser push.
    assertTrue(!!$('#preferences-editor'));
    await pushPreferences(DEFAULT_PREFERENCES);
    assertEquals(DEFAULT_PREFERENCES, preferencesInput().value);

    // Saving whitespace-only text also sends '' and closes the editor.
    await typePreferences('   ');
    assertEquals(
        `0 / ${MAX_PREFERENCES_WORDS} words`,
        $('#preferences-word-count')!.textContent.trim());
    await click('#save-preferences-button');
    assertEquals('', handler.getArgs('setAutoTabGroupsPreferences')[1]);
    assertFalse(!!$('#preferences-editor'));
    await pushPreferences(DEFAULT_PREFERENCES);
    await click('#preferences-toggle-button');
    assertEquals(DEFAULT_PREFERENCES, preferencesInput().value);
    assertTrue($<CrButtonElement>('#save-preferences-button')!.disabled);
  });

  test('a push updates a clean draft but not a dirty one', async () => {
    const initialFetch = new PromiseResolver<{text: string}>();
    handler.setResultFor('getAutoTabGroupsPreferences', initialFetch.promise);
    await openEditor();
    // A push arriving before the initial fetch resolves wins over it.
    await pushPreferences('- Refined by the model.');
    initialFetch.resolve({text: DEFAULT_PREFERENCES});
    await microtasksFinished();
    assertEquals('- Refined by the model.', preferencesInput().value);

    await typePreferences('- My own edit.');
    await pushPreferences('- Refined again.');
    assertEquals('- My own edit.', preferencesInput().value);
    // Discarding reveals the latest confirmed document.
    await click('#discard-preferences-button');
    assertEquals('- Refined again.', preferencesInput().value);
  });

  test(
      'refinement toast opens the editor from grouped and landing views',
      async () => {
        await createView();
        await pushPreferences(
            '- Refined by the model.', PreferencesChangeSource.kRefinement);
        assertTrue(preferencesToast().open);
        assertNotEquals(
            $('#view-preferences-button'), view.shadowRoot.activeElement);

        // On the landing card, the editor follows the card with no Back button.
        await click('#view-preferences-button');
        assertTrue(!!$('#preferences-editor'));
        assertTrue(!!$('#landing-card'));
        assertFalse(!!$('#preferences-back-button'));
        assertFalse(preferencesToast().open);
        assertEquals('- Refined by the model.', preferencesInput().value);
        assertEquals(preferencesInput(), view.shadowRoot.activeElement);

        // A refinement while the editor is already open does not show a toast.
        await pushPreferences(
            '- Refined while open.', PreferencesChangeSource.kRefinement);
        assertFalse(preferencesToast().open);

        // Closing on the landing card falls back focus to Check now.
        await click('#preferences-close-button');
        assertFalse(!!$('#preferences-editor'));
        assertEquals($('#check-now-button'), view.shadowRoot.activeElement);

        // Dirtying the draft and starting a new grouping closes the editor but
        // preserves the draft.
        await click('#view-preferences-button');
        await typePreferences('- My own edit.');
        handler.setResultFor(
            'retrieveAndGroupTabs',
            Promise.resolve(
                groupingResult([createGroup('Work', TAB_1, TAB_2)], [TAB_3])));
        await click('#check-now-button');
        assertTrue(!!$('#suggestions-card'));
        assertTrue(!!$('#prompt-card'));
        assertFalse(!!$('#preferences-editor'));

        // On the grouped view, the toast action replaces the changes card.
        await pushPreferences(
            '- Refined in session.', PreferencesChangeSource.kRefinement);
        assertTrue(preferencesToast().open);
        await click('#view-preferences-button');
        assertTrue(!!$('#preferences-editor'));
        assertFalse(!!$('#prompt-card'));
        assertFalse(preferencesToast().open);
        assertEquals('- My own edit.', preferencesInput().value);
      });
});
