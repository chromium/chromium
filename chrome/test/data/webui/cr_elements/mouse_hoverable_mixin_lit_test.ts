// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {MouseHoverableMixinLit} from 'chrome://resources/cr_elements/mouse_hoverable_mixin_lit.js';
import {CrLitElement, html} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';

const TestElementBase = MouseHoverableMixinLit(CrLitElement);

class TestMouseHoverableElement extends TestElementBase {
  static get is() {
    return 'test-mouse-hoverable';
  }

  override render() {
    return html`<div></div>`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-mouse-hoverable': TestMouseHoverableElement;
  }
}

customElements.define(TestMouseHoverableElement.is, TestMouseHoverableElement);

suite('MouseHoverableMixinLit', function() {
  let element: TestMouseHoverableElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    element = document.createElement('test-mouse-hoverable');
    document.body.appendChild(element);
  });

  test('MousePointerTogglesHoveredClass', function() {
    assertFalse(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'mouse'}));
    assertTrue(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerleave', {pointerType: 'mouse'}));
    assertFalse(element.classList.contains('hovered'));
  });

  test('NonMousePointersDoNotSetHoveredClass', function() {
    assertFalse(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'touch'}));
    assertFalse(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'pen'}));
    assertFalse(element.classList.contains('hovered'));
  });

  test('NonMousePointerLeaveDoesNotRemoveHoveredClass', function() {
    element.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'mouse'}));
    assertTrue(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerleave', {pointerType: 'touch'}));
    assertTrue(element.classList.contains('hovered'));

    element.dispatchEvent(
        new PointerEvent('pointerleave', {pointerType: 'pen'}));
    assertTrue(element.classList.contains('hovered'));

    // Entering with a non-mouse pointer clears the hovered state.
    element.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'touch'}));
    assertFalse(element.classList.contains('hovered'));
  });
});
