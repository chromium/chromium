// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button_option.js';
import 'chrome://resources/cr_elements/icons.html.js';

import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import type {CrSegmentedButtonOptionElement} from 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button_option.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('CrSegmentedButtonOption', function() {
  let option: CrSegmentedButtonOptionElement;
  let prefixIcon: CrIconElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    option = document.createElement('cr-segmented-button-option');
    option.style.display = 'block';
    option.style.width = '200px';

    prefixIcon = document.createElement('cr-icon');
    prefixIcon.slot = 'prefix-icon';
    prefixIcon.icon = 'cr:search';
    option.appendChild(prefixIcon);
    option.append('Option 1');

    document.body.appendChild(option);
  });

  test('DefaultState', function() {
    assertFalse(option.checked);
    assertFalse(option.hasAttribute('checked'));
    assertFalse(option.disabled);
    assertFalse(option.hasAttribute('disabled'));
    assertFalse(option.focusable);
    assertEquals('radio', option.$.button.role);
    assertEquals('false', option.$.button.ariaChecked);
    assertEquals('false', option.$.button.ariaDisabled);
    assertEquals(-1, option.$.button.tabIndex);
    assertFalse(isChildVisible(option, '#checkmark'));
    assertTrue(isVisible(prefixIcon));
  });

  test('CheckedUpdatesAriaAndIcons', async function() {
    assertFalse(isChildVisible(option, '#checkmark'));
    assertTrue(isVisible(prefixIcon));

    option.checked = true;
    await microtasksFinished();
    assertTrue(option.hasAttribute('checked'));
    assertEquals('true', option.$.button.ariaChecked);
    assertTrue(isChildVisible(option, '#checkmark'));
    assertFalse(isVisible(prefixIcon));

    option.checked = false;
    await microtasksFinished();
    assertFalse(option.hasAttribute('checked'));
    assertEquals('false', option.$.button.ariaChecked);
    assertFalse(isChildVisible(option, '#checkmark'));
    assertTrue(isVisible(prefixIcon));
  });

  test('DisabledAndFocusableProperties', async function() {
    const whenDisabledChanged = eventToPromise<CustomEvent<{value: boolean}>>(
        'disabled-changed', option);
    option.disabled = true;
    const event = await whenDisabledChanged;
    assertTrue(event.detail.value);
    assertTrue(option.hasAttribute('disabled'));
    assertEquals('true', option.$.button.ariaDisabled);

    option.disabled = false;
    await microtasksFinished();
    assertFalse(option.hasAttribute('disabled'));
    assertEquals('false', option.$.button.ariaDisabled);

    option.focusable = true;
    await microtasksFinished();
    assertEquals(0, option.$.button.tabIndex);

    option.focusable = false;
    await microtasksFinished();
    assertEquals(-1, option.$.button.tabIndex);
  });

  test('NarrowContainerHidesIcons', async function() {
    assertTrue(isVisible(prefixIcon));

    option.style.width = '50px';
    assertFalse(isVisible(prefixIcon));

    option.checked = true;
    await microtasksFinished();
    assertFalse(isChildVisible(option, '#checkmark'));

    option.style.width = '200px';
    assertTrue(isChildVisible(option, '#checkmark'));
    assertFalse(isVisible(prefixIcon));
  });

  test('CreateRippleUsesButtonContainerAndRespectsNoRipple', function() {
    assertFalse(option.hasRipple());
    assertNull(option.$.button.querySelector('cr-ripple'));

    option.ensureRipple();
    assertTrue(option.hasRipple());
    const ripple = option.getRipple();
    assertEquals(option.$.button, ripple.parentNode);

    ripple.holdDown = true;
    option.fire('up');
    assertFalse(ripple.holdDown);

    // When noRipple is set before connecting, up/blur do not create a ripple.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const noRippleOption = document.createElement('cr-segmented-button-option');
    noRippleOption.noRipple = true;
    document.body.appendChild(noRippleOption);

    assertFalse(noRippleOption.hasRipple());
    noRippleOption.fire('up');
    assertFalse(noRippleOption.hasRipple());
    noRippleOption.fire('blur');
    assertFalse(noRippleOption.hasRipple());
  });
});
