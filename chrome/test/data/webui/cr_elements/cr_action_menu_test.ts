// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';

import type { CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import {isMac, isWindows} from 'chrome://resources/js/platform.js';
import {FocusOutlineManager} from 'chrome://resources/js/focus_outline_manager.js';
import {getDeepActiveElement} from 'chrome://resources/js/util.js';
import {keyDownOn} from 'chrome://webui-test/keyboard_mock_interactions.js';
import {assertEquals, assertFalse, assertNear, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
// <if expr="not is_android or is_desktop_android">
import {html, css, CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {getTrustedHtml} from 'chrome://webui-test/trusted_html.js';
// </if>
// <if expr="not is_android">
import {assertThrows} from 'chrome://webui-test/chai_assert.js';
// </if>
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';
import {getTrustedHTML as getTrustedStaticHtml} from 'chrome://resources/js/static_types.js';
// clang-format on

/**
 * @fileoverview Tests for cr-action-menu element. Runs as an interactive UI
 * test, since many of these tests check focus behavior.
 */
suite('CrActionMenu', function() {
  let menu: CrActionMenuElement;
  let dialog: HTMLDialogElement;
  let items: NodeListOf<HTMLElement>;
  let dots: HTMLElement;
  let checkboxFocusableElement: Element|null = null;

  setup(function() {
    FocusOutlineManager.forDocument(document).visible = false;
    document.body.innerHTML = getTrustedStaticHtml`
      <button id="dots">...</button>
      <cr-action-menu>
        <button class="dropdown-item">Un</button>
        <hr>
        <button class="dropdown-item">Dos</button>
        <cr-checkbox class="dropdown-item">Tres</cr-checkbox>
      </cr-action-menu>
    `;

    menu = document.querySelector('cr-action-menu')!;
    dialog = menu.getDialog();
    items = menu.querySelectorAll('.dropdown-item');
    checkboxFocusableElement =
        (items[2] as CrCheckboxElement).getFocusableElement();
    dots = document.querySelector('#dots')!;
    assertEquals(3, items.length);
  });

  teardown(function() {
    document.body.style.direction = 'ltr';

    if (dialog.open) {
      menu.close();
    }
  });

  function down() {
    keyDownOn(menu, 0, [], 'ArrowDown');
  }

  function up() {
    keyDownOn(menu, 0, [], 'ArrowUp');
  }

  function enter() {
    keyDownOn(menu, 0, [], 'Enter');
  }

  test('open-changed event fires', async function() {
    let whenFired =
        eventToPromise<CustomEvent<{value: boolean}>>('open-changed', menu);
    menu.showAt(dots);
    let event = await whenFired;
    assertTrue(event.detail.value);

    whenFired =
        eventToPromise<CustomEvent<{value: boolean}>>('open-changed', menu);
    menu.close();
    event = await whenFired;
    assertFalse(event.detail.value);
  });

  test('close event bubbles', function() {
    menu.showAt(dots);
    const whenFired = eventToPromise('close', menu);
    menu.close();
    return whenFired;
  });

  test('hidden or disabled items', function() {
    menu.showAt(dots);
    down();
    assertEquals(items[0], getDeepActiveElement());

    menu.close();
    items[0]!.hidden = true;
    menu.showAt(dots);
    down();
    assertEquals(items[1], getDeepActiveElement());

    menu.close();
    (items[1] as HTMLButtonElement).disabled = true;
    menu.showAt(dots);
    down();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());
  });

  test('focus after down/up arrow', function() {
    menu.showAt(dots);

    // The menu should be focused when shown, but not on any of the items.
    assertEquals(menu, document.activeElement);
    assertNotEquals(items[0], getDeepActiveElement());
    assertNotEquals(items[1], getDeepActiveElement());
    assertNotEquals(checkboxFocusableElement, getDeepActiveElement());

    down();
    assertEquals(items[0], getDeepActiveElement());
    down();
    assertEquals(items[1], getDeepActiveElement());
    down();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());
    down();
    assertEquals(items[0], getDeepActiveElement());
    up();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());
    up();
    assertEquals(items[1], getDeepActiveElement());
    up();
    assertEquals(items[0], getDeepActiveElement());
    up();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());

    (items[1] as HTMLButtonElement).disabled = true;
    up();
    assertEquals(items[0], getDeepActiveElement());
  });

  test('focus skips cr-checkbox when disabled or hidden', async () => {
    menu.showAt(dots);
    const crCheckbox = document.querySelector('cr-checkbox')!;
    assertEquals(items[2], crCheckbox);

    // Check checkbox is focusable when not disabled or hidden.
    down();
    assertEquals(items[0], getDeepActiveElement());
    down();
    assertEquals(items[1], getDeepActiveElement());
    down();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());

    // Check checkbox is not focusable when either disabled or hidden.
    const cases: Array<[boolean, boolean]> = [
      [false, true],
      [true, false],
      [true, true],
    ];

    for (const [disabled, hidden] of cases) {
      crCheckbox.disabled = disabled;
      crCheckbox.hidden = hidden;
      await crCheckbox.updateComplete;
      (getDeepActiveElement() as HTMLElement).blur();
      down();
      assertEquals(items[0], getDeepActiveElement());
      down();
      assertEquals(items[1], getDeepActiveElement());
      down();
      assertEquals(items[0], getDeepActiveElement());
    }
  });

  test('pressing up arrow when no focus will focus last item', function() {
    menu.showAt(dots);
    assertEquals(menu, document.activeElement);

    up();
    assertEquals(checkboxFocusableElement, getDeepActiveElement());
  });

  test('pressing enter when no focus', function() {
    if (isWindows || isMac) {
      return testFocusAfterClosing('Enter');
    }

    // First item is selected
    menu.showAt(dots);
    assertEquals(menu, document.activeElement);
    enter();
    assertEquals(items[0], getDeepActiveElement());
    return;
  });

  test('pressing control+enter when no focus', function() {
    menu.showAt(dots);
    assertEquals(menu, document.activeElement);
    const keydown = new KeyboardEvent(
        'keydown', {key: 'Enter', ctrlKey: true, cancelable: true});
    menu.dispatchEvent(keydown);
    assertEquals(!isMac, keydown.defaultPrevented);
    assertEquals(!isWindows, dialog.open);
    if (!isWindows && !isMac) {
      assertEquals(items[0], getDeepActiveElement());
    }
  });

  test('pressing enter when when item has focus', function() {
    menu.showAt(dots);
    down();
    enter();
    assertEquals(items[0], getDeepActiveElement());
  });

  test('can navigate to dynamically added items', async function() {
    // Can modify children after attached() and before showAt().
    const item = document.createElement('button');
    item.classList.add('dropdown-item');
    menu.insertBefore(item, items[0]!);
    menu.showAt(dots);
    await microtasksFinished();

    down();
    assertEquals(item, getDeepActiveElement());
    down();
    assertEquals(items[0], getDeepActiveElement());

    // Can modify children while menu is open.
    menu.removeChild(item);

    up();
    // Focus should have wrapped around to final item.
    assertEquals(checkboxFocusableElement, getDeepActiveElement());
  });

  test('close on click away', function() {
    menu.showAt(dots);
    assertTrue(dialog.open);
    dialog.click();
    assertFalse(dialog.open);
  });

  test(
      'does not close when click targets host from drag across items',
      function() {
        menu.showAt(dots);
        assertTrue(dialog.open);

        // When dragging across slotted items or selecting text, the browser
        // fires the 'click' event on the common ancestor (<cr-action-menu>).
        // This should not dismiss the menu.
        menu.click();
        assertTrue(dialog.open);
      });

  test('close on resize', function() {
    menu.showAt(dots);
    assertTrue(dialog.open);

    window.dispatchEvent(new CustomEvent('resize'));
    assertFalse(dialog.open);
  });

  test('keepOpenOnResize keeps menu open on resize', function() {
    menu.keepOpenOnResize = true;
    menu.showAt(dots);
    assertTrue(dialog.open);

    window.dispatchEvent(new CustomEvent('resize'));
    assertTrue(dialog.open);

    // Still closes on popstate.
    window.dispatchEvent(new CustomEvent('popstate'));
    assertFalse(dialog.open);

    menu.keepOpenOnResize = false;
    menu.showAt(dots);
    assertTrue(dialog.open);
    window.dispatchEvent(new CustomEvent('resize'));
    assertFalse(dialog.open);
  });

  test('showing again while open observes the size only once', async () => {
    menu.autoReposition = true;
    menu.showAt(dots);
    menu.showAt(dots);
    assertTrue(dialog.open);
    // Let the initial observations run.
    await new Promise(resolve => requestAnimationFrame(resolve));
    await new Promise(resolve => requestAnimationFrame(resolve));

    let repositioned = 0;
    menu.addEventListener('cr-action-menu-repositioned', () => repositioned++);
    dialog.style.minHeight = `${dialog.offsetHeight + 50}px`;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(1, repositioned);
    menu.close();
  });

  test('close on popstate', function() {
    menu.showAt(dots);
    assertTrue(dialog.open);

    window.dispatchEvent(new CustomEvent('popstate'));
    assertFalse(dialog.open);
  });

  test('auto-close on focusout', function() {
    menu.autoCloseOnFocusout = true;
    menu.showAt(dots);
    assertTrue(menu.open);

    // Focus out to an external element.
    menu.dispatchEvent(new FocusEvent('focusout', {
      relatedTarget: dots,
      bubbles: true,
      composed: true,
    }));
    assertFalse(menu.open);

    // Reset and test with autoCloseOnFocusout = false.
    menu.autoCloseOnFocusout = false;
    menu.showAt(dots);
    assertTrue(menu.open);

    menu.dispatchEvent(new FocusEvent('focusout', {
      relatedTarget: dots,
      bubbles: true,
      composed: true,
    }));
    assertTrue(menu.open);
  });

  /** @param key The key to use for closing. */
  function testFocusAfterClosing(key: string): Promise<void> {
    return new Promise<void>(function(resolve) {
      menu.showAt(dots);
      assertTrue(dialog.open);

      let anchorHasFocus = false;
      let tabkeyCloseEventFired = false;

      const checkTestDone = () => {
        assertFalse(dialog.open);
        if (key !== 'Tab') {
          resolve();
        } else if (anchorHasFocus && tabkeyCloseEventFired) {
          resolve();
        }
      };

      // Check that focus returns to the anchor element.
      dots.addEventListener('focus', () => {
        anchorHasFocus = true;
        checkTestDone();
      });

      // Check that a Tab key close fires a custom event.
      menu.addEventListener('tabkeyclose', () => {
        tabkeyCloseEventFired = true;
        checkTestDone();
      });

      keyDownOn(menu, 0, [], key);
    });
  }

  test('close on Tab', () => testFocusAfterClosing('Tab'));

  test('close on Escape', () => testFocusAfterClosing('Escape'));

  function dispatchMouseoverEvent(eventTarget: EventTarget) {
    eventTarget.dispatchEvent(new MouseEvent('mouseover', {bubbles: true}));
  }

  test('moving mouse on option 1 should focus it', () => {
    menu.showAt(dots);
    assertNotEquals(items[0], getDeepActiveElement());
    dispatchMouseoverEvent(items[0]!);
    assertEquals(items[0], getDeepActiveElement());
  });

  test('moving mouse on the menu (not on option) should focus the menu', () => {
    menu.showAt(dots);
    items[0]!.focus();
    dispatchMouseoverEvent(menu);
    assertEquals(dialog.querySelector('[role="menu"]'), getDeepActiveElement());
  });

  test('moving mouse on a disabled item should focus the menu', () => {
    menu.showAt(dots);
    items[2]!.toggleAttribute('disabled', true);
    items[0]!.focus();
    dispatchMouseoverEvent(items[2]!);
    assertEquals(dialog.querySelector('[role="menu"]'), getDeepActiveElement());
  });

  test('mouse movements should override keyboard focus', () => {
    menu.showAt(dots);
    items[0]!.focus();
    down();
    assertEquals(items[1], getDeepActiveElement());
    dispatchMouseoverEvent(items[0]!);
    assertEquals(items[0], getDeepActiveElement());
  });

  test('items automatically given accessibility role', async function() {
    const newItem = document.createElement('button');
    newItem.classList.add('dropdown-item');

    items[1]!.setAttribute('role', 'checkbox');
    menu.showAt(dots);

    await microtasksFinished();
    assertEquals('menuitem', items[0]!.getAttribute('role'));
    assertEquals('checkbox', items[1]!.getAttribute('role'));

    menu.insertBefore(newItem, items[0]!);
    await microtasksFinished();
    assertEquals('menuitem', newItem.getAttribute('role'));
  });

  test('positioning', function() {
    // A 40x10 box at (200, 250).
    const config = {
      left: 200,
      top: 250,
      width: 40,
      height: 10,
      maxX: 1000,
      maxY: 2000,
    };

    // By default, aligns top-left of menu with top-left of anchor.
    menu.showAtPosition(config);
    assertTrue(dialog.open);
    assertEquals(`${config.left}px`, dialog.style.left);
    assertEquals(`${config.top}px`, dialog.style.top);
    assertTrue(menu.getDialog().matches(':modal'));
    menu.close();

    // Align the menu's bottom-right to the anchor's top-left.
    menu.showAtPosition(Object.assign({}, config, {
      anchorAlignmentX: AnchorAlignment.BEFORE_START,
      anchorAlignmentY: AnchorAlignment.BEFORE_START,
    }));
    const menuHeight = dialog.offsetHeight;
    const menuWidth = dialog.offsetWidth;
    assertEquals(`${config.top - menuHeight}px`, dialog.style.top);
    assertEquals(`${config.left - menuWidth}px`, dialog.style.left);

    // Center the menu horizontally.
    menu.showAtPosition(Object.assign({}, config, {
      anchorAlignmentX: AnchorAlignment.CENTER,
    }));
    assertEquals(
        `${(config.left + config.width / 2) - menuWidth / 2}px`,
        dialog.style.left);
    assertEquals(`${config.top}px`, dialog.style.top);
    menu.close();

    // Center the menu in both axes.
    menu.showAtPosition(Object.assign({}, config, {
      anchorAlignmentX: AnchorAlignment.CENTER,
      anchorAlignmentY: AnchorAlignment.CENTER,
    }));
    assertEquals(
        `${(config.left + config.width / 2) - menuWidth / 2}px`,
        dialog.style.left);
    assertEquals(
        `${(config.top + config.height / 2) - menuHeight / 2}px`,
        dialog.style.top);
    menu.close();

    // Align bottom-right of menu to top-left of anchor.
    menu.showAtPosition(Object.assign({}, config, {
      anchorAlignmentX: AnchorAlignment.BEFORE_END,
      anchorAlignmentY: AnchorAlignment.BEFORE_END,
    }));
    assertEquals(
        `${config.left + config.width - menuWidth}px`, dialog.style.left);
    assertEquals(
        `${config.top + config.height - menuHeight}px`, dialog.style.top);
    menu.close();

    // Being left and top aligned at (0, 0) should anchor to the bottom right.
    menu.showAtPosition(Object.assign({}, config, {
      anchorAlignmentX: AnchorAlignment.BEFORE_END,
      anchorAlignmentY: AnchorAlignment.BEFORE_END,
      left: 0,
      top: 0,
    }));
    assertEquals('0px', dialog.style.left);
    assertEquals('0px', dialog.style.top);
    menu.close();

    // Being aligned to a point in the bottom right should anchor to the top
    // left.
    menu.showAtPosition({
      left: 1000,
      top: 2000,
      maxX: 1000,
      maxY: 2000,
    });
    assertEquals(`${1000 - menuWidth}px`, dialog.style.left);
    assertEquals(`${2000 - menuHeight}px`, dialog.style.top);
    menu.close();

    // If the viewport can't fit the menu, align the menu to the viewport.
    menu.showAtPosition({
      left: menuWidth - 5,
      top: 0,
      width: 0,
      height: 0,
      maxX: menuWidth * 2 - 10,
    });
    assertEquals(`${menuWidth - 10}px`, dialog.style.left);
    assertEquals('0px', dialog.style.top);
    menu.close();

    // Alignment is reversed in RTL.
    document.body.style.direction = 'rtl';
    menu.showAtPosition(config);
    assertTrue(dialog.open);
    assertNear(config.left + config.width - menuWidth, dialog.offsetLeft, 1);
    assertEquals(`${config.top}px`, dialog.style.top);
    menu.close();
  });

  function autoRepositionTest(done: () => void) {
    menu.autoReposition = true;

    const marginLeft =
        Math.min(800, document.scrollingElement!.clientWidth - 100);
    dots.style.marginLeft = `${marginLeft}px`;

    const dotsRect = dots.getBoundingClientRect();

    // Anchored at right-top by default.
    menu.showAt(dots);
    assertTrue(dialog.open);
    let menuRect = dialog.getBoundingClientRect();
    assertNear(
        dotsRect.left + dotsRect.width, menuRect.left + menuRect.width, 1);
    assertNear(dotsRect.top, menuRect.top, 1);

    const lastMenuLeft = menuRect.left;
    const lastMenuWidth = menuRect.width;

    menu.addEventListener('cr-action-menu-repositioned', () => {
      assertTrue(dialog.open);
      menuRect = dialog.getBoundingClientRect();
      // Test that menu width got larger.
      assertTrue(menuRect.width > lastMenuWidth);
      // Test that menu upper-left moved further left.
      assertTrue(menuRect.left < lastMenuLeft);
      // Test that right and top did not move since it is anchored there.
      assertNear(
          dotsRect.left + dotsRect.width, menuRect.left + menuRect.width, 1);
      assertNear(dotsRect.top, menuRect.top, 1);
      done();
    });

    // Still anchored at the right place after content size changes.
    items[0]!.style.whiteSpace = 'nowrap';  // prevent text wrapping
    items[0]!.textContent = 'this is a long string to make menu wide';
  }

  // <if expr="is_win or is_macosx">
  // TODO(dpapad): Figure out why it fails on windows only and re-enable.
  // TODO(crbug.com/329266310): Flakes on MacOS.
  test.skip(
      '[auto-reposition] enables repositioning if content changes',
      autoRepositionTest);
  // </if>
  // <if expr="not is_win and not is_macosx">
  test(
      '[auto-reposition] enables repositioning if content changes',
      autoRepositionTest);
  // </if>

  test('accessibilityLabel', async function() {
    document.body.innerHTML = getTrustedStaticHtml`
      <cr-action-menu accessibility-label="foo">
        <button class="dropdown-item">Un</button>
      </cr-action-menu>`;
    menu = document.querySelector('cr-action-menu')!;

    // Check initial state, populated from HTML markup.
    assertEquals('foo', menu.accessibilityLabel);
    assertEquals('foo', menu.$.wrapper.getAttribute('aria-label'));

    // Check value provided with direct assignment.
    const label: string = 'dummy label';
    menu.accessibilityLabel = label;
    await menu.updateComplete;
    assertEquals(label, menu.$.wrapper.ariaLabel);
    assertEquals(label, menu.$.wrapper.getAttribute('aria-label'));

    // Check setting to undefined.
    menu.accessibilityLabel = undefined;
    await menu.updateComplete;
    assertEquals(null, menu.$.wrapper.ariaLabel);
    assertFalse(menu.$.wrapper.hasAttribute('aria-label'));
  });

  test('roleDescription', async function() {
    document.body.innerHTML = getTrustedStaticHtml`
      <cr-action-menu role-description="foo">
        <button class="dropdown-item">Un</button>
      </cr-action-menu>`;
    menu = document.querySelector('cr-action-menu')!;

    // Check initial state, populated from HTML markup.
    assertEquals('foo', menu.roleDescription);
    assertEquals('foo', menu.$.dialog.ariaRoleDescription);
    assertEquals('foo', menu.$.dialog.getAttribute('aria-roledescription'));

    // Check value provided with direct assignment.
    const description: string = 'dummy description';
    menu.roleDescription = description;
    await menu.updateComplete;
    assertEquals(description, menu.$.dialog.ariaRoleDescription);
    assertEquals(
        description, menu.$.dialog.getAttribute('aria-roledescription'));

    // Check setting to undefined.
    menu.roleDescription = undefined;
    await menu.updateComplete;
    assertEquals(null, menu.$.dialog.ariaRoleDescription);
    assertFalse(menu.$.dialog.hasAttribute('aria-roledescription'));
  });

  // <if expr="not is_android or is_desktop_android">
  // Mobile Android uses a scaled dual visual/layout viewport for the
  // 20000px-wide test document, causing scrollIntoViewIfNeeded() and
  // document.scrollingElement bounds to diverge from desktop expectations.
  suite('offscreen scroll positioning', function() {
    let container: HTMLElement;
    const bodyHeight = 10000;
    const bodyWidth = 20000;
    const containerLeft = 5000;
    const containerTop = 10000;
    const containerWidth = 500;

    class TestDummyElement extends CrLitElement {
      static get is() {
        return 'test-dummy';
      }

      static override get styles() {
        return css`
          #container {
            overflow: auto;
            position: absolute;
            top: 10000px; /* containerTop */
            left: 5000px; /* containerLeft */
            right: 5000px; /* containerLeft */
            height: 500px; /* containerWidth */
            width: 500px; /* containerWidth */
          }

          #inner-container {
            height: 1000px;
            width: 1000px;
          }
        `;
      }

      override render() {
        return html`
          <div id="container">
            <div id="inner-container">
              <button id="dots">...</button>
              <cr-action-menu>
                <button class="dropdown-item">Un</button>
                <hr>
                <button class="dropdown-item">Dos</button>
                <button class="dropdown-item">Tres</button>
              </cr-action-menu>
            </div>
          </div>
        `;
      }
    }

    customElements.define(TestDummyElement.is, TestDummyElement);

    setup(function() {
      document.body.scrollTop = 0;
      document.body.scrollLeft = 0;
      document.body.innerHTML = getTrustedHtml(`
        <style>
          test-dummy {
            height: ${bodyHeight}px;
            width: ${bodyWidth}px;
          }
        </style>
        <test-dummy></test-dummy>`);

      const testElement =
          document.body.querySelector<TestDummyElement>('test-dummy')!;
      menu = testElement.shadowRoot.querySelector('cr-action-menu')!;
      dialog = menu.getDialog();
      dots = testElement.shadowRoot.querySelector('#dots')!;
      container = testElement.shadowRoot.querySelector('#container')!;
    });

    // Show the menu, scrolling the body to the button.
    test('simple offscreen', function() {
      menu.showAt(dots, {anchorAlignmentX: AnchorAlignment.AFTER_START});
      assertNear(containerLeft, parseFloat(dialog.style.left), 1);
      assertNear(containerTop, parseFloat(dialog.style.top), 1);
      menu.close();
    });

    // Show the menu, scrolling the container to the button, and the body to the
    // button.
    test('offscreen and out of scroll container viewport', function() {
      document.body.scrollLeft = bodyWidth;
      document.body.scrollTop = bodyHeight;

      container.scrollLeft = containerLeft;
      container.scrollTop = containerTop;

      menu.showAt(dots, {anchorAlignmentX: AnchorAlignment.AFTER_START});
      assertNear(containerLeft, parseFloat(dialog.style.left), 1);
      assertNear(containerTop, parseFloat(dialog.style.top), 1);
      menu.close();
    });

    // Show the menu for an already onscreen button. The anchor should be
    // overridden so that no scrolling happens.
    test('onscreen forces anchor change', function() {
      const rect = dots.getBoundingClientRect();
      document.documentElement.scrollLeft =
          rect.right - document.documentElement.clientWidth + 10;
      document.documentElement.scrollTop =
          rect.bottom - document.documentElement.clientHeight + 10;

      menu.showAt(dots, {anchorAlignmentX: AnchorAlignment.AFTER_START});
      const buttonWidth = dots.offsetWidth;
      const buttonHeight = dots.offsetHeight;
      const menuWidth = dialog.offsetWidth;
      const menuHeight = dialog.offsetHeight;
      assertNear(containerLeft - menuWidth + buttonWidth, dialog.offsetLeft, 1);
      assertNear(containerTop - menuHeight + buttonHeight, dialog.offsetTop, 1);
      menu.close();
    });

    test('scroll position maintained for showAtPosition', function() {
      document.documentElement.scrollLeft = 500;
      document.documentElement.scrollTop = 1000;
      menu.showAtPosition({top: 50, left: 50});
      assertEquals(550, dialog.offsetLeft);
      assertEquals(1050, dialog.offsetTop);
      menu.close();
    });

    test('rtl', function() {
      // Anchor to an item in RTL.
      document.body.style.direction = 'rtl';
      menu.showAt(dots, {anchorAlignmentX: AnchorAlignment.AFTER_START});
      const menuWidth = dialog.offsetWidth;
      assertNear(
          container.offsetLeft + containerWidth - menuWidth, dialog.offsetLeft,
          1);
      assertNear(containerTop, dialog.offsetTop, 1);
      menu.close();
    });

    test('FocusFirstItemWhenOpenedWithKeyboard', async () => {
      FocusOutlineManager.forDocument(document).visible = true;
      menu.showAtPosition({top: 50, left: 50});
      await new Promise(resolve => requestAnimationFrame(resolve));
      assertEquals(
          menu.querySelector('.dropdown-item'), getDeepActiveElement());
    });
  });
  // </if>

  suite('NonModal', function() {
    let menu: CrActionMenuElement;
    let dots: HTMLElement;

    setup(function() {
      document.body.innerHTML = getTrustedStaticHtml`
        <button id="dots">...</button>
        <cr-action-menu non-modal>
          <button class="dropdown-item">Item</button>
        </cr-action-menu>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;
    });

    test('verifies opening and positioning', function() {
      // Use showAtPosition directly to test exact coordinates.
      // showAt() adds alignment logic relative to the anchor (e.g. right-align)
      // which makes asserting specific pixel values difficult.
      menu.showAtPosition({top: 100, left: 200});

      assertTrue(menu.getDialog().open);
      assertEquals('100px', menu.getDialog().style.top);
      assertEquals('200px', menu.getDialog().style.left);
      assertFalse(menu.getDialog().matches(':modal'));
    });

    test('close on Tab key', async function() {
      // showAsNonModal doesn't use the native dialog focus trap.
      // We must verify our custom 'Tab' handler works.
      menu.showAt(dots);
      assertTrue(menu.getDialog().open);

      const whenFired = eventToPromise('tabkeyclose', menu);
      keyDownOn(menu, 0, [], 'Tab');

      await whenFired;
      assertFalse(menu.getDialog().open);
    });

    test('close on Escape key', function() {
      menu.showAt(dots);
      assertTrue(menu.getDialog().open);
      keyDownOn(menu, 0, [], 'Escape');
      assertFalse(menu.getDialog().open);
    });

    test('positions inside offset containing block', function() {
      document.body.innerHTML = getTrustedStaticHtml`
        <div id="offsetHost"
            style="position: relative; top: 40px; left: 60px; width: 400px;
                   height: 200px;">
          <button id="dots">...</button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">Item</button>
          </cr-action-menu>
        </div>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;

      menu.showAtPosition({top: 100, left: 200});
      let dialogRect = menu.getDialog().getBoundingClientRect();
      assertNear(100, dialogRect.top, 1);
      assertNear(200, dialogRect.left, 1);

      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
      const dotsRect = dots.getBoundingClientRect();
      dialogRect = menu.getDialog().getBoundingClientRect();
      assertNear(dotsRect.left, dialogRect.left, 1);
      assertNear(dotsRect.bottom, dialogRect.top, 1);
    });

    test('positions inside offset containing block in rtl', function() {
      document.body.style.direction = 'rtl';
      document.body.innerHTML = getTrustedStaticHtml`
        <div id="offsetHost"
            style="position: relative; top: 40px; inset-inline-start: 60px;
                   width: 400px; height: 200px;">
          <button id="dots">...</button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">Item</button>
          </cr-action-menu>
        </div>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;

      // In RTL, the X alignment flips, so the menu ends at `left`.
      menu.showAtPosition({top: 100, left: 200});
      let dialogRect = menu.getDialog().getBoundingClientRect();
      assertNear(100, dialogRect.top, 1);
      assertNear(200, dialogRect.right, 1);

      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
      const dotsRect = dots.getBoundingClientRect();
      dialogRect = menu.getDialog().getBoundingClientRect();
      assertNear(dotsRect.right, dialogRect.right, 1);
      assertNear(dotsRect.bottom, dialogRect.top, 1);
    });

    test('positions inside offset containing block when scrolled', function() {
      const scrollingElement = document.scrollingElement!;
      try {
        document.body.innerHTML = getTrustedStaticHtml`
          <div style="height: 4000px; width: 2000px;">
            <div id="offsetHost"
                style="position: relative; top: 140px; left: 60px;
                       width: 400px; height: 200px;">
              <button id="dots">...</button>
              <cr-action-menu non-modal>
                <button class="dropdown-item">Item</button>
              </cr-action-menu>
            </div>
          </div>
        `;
        scrollingElement.scrollTop = 100;
        assertNear(100, scrollingElement.scrollTop, 1);
        menu = document.querySelector('cr-action-menu')!;
        dots = document.querySelector('#dots')!;

        menu.showAt(dots, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY: AnchorAlignment.AFTER_END,
          noOffset: true,
        });
        const dotsRect = dots.getBoundingClientRect();
        const dialogRect = menu.getDialog().getBoundingClientRect();
        assertNear(dotsRect.left, dialogRect.left, 1);
        assertNear(dotsRect.bottom, dialogRect.top, 1);
      } finally {
        scrollingElement.scrollTop = 0;
      }
    });

    // <if expr="not is_android or is_desktop_android">
    // Mobile/tablet Android uses a scaled shrink-to-fit viewport for the
    // 3000px-wide test document, preventing horizontal overflow or shifting
    // RTL `scrollingElement.scrollLeft` clamping relative to desktop.
    // Scrolls the document horizontally by 100px towards the inline end,
    // opens the menu below `#dots`, and checks that it's aligned with it.
    function assertPositionedWhenScrolledHorizontally() {
      const scrollingElement = document.scrollingElement!;
      const rtl = document.body.style.direction === 'rtl';
      try {
        document.body.innerHTML = getTrustedStaticHtml`
          <div style="height: 2000px; width: 3000px;">
            <div id="offsetHost"
                style="position: relative; top: 40px;
                       inset-inline-start: 160px; width: 400px;
                       height: 200px;">
              <button id="dots">...</button>
              <cr-action-menu non-modal>
                <button class="dropdown-item">Item</button>
              </cr-action-menu>
            </div>
          </div>
        `;
        // In RTL, `scrollLeft` is 0 at the start and negative towards the
        // end.
        scrollingElement.scrollLeft = rtl ? -100 : 100;
        assertNear(rtl ? -100 : 100, scrollingElement.scrollLeft, 1);
        menu = document.querySelector('cr-action-menu')!;
        dots = document.querySelector('#dots')!;

        menu.showAt(dots, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
          anchorAlignmentY: AnchorAlignment.AFTER_END,
          noOffset: true,
        });
        const dotsRect = dots.getBoundingClientRect();
        const dialogRect = menu.getDialog().getBoundingClientRect();
        if (rtl) {
          assertNear(dotsRect.right, dialogRect.right, 1);
        } else {
          assertNear(dotsRect.left, dialogRect.left, 1);
        }
        assertNear(dotsRect.bottom, dialogRect.top, 1);
      } finally {
        scrollingElement.scrollLeft = 0;
      }
    }

    test(
        'positions inside offset containing block when scrolled horizontally',
        () => {
          assertPositionedWhenScrolledHorizontally();
        });

    test(
        'positions inside offset containing block when scrolled horizontally ' +
            'in rtl',
        () => {
          document.body.style.direction = 'rtl';
          assertPositionedWhenScrolledHorizontally();
        });
    // </if>

    test('positions inside offset containing block in shadow root', () => {
      document.body.innerHTML = getTrustedStaticHtml`<div id="host"></div>`;
      const host = document.querySelector<HTMLElement>('#host')!;
      const shadowRoot = host.attachShadow({mode: 'open'});
      shadowRoot.innerHTML = getTrustedStaticHtml`
        <div style="position: relative; top: 40px; left: 60px; width: 400px;
                    height: 200px;">
          <button id="dots">...</button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">Item</button>
          </cr-action-menu>
        </div>
      `;
      menu = shadowRoot.querySelector('cr-action-menu')!;
      dots = shadowRoot.querySelector<HTMLElement>('#dots')!;

      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
      const dotsRect = dots.getBoundingClientRect();
      const dialogRect = menu.getDialog().getBoundingClientRect();
      assertNear(dotsRect.left, dialogRect.left, 1);
      assertNear(dotsRect.bottom, dialogRect.top, 1);
    });

    test('flips at viewport edge inside offset containing block', () => {
      document.body.innerHTML = getTrustedStaticHtml`
        <div id="offsetHost"
            style="position: relative; top: 40px; left: 60px;
                   width: calc(100vw - 80px); height: 200px;">
          <button id="dots"
              style="position: absolute; top: 0; inset-inline-end: 0;">
            ...
          </button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">An item with a longer label</button>
          </cr-action-menu>
        </div>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;

      // There is no room after the start of `#dots`, so the menu flips to end
      // at its end.
      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
      const dotsRect = dots.getBoundingClientRect();
      const dialogRect = menu.getDialog().getBoundingClientRect();
      assertTrue(
          dialogRect.right <= document.scrollingElement!.clientWidth + 1);
      assertNear(dotsRect.right, dialogRect.right, 1);
      assertNear(dotsRect.bottom, dialogRect.top, 1);
    });

    test('fits its content with a border', () => {
      document.body.innerHTML = getTrustedStaticHtml`
        <div id="offsetHost"
            style="position: relative; top: 40px; left: 60px; width: 400px;
                   height: 200px;">
          <button id="dots">...</button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">An item with a longer label</button>
          </cr-action-menu>
        </div>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;
      // As in forced colors mode.
      menu.getDialog().style.border = '2px solid';

      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      });
      // The border doesn't take room from the content.
      const dialog = menu.getDialog();
      assertTrue(dialog.scrollWidth <= dialog.clientWidth);
      assertNear(
          dots.getBoundingClientRect().left,
          dialog.getBoundingClientRect().left, 1);
    });

    // Opens the menu at `#start`, then at `#end` near the end edge of
    // `#offsetHost`, and checks that the menu keeps its full width there
    // rather than shrinking to the room left in the host.
    function assertKeepsFullWidthNearEndEdge() {
      menu = document.querySelector('cr-action-menu')!;
      const config = {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
        noOffset: true,
      };
      menu.showAt(document.querySelector<HTMLElement>('#start')!, config);
      const fullWidth = menu.getDialog().getBoundingClientRect().width;
      menu.close();

      const end = document.querySelector<HTMLElement>('#end')!;
      menu.showAt(end, config);
      const host = document.querySelector<HTMLElement>('#offsetHost')!;
      const hostRect = host.getBoundingClientRect();
      const endRect = end.getBoundingClientRect();
      const roomInHost = document.body.style.direction === 'rtl' ?
          endRect.right - hostRect.left :
          hostRect.right - endRect.left;
      // The label is wider than the room left in the host, and than the
      // menu's 128px `min-width` (cr_action_menu.css).
      assertTrue(fullWidth > roomInHost);
      assertTrue(fullWidth > 128);
      assertNear(fullWidth, menu.getDialog().getBoundingClientRect().width, 1);
    }

    test('keeps full width near the end of offset containing block', () => {
      document.body.innerHTML = getTrustedStaticHtml`
        <div id="offsetHost"
            style="position: relative; top: 40px; left: 20px; width: 300px;
                   height: 200px;">
          <button id="start">S</button>
          <button id="end"
              style="position: absolute; top: 0; inset-inline-end: 0;">
            E
          </button>
          <cr-action-menu non-modal>
            <button class="dropdown-item">An item with a longer label</button>
          </cr-action-menu>
        </div>
      `;
      assertKeepsFullWidthNearEndEdge();
    });

    test(
        'keeps full width near the end of offset containing block in rtl',
        () => {
          document.body.style.direction = 'rtl';
          document.body.innerHTML = getTrustedStaticHtml`
            <div id="offsetHost"
                style="position: relative; top: 40px;
                       inset-inline-start: 20px; width: 300px;
                       height: 200px;">
              <button id="start">S</button>
              <button id="end"
                  style="position: absolute; top: 0; inset-inline-end: 0;">
                E
              </button>
              <cr-action-menu non-modal>
                <button class="dropdown-item">
                  An item with a longer label
                </button>
              </cr-action-menu>
            </div>
          `;
          assertKeepsFullWidthNearEndEdge();
        });

    test(
        'keeps full width when nonModal is set synchronously before showAt',
        () => {
          document.body.innerHTML = getTrustedStaticHtml`
            <div id="offsetHost"
                style="position: relative; top: 40px; left: 20px; width: 300px;
                       height: 200px;">
              <button id="start">S</button>
              <button id="end"
                  style="position: absolute; top: 0; inset-inline-end: 0;">
                E
              </button>
              <cr-action-menu>
                <button class="dropdown-item">
                  An item with a longer label
                </button>
              </cr-action-menu>
            </div>
          `;
          menu = document.querySelector('cr-action-menu')!;
          menu.nonModal = true;
          assertFalse(menu.hasAttribute('non-modal'));
          assertKeepsFullWidthNearEndEdge();
          assertFalse(menu.getDialog().matches(':modal'));
          assertFalse(menu.hasAttribute('non-modal'));
        });
  });

  // <if expr="not is_android">
  // Unbounded elements are disabled on Android emulators / pre-U Android.
  suite('Unbounded', function() {
    let menu: CrActionMenuElement;
    let dots: HTMLElement;

    setup(async function() {
      document.body.innerHTML = getTrustedStaticHtml`
        <button id="dots">...</button>
        <cr-action-menu>
          <button class="dropdown-item">Item 1</button>
          <button class="dropdown-item">Item 2</button>
        </cr-action-menu>
      `;
      menu = document.querySelector('cr-action-menu')!;
      dots = document.querySelector('#dots')!;
      await menu.setUnbounded();
    });

    function positionAnchor(
        left: number, top: number, width: number = 100, height: number = 30) {
      dots.style.cssText = `position: fixed; left: ${left}px; top: ${
          top}px; width: ${width}px; height: ${
          height}px; margin: 0; padding: 0; border: none;`;
    }

    // Measures the display work area in local CSS coordinates via anchor-center
    // safety clamping without a position-area inset.
    function getScreenBounds() {
      const dialog = menu.getDialog();
      positionAnchor(-100000, -100000, 0, 0);
      menu.showAt(dots);
      dialog.style.positionArea = '';
      dialog.style.justifySelf = 'anchor-center';
      dialog.style.alignSelf = 'anchor-center';
      const minRect = dialog.getBoundingClientRect();
      const minX = minRect.left;
      const minY = minRect.top;
      dialog.style.justifySelf = '';
      dialog.style.alignSelf = '';
      menu.close();

      positionAnchor(100000, 100000, 0, 0);
      menu.showAt(dots);
      dialog.style.positionArea = '';
      dialog.style.justifySelf = 'anchor-center';
      dialog.style.alignSelf = 'anchor-center';
      const maxRect = dialog.getBoundingClientRect();
      const maxX = maxRect.right;
      const maxY = maxRect.bottom;
      dialog.style.justifySelf = '';
      dialog.style.alignSelf = '';
      menu.close();
      return {minX, minY, maxX, maxY};
    }

    test(
        'allows negative coordinates without clamping to document', function() {
          positionAnchor(-30, -50);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
            anchorAlignmentY: AnchorAlignment.AFTER_START,
          });

          const dialog = menu.getDialog();
          assertTrue(dialog.open);
          const rect = dialog.getBoundingClientRect();
          assertEquals(-50, Math.round(rect.top));
          assertEquals(-30, Math.round(rect.left));
          menu.close();
        });

    test('opens without throwing in unbounded mode', function() {
      const beforeToggleSources: Array<Element|null> = [];
      menu.getDialog().addEventListener('beforetoggle', (e: Event) => {
        beforeToggleSources.push((e as ToggleEvent).source);
      });

      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.AFTER_START,
        anchorAlignmentY: AnchorAlignment.AFTER_END,
      });

      const dialog = menu.getDialog();
      assertTrue(dialog.open);
      assertTrue(dialog.hasAttribute('unbounded'));
      assertEquals(dots, beforeToggleSources[beforeToggleSources.length - 1]);
      assertEquals('auto', dialog.style.positionAnchor);
      const dotsRect = dots.getBoundingClientRect();
      const dialogRect = dialog.getBoundingClientRect();
      assertEquals(Math.round(dotsRect.left), Math.round(dialogRect.left));
      assertEquals(
          Math.round(dotsRect.bottom - 10), Math.round(dialogRect.top));
      menu.close();
    });

    test('does not close on window resize in unbounded mode', function() {
      menu.showAt(dots);
      assertTrue(menu.open);
      assertTrue(menu.getDialog().open);

      window.dispatchEvent(new CustomEvent('resize'));
      assertTrue(menu.open);
      assertTrue(menu.getDialog().open);
      menu.close();
    });

    test(
        'fires unbounded-shown event on successful unbounded presentation',
        async () => {
          const shownPromise = eventToPromise('unbounded-shown', menu);
          menu.showAt(dots);
          await shownPromise;
          assertTrue(menu.open);
          assertTrue(menu.getDialog().matches(':unbounded'));
          menu.close();
        });

    test(
        'fires unbounded-show-error when showUnboundedElement rejects with non-AbortError',
        async () => {
          const dialog = menu.getDialog() as UnboundedDialogElement;
          const originalShow = dialog.showUnboundedElement;
          dialog.showUnboundedElement = () =>
              Promise.reject(new Error('Presentation failed'));

          const errorPromise = eventToPromise('unbounded-show-error', menu);
          const originalConsoleError = console.error;
          console.error = () => {};
          try {
            menu.showAt(dots);
            await errorPromise;
          } finally {
            console.error = originalConsoleError;
          }

          dialog.showUnboundedElement = originalShow;
          menu.close();
        });

    test(
        'does not fire unbounded-shown or unbounded-show-error on AbortError',
        async () => {
          const dialog = menu.getDialog() as UnboundedDialogElement;
          const originalShow = dialog.showUnboundedElement;
          dialog.showUnboundedElement = () =>
              Promise.reject(new DOMException('Dismissed', 'AbortError'));

          let eventFired = false;
          const onEvent = () => {
            eventFired = true;
          };
          menu.addEventListener('unbounded-shown', onEvent);
          menu.addEventListener('unbounded-show-error', onEvent);

          menu.showAt(dots);
          await microtasksFinished();
          assertFalse(eventFired);

          menu.removeEventListener('unbounded-shown', onEvent);
          menu.removeEventListener('unbounded-show-error', onEvent);
          dialog.showUnboundedElement = originalShow;
          menu.close();
        });

    test(
        'activates and deactivates unbounded dialog in unbounded mode', () => {
          let showEventFired = false;
          let hideEventFired = false;
          const dialog = menu.getDialog();
          dialog.addEventListener('beforetoggle', (e: Event) => {
            const toggleEvent = e as ToggleEvent;
            if (toggleEvent.newState === 'open') {
              showEventFired = true;
            } else if (toggleEvent.newState === 'closed') {
              hideEventFired = true;
            }
          });

          menu.showAt(dots);
          assertTrue(menu.open);
          assertTrue(dialog.matches(':unbounded'));
          assertTrue(dialog.hasAttribute('unbounded'));
          assertTrue(showEventFired);

          menu.close();
          assertFalse(menu.open);
          assertFalse(dialog.matches(':unbounded'));
          assertTrue(dialog.hasAttribute('unbounded'));
          assertTrue(hideEventFired);
        });

    test(
        'setUnbounded returns true and enables unbounded mode when supported',
        async () => {
          const newMenu = document.createElement('cr-action-menu');
          document.body.appendChild(newMenu);
          const success = await newMenu.setUnbounded();
          assertTrue(success);
          assertTrue(newMenu.getDialog().hasAttribute('unbounded'));
          newMenu.remove();
        });

    test(
        'setUnbounded returns false and logs warning if API is unsupported',
        async () => {
          const original =
              (HTMLElement.prototype as unknown as
               Record<string, unknown>)['showUnboundedElement'];
          delete (
              HTMLElement.prototype as unknown as
              Record<string, unknown>)['showUnboundedElement'];

          const warnCalls: string[] = [];
          const originalWarn = console.warn;
          console.warn = (...args: unknown[]) => {
            warnCalls.push(args.join(' '));
          };

          try {
            const newMenu = document.createElement('cr-action-menu');
            document.body.appendChild(newMenu);
            const success = await newMenu.setUnbounded();

            assertFalse(success);
            assertFalse(newMenu.getDialog().hasAttribute('unbounded'));
            assertEquals(1, warnCalls.length);
            assertTrue(warnCalls[0]!.includes('not supported'));
            newMenu.remove();
          } finally {
            if (original !== undefined) {
              (HTMLElement.prototype as unknown as
               Record<string, unknown>)['showUnboundedElement'] = original;
            }
            console.warn = originalWarn;
          }
        });

    test('clamps center alignment to screen bounds in unbounded mode', () => {
      const dialog = menu.getDialog();
      const {minX, minY, maxX} = getScreenBounds();
      assertTrue(minX <= 0);
      assertTrue(maxX >= window.innerWidth);

      // Center alignment near the left edge of the display work area clamps to
      // minX when the 128px+ menu would underflow.
      positionAnchor(Math.ceil(minX) + 5, Math.ceil(minY) + 50, 20, 30);
      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.CENTER,
      });
      assertEquals(
          Math.round(minX), Math.round(dialog.getBoundingClientRect().left));
      menu.close();

      // Center alignment near the right edge of the display work area clamps to
      // maxX - menuWidth when the 128px+ menu would overflow.
      positionAnchor(Math.floor(maxX) - 25, Math.ceil(minY) + 50, 20, 30);
      menu.showAt(dots, {
        anchorAlignmentX: AnchorAlignment.CENTER,
      });
      assertEquals(
          Math.round(maxX), Math.round(dialog.getBoundingClientRect().right));
      menu.close();
    });

    test('closes menu when receiving beforetoggle closed toggle event', () => {
      menu.showAt(dots);
      assertTrue(menu.open);

      const dialog = menu.getDialog() as UnboundedDialogElement;
      let hideCalled = false;
      const originalHide = dialog.hideUnboundedElement;
      dialog.hideUnboundedElement = () => {
        hideCalled = true;
        return originalHide ? originalHide.call(dialog) : Promise.resolve();
      };

      try {
        const toggleEvent = new CustomEvent('beforetoggle');
        Object.assign(toggleEvent, {oldState: 'open', newState: 'closed'});
        dialog.dispatchEvent(toggleEvent);

        assertFalse(menu.open);
        assertFalse(dialog.open);
        assertFalse(hideCalled);
      } finally {
        dialog.hideUnboundedElement = originalHide;
      }
    });

    test('preserves host document scroll position when opening', () => {
      document.body.style.height = '2000px';
      document.body.style.width = '2000px';
      document.documentElement.scrollLeft = 120;
      document.documentElement.scrollTop = 240;

      positionAnchor(50, 50);
      menu.showAt(dots);
      assertEquals(120, document.documentElement.scrollLeft);
      assertEquals(240, document.documentElement.scrollTop);

      menu.close();
      document.documentElement.scrollLeft = 0;
      document.documentElement.scrollTop = 0;
      document.body.style.height = '';
      document.body.style.width = '';
    });

    test(
        'preserves requested anchor alignment without clamping in ' +
            'unbounded mode',
        () => {
          positionAnchor(50, 200, 100, 30);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
            anchorAlignmentY: AnchorAlignment.AFTER_END,
            noOffset: true,
          });

          assertEquals(
              230, Math.round(menu.getDialog().getBoundingClientRect().top));
          menu.close();
        });

    test('reverses X alignment in RTL in unbounded mode', () => {
      const dialog = menu.getDialog();
      positionAnchor(200, 100, 40, 30);
      document.body.style.direction = 'rtl';
      try {
        menu.showAt(dots, {
          anchorAlignmentX: AnchorAlignment.AFTER_START,
        });
        assertEquals(240, Math.round(dialog.getBoundingClientRect().right));
        menu.close();

        menu.showAt(dots, {
          anchorAlignmentX: AnchorAlignment.BEFORE_END,
        });
        assertEquals(200, Math.round(dialog.getBoundingClientRect().left));
        menu.close();
      } finally {
        document.body.style.direction = '';
      }
    });

    test(
        'flips forward and backward alignments when overflowing display ' +
            'bounds in unbounded mode',
        () => {
          const dialog = menu.getDialog();
          const {
            minX: screenMinX,
            minY: screenMinY,
            maxX: screenMaxX,
            maxY: screenMaxY,
          } = getScreenBounds();

          // Forward AFTER_END flips to backward (start - menuLength) when
          // overflowing screenMaxY, clearing the default -10px AFTER_END offset
          // so the flipped menu does not overlap the anchor's top edge.
          const nearBottomY = Math.round(screenMaxY - 40);
          positionAnchor(Math.round(screenMinX + 50), nearBottomY, 100, 30);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
            anchorAlignmentY: AnchorAlignment.AFTER_END,
          });
          const menuHeight = dialog.offsetHeight;
          assertEquals(
              nearBottomY - menuHeight,
              Math.round(dialog.getBoundingClientRect().top));
          menu.close();

          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
            anchorAlignmentY: AnchorAlignment.AFTER_END,
            noOffset: true,
          });
          assertEquals(
              nearBottomY - menuHeight,
              Math.round(dialog.getBoundingClientRect().top));
          menu.close();

          // Forward AFTER_START flips to backward (end - menuLength) when
          // overflowing screenMaxX.
          const nearRightX = Math.round(screenMaxX - 60);
          positionAnchor(nearRightX, Math.round(screenMinY + 50), 40, 30);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
          });
          const menuWidth = dialog.offsetWidth;
          assertEquals(
              nearRightX + 40 - menuWidth,
              Math.round(dialog.getBoundingClientRect().left));
          menu.close();

          // Backward BEFORE_START flips to forward (end) when underflowing
          // screenMinY.
          const nearTopY = Math.round(screenMinY + 20);
          positionAnchor(Math.round(screenMinX + 50), nearTopY, 100, 30);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.AFTER_START,
            anchorAlignmentY: AnchorAlignment.BEFORE_START,
          });
          assertEquals(
              nearTopY + 30, Math.round(dialog.getBoundingClientRect().top));
          menu.close();

          // Backward BEFORE_END flips to forward (start) when underflowing
          // screenMinX.
          const nearLeftX = Math.round(screenMinX + 20);
          positionAnchor(nearLeftX, Math.round(screenMinY + 50), 40, 30);
          menu.showAt(dots, {
            anchorAlignmentX: AnchorAlignment.BEFORE_END,
          });
          assertEquals(
              nearLeftX, Math.round(dialog.getBoundingClientRect().left));
          menu.close();
        });

    test(
        'rejects showAtPosition and coordinate overrides in unbounded mode',
        () => {
          assertThrows(() => menu.showAtPosition({top: 10, left: 20}));
          assertThrows(() => menu.showAt(dots, {top: 10}));
          assertThrows(() => menu.showAt(dots, {minX: 0}));
        });

    test(
        'focuses items on mouseover with preventScroll in unbounded mode',
        () => {
          menu.showAt(dots);
          const firstItem = menu.querySelector<HTMLElement>('.dropdown-item')!;
          let preventScrollValue: boolean|undefined;
          const originalFocus = firstItem.focus.bind(firstItem);
          firstItem.focus = (options?: FocusOptions) => {
            preventScrollValue = options?.preventScroll;
            originalFocus(options);
          };

          firstItem.dispatchEvent(
              new MouseEvent('mouseover', {bubbles: true, composed: true}));
          assertEquals(true, preventScrollValue);
          menu.close();
        });

    test(
        'focuses items on arrow key navigation with preventScroll in ' +
            'unbounded mode',
        () => {
          menu.showAt(dots);
          const firstItem = menu.querySelector<HTMLElement>('.dropdown-item')!;
          let preventScrollValue: boolean|undefined;
          const originalFocus = firstItem.focus.bind(firstItem);
          firstItem.focus = (options?: FocusOptions) => {
            preventScrollValue = options?.preventScroll;
            originalFocus(options);
          };

          keyDownOn(menu, 0, [], 'ArrowDown');
          assertEquals(true, preventScrollValue);
          menu.close();
        });

    test('focuses wrapper with preventScroll in unbounded mode', () => {
      let preventScrollValue: boolean|undefined;
      const originalFocus = menu.$.wrapper.focus.bind(menu.$.wrapper);
      menu.$.wrapper.focus = (options?: FocusOptions) => {
        preventScrollValue = options?.preventScroll;
        originalFocus(options);
      };

      menu.showAt(dots);
      assertEquals(true, preventScrollValue);
      menu.close();
    });

    test('does not set preventScroll on focus in bounded mode', () => {
      // A menu that never had setUnbounded() called on it stays bounded.
      const boundedMenu = document.createElement('cr-action-menu');
      const item = document.createElement('button');
      item.classList.add('dropdown-item');
      boundedMenu.appendChild(item);
      document.body.appendChild(boundedMenu);
      assertFalse(boundedMenu.getDialog().hasAttribute('unbounded'));

      boundedMenu.showAt(dots);
      let preventScrollValue: boolean|undefined;
      const originalFocus = item.focus.bind(item);
      item.focus = (options?: FocusOptions) => {
        preventScrollValue = options?.preventScroll;
        originalFocus(options);
      };

      item.dispatchEvent(
          new MouseEvent('mouseover', {bubbles: true, composed: true}));
      assertEquals(false, preventScrollValue);
      boundedMenu.close();
      boundedMenu.remove();
    });
  });
  // </if>
});
