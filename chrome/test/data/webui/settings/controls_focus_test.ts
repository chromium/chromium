// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';
import 'chrome://settings/settings.js';

import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('ControlsFocus', function() {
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

  test('ControlledButton', async function() {
    const element = document.createElement('controlled-button');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.button);
  });

  test('SettingsCheckbox', async function() {
    const element = document.createElement('settings-checkbox');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(
        element, element.$.checkbox.getFocusableElement());
  });

  test('SettingsCollapseRadioButton', async function() {
    const element = document.createElement('settings-collapse-radio-button');
    element.focusable = true;
    document.body.appendChild(element);
    await microtasksFinished();

    assertEquals(document.body, getDeepActiveElement());
    assertFalse(isChildVisible(element, '#overlay'));
    assertFalse(element.hasRipple());

    element.focus({focusVisible: false});
    assertEquals(element.$.button, getDeepActiveElement());
    assertFalse(element.$.button.matches(':focus-visible'));
    assertFalse(isChildVisible(element, '#overlay'));
    assertFalse(element.hasRipple());

    element.$.button.blur();
    assertEquals(document.body, getDeepActiveElement());

    element.focus({focusVisible: true});
    assertEquals(element.$.button, getDeepActiveElement());
    assertTrue(element.$.button.matches(':focus-visible'));
    assertTrue(isChildVisible(element, '#overlay'));
    assertFalse(element.getRipple().holdDown);
  });

  test('SettingsDropdownMenu', async function() {
    const element = document.createElement('settings-dropdown-menu');
    element.menuOptions = [{value: 'a', name: 'A'}];
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.dropdownMenu);
  });

  test('SettingsRadioGroup', async function() {
    const radioGroup = document.createElement('settings-radio-group');
    const radioButton = document.createElement('cr-radio-button');
    radioButton.name = 'a';
    radioGroup.appendChild(radioButton);
    radioGroup.selected = 'a';
    document.body.appendChild(radioGroup);
    await microtasksFinished();
    assertForwardsFocusOptions(radioGroup, radioButton.$.button);
  });

  test('SettingsSlider', async function() {
    const element = document.createElement('settings-slider');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.slider);
  });

  test('SettingsToggleButton', async function() {
    const element = document.createElement('settings-toggle-button');
    document.body.appendChild(element);
    await microtasksFinished();
    assertForwardsFocusOptions(element, element.$.control);
  });
});
