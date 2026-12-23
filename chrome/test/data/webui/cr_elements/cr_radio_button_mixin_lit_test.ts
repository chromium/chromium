// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrRadioButtonMixinLit} from 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button_mixin_lit.js';
import {CrRippleMixin} from 'chrome://resources/cr_elements/cr_ripple/cr_ripple_mixin.js';
import {CrLitElement, html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

const TestElementBase = CrRippleMixin(CrRadioButtonMixinLit(CrLitElement));

interface TestRadioButtonElement {
  $: {
    button: HTMLElement,
  };
}

class TestRadioButtonElement extends TestElementBase {
  static get is() {
    return 'test-radio-button';
  }

  override render() {
    return html`
      <div id="button" role="radio"
          aria-checked="${this.getAriaChecked()}"
          aria-disabled="${this.getAriaDisabled()}"
          tabindex="${this.getButtonTabIndex()}"
          @keydown="${this.onInputKeydown}">
        <slot></slot>
      </div>
    `;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-radio-button': TestRadioButtonElement;
  }
}

customElements.define(TestRadioButtonElement.is, TestRadioButtonElement);

function createTestElement(noRipple: boolean = false): TestRadioButtonElement {
  document.body.innerHTML = window.trustedTypes!.emptyHTML;
  const element = document.createElement('test-radio-button');
  element.noRipple = noRipple;
  document.body.appendChild(element);
  return element;
}

suite('CrRadioButtonMixinLitTest', function() {
  let element: TestRadioButtonElement;

  setup(function() {
    element = createTestElement();
  });

  test('DefaultStateAndAriaGetters', function() {
    assertFalse(element.checked);
    assertFalse(element.hasAttribute('checked'));
    assertFalse(element.disabled);
    assertFalse(element.hasAttribute('disabled'));
    assertFalse(element.focusable);
    assertFalse(element.hideLabelText);
    assertFalse(element.hasAttribute('hide-label-text'));
    assertEquals('', element.label);
    assertEquals(undefined, element.name);
    assertFalse(element.hasAttribute('name'));
    assertFalse(element.noRipple);

    assertEquals('false', element.getAriaChecked());
    assertEquals('false', element.getAriaDisabled());
    assertEquals(-1, element.getButtonTabIndex());
    assertEquals('false', element.$.button.ariaChecked);
    assertEquals('false', element.$.button.ariaDisabled);
    assertEquals(-1, element.$.button.tabIndex);
  });

  test('CheckedAndDisabledProperties', async function() {
    element.checked = true;
    await microtasksFinished();
    assertTrue(element.hasAttribute('checked'));
    assertEquals('true', element.getAriaChecked());
    assertEquals('true', element.$.button.ariaChecked);

    element.checked = false;
    await microtasksFinished();
    assertFalse(element.hasAttribute('checked'));
    assertEquals('false', element.getAriaChecked());
    assertEquals('false', element.$.button.ariaChecked);

    const whenDisabledTrue = eventToPromise<CustomEvent<{value: boolean}>>(
        'disabled-changed', element);
    element.disabled = true;
    const disabledTrueEvent = await whenDisabledTrue;
    assertTrue(disabledTrueEvent.detail.value);
    assertTrue(element.hasAttribute('disabled'));
    assertEquals('true', element.getAriaDisabled());
    assertEquals('true', element.$.button.ariaDisabled);

    const whenDisabledFalse = eventToPromise<CustomEvent<{value: boolean}>>(
        'disabled-changed', element);
    element.disabled = false;
    const disabledFalseEvent = await whenDisabledFalse;
    assertFalse(disabledFalseEvent.detail.value);
    assertFalse(element.hasAttribute('disabled'));
    assertEquals('false', element.getAriaDisabled());
    assertEquals('false', element.$.button.ariaDisabled);
  });

  test('FocusableHideLabelTextLabelAndName', async function() {
    element.focusable = true;
    await microtasksFinished();
    assertEquals(0, element.getButtonTabIndex());
    assertEquals(0, element.$.button.tabIndex);

    element.focusable = false;
    await microtasksFinished();
    assertEquals(-1, element.getButtonTabIndex());
    assertEquals(-1, element.$.button.tabIndex);

    element.hideLabelText = true;
    await microtasksFinished();
    assertTrue(element.hasAttribute('hide-label-text'));

    element.label = 'Radio label';
    assertEquals('Radio label', element.label);

    const whenNameChanged =
        eventToPromise<CustomEvent<{value: string}>>('name-changed', element);
    element.name = 'option-a';
    const nameEvent = await whenNameChanged;
    assertEquals('option-a', nameEvent.detail.value);
    assertEquals('option-a', element.getAttribute('name'));
  });

  test('FocusableUpdatesSlottedLinkTabIndex', async function() {
    const link = document.createElement('a');
    link.href = 'https://example.com/';
    link.textContent = 'Learn more';
    element.appendChild(link);

    // Unchecked: toggling focusable sets link tabIndex to -1.
    element.focusable = true;
    await microtasksFinished();
    assertEquals(-1, link.tabIndex);

    // Checked: toggling focusable sets link tabIndex to 0.
    element.checked = true;
    element.focusable = false;
    await microtasksFinished();
    assertEquals(0, link.tabIndex);

    // Unchecked again: toggling focusable sets link tabIndex back to -1.
    element.checked = false;
    element.focusable = true;
    await microtasksFinished();
    assertEquals(-1, link.tabIndex);
  });

  test('RippleClearedOnUpAndBlur', function() {
    assertFalse(element.hasRipple());
    element.ensureRipple();
    const ripple = element.getRipple();

    ripple.holdDown = true;
    assertTrue(ripple.holdDown);
    element.fire('up');
    assertFalse(ripple.holdDown);

    ripple.holdDown = true;
    assertTrue(ripple.holdDown);
    element.fire('blur');
    assertFalse(ripple.holdDown);
  });

  test('NoRippleSkipsRippleListeners', function() {
    element = createTestElement(/*noRipple=*/ true);
    assertFalse(element.hasRipple());

    element.fire('up');
    assertFalse(element.hasRipple());

    element.fire('blur');
    assertFalse(element.hasRipple());
  });
});

suite('CrRadioButtonMixinLitFocusTest', function() {
  let element: TestRadioButtonElement;

  setup(async function() {
    element = createTestElement();
    element.focusable = true;
    await microtasksFinished();
  });

  test('FocusMethodFocusesInternalButton', function() {
    assertNotEquals(element.$.button, element.shadowRoot.activeElement);

    element.focus();
    assertEquals(element, document.activeElement);
    assertEquals(element.$.button, element.shadowRoot.activeElement);
  });

  test('ShiftTabKeydownFocusesInternalButton', function() {
    const childButton = document.createElement('button');
    childButton.textContent = 'Action';
    element.appendChild(childButton);

    childButton.focus();
    assertEquals(childButton, document.activeElement);

    // Plain Tab does not move focus to #button.
    element.$.button.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Tab', bubbles: true}));
    assertEquals(childButton, document.activeElement);

    // Shift+Tab moves focus to #button.
    element.$.button.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', shiftKey: true, bubbles: true}));
    assertEquals(element, document.activeElement);
    assertEquals(element.$.button, element.shadowRoot.activeElement);
  });
});
