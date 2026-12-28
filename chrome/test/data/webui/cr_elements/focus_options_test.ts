// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import 'chrome://resources/cr_elements/cr_dialog/cr_dialog.js';
import 'chrome://resources/cr_elements/cr_expand_button/cr_expand_button.js';
import 'chrome://resources/cr_elements/cr_input/cr_input.js';
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import 'chrome://resources/cr_elements/cr_url_list_item/cr_url_list_item.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('FocusOptions', function() {
  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  function assertForwardsFocusOptions(
      host: HTMLElement, expectedTarget: HTMLElement) {
    assertEquals(document.body, getDeepActiveElement());

    host.focus({focusVisible: false});
    assertEquals(expectedTarget, getDeepActiveElement());
    assertFalse(expectedTarget.matches(':focus-visible'));

    expectedTarget.blur();
    assertEquals(document.body, getDeepActiveElement());

    host.focus({focusVisible: true});
    assertEquals(expectedTarget, getDeepActiveElement());
    assertTrue(expectedTarget.matches(':focus-visible'));
  }

  test('CrCheckbox', async function() {
    const element = document.createElement('cr-checkbox');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.getFocusableElement());
  });

  test('CrDialog', async function() {
    const element = document.createElement('cr-dialog');
    document.body.appendChild(element);
    element.showModal();
    await microtasksFinished();
    const titleContainer =
        element.shadowRoot.querySelector<HTMLElement>('.title-container');
    assertTrue(!!titleContainer);
    // showModal() initially focuses .title-container; blur it before testing
    // focus() forwarding.
    assertEquals(titleContainer, getDeepActiveElement());
    titleContainer.blur();
    assertForwardsFocusOptions(element, titleContainer);
  });

  test('CrExpandButton', async function() {
    const element = document.createElement('cr-expand-button');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.icon);
  });

  test('CrInput', async function() {
    const element = document.createElement('cr-input');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.inputElement);
  });

  test('CrLinkRow', async function() {
    const element = document.createElement('cr-link-row');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.icon);
  });

  test('CrRadioButton', async function() {
    const element = document.createElement('cr-radio-button');
    element.focusable = true;
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.button);
  });

  test('CrRadioGroup', async function() {
    const radioGroup = document.createElement('cr-radio-group');
    const radioButton = document.createElement('cr-radio-button');
    radioButton.name = 'a';
    radioGroup.appendChild(radioButton);
    radioGroup.selected = 'a';
    document.body.appendChild(radioGroup);
    await microtasksFinished();
    assertForwardsFocusOptions(radioGroup, radioButton.$.button);
  });

  test('CrUrlListItem', async function() {
    const element = document.createElement('cr-url-list-item');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.getFocusableElement());
  });
});
