// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {ModuleHeaderElementV2, WidgetResizeMenuState, WidgetResizeOption, WidgetResizeStateRequestEvent} from 'chrome://new-tab-page/lazy_load.js';
import {$$} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertFocus} from '../test_support.js';

suite('ModuleHeaderV2', () => {
  let moduleHeader: ModuleHeaderElementV2;

  function createModuleHeader() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    moduleHeader = document.createElement('ntp-module-header');
    document.body.appendChild(moduleHeader);
  }

  setup(() => {
    loadTimeData.overrideValues({widgetPlatformEnabled: false});
    createModuleHeader();
  });

  test('title only shows if headerText is not null', async () => {
    // Assert.
    assertFalse(isVisible(moduleHeader.$.title));

    // Act.
    moduleHeader.headerText = 'foo';
    await microtasksFinished();

    // Assert
    assertTrue(isVisible(moduleHeader.$.title));
  });

  test('renders slotted title icon before title', async () => {
    const slot = moduleHeader.shadowRoot.querySelector<HTMLSlotElement>(
        'slot[name="title-icon"]');
    assertTrue(!!slot);
    assertEquals(0, slot.assignedElements().length);

    const icon = document.createElement('cr-icon');
    icon.setAttribute('slot', 'title-icon');
    icon.setAttribute('icon', 'modules:tune');
    moduleHeader.headerText = 'foo';
    moduleHeader.appendChild(icon);
    await microtasksFinished();

    assertEquals(1, slot.assignedElements().length);
    assertEquals(icon, slot.assignedElements()[0]);
    assertTrue(isVisible(icon));
    assertTrue(
        !!(slot.compareDocumentPosition(moduleHeader.$.title) &
           Node.DOCUMENT_POSITION_FOLLOWING));
  });

  test('clicking the menu button shows the action menu', async () => {
    // Act.
    moduleHeader.$.menuButton.click();
    await microtasksFinished();

    // Assert.
    assertTrue(moduleHeader.$.actionMenu.open);
  });

  test('menu button exposes popup and expanded state', async () => {
    const menuButton = moduleHeader.$.menuButton;
    assertEquals('menu', menuButton.getAttribute('aria-haspopup'));
    assertEquals('false', menuButton.getAttribute('aria-expanded'));

    menuButton.click();
    await microtasksFinished();
    assertTrue(moduleHeader.$.actionMenu.open);
    assertEquals('true', menuButton.getAttribute('aria-expanded'));

    moduleHeader.$.actionMenu.close();
    await microtasksFinished();
    assertEquals('false', menuButton.getAttribute('aria-expanded'));

    menuButton.click();
    await microtasksFinished();
    assertEquals('true', menuButton.getAttribute('aria-expanded'));

    moduleHeader.$.actionMenu.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    await microtasksFinished();
    assertFalse(moduleHeader.$.actionMenu.open);
    assertEquals('false', menuButton.getAttribute('aria-expanded'));
  });

  test(
      'menu button ignores widget chrome opacity when widget platform is ' +
          'disabled',
      async () => {
        moduleHeader.style.setProperty('--ntp-widget-chrome-opacity', '0');
        await microtasksFinished();

        assertEquals('1', getComputedStyle(moduleHeader.$.menuButton).opacity);
      });

  test('menu items are displayed', async () => {
    // Act.
    moduleHeader.menuItems = [
      {
        action: 'foo',
        icon: 'modules:foo',
        text: 'Foo',
      },
      {
        action: 'bar',
        icon: 'modules:bar',
        text: 'Bar',
      },
    ];
    moduleHeader.$.menuButton.click();
    await microtasksFinished();

    // Assert.
    const dropDownItems = moduleHeader.shadowRoot.querySelectorAll('button');
    assertEquals(3, dropDownItems.length);
    assertEquals('foo', dropDownItems[0]!.id);
    assertEquals('bar', dropDownItems[1]!.id);
    assertEquals('customize-module', dropDownItems[2]!.id);
  });

  test('customize modules hides if `hideCustomize` is set', async () => {
    // Arrange.
    moduleHeader.menuItems = [
      {
        action: 'foo',
        icon: 'modules:foo',
        text: 'Foo',
      },
      {
        action: 'bar',
        icon: 'modules:bar',
        text: 'Bar',
      },
    ];
    moduleHeader.$.menuButton.click();
    await microtasksFinished();
    let dropDownItems = moduleHeader.shadowRoot.querySelectorAll('button');
    assertEquals(3, dropDownItems.length);
    assertEquals('customize-module', dropDownItems[2]!.id);
    const horizontalRule = $$(moduleHeader, 'hr');
    assertTrue(isVisible(horizontalRule));

    // Act.
    moduleHeader.hideCustomize = true;
    await microtasksFinished();

    // Assert.
    dropDownItems = moduleHeader.shadowRoot.querySelectorAll('button');
    assertEquals(2, dropDownItems.length);
    assertFalse(isVisible(horizontalRule));
  });


  test('horizontal rule shows if `menuItems` is not empty', async () => {
    // Act.
    moduleHeader.menuItems = [
      {
        action: 'baz',
        icon: 'modules:baz',
        text: 'Baz',
      },
    ];
    moduleHeader.$.menuButton.click();
    await microtasksFinished();

    // Assert.
    const horizontalRule = $$(moduleHeader, 'hr');
    assertTrue(isVisible(horizontalRule));
  });

  test('horizontal rule hides if `menuItems` is empty', async () => {
    // Act.
    moduleHeader.$.menuButton.click();
    await microtasksFinished();

    // Assert.
    const dropDownItems = moduleHeader.shadowRoot.querySelectorAll('button');
    assertEquals(1, dropDownItems.length);
    const horizontalRule = $$(moduleHeader, 'hr');
    assertFalse(isVisible(horizontalRule));
  });

  test('menu items use button type and decorative icons', async () => {
    moduleHeader.menuItems = [
      {action: 'foo', icon: 'modules:foo', text: 'Foo'},
    ];
    await microtasksFinished();

    const buttons = moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
        'button.dropdown-item');
    assertEquals(2, buttons.length);
    buttons.forEach(button => {
      assertEquals('button', button.getAttribute('type'));
    });

    const icons =
        moduleHeader.shadowRoot.querySelectorAll('cr-icon.action-menu-icon');
    assertEquals(2, icons.length);
    icons.forEach(icon => {
      assertEquals('true', icon.getAttribute('aria-hidden'));
    });
  });

  test(
      'keeps legacy menu keyboard behavior when widget platform is disabled',
      async () => {
        moduleHeader.menuItems = [
          {action: 'foo', icon: 'modules:foo', text: 'Foo'},
        ];
        await microtasksFinished();

        const buttons = Array.from(
            moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                'button.dropdown-item'));
        assertEquals(2, buttons.length);

        moduleHeader.$.menuButton.click();
        await microtasksFinished();

        assertTrue(moduleHeader.$.actionMenu.open);

        buttons[0]!.focus();
        const endEvent = new KeyboardEvent('keydown', {
          key: 'End',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        moduleHeader.$.actionMenu.dispatchEvent(endEvent);
        assertFalse(endEvent.defaultPrevented);
        assertEquals(buttons[0], moduleHeader.shadowRoot.activeElement);

        buttons[1]!.focus();
        const homeEvent = new KeyboardEvent('keydown', {
          key: 'Home',
          bubbles: true,
          composed: true,
          cancelable: true,
        });
        moduleHeader.$.actionMenu.dispatchEvent(homeEvent);
        assertFalse(homeEvent.defaultPrevented);
        assertEquals(buttons[1], moduleHeader.shadowRoot.activeElement);
      });

  test(
      'ignores resize options and uses default menu when widget platform ' +
          'is disabled',
      async () => {
        assertFalse(moduleHeader.hasAttribute('widget-platform-enabled'));

        let stateRequests = 0;
        moduleHeader.addEventListener(
            'widget-resize-state-request',
            (e: WidgetResizeStateRequestEvent) => {
              stateRequests++;
              e.detail.setState({
                options: [
                  {colSpan: 2, rowSpan: 2, disabled: false, selected: true},
                ],
              });
            });

        moduleHeader.$.menuButton.click();
        await microtasksFinished();

        assertEquals(0, stateRequests);
        assertTrue(moduleHeader.$.actionMenu.open);
        assertEquals(
            null, moduleHeader.shadowRoot.querySelector('#sizeSection'));
        assertEquals(
            0, moduleHeader.shadowRoot.querySelectorAll('.size-option').length);

        const buttonRect = moduleHeader.$.menuButton.getBoundingClientRect();
        const dialog = moduleHeader.$.actionMenu.getDialog();
        const dialogRect = dialog.getBoundingClientRect();
        assertTrue(dialogRect.top < buttonRect.bottom);
        assertTrue(
            Math.abs(dialogRect.top - buttonRect.top) <= 1,
            `Expected dialog top near ${buttonRect.top}, got ${
                dialogRect.top}`);
        assertNotEquals('210px', getComputedStyle(dialog).minWidth);
      });

  suite('WidgetPlatform', () => {
    setup(() => {
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      createModuleHeader();
    });

    test(
        'replaces legacy menu items with customize and remove actions',
        async () => {
          moduleHeader.menuItems = [
            {
              action: 'disable',
              icon: 'modules:visibility_off',
              text: 'Don\'t show Foo',
            },
            {
              action: 'info',
              icon: 'modules:info',
              text: 'About this card',
            },
            {
              action: 'signout',
              icon: 'modules:logout',
              text: 'Sign out',
            },
          ];
          moduleHeader.$.menuButton.click();
          await microtasksFinished();

          assertTrue(moduleHeader.$.actionMenu.open);
          const items = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  '#actionMenu > .dropdown-item'));
          assertDeepEquals(
              ['customize-module', 'disable'], items.map(item => item.id));
          assertDeepEquals(
              ['Customize widgets', 'Remove from page'],
              items.map(item => item.textContent.trim()));
          items.forEach(item => {
            assertTrue(isVisible(item));
            assertEquals('button', item.getAttribute('type'));
            assertEquals('menuitem', item.getAttribute('role'));
          });

          assertEquals(null, moduleHeader.shadowRoot.querySelector('#info'));
          assertEquals(null, moduleHeader.shadowRoot.querySelector('#signout'));
          assertEquals(
              null,
              moduleHeader.shadowRoot.querySelector('#actionMenuDivider'));

          const customizeIcon = items[0]!.querySelector('cr-icon');
          const removeIcon = items[1]!.querySelector('cr-icon');
          assertTrue(!!customizeIcon && !!removeIcon);
          assertEquals('true', customizeIcon.getAttribute('aria-hidden'));
          assertEquals('true', removeIcon.getAttribute('aria-hidden'));
          assertEquals(
              loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
                  'modules:edit' :
                  'modules:edit-old',
              customizeIcon.getAttribute('icon'));
          assertEquals('cr:close', removeIcon.getAttribute('icon'));
          assertTrue(!!customizeIcon.shadowRoot?.querySelector('svg'));
          assertTrue(!!removeIcon.shadowRoot?.querySelector('svg'));
        });

    test('selects edit icon from webuiRoundedIconsEnabled', async () => {
      const originalRoundedIcons =
          loadTimeData.getBoolean('webuiRoundedIconsEnabled');
      try {
        for (const rounded of [true, false]) {
          loadTimeData.overrideValues({webuiRoundedIconsEnabled: rounded});
          createModuleHeader();
          await microtasksFinished();

          const customizeIcon = moduleHeader.shadowRoot.querySelector(
              '#customize-module cr-icon');
          assertTrue(!!customizeIcon);
          assertEquals(
              rounded ? 'modules:edit' : 'modules:edit-old',
              customizeIcon.getAttribute('icon'));
          assertTrue(!!customizeIcon.shadowRoot?.querySelector('svg'));
        }
      } finally {
        loadTimeData.overrideValues(
            {webuiRoundedIconsEnabled: originalRoundedIcons});
      }
    });

    test('hides customize button when hideCustomize is set', async () => {
      moduleHeader.hideCustomize = true;
      moduleHeader.$.menuButton.click();
      await microtasksFinished();

      const items = Array.from(
          moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
              '#actionMenu > .dropdown-item'));
      assertDeepEquals(['disable'], items.map(item => item.id));
      assertEquals(
          null, moduleHeader.shadowRoot.querySelector('#customize-module'));
      assertEquals(
          null, moduleHeader.shadowRoot.querySelector('#actionMenuDivider'));
    });

    test(
        'clicking customize and remove actions closes menu and fires events',
        async () => {
          let hostClicks = 0;
          moduleHeader.addEventListener('click', () => {
            hostClicks++;
          });

          moduleHeader.$.menuButton.click();
          await microtasksFinished();
          hostClicks = 0;

          const customizePromise =
              eventToPromise('customize-module', moduleHeader);
          const customizeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#customize-module');
          assertTrue(!!customizeButton);
          customizeButton.click();
          const customizeEvent = await customizePromise;
          assertTrue(customizeEvent.bubbles);
          assertTrue(customizeEvent.composed);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertEquals(0, hostClicks);

          moduleHeader.$.menuButton.click();
          await microtasksFinished();
          hostClicks = 0;

          const disablePromise =
              eventToPromise('disable-button-click', moduleHeader);
          const removeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#disable');
          assertTrue(!!removeButton);
          removeButton.click();
          const disableEvent = await disablePromise;
          assertTrue(disableEvent.bubbles);
          assertTrue(disableEvent.composed);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertEquals(0, hostClicks);
        });

    test('menu button follows widget chrome opacity unless open', async () => {
      const menuButton = moduleHeader.$.menuButton;
      menuButton.style.transition = 'none';
      assertEquals('1', getComputedStyle(menuButton).opacity);

      moduleHeader.style.setProperty('--ntp-widget-chrome-opacity', '0');
      assertEquals('0', getComputedStyle(menuButton).opacity);

      menuButton.click();
      await microtasksFinished();
      assertTrue(moduleHeader.$.actionMenu.open);
      assertEquals('true', menuButton.getAttribute('aria-expanded'));
      assertEquals('1', getComputedStyle(menuButton).opacity);

      moduleHeader.$.actionMenu.close();
      await microtasksFinished();
      assertEquals('false', menuButton.getAttribute('aria-expanded'));
      // close() restores focus to the menu button; blur it to check the
      // resting state.
      menuButton.blur();
      assertEquals('0', getComputedStyle(menuButton).opacity);
    });

    test(
        'menu button stays visible when title actions are slotted',
        async () => {
          const menuButton = moduleHeader.$.menuButton;
          menuButton.style.transition = 'none';
          moduleHeader.style.setProperty('--ntp-widget-chrome-opacity', '0');
          assertEquals('0', getComputedStyle(menuButton).opacity);

          const action = document.createElement('button');
          action.setAttribute('slot', 'title-actions');
          moduleHeader.appendChild(action);
          await microtasksFinished();
          assertTrue(moduleHeader.hasAttribute('has-title-actions'));
          assertEquals('1', getComputedStyle(menuButton).opacity);

          action.remove();
          await microtasksFinished();
          assertFalse(moduleHeader.hasAttribute('has-title-actions'));
          assertEquals('0', getComputedStyle(menuButton).opacity);
        });

    test('styles remove action with error color token', async () => {
      moduleHeader.style.setProperty(
          '--color-menu-item-foreground', 'rgb(31, 31, 31)');
      moduleHeader.style.setProperty('--color-sys-error', 'rgb(179, 38, 30)');
      moduleHeader.style.setProperty('--iron-icon-fill-color', 'rgb(0, 0, 0)');
      moduleHeader.$.menuButton.click();
      await microtasksFinished();

      const customizeButton =
          moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
              '#customize-module')!;
      const removeButton =
          moduleHeader.shadowRoot.querySelector<HTMLButtonElement>('#disable')!;
      const removeIcon = removeButton.querySelector('cr-icon')!;

      assertEquals('rgb(31, 31, 31)', getComputedStyle(customizeButton).color);
      assertEquals('rgb(179, 38, 30)', getComputedStyle(removeButton).color);
      assertEquals('rgb(179, 38, 30)', getComputedStyle(removeIcon).color);
      assertEquals('rgb(179, 38, 30)', getComputedStyle(removeIcon).fill);
    });
  });

  suite('ResizeOptions', () => {
    let resizeState: WidgetResizeMenuState|null = null;
    let stateRequests = 0;

    function attachResizeStateListener(header: ModuleHeaderElementV2) {
      header.addEventListener(
          'widget-resize-state-request', (e: WidgetResizeStateRequestEvent) => {
            stateRequests++;
            if (resizeState) {
              e.detail.setState(resizeState);
            }
          });
    }

    function createResizeOptions(overrides: {
      selected?: {colSpan: number, rowSpan: number}|null,
      disabled?: Array<{colSpan: number, rowSpan: number}>,
    } = {}): WidgetResizeOption[] {
      const selected = overrides.selected === undefined ?
          {colSpan: 1, rowSpan: 1} :
          overrides.selected;
      const disabled = overrides.disabled ?? [];
      const spans = [
        {colSpan: 1, rowSpan: 1},
        {colSpan: 2, rowSpan: 1},
        {colSpan: 1, rowSpan: 2},
        {colSpan: 2, rowSpan: 2},
      ];
      return spans.map(({colSpan, rowSpan}) => {
        return {
          colSpan,
          rowSpan,
          disabled: disabled.some(
              span => span.colSpan === colSpan && span.rowSpan === rowSpan),
          selected: selected !== null && selected.colSpan === colSpan &&
              selected.rowSpan === rowSpan,
        };
      });
    }

    async function openMenuWithResizeState(
        state?: Partial<WidgetResizeMenuState>) {
      resizeState = state ? {
        options: createResizeOptions(),
        ...state,
      } :
                            null;
      if (moduleHeader.$.actionMenu.open) {
        moduleHeader.$.actionMenu.close();
        await microtasksFinished();
      }
      moduleHeader.$.menuButton.click();
      await microtasksFinished();
    }

    function nextFrame(): Promise<void> {
      return new Promise(resolve => requestAnimationFrame(() => resolve()));
    }

    function pressKey(
        target: EventTarget, key: string,
        init: KeyboardEventInit = {}): KeyboardEvent {
      const event = new KeyboardEvent('keydown', {
        key,
        bubbles: true,
        composed: true,
        cancelable: true,
        ...init,
      });
      target.dispatchEvent(event);
      return event;
    }

    setup(() => {
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      resizeState = null;
      stateRequests = 0;
      createModuleHeader();
      attachResizeStateListener(moduleHeader);
    });

    test('hides size options by default', async () => {
      await openMenuWithResizeState();

      assertEquals(null, moduleHeader.shadowRoot.querySelector('#sizeSection'));
      assertEquals(
          0, moduleHeader.shadowRoot.querySelectorAll('.size-option').length);
    });

    test(
        'renders accessible card size group and active selection when enabled',
        async () => {
          await openMenuWithResizeState({
            options: createResizeOptions({selected: {colSpan: 2, rowSpan: 1}}),
          });

          const section = moduleHeader.shadowRoot.querySelector('#sizeSection');
          assertTrue(!!section);
          assertEquals('none', section.getAttribute('role'));

          const label = moduleHeader.shadowRoot.querySelector('#sizeLabel');
          assertTrue(!!label);
          assertEquals('Card size', label.textContent.trim());
          assertEquals('true', label.getAttribute('aria-hidden'));

          const group = moduleHeader.shadowRoot.querySelector('#sizeOptions');
          assertTrue(!!group);
          assertEquals('group', group.getAttribute('role'));
          assertEquals('sizeLabel', group.getAttribute('aria-labelledby'));

          const buttons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertEquals(4, buttons.length);
          assertDeepEquals(
              ['1×1', '2×1', '1×2', '2×2'],
              buttons.map(button => button.textContent.trim()));
          assertDeepEquals(
              ['1 by 1', '2 by 1', '1 by 2', '2 by 2'],
              buttons.map(button => button.getAttribute('aria-label')));
          assertDeepEquals(
              ['false', 'true', 'false', 'false'],
              buttons.map(button => button.getAttribute('aria-checked')));
          buttons.forEach(button => {
            assertEquals('menuitemradio', button.getAttribute('role'));
            assertFalse(button.disabled);
          });
        });

    test(
        'marks no option checked when no option is selected', async () => {
          await openMenuWithResizeState({
            options: createResizeOptions({selected: null}),
          });

          const buttons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertEquals(4, buttons.length);
          assertDeepEquals(
              ['false', 'false', 'false', 'false'],
              buttons.map(button => button.getAttribute('aria-checked')));
        });

    test(
        'clicking a size option closes the menu and dispatches resize request',
        async () => {
          await openMenuWithResizeState({});
          await nextFrame();

          const resizeEventPromise =
              eventToPromise('widget-resize-request', moduleHeader);
          const button1x1 =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  'button.size-option[data-col-span="1"][data-row-span="1"]');
          const button2x2 =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  'button.size-option[data-col-span="2"][data-row-span="2"]');
          assertTrue(!!button1x1);
          assertTrue(!!button2x2);
          button2x2.click();
          await microtasksFinished();

          const event = await resizeEventPromise;
          assertDeepEquals({colSpan: 2, rowSpan: 2}, event.detail);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertFocus(moduleHeader.$.menuButton);
          // Does not mutate local checked state optimistically.
          assertEquals('true', button1x1.getAttribute('aria-checked'));
          assertEquals('false', button2x2.getAttribute('aria-checked'));

          // Reopening with unchanged provider state preserves 1x1 checked.
          moduleHeader.$.menuButton.click();
          await microtasksFinished();
          const reopened1x1 = moduleHeader.shadowRoot.querySelector(
              'button.size-option[data-col-span="1"][data-row-span="1"]');
          const reopened2x2 = moduleHeader.shadowRoot.querySelector(
              'button.size-option[data-col-span="2"][data-row-span="2"]');
          assertTrue(!!reopened1x1);
          assertTrue(!!reopened2x2);
          assertEquals('true', reopened1x1.getAttribute('aria-checked'));
          assertEquals('false', reopened2x2.getAttribute('aria-checked'));
        });

    test(
        'renders disabled options and ignores clicks on them', async () => {
          await openMenuWithResizeState({
            options: createResizeOptions({
              selected: {colSpan: 1, rowSpan: 1},
              disabled: [{colSpan: 2, rowSpan: 1}, {colSpan: 2, rowSpan: 2}],
            }),
          });

          const buttons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertDeepEquals(
              [false, true, false, true], buttons.map(b => b.disabled));
          assertDeepEquals(
              ['true', 'false', 'false', 'false'],
              buttons.map(b => b.getAttribute('aria-checked')));

          let resizeRequests = 0;
          moduleHeader.addEventListener('widget-resize-request', () => {
            resizeRequests++;
          });
          buttons[1]!.dispatchEvent(new MouseEvent('click', {bubbles: true}));
          await microtasksFinished();
          assertEquals(0, resizeRequests);
          assertTrue(moduleHeader.$.actionMenu.open);

          buttons[1]!.disabled = false;
          buttons[1]!.click();
          await microtasksFinished();
          assertEquals(0, resizeRequests);
          assertTrue(moduleHeader.$.actionMenu.open);
        });

    test('requests resize state from ancestor when opening menu', async () => {
      const wrapper = document.createElement('div');
      const header = document.createElement('ntp-module-header');
      wrapper.appendChild(header);
      document.body.appendChild(wrapper);

      let providedState: WidgetResizeMenuState = {
        options: createResizeOptions({selected: {colSpan: 1, rowSpan: 2}}),
      };
      const onStateRequest = (e: WidgetResizeStateRequestEvent) => {
        e.detail.setState(providedState);
      };
      wrapper.addEventListener('widget-resize-state-request', onStateRequest);

      header.$.menuButton.click();
      await microtasksFinished();

      assertTrue(header.$.actionMenu.open);
      assertTrue(!!header.shadowRoot.querySelector('#sizeSection'));
      const checkedButton = header.shadowRoot.querySelector<HTMLButtonElement>(
          'button.size-option[aria-checked="true"]');
      assertTrue(!!checkedButton);
      assertEquals('1×2', checkedButton.textContent.trim());
      const buttons =
          Array.from(header.shadowRoot.querySelectorAll<HTMLButtonElement>(
              'button.size-option'));
      assertEquals(4, buttons.length);
      assertTrue(buttons.every(b => !b.disabled));

      // Reopening with empty options clears #sizeSection.
      header.$.actionMenu.close();
      await microtasksFinished();
      providedState = {options: []};
      header.$.menuButton.click();
      await microtasksFinished();
      assertTrue(header.$.actionMenu.open);
      assertEquals(null, header.shadowRoot.querySelector('#sizeSection'));

      // Reopen with options, then remove listener and verify stale
      // #sizeSection is cleared when no listener responds.
      header.$.actionMenu.close();
      await microtasksFinished();
      providedState = {
        options: createResizeOptions({selected: {colSpan: 2, rowSpan: 2}}),
      };
      header.$.menuButton.click();
      await microtasksFinished();
      assertTrue(!!header.shadowRoot.querySelector('#sizeSection'));

      header.$.actionMenu.close();
      await microtasksFinished();
      wrapper.removeEventListener(
          'widget-resize-state-request', onStateRequest);
      header.$.menuButton.click();
      await microtasksFinished();
      assertTrue(header.$.actionMenu.open);
      assertEquals(null, header.shadowRoot.querySelector('#sizeSection'));
    });

    test(
        'skips Lit update when opening menu with empty resize options',
        async () => {
          await microtasksFinished();
          resizeState = {options: []};

          moduleHeader.$.menuButton.click();
          assertFalse(moduleHeader.isUpdatePending);
          assertTrue(moduleHeader.$.actionMenu.open);
          assertEquals(
              null, moduleHeader.shadowRoot.querySelector('#sizeSection'));

          await microtasksFinished();
          assertEquals(
              null, moduleHeader.shadowRoot.querySelector('#sizeSection'));
        });

    test(
        'closes already-open menu without requesting resize state again',
        async () => {
          await openMenuWithResizeState({});
          await nextFrame();
          assertTrue(moduleHeader.$.actionMenu.open);
          assertEquals(1, stateRequests);

          moduleHeader.$.menuButton.click();
          await microtasksFinished();
          assertFalse(moduleHeader.$.actionMenu.open);
          assertEquals(1, stateRequests);
        });

    test(
        'does not open menu if disconnected while awaiting resize render',
        async () => {
          await microtasksFinished();
          let showAtCalls = 0;
          const origShowAt =
              moduleHeader.$.actionMenu.showAt.bind(moduleHeader.$.actionMenu);
          moduleHeader.$.actionMenu.showAt = (...args) => {
            showAtCalls++;
            return origShowAt(...args);
          };

          resizeState = {options: createResizeOptions()};
          moduleHeader.$.menuButton.click();
          assertTrue(moduleHeader.isUpdatePending);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertEquals(0, showAtCalls);

          moduleHeader.remove();
          await microtasksFinished();
          assertFalse(moduleHeader.$.actionMenu.open);
          assertEquals(0, showAtCalls);
        });

    test(
        'opens menu once with size section on synchronous double-click',
        async () => {
          await microtasksFinished();
          let showAtCalls = 0;
          let hadSizeSectionOnShowAt = false;
          const origShowAt =
              moduleHeader.$.actionMenu.showAt.bind(moduleHeader.$.actionMenu);
          moduleHeader.$.actionMenu.showAt = (...args) => {
            showAtCalls++;
            hadSizeSectionOnShowAt =
                !!moduleHeader.shadowRoot.querySelector('#sizeSection');
            return origShowAt(...args);
          };

          resizeState = {options: createResizeOptions()};
          moduleHeader.$.menuButton.click();
          moduleHeader.$.menuButton.click();
          assertFalse(moduleHeader.$.actionMenu.open);

          await microtasksFinished();
          assertTrue(moduleHeader.$.actionMenu.open);
          assertEquals(1, showAtCalls);
          assertTrue(hadSizeSectionOnShowAt);
        });

    test(
        'supports LTR and RTL horizontal arrow wrapping across size options',
        async () => {
          moduleHeader.menuItems = [
            {action: 'foo', icon: 'modules:foo', text: 'Foo'},
          ];
          await openMenuWithResizeState({});
          await nextFrame();

          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertEquals(4, sizeButtons.length);

          let actionMenuKeydowns = 0;
          moduleHeader.$.actionMenu.addEventListener('keydown', () => {
            actionMenuKeydowns++;
          });

          sizeButtons[0]!.focus();
          assertFocus(sizeButtons[0]!);

          assertTrue(pressKey(sizeButtons[0]!, 'ArrowRight').defaultPrevented);
          assertFocus(sizeButtons[1]!);

          assertTrue(pressKey(sizeButtons[1]!, 'ArrowLeft').defaultPrevented);
          assertFocus(sizeButtons[0]!);

          assertTrue(pressKey(sizeButtons[0]!, 'ArrowLeft').defaultPrevented);
          assertFocus(sizeButtons[3]!);

          assertTrue(pressKey(sizeButtons[3]!, 'ArrowRight').defaultPrevented);
          assertFocus(sizeButtons[0]!);

          assertEquals(0, actionMenuKeydowns);

          try {
            moduleHeader.dir = 'rtl';
            sizeButtons[0]!.focus();
            assertTrue(pressKey(sizeButtons[0]!, 'ArrowLeft').defaultPrevented);
            assertFocus(sizeButtons[1]!);

            assertTrue(
                pressKey(sizeButtons[1]!, 'ArrowRight').defaultPrevented);
            assertFocus(sizeButtons[0]!);

            assertTrue(
                pressKey(sizeButtons[0]!, 'ArrowRight').defaultPrevented);
            assertFocus(sizeButtons[3]!);
          } finally {
            moduleHeader.dir = 'ltr';
          }
        });

    test(
        'ignores modified arrow and Home/End keys and non-size focus',
        async () => {
          moduleHeader.menuItems = [
            {action: 'foo', icon: 'modules:foo', text: 'Foo'},
          ];
          await openMenuWithResizeState({});
          await nextFrame();

          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          const sizeOptions =
              moduleHeader.shadowRoot.querySelector('#sizeOptions')!;
          const customizeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#customize-module')!;

          const modifiers: Array<keyof KeyboardEventInit> =
              ['altKey', 'ctrlKey', 'metaKey', 'shiftKey'];
          for (const modifier of modifiers) {
            for (const key of ['ArrowLeft', 'ArrowRight', 'Home', 'End']) {
              sizeButtons[1]!.focus();
              assertFocus(sizeButtons[1]!);
              const event = pressKey(sizeButtons[1]!, key, {[modifier]: true});
              assertFalse(event.defaultPrevented);
              assertFocus(sizeButtons[1]!);
            }
          }

          customizeButton.focus();
          assertFocus(customizeButton);
          const nonSizeArrow = pressKey(sizeOptions, 'ArrowRight');
          assertFalse(nonSizeArrow.defaultPrevented);
          assertFocus(customizeButton);
        });

    test(
        'skips and wraps disabled size options during arrow navigation',
        async () => {
          await openMenuWithResizeState({
            options: createResizeOptions({
              disabled: [{colSpan: 2, rowSpan: 1}, {colSpan: 2, rowSpan: 2}],
            }),
          });
          await nextFrame();

          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          sizeButtons[0]!.focus();
          assertFocus(sizeButtons[0]!);

          assertTrue(pressKey(sizeButtons[0]!, 'ArrowRight').defaultPrevented);
          assertFocus(sizeButtons[2]!);

          assertTrue(pressKey(sizeButtons[2]!, 'ArrowRight').defaultPrevented);
          assertFocus(sizeButtons[0]!);

          assertTrue(pressKey(sizeButtons[0]!, 'ArrowLeft').defaultPrevented);
          assertFocus(sizeButtons[2]!);
        });

    test(
        'supports Home, End, ArrowDown, and ArrowUp across menu items',
        async () => {
          moduleHeader.menuItems = [
            {action: 'foo', icon: 'modules:foo', text: 'Foo'},
          ];
          await openMenuWithResizeState({});
          await nextFrame();

          assertEquals(null, moduleHeader.shadowRoot.querySelector('#foo'));
          assertEquals(
              null,
              moduleHeader.shadowRoot.querySelector('#actionMenuDivider'));

          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          const customizeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#customize-module')!;
          const removeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#disable')!;

          let headerKeydowns = 0;
          moduleHeader.addEventListener('keydown', () => {
            headerKeydowns++;
          });

          sizeButtons[1]!.focus();
          assertTrue(pressKey(sizeButtons[1]!, 'End').defaultPrevented);
          assertFocus(removeButton);
          assertEquals(0, headerKeydowns);

          assertTrue(pressKey(removeButton, 'Home').defaultPrevented);
          assertFocus(sizeButtons[0]!);
          assertEquals(0, headerKeydowns);

          sizeButtons[3]!.focus();
          pressKey(sizeButtons[3]!, 'ArrowDown');
          assertFocus(customizeButton);

          pressKey(customizeButton, 'ArrowDown');
          assertFocus(removeButton);

          sizeButtons[0]!.focus();
          pressKey(sizeButtons[0]!, 'ArrowUp');
          assertFocus(removeButton);

          removeButton.disabled = true;
          sizeButtons[0]!.focus();
          assertTrue(pressKey(sizeButtons[0]!, 'End').defaultPrevented);
          assertFocus(customizeButton);
        });

    test('ignores Home and End when menu has no selectable items', async () => {
      moduleHeader.hideCustomize = true;
      moduleHeader.menuItems = [];
      await openMenuWithResizeState();
      await nextFrame();

      const removeButton =
          moduleHeader.shadowRoot.querySelector<HTMLButtonElement>('#disable')!;
      removeButton.disabled = true;

      assertFalse(pressKey(moduleHeader.$.actionMenu, 'Home').defaultPrevented);
      assertFalse(pressKey(moduleHeader.$.actionMenu, 'End').defaultPrevented);
    });

    test(
        'closes menu on Escape and Tab and restores focus to menuButton',
        async () => {
          await openMenuWithResizeState({});
          await nextFrame();

          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          sizeButtons[0]!.focus();
          const escapeEvent = pressKey(sizeButtons[0]!, 'Escape');
          await microtasksFinished();
          assertTrue(escapeEvent.defaultPrevented);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertFocus(moduleHeader.$.menuButton);

          await openMenuWithResizeState({});
          await nextFrame();
          const reopenedSizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          reopenedSizeButtons[0]!.focus();
          const tabClosePromise =
              eventToPromise('tabkeyclose', moduleHeader.$.actionMenu);
          const tabEvent = pressKey(reopenedSizeButtons[0]!, 'Tab');
          await tabClosePromise;
          await microtasksFinished();
          assertTrue(tabEvent.defaultPrevented);
          assertFalse(moduleHeader.$.actionMenu.open);
          assertFocus(moduleHeader.$.menuButton);
        });

    test(
        'preserves visual LTR digit order for size options in RTL',
        async () => {
          moduleHeader.dir = 'rtl';
          await openMenuWithResizeState({
            options: createResizeOptions({selected: {colSpan: 2, rowSpan: 1}}),
          });

          function getVisualText(button: HTMLButtonElement): string {
            const walker =
                document.createTreeWalker(button, NodeFilter.SHOW_TEXT);
            let textNode: Node|null = null;
            let rawText = '';
            while ((textNode = walker.nextNode())) {
              if (textNode.nodeValue && textNode.nodeValue.trim().length > 0) {
                rawText = textNode.nodeValue;
                break;
              }
            }
            assertTrue(!!textNode);
            const trimmed = rawText.trim();
            const startOffset = rawText.indexOf(trimmed);
            const chars: Array<{ch: string, left: number}> = [];
            for (let i = 0; i < trimmed.length; i++) {
              const range = document.createRange();
              range.setStart(textNode, startOffset + i);
              range.setEnd(textNode, startOffset + i + 1);
              chars.push({
                ch: trimmed[i]!,
                left: range.getBoundingClientRect().left,
              });
            }
            return chars.sort((a, b) => a.left - b.left)
                .map(c => c.ch)
                .join('');
          }

          const button2x1 =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  'button.size-option[data-col-span="2"][data-row-span="1"]');
          const button1x2 =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  'button.size-option[data-col-span="1"][data-row-span="2"]');
          assertTrue(!!button2x1);
          assertTrue(!!button1x2);
          assertEquals('ltr', getComputedStyle(button2x1).direction);
          assertEquals('isolate', getComputedStyle(button2x1).unicodeBidi);
          assertEquals('2×1', getVisualText(button2x1));
          assertEquals('1×2', getVisualText(button1x2));
          moduleHeader.dir = 'ltr';
        });

    test(
        'positions cardPop menu below button after scrolling into view',
        async () => {
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          const topSpacer = document.createElement('div');
          topSpacer.style.height = '1200px';
          const bottomSpacer = document.createElement('div');
          bottomSpacer.style.height = '800px';
          moduleHeader = document.createElement('ntp-module-header');
          attachResizeStateListener(moduleHeader);
          resizeState = {options: createResizeOptions()};
          document.body.appendChild(topSpacer);
          document.body.appendChild(moduleHeader);
          document.body.appendChild(bottomSpacer);
          window.scrollTo(0, 0);
          await microtasksFinished();

          moduleHeader.$.menuButton.click();
          await microtasksFinished();

          const buttonRect = moduleHeader.$.menuButton.getBoundingClientRect();
          const dialogRect =
              moduleHeader.$.actionMenu.getDialog().getBoundingClientRect();
          assertTrue(
              Math.abs(dialogRect.top - (buttonRect.bottom + 6)) <= 1,
              `Expected dialog top near ${buttonRect.bottom + 6}, got ${
                  dialogRect.top}`);
          window.scrollTo(0, 0);
        });

    test(
        'distinguishes focused unchecked size option from checked option',
        async () => {
          moduleHeader.style.setProperty('--cr-animations-disabled', '1');
          moduleHeader.style.setProperty(
              '--color-sys-base-container', 'rgb(237, 242, 250)');
          moduleHeader.style.setProperty(
              '--color-sys-on-surface', 'rgb(25, 27, 31)');
          moduleHeader.style.setProperty(
              '--color-sys-tonal-container', 'rgb(211, 227, 253)');
          moduleHeader.style.setProperty(
              '--color-sys-on-tonal-container', 'rgb(4, 30, 73)');
          await openMenuWithResizeState({
            options: createResizeOptions({selected: {colSpan: 2, rowSpan: 1}}),
          });
          await nextFrame();

          const buttons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertEquals(4, buttons.length);
          buttons[0]!.focus();

          const focusedUncheckedStyle = getComputedStyle(buttons[0]!);
          const checkedStyle = getComputedStyle(buttons[1]!);
          const unfocusedUncheckedStyle = getComputedStyle(buttons[2]!);
          assertEquals(
              unfocusedUncheckedStyle.backgroundColor,
              focusedUncheckedStyle.backgroundColor);
          assertEquals(
              unfocusedUncheckedStyle.color, focusedUncheckedStyle.color);
          assertTrue(
              focusedUncheckedStyle.backgroundColor !==
              checkedStyle.backgroundColor);
          assertTrue(focusedUncheckedStyle.color !== checkedStyle.color);
        });

    test(
        'overrides menu focus ring token, cursor, and default border',
        async () => {
          moduleHeader.style.cursor = 'grab';
          moduleHeader.style.setProperty(
              '--cr-focus-outline-color', 'rgb(1, 2, 3)');
          moduleHeader.style.setProperty(
              '--color-new-tab-page-focus-ring', 'rgb(4, 5, 6)');
          moduleHeader.style.setProperty(
              '--color-sys-state-focus-ring', 'rgb(11, 87, 208)');
          await openMenuWithResizeState({});
          await nextFrame();

          const dialog = moduleHeader.$.actionMenu.getDialog();
          const sizeLabel =
              moduleHeader.shadowRoot.querySelector<HTMLElement>('#sizeLabel')!;
          const sizeButtons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          const customizeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#customize-module')!;
          const removeButton =
              moduleHeader.shadowRoot.querySelector<HTMLButtonElement>(
                  '#disable')!;

          assertEquals('default', getComputedStyle(dialog).cursor);
          assertEquals('default', getComputedStyle(sizeLabel).cursor);
          assertEquals('pointer', getComputedStyle(sizeButtons[0]!).cursor);
          assertEquals('pointer', getComputedStyle(customizeButton).cursor);
          assertEquals('pointer', getComputedStyle(removeButton).cursor);

          const dialogStyle = getComputedStyle(dialog);
          assertEquals('none', dialogStyle.borderTopStyle);
          assertEquals('0px', dialogStyle.borderTopWidth);

          assertEquals(
              'rgb(11, 87, 208)',
              getComputedStyle(moduleHeader.$.actionMenu)
                  .getPropertyValue('--cr-focus-outline-color')
                  .trim());
          assertEquals(
              'rgb(11, 87, 208)',
              getComputedStyle(sizeButtons[0]!)
                  .getPropertyValue('--cr-focus-outline-color')
                  .trim());
        });

    test(
        'renders provider-supplied options without grid clamping', async () => {
          await openMenuWithResizeState({
            options: [
              {colSpan: 2, rowSpan: 1, disabled: false, selected: false},
              {colSpan: 5, rowSpan: 4, disabled: false, selected: true},
              {colSpan: 3, rowSpan: 3, disabled: true, selected: false},
            ],
          });

          const buttons = Array.from(
              moduleHeader.shadowRoot.querySelectorAll<HTMLButtonElement>(
                  'button.size-option'));
          assertEquals(3, buttons.length);
          assertDeepEquals(
              ['2×1', '5×4', '3×3'],
              buttons.map(button => button.textContent.trim()));
          assertDeepEquals(
              ['2 by 1', '5 by 4', '3 by 3'],
              buttons.map(button => button.getAttribute('aria-label')));
          assertDeepEquals([false, false, true], buttons.map(b => b.disabled));
          assertDeepEquals(
              ['false', 'true', 'false'],
              buttons.map(b => b.getAttribute('aria-checked')));

          const resizeEventPromise =
              eventToPromise('widget-resize-request', moduleHeader);
          buttons[1]!.click();
          await microtasksFinished();

          const event = await resizeEventPromise;
          assertDeepEquals({colSpan: 5, rowSpan: 4}, event.detail);
          assertFalse(moduleHeader.$.actionMenu.open);
        });

    test(
        'positions widget platform menu below button without resize options',
        async () => {
          await openMenuWithResizeState();

          assertTrue(moduleHeader.hasAttribute('widget-platform-enabled'));
          assertEquals(
              null, moduleHeader.shadowRoot.querySelector('#sizeSection'));
          const dialog = moduleHeader.$.actionMenu.getDialog();
          assertEquals('210px', getComputedStyle(dialog).minWidth);

          const buttonRect = moduleHeader.$.menuButton.getBoundingClientRect();
          const dialogRect = dialog.getBoundingClientRect();
          assertTrue(dialogRect.top >= buttonRect.bottom);
          assertTrue(
              Math.abs(dialogRect.top - (buttonRect.bottom + 6)) <= 1,
              `Expected dialog top near ${buttonRect.bottom + 6}, got ${
                  dialogRect.top}`);
        });
  });
});
