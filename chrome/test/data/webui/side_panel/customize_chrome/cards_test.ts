// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/cards.js';

import type {ButtonLabelElement} from 'chrome://customize-chrome-side-panel.top-chrome/button_label.js';
import type {CardsElement} from 'chrome://customize-chrome-side-panel.top-chrome/cards.js';
import {CustomizeChromeAction} from 'chrome://customize-chrome-side-panel.top-chrome/common.js';
import type {CustomizeChromePageRemote, ModuleSettings} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import {browserProxyFactory, CustomizeChromePageHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/customize_chrome.mojom-webui.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertNotStyle, assertStyle, installMock} from './test_support.js';

suite('CardsTest', () => {
  let customizeCards: CardsElement;
  let metrics: MetricsTracker;
  let handler: TestMock<CustomizeChromePageHandlerRemote>;
  let callbackRouterRemote: CustomizeChromePageRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      widgetPlatformEnabled: false,
    });
    metrics = fakeMetricsPrivate();
    handler = installMock(
        CustomizeChromePageHandlerRemote,
        (mock: CustomizeChromePageHandlerRemote) => {
          const {instance, remote} = browserProxyFactory.createForTest(mock);
          browserProxyFactory.setInstance(instance);
          callbackRouterRemote = remote;
        });
  });

  async function setupTest(
      modules: ModuleSettings[], modulesManaged: boolean,
      modulesVisible: boolean) {
    callbackRouterRemote.setModulesSettings(
        modules, modulesManaged, modulesVisible);

    customizeCards = document.createElement('customize-chrome-cards');
    document.body.appendChild(customizeCards);
    await handler.whenCalled('updateModulesSettings');
    await microtasksFinished();
  }

  function getToggleElement(): CrToggleElement {
    return customizeCards.$['showToggleContainer'].querySelector('cr-toggle')!;
  }

  function getCollapseElement() {
    return customizeCards.shadowRoot.querySelector('cr-collapse')!;
  }

  function getCardsMap(): Map<string, HTMLElement> {
    const elements: HTMLElement[] = Array.from(
        customizeCards.shadowRoot.querySelectorAll<HTMLElement>('.card'));
    return Object.freeze(new Map(elements.map(cardEl => {
      const cardNameEl =
          cardEl.querySelector<ButtonLabelElement>('.card-label');
      assertTrue(!!cardNameEl);
      assertNotEquals(null, cardNameEl.label);
      return [cardNameEl.label, cardEl];
    })));
  }

  function assertCardCheckedStatus(
      cards: Map<string, HTMLElement>, name: string, checked: boolean) {
    assertTrue(cards.has(name));
    const checkbox: CrCheckboxElement =
        cards.get(name)!.querySelector('cr-checkbox')!;
    assertEquals(checked, checkbox.checked);
  }

  function assertCardVisibility(
      cards: Map<string, HTMLElement>, name: string, visible: boolean) {
    assertTrue(cards.has(name));
    assertEquals(visible, isVisible(cards.get(name)!));
  }

  [true, false].forEach(visible => {
    test(
        `creating element shows correctly for cards visibility '${visible}'`,
        async () => {
          // Arrange & Act.
          await setupTest(
              [
                {
                  id: 'foo',
                  name: 'foo name',
                  description: null,
                  enabled: true,
                  visible: true,
                },
                {
                  id: 'bar',
                  name: 'bar name',
                  description: 'bar description',
                  enabled: true,
                  visible: true,
                },
                {
                  id: 'baz',
                  name: 'baz name',
                  description: null,
                  enabled: false,
                  visible: true,
                },
              ],
              /*modulesManaged=*/ false,
              /*modulesVisible=*/ visible);

          // Assert.
          assertEquals(visible, getToggleElement().checked);
          const policyIndicator =
              customizeCards.shadowRoot.querySelector('cr-policy-indicator');
          assertStyle(policyIndicator!, 'display', 'none');

          const collapseElement = getCollapseElement();
          assertEquals(visible, collapseElement.opened);

          const cards = getCardsMap();
          if (visible) {
            assertCardCheckedStatus(cards, 'foo name', true);
            assertCardCheckedStatus(cards, 'bar name', true);
            assertCardCheckedStatus(cards, 'baz name', false);
            assertFalse(cards.get('foo name')!.hasAttribute('has-description'));
            assertTrue(cards.get('bar name')!.hasAttribute('has-description'));
            assertFalse(cards.get('baz name')!.hasAttribute('has-description'));
          }
        });

    const toggleState = visible ? 'on' : 'off';
    test(`toggling 'Show cards' ${toggleState} shows correctly`, async () => {
      await setupTest(
          [
            {
              id: 'foo',
              name: 'foo name',
              description: 'foo description',
              enabled: true,
              visible: true,
            },
            {
              id: 'bar',
              name: 'bar name',
              description: null,
              enabled: false,
              visible: true,
            },
          ],
          /*modulesManaged=*/ false,
          /*modulesVisible=*/ visible);

      assertEquals(visible, getCollapseElement().opened);
      getToggleElement().click();
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      // Assert.
      assertEquals(!visible, getToggleElement().checked);
      assertEquals(!visible, getCollapseElement().opened);
      const cards = getCardsMap();
      assertCardCheckedStatus(cards, 'foo name', true);
      assertCardCheckedStatus(cards, 'bar name', false);
    });

    test(
        `toggling 'Show cards' ${toggleState} via its container works`,
        async () => {
          await setupTest(
              [
                {
                  id: 'foo',
                  name: 'foo name',
                  description: null,
                  enabled: true,
                  visible: true,
                },
                {
                  id: 'bar',
                  name: 'bar name',
                  description: 'bar description',
                  enabled: false,
                  visible: true,
                },
              ],
              /*modulesManaged=*/ false,
              /*modulesVisible=*/ visible);

          assertEquals(visible, getCollapseElement().opened);
          customizeCards.$.showToggleContainer.click();
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          // Assert.
          assertEquals(!visible, getToggleElement().checked);
          assertEquals(!visible, getCollapseElement().opened);
          const cards = getCardsMap();
          assertCardCheckedStatus(cards, 'foo name', true);
          assertCardCheckedStatus(cards, 'bar name', false);
        });

    test(
        `Policy disables toggling 'Show cards' when cards visibility is ${
            visible}`,
        async () => {
          await setupTest(
              [
                {
                  id: 'foo',
                  name: 'foo name',
                  description: null,
                  enabled: true,
                  visible: true,
                },
                {
                  id: 'bar',
                  name: 'bar name',
                  description: 'bar description',
                  enabled: false,
                  visible: true,
                },
              ],
              /*modulesManaged=*/ true,
              /*modulesVisible=*/ visible);

          customizeCards.$.showToggleContainer.click();
          await callbackRouterRemote.$.flushForTesting();
          await microtasksFinished();

          // Assert.
          assertEquals(visible, getToggleElement().checked);
        });

    test(
        `Policy disables actionable elements when cards visibility is ${
            visible}`,
        async () => {
          await setupTest(
              [
                {
                  id: 'foo',
                  name: 'foo name',
                  description: null,
                  enabled: true,
                  visible: true,
                },
                {
                  id: 'bar',
                  name: 'bar name',
                  description: 'bar description',
                  enabled: false,
                  visible: true,
                },
              ],
              /*modulesManaged=*/ true,
              /*modulesVisible=*/ visible);

          const policyIndicator =
              customizeCards.shadowRoot.querySelector('cr-policy-indicator');
          assertNotStyle(policyIndicator!, 'display', 'none');
          assertTrue(getToggleElement().disabled);
          const cards = getCardsMap();
          cards.forEach(cardEl => {
            const checkbox: CrCheckboxElement =
                cardEl.querySelector('cr-checkbox')!;
            assertTrue(checkbox.disabled);
          });
          assertCardCheckedStatus(cards, 'foo name', true);
          assertCardCheckedStatus(cards, 'bar name', false);
        });
  });

  test(
      'cards visiblity depends on their associated module settings',
      async () => {
        // Arrange/Act.
        await setupTest(
            [
              {
                id: 'foo',
                name: 'foo name',
                description: null,
                enabled: true,
                visible: true,
              },
              {
                id: 'bar',
                name: 'bar name',
                description: 'bar description',
                enabled: false,
                visible: false,
              },
            ],
            /*modulesManaged=*/ false,
            /*modulesVisible=*/ true);
        await microtasksFinished();

        // Assert.
        const cards = getCardsMap();
        assertCardVisibility(cards, 'foo name', true);
        assertCardVisibility(cards, 'bar name', false);
      });


  test('cards can be disabled/enabled via their checkbox', async () => {
    // Arrange & Act.
    await setupTest(
        [
          {
            id: 'foo',
            name: 'foo name',
            description: null,
            enabled: true,
            visible: true,
          },
        ],
        /*modulesManaged=*/ false,
        /*modulesVisible=*/ true);

    const cards = getCardsMap();
    const fooCheckbox = cards.get('foo name')!.querySelector('cr-checkbox');
    assertTrue(!!fooCheckbox);

    // Act.
    fooCheckbox.click();
    await fooCheckbox.updateComplete;

    // Assert.
    assertDeepEquals(['foo', true], handler.getArgs('setModuleDisabled')[0]);
    assertCardCheckedStatus(cards, 'foo name', false);
    assertEquals(1, metrics.count('NewTabPage.Modules.Disabled', 'foo'));
    assertEquals(
        1, metrics.count('NewTabPage.Modules.Disabled.Customize', 'foo'));

    // Act.
    fooCheckbox.click();
    await fooCheckbox.updateComplete;

    // Assert.
    assertDeepEquals(['foo', false], handler.getArgs('setModuleDisabled')[1]);
    assertCardCheckedStatus(cards, 'foo name', true);
    assertEquals(1, metrics.count('NewTabPage.Modules.Enabled', 'foo'));
    assertEquals(
        1, metrics.count('NewTabPage.Modules.Enabled.Customize', 'foo'));
  });

  test('cards can be disabled/enabled via their label', async () => {
    // Arrange & Act.
    await setupTest(
        [
          {
            id: 'foo',
            name: 'foo name',
            description: null,
            enabled: true,
            visible: true,
          },
        ],
        /*modulesManaged=*/ false,
        /*modulesVisible=*/ true);

    const cards = getCardsMap();
    const fooCard = cards.get('foo name')!;
    assertTrue(!!fooCard);
    const fooCheckbox = cards.get('foo name')!.querySelector('cr-checkbox');
    assertTrue(!!fooCheckbox);

    // Act.
    (fooCard).click();
    await fooCheckbox.updateComplete;

    // Assert.
    assertDeepEquals(['foo', true], handler.getArgs('setModuleDisabled')[0]);
    assertCardCheckedStatus(cards, 'foo name', false);
    assertEquals(1, metrics.count('NewTabPage.Modules.Disabled', 'foo'));
    assertEquals(
        1, metrics.count('NewTabPage.Modules.Disabled.Customize', 'foo'));

    // Act.
    fooCheckbox.click();
    await fooCheckbox.updateComplete;

    // Assert.
    assertDeepEquals(['foo', false], handler.getArgs('setModuleDisabled')[1]);
    assertCardCheckedStatus(cards, 'foo name', true);
    assertEquals(1, metrics.count('NewTabPage.Modules.Enabled', 'foo'));
    assertEquals(
        1, metrics.count('NewTabPage.Modules.Enabled.Customize', 'foo'));
  });

  test('only animates after initialization', async () => {
    // Arrange.
    customizeCards = document.createElement('customize-chrome-cards');
    document.body.appendChild(customizeCards);

    // Assert (no animation before initialize).
    assertTrue(getCollapseElement().noAnimation);

    // Act (initialize).
    callbackRouterRemote.setModulesSettings(
        [{
          id: 'foo',
          name: 'Foo',
          description: null,
          enabled: true,
          visible: true,
        }],
        /*modulesManaged=*/ false,
        /*modulesVisible=*/ true);
    await callbackRouterRemote.$.flushForTesting();

    // Assert (animation after initialize).
    assertFalse(getCollapseElement().noAnimation);

    // Act (update).
    callbackRouterRemote.setModulesSettings(
        [{
          id: 'bar',
          name: 'Bar',
          description: null,
          enabled: true,
          visible: true,
        }],
        /*modulesManaged=*/ false,
        /*modulesVisible=*/ true);
    await callbackRouterRemote.$.flushForTesting();

    // Assert (still animation after update).
    assertFalse(getCollapseElement().noAnimation);
  });

  test(
      'hides show cards description when widget platform is disabled',
      async () => {
        await setupTest(
            [], /*modulesManaged=*/ false, /*modulesVisible=*/ true);

        const titleEl = customizeCards.$.showToggleTitle;
        assertEquals(null, titleEl.labelDescription);
        assertFalse(isVisible(titleEl.$.labelDescription));
        assertFalse(getToggleElement().hasAttribute('aria-description'));
        assertFalse(customizeCards.$.showToggleContainer.hasAttribute(
            'has-description'));
      });

  test(
      'shows show cards description when widget platform is enabled',
      async () => {
        const description = 'Turn off to switch your page to Focus';
        loadTimeData.overrideValues({
          widgetPlatformEnabled: true,
          showCardsToggleDescription: description,
        });
        await setupTest(
            [], /*modulesManaged=*/ false, /*modulesVisible=*/ true);

        const titleEl = customizeCards.$.showToggleTitle;
        assertEquals(description, titleEl.labelDescription);
        assertTrue(isVisible(titleEl.$.labelDescription));
        assertEquals(
            description, titleEl.$.labelDescription.textContent.trim());
        assertEquals(
            description, getToggleElement().getAttribute('aria-description'));
        assertTrue(customizeCards.$.showToggleContainer.hasAttribute(
            'has-description'));
      });

  test('hides show cards description when managed by policy', async () => {
    loadTimeData.overrideValues({
      widgetPlatformEnabled: true,
      showCardsToggleDescription: 'Turn off to switch your page to Focus',
    });
    await setupTest([], /*modulesManaged=*/ true, /*modulesVisible=*/ true);

    const titleEl = customizeCards.$.showToggleTitle;
    assertEquals(null, titleEl.labelDescription);
    assertFalse(isVisible(titleEl.$.labelDescription));
    assertFalse(getToggleElement().hasAttribute('aria-description'));
    assertFalse(
        customizeCards.$.showToggleContainer.hasAttribute('has-description'));
  });

  test(
      'cards toggle and item labels keep desktop typography with refresh',
      async () => {
        await setupTest(
            [{
              id: 'foo',
              name: 'foo name',
              description: 'foo description',
              enabled: true,
              visible: true,
            }],
            /*modulesManaged=*/ false,
            /*modulesVisible=*/ true);
        // Stands in for .sp-card in app.css, which the text inherits from.
        customizeCards.style.fontSize = '12px';
        customizeCards.style.fontWeight = '500';
        customizeCards.style.lineHeight = '16px';
        document.documentElement.setAttribute('customize-chrome-refresh', '');
        try {
          for (const labelEl
                   of [customizeCards.$.showToggleTitle,
                       customizeCards.shadowRoot.querySelector<
                           ButtonLabelElement>('.card .card-label')!,
          ]) {
            assertStyle(labelEl.$.label, 'font-size', '12px');
            assertStyle(labelEl.$.label, 'font-weight', '500');
            assertStyle(labelEl.$.label, 'line-height', '16px');
            assertStyle(labelEl.$.labelDescription, 'font-size', '12px');
            assertStyle(labelEl.$.labelDescription, 'line-height', '16px');
          }
        } finally {
          document.documentElement.removeAttribute('customize-chrome-refresh');
        }
      });

  suite('Metrics', () => {
    setup(async () => {
      await setupTest([], /*modulesManaged=*/ false, /*modulesVisible=*/ true);
    });

    test('Clicking show cards toggle sets metric', async () => {
      getToggleElement().click();
      await callbackRouterRemote.$.flushForTesting();
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.CustomizeChromeSidePanelAction'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.CustomizeChromeSidePanelAction',
              CustomizeChromeAction.SHOW_CARDS_TOGGLE_CLICKED));
    });
  });
});
