// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar_selection_overlay.js';

import type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import type {CrToolbarSelectionOverlayElement} from 'chrome://resources/cr_elements/cr_toolbar/cr_toolbar_selection_overlay.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, hasStyle, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('CrToolbarSelectionOverlay', function() {
  let overlay: CrToolbarSelectionOverlayElement;

  function getClearButton(): CrIconButtonElement {
    const button = overlay.shadowRoot.querySelector('cr-icon-button');
    assertTrue(!!button);
    return button;
  }

  function getNumberSelected(): HTMLElement {
    const numberSelected =
        overlay.shadowRoot.querySelector<HTMLElement>('#number-selected');
    assertTrue(!!numberSelected);
    return numberSelected;
  }

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    overlay = document.createElement('cr-toolbar-selection-overlay');
    // Disable the 150ms overlay visibility transition so show/hide assertions
    // are deterministic.
    overlay.style.setProperty('--cr-toolbar-overlay-animation-duration', '0s');
    document.body.appendChild(overlay);
  });

  test('DefaultState', function() {
    assertEquals('toolbar', overlay.role);
    assertFalse(overlay.show);
    assertFalse(overlay.hasAttribute('show'));
    assertTrue(hasStyle(overlay, 'visibility', 'hidden'));
    assertEquals('', overlay.cancelLabel);
    assertEquals('', overlay.selectionLabel);
    assertEquals('', getClearButton().title);
    assertEquals('', getNumberSelected().textContent);
    // Initial empty selectionLabel does not set aria-label or create an
    // announcer.
    assertNull(overlay.ariaLabel);
    assertNull(document.body.querySelector('cr-a11y-announcer'));
  });

  test('ShowReflectsAndTogglesVisibility', async function() {
    assertFalse(overlay.hasAttribute('show'));
    assertTrue(hasStyle(overlay, 'visibility', 'hidden'));

    overlay.show = true;
    await microtasksFinished();
    assertTrue(overlay.hasAttribute('show'));
    assertTrue(hasStyle(overlay, 'visibility', 'visible'));

    overlay.show = false;
    await microtasksFinished();
    assertFalse(overlay.hasAttribute('show'));
    assertTrue(hasStyle(overlay, 'visibility', 'hidden'));
  });

  test('CancelLabelUpdatesClearButtonTitle', async function() {
    const clearButton = getClearButton();
    assertEquals('', clearButton.title);

    overlay.cancelLabel = 'Cancel selection';
    await microtasksFinished();
    assertEquals('Cancel selection', clearButton.title);
  });

  test('SelectionLabelUpdatesDomAriaLabelAndAnnounces', async function() {
    const whenAnnounced = eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
        'cr-a11y-announcer-messages-sent', document.body);
    overlay.selectionLabel = '3 selected';
    await microtasksFinished();

    assertEquals('3 selected', getNumberSelected().textContent);
    assertEquals('3 selected', overlay.ariaLabel);
    const event = await whenAnnounced;
    assertDeepEquals(['3 selected'], event.detail.messages);

    // Clearing selectionLabel after it was set updates aria-label, text, and
    // announces the empty label.
    const whenClearedAnnounced =
        eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
            'cr-a11y-announcer-messages-sent', document.body);
    overlay.selectionLabel = '';
    await microtasksFinished();
    assertEquals('', getNumberSelected().textContent);
    assertEquals('', overlay.ariaLabel);
    const clearedEvent = await whenClearedAnnounced;
    assertDeepEquals([''], clearedEvent.detail.messages);
  });

  test(
      'InitialNonEmptySelectionLabelUpdatesAriaLabelAndAnnounces',
      async function() {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const whenAnnounced = eventToPromise<CrA11yAnnouncerMessagesSentEvent>(
            'cr-a11y-announcer-messages-sent', document.body);
        overlay = document.createElement('cr-toolbar-selection-overlay');
        overlay.selectionLabel = '2 selected';
        document.body.appendChild(overlay);
        await microtasksFinished();

        assertEquals('2 selected', getNumberSelected().textContent);
        assertEquals('2 selected', overlay.ariaLabel);
        const event = await whenAnnounced;
        assertDeepEquals(['2 selected'], event.detail.messages);
      });

  test('ClearButtonFiresClearSelectedItems', async function() {
    const whenClear = eventToPromise('clear-selected-items', overlay);
    getClearButton().click();
    await whenClear;
  });
});
