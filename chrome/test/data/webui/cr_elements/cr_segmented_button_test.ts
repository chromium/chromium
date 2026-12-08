// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button.js';
import 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button_option.js';
import 'chrome://resources/cr_elements/icons.html.js';

import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import type {CrSegmentedButtonElement} from 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button.js';
import type {CrSegmentedButtonOptionElement} from 'chrome://resources/cr_elements/cr_segmented_button/cr_segmented_button_option.js';
import {getTrustedHTML} from 'chrome://resources/js/static_types.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {pressAndReleaseKeyOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('cr-segmented-button', () => {
  let segmentedButton: CrSegmentedButtonElement;
  let options: NodeListOf<CrSegmentedButtonOptionElement>;

  function getCheckmark(option: CrSegmentedButtonOptionElement): HTMLElement {
    const checkmark =
        option.shadowRoot.querySelector<HTMLElement>('#checkmark');
    assertTrue(!!checkmark);
    return checkmark;
  }

  function getPrefixIcon(option: CrSegmentedButtonOptionElement):
      CrIconElement {
    const icon =
        option.querySelector<CrIconElement>('cr-icon[slot="prefix-icon"]');
    assertTrue(!!icon);
    return icon;
  }

  setup(async () => {
    document.body.innerHTML = getTrustedHTML`
      <cr-segmented-button group-aria-label="Test Group">
        <cr-segmented-button-option name="one">
          <cr-icon slot="prefix-icon" icon="cr:search"></cr-icon>
          Option 1
        </cr-segmented-button-option>
        <cr-segmented-button-option name="two">
          <cr-icon slot="prefix-icon" icon="cr:history"></cr-icon>
          Option 2
        </cr-segmented-button-option>
        <cr-segmented-button-option name="three">
          <cr-icon slot="prefix-icon" icon="cr:star-filled"></cr-icon>
          Option 3
        </cr-segmented-button-option>
      </cr-segmented-button>`;
    segmentedButton = document.body.querySelector('cr-segmented-button')!;
    assertTrue(!!segmentedButton);
    options = segmentedButton.querySelectorAll('cr-segmented-button-option');
    assertEquals(3, options.length);
    await microtasksFinished();
  });

  test('DefaultState', async () => {
    const radioGroup =
        segmentedButton.shadowRoot.querySelector('cr-radio-group');
    assertTrue(!!radioGroup);

    assertEquals(undefined, segmentedButton.selected);

    for (const option of options) {
      assertFalse(option.checked);
    }
    assertEquals(0, options[0]!.$.button.tabIndex);
    assertEquals(-1, options[1]!.$.button.tabIndex);
    assertEquals(-1, options[2]!.$.button.tabIndex);

    assertEquals('Test Group', radioGroup.getAttribute('aria-label'));

    // Updating groupAriaLabel updates the inner radio group's aria-label.
    segmentedButton.groupAriaLabel = 'Updated Group';
    await microtasksFinished();
    assertEquals('Updated Group', radioGroup.getAttribute('aria-label'));
  });

  test('Hidden', () => {
    assertTrue(isVisible(segmentedButton));

    segmentedButton.hidden = true;
    assertFalse(isVisible(segmentedButton));

    segmentedButton.hidden = false;
    assertTrue(isVisible(segmentedButton));
  });

  test('SelectionViaProperty', async () => {
    function assertUnchecked(option: CrSegmentedButtonOptionElement) {
      assertFalse(option.checked);
      assertFalse(option.hasAttribute('checked'));
      assertEquals('false', option.$.button.getAttribute('aria-checked'));
      assertEquals(-1, option.$.button.tabIndex);
      assertFalse(isVisible(getCheckmark(option)));
      assertTrue(isVisible(getPrefixIcon(option)));
    }

    segmentedButton.selected = 'two';
    await microtasksFinished();

    // Option 1: unchecked.
    assertUnchecked(options[0]!);

    // Option 2: checked.
    assertTrue(options[1]!.checked);
    assertTrue(options[1]!.hasAttribute('checked'));
    assertEquals('true', options[1]!.$.button.getAttribute('aria-checked'));
    assertEquals(0, options[1]!.$.button.tabIndex);
    assertTrue(isVisible(getCheckmark(options[1]!)));
    assertFalse(isVisible(getPrefixIcon(options[1]!)));

    // Option 3: unchecked.
    assertUnchecked(options[2]!);
  });

  test('SelectionViaClick', async () => {
    const whenSelectedChanged = eventToPromise<CustomEvent<{value: string}>>(
        'selected-changed', segmentedButton);
    options[2]!.click();
    const event = await whenSelectedChanged;

    assertEquals('three', event.detail.value);
    assertEquals('three', segmentedButton.selected);
    assertFalse(options[0]!.checked);
    assertFalse(options[1]!.checked);
    assertTrue(options[2]!.checked);
  });

  test('KeyboardNavigation', async () => {
    async function checkNavigation(
        navigationFn: () => void,
        expectedOption: CrSegmentedButtonOptionElement) {
      const whenSelectedChanged = eventToPromise<CustomEvent<{value: string}>>(
          'selected-changed', segmentedButton);
      navigationFn();
      const event = await whenSelectedChanged;
      assertEquals(expectedOption.name, event.detail.value);
      assertEquals(expectedOption.name, segmentedButton.selected);
      assertTrue(expectedOption.checked);
    }

    segmentedButton.selected = 'one';
    await microtasksFinished();

    // Focus the selected option.
    options[0]!.$.button.focus();
    assertEquals(options[0]!, document.activeElement);
    assertEquals(options[0]!.$.button, options[0]!.shadowRoot.activeElement);

    // ArrowRight selects the next option.
    await checkNavigation(
        () => pressAndReleaseKeyOn(options[0]!, -1, [], 'ArrowRight'),
        options[1]!);

    // ArrowLeft selects the previous option.
    await checkNavigation(
        () => pressAndReleaseKeyOn(options[1]!, -1, [], 'ArrowLeft'),
        options[0]!);

    // End selects the last option.
    await checkNavigation(
        () => pressAndReleaseKeyOn(options[0]!, -1, [], 'End'), options[2]!);

    // Home selects the first option.
    await checkNavigation(
        () => pressAndReleaseKeyOn(options[2]!, -1, [], 'Home'), options[0]!);
  });

  test('Ripple', () => {
    assertFalse(options[0]!.hasRipple());
    assertFalse(!!options[0]!.$.button.querySelector('cr-ripple'));

    options[0]!.fire('up');
    assertTrue(options[0]!.hasRipple());
    const ripple = options[0]!.$.button.querySelector('cr-ripple');
    assertTrue(!!ripple);
    assertFalse(ripple.holdDown);
  });

  test('NoRipple', () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    // Create a new option with noRipple set before connecting, as
    // CrRadioButtonMixinLit only checks noRipple in connectedCallback().
    const option = document.createElement('cr-segmented-button-option');
    option.noRipple = true;
    document.body.appendChild(option);

    assertFalse(option.hasRipple());
    option.fire('up');
    assertFalse(option.hasRipple());
    assertFalse(!!option.$.button.querySelector('cr-ripple'));

    option.fire('blur');
    assertFalse(option.hasRipple());
    assertFalse(!!option.$.button.querySelector('cr-ripple'));
  });

  test('HideIconsWhenNarrowContainer', async () => {
    segmentedButton.style.width = '100px';
    segmentedButton.selected = 'one';
    await microtasksFinished();

    assertFalse(isVisible(getCheckmark(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[1]!)));
    assertFalse(isVisible(getPrefixIcon(options[2]!)));

    segmentedButton.style.width = '400px';

    assertTrue(isVisible(getCheckmark(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[0]!)));
    assertTrue(isVisible(getPrefixIcon(options[1]!)));
    assertTrue(isVisible(getPrefixIcon(options[2]!)));
  });

  test('HideIconsWhenNarrowContainerWithHideCheckmark', async () => {
    segmentedButton.toggleAttribute('hide-checkmark', true);
    segmentedButton.style.width = '100px';
    segmentedButton.selected = 'one';
    await microtasksFinished();

    assertFalse(isVisible(getCheckmark(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[1]!)));
    assertFalse(isVisible(getPrefixIcon(options[2]!)));

    segmentedButton.style.width = '400px';

    assertFalse(isVisible(getCheckmark(options[0]!)));
    assertTrue(isVisible(getPrefixIcon(options[0]!)));
    assertTrue(isVisible(getPrefixIcon(options[1]!)));
    assertTrue(isVisible(getPrefixIcon(options[2]!)));
  });

  test('HideCheckmark', async () => {
    segmentedButton.toggleAttribute('hide-checkmark', true);
    segmentedButton.selected = 'one';
    await microtasksFinished();

    assertFalse(isVisible(getCheckmark(options[0]!)));
    assertTrue(isVisible(getPrefixIcon(options[0]!)));

    segmentedButton.toggleAttribute('hide-checkmark', false);

    assertTrue(isVisible(getCheckmark(options[0]!)));
    assertFalse(isVisible(getPrefixIcon(options[0]!)));
  });

  test('HideCheckmarkTextOnly', async () => {
    document.body.innerHTML = getTrustedHTML`
      <cr-segmented-button group-aria-label="Text Only Group"
          hide-checkmark selected="one">
        <cr-segmented-button-option name="one">
          Option 1
        </cr-segmented-button-option>
        <cr-segmented-button-option name="two">
          Option 2
        </cr-segmented-button-option>
      </cr-segmented-button>`;
    const button = document.body.querySelector('cr-segmented-button');
    assertTrue(!!button);
    const buttonOptions = button.querySelectorAll('cr-segmented-button-option');
    assertEquals(2, buttonOptions.length);
    await microtasksFinished();

    assertTrue(buttonOptions[0]!.checked);
    assertFalse(isVisible(getCheckmark(buttonOptions[0]!)));

    button.selected = 'two';
    await microtasksFinished();
    assertTrue(buttonOptions[1]!.checked);
    assertFalse(isVisible(getCheckmark(buttonOptions[1]!)));
  });
});
