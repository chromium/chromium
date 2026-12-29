// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import 'chrome://resources/cr_components/composebox/contextual_entrypoint_button.js';

import type {ContextualEntrypointButtonElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_button.js';
import {WindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
import {MojoPluralStringProxy} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {FakeMediaQueryList} from 'chrome://webui-test/fake_media_query_list.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {TestPluralStringProxy} from 'chrome://webui-test/test_plural_string_proxy.js';
import {$$, eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('ContextualEntrypointButton', () => {
  let entrypointButton: ContextualEntrypointButtonElement;

  function createEntrypointButton(): ContextualEntrypointButtonElement {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const element =
        document.createElement('cr-composebox-contextual-entrypoint-button');
    document.body.appendChild(element);
    return element;
  }

  setup(async () => {
    MojoPluralStringProxy.setInstance(new TestPluralStringProxy());
    entrypointButton = createEntrypointButton();
    await microtasksFinished();
  });

  test('clicking entrypoint fires event', async () => {
    // Act.
    const eventPromise =
        eventToPromise('context-menu-entrypoint-click', entrypointButton);
    const entrypoint = $$(entrypointButton, '#entrypoint');
    assertTrue(!!entrypoint);
    entrypoint.click();
    await microtasksFinished();

    // Assert.
    const event = await eventPromise;
    assertTrue(!!event);
    assertDeepEquals(
        entrypointButton.getAnchorPoint(), (event as CustomEvent).detail);
  });

  test('hides description when window is narrow', async () => {
    const mockMql = new FakeMediaQueryList('(width <= 264px)');

    const windowProxy = TestMock.fromClass(WindowProxy);
    windowProxy.setResultMapperFor('matchMedia', (query: string) => {
      if (query === '(width <= 264px)') {
        return mockMql;
      }
      return window.matchMedia(query);
    });

    WindowProxy.setInstance(windowProxy);

    const testElement = createEntrypointButton();
    testElement.showContextMenuDescription = true;
    await microtasksFinished();

    // Assert initial wide state.
    let description = $$(testElement, '#description');
    assertTrue(!!description);

    // Act: Simulate the window becoming narrow by firing the change event.
    mockMql.matches = true;
    await microtasksFinished();

    // Assert narrow state.
    description = $$(testElement, '#description');
    assertFalse(!!description);
  });

  test('ShowContextMenuDescription', async () => {
    loadTimeData.overrideValues({
      addContext: 'Add tabs and more',
    });

    const testElement = createEntrypointButton();
    testElement.showContextMenuDescription = false;
    await microtasksFinished();

    assertFalse(!!$$(testElement, '#description'));

    testElement.showContextMenuDescription = true;
    await microtasksFinished();

    const description = $$(testElement, '#description');
    assertTrue(!!description);
    assertEquals('Add tabs and more', description.textContent.trim());
  });

  test('disables animations when --cr-animations-disabled is 1', async () => {
    document.body.style.setProperty('--cr-animations-disabled', '1');
    const testElement = createEntrypointButton();
    testElement.showContextMenuDescription = true;
    testElement.setAttribute('glif-animation-state', 'started');
    await microtasksFinished();

    // selector: The query selector for the element to check.
    // style_assertion: The expected styles for the element.
    const checks = [
      {
        selector: '.aim-gradient-outer-blur',
        style_assertion: {
          'display': 'none',
        },
      },
      {
        selector: '.aim-gradient-solid',
        style_assertion: {
          'display': 'none',
        },
      },
      {
        selector: '.aim-background',
        style_assertion: {
          'display': 'none',
        },
      },
      {
        selector: '#entrypoint',
        style_assertion: {
          'animation-name': 'none',
        },
      },
      {
        selector: '#description',
        style_assertion: {
          'animation-name': 'none',
          'opacity': '1',
          'transform': 'none',
        },
      },
    ];

    for (const check of checks) {
      const element = $$(testElement, check.selector);
      assertTrue(!!element, `Expect an element with ${check.selector}`);
      const style = window.getComputedStyle(element);
      const actualStyles: Record<string, string> = {};
      for (const property of Object.keys(check.style_assertion)) {
        actualStyles[property] =
            style[property as keyof CSSStyleDeclaration] as unknown as string;
      }
      assertDeepEquals(
          actualStyles, check.style_assertion,
          `Expect ${check.selector} to have the following styles: ${
              JSON.stringify(check.style_assertion)}, got: ${
              JSON.stringify(actualStyles)}`);
    }

    // Clean up
    document.body.style.removeProperty('--cr-animations-disabled');
  });

  test('onIconAnimationend transitions to finished state', async () => {
    const testElement = createEntrypointButton();
    testElement.showContextMenuDescription = true;
    testElement.energyEffectAnimationEnabled = true;
    testElement.setAttribute('glif-animation-state', 'started');
    await microtasksFinished();

    assertEquals('started', testElement.getAttribute('glif-animation-state'));

    // Act: Simulate the icon-rotate animation completing.
    const icon = $$(testElement, '#entrypointIcon');
    assertTrue(!!icon);
    icon.dispatchEvent(
        new AnimationEvent('animationend', {animationName: 'icon-rotate'}));
    await microtasksFinished();

    // Assert.
    assertEquals('finished', testElement.getAttribute('glif-animation-state'));
  });

  test(
      'No animations when --cr-animations-disabled is 1 with energy effect',
      async () => {
        document.body.style.setProperty('--cr-animations-disabled', '1');
        const testElement = createEntrypointButton();
        testElement.showContextMenuDescription = true;
        testElement.energyEffectAnimationEnabled = true;
        testElement.setAttribute('glif-animation-state', 'started');
        await microtasksFinished();

        // selector: The query selector for the element to check.
        // style_assertion: The expected styles for the element.
        const checks = [
          {
            selector: '#entrypoint',
            style_assertion: {
              'animation-name': 'none',
            },
          },
          {
            selector: '#entrypointIcon',
            style_assertion: {
              'animation-name': 'none',
            },
          },
          {
            selector: '#description',
            style_assertion: {
              'animation-name': 'none',
              'opacity': '1',
              'transform': 'none',
            },
          },
        ];

        for (const check of checks) {
          const element = $$(testElement, check.selector);
          assertTrue(!!element, `Expect an element with ${check.selector}`);
          const style = window.getComputedStyle(element);
          const actualStyles: Record<string, string> = {};
          for (const property of Object.keys(check.style_assertion)) {
            actualStyles[property] =
                style[property as keyof CSSStyleDeclaration] as unknown as
                string;
          }
          assertDeepEquals(
              actualStyles, check.style_assertion,
              `Expect ${check.selector} to have the following styles: ${
                  JSON.stringify(check.style_assertion)}, got: ${
                  JSON.stringify(actualStyles)}`);
        }

        // Clean up
        document.body.style.removeProperty('--cr-animations-disabled');
      });

  suite('SmartTabSharingEntrypoint', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        tabFaviconChipsToCoinsEnabled: true,
      });

      entrypointButton = createEntrypointButton();
      await microtasksFinished();
    });

    test('STS is active (with description)', async () => {
      entrypointButton.smartTabSharingActive = true;
      entrypointButton.showContextMenuDescription = true;

      await microtasksFinished();
      await entrypointButton.updateComplete;

      const entrypoint = $$(entrypointButton, '#entrypoint');
      assertTrue(!!entrypoint);
      assertEquals(
          entrypointButton.i18n('addContextTitle'),
          entrypoint.getAttribute('title'));

      // Main icon remains "+"
      const icon = $$(entrypointButton, '#entrypointIcon');
      assertTrue(!!icon);
      assertEquals('cr:add', icon.getAttribute('icon'));

      // STS icon is shown in coins slot
      const coinIcon = $$(entrypointButton, '.sts-active-coin');
      assertTrue(!!coinIcon);
      assertEquals('composebox:screensaverAuto', coinIcon.getAttribute('icon'));
      assertEquals(
          entrypointButton.i18n('stsMegaplusShareRelevantOpenTabs'),
          coinIcon.getAttribute('title'));

      // Favicon group is NOT shown
      const faviconGroup = $$(entrypointButton, 'composebox-favicon-group');
      assertFalse(!!faviconGroup);
    });

    test('STS is active (description hidden)', async () => {
      entrypointButton.smartTabSharingActive = true;
      entrypointButton.showContextMenuDescription = false;

      await microtasksFinished();
      await entrypointButton.updateComplete;

      const entrypoint = $$(entrypointButton, '#entrypoint');
      assertTrue(!!entrypoint);
      assertTrue(
          entrypoint.classList.contains('pill-button'));  // Pill button layout
      assertEquals(
          entrypointButton.i18n('addContextTitle'),
          entrypoint.getAttribute('title'));

      // Main icon remains "+"
      const icon = $$(entrypointButton, '#entrypointIcon');

      assertTrue(!!icon);
      assertEquals('cr:add', icon.getAttribute('icon'));

      // STS icon is shown in coins slot
      const coinIcon = $$(entrypointButton, '.sts-active-coin');
      assertTrue(!!coinIcon);
      assertEquals('composebox:screensaverAuto', coinIcon.getAttribute('icon'));
      assertEquals(
          entrypointButton.i18n('stsMegaplusShareRelevantOpenTabs'),
          coinIcon.getAttribute('title'));
    });

    test('reports the STS icon while STS is active', async () => {
      const whenShown = eventToPromise<CustomEvent<HTMLElement|null>>(
          'smart-tab-sharing-icon-changed', entrypointButton);
      entrypointButton.smartTabSharingActive = true;
      const shown = (await whenShown).detail;
      assertTrue(!!shown);
      assertEquals($$(entrypointButton, '.sts-active-coin'), shown);

      // Showing the description re-creates the icon.
      const whenRecreated = eventToPromise<CustomEvent<HTMLElement|null>>(
          'smart-tab-sharing-icon-changed', entrypointButton);
      entrypointButton.showContextMenuDescription = true;
      const recreated = (await whenRecreated).detail;
      assertTrue(!!recreated);
      assertTrue(recreated !== shown);
      assertEquals($$(entrypointButton, '.sts-active-coin'), recreated);

      const whenHidden = eventToPromise<CustomEvent<HTMLElement|null>>(
          'smart-tab-sharing-icon-changed', entrypointButton);
      entrypointButton.smartTabSharingActive = false;
      assertEquals(null, (await whenHidden).detail);
    });

    test(
        'reports the STS icon gone when removed and back when re-added',
        async () => {
          const whenShown = eventToPromise<CustomEvent<HTMLElement|null>>(
              'smart-tab-sharing-icon-changed', entrypointButton);
          entrypointButton.smartTabSharingActive = true;
          assertTrue(!!(await whenShown).detail);

          const whenRemoved = eventToPromise<CustomEvent<HTMLElement|null>>(
              'smart-tab-sharing-icon-changed', entrypointButton);
          entrypointButton.remove();
          assertEquals(null, (await whenRemoved).detail);

          const whenReadded = eventToPromise<CustomEvent<HTMLElement|null>>(
              'smart-tab-sharing-icon-changed', entrypointButton);
          document.body.appendChild(entrypointButton);
          assertEquals(
              $$(entrypointButton, '.sts-active-coin'),
              (await whenReadded).detail);
        });

    test('reports no STS icon from an update after removal', async () => {
      const whenShown = eventToPromise<CustomEvent<HTMLElement|null>>(
          'smart-tab-sharing-icon-changed', entrypointButton);
      entrypointButton.smartTabSharingActive = true;
      assertTrue(!!(await whenShown).detail);

      const reported: Array<HTMLElement|null> = [];
      entrypointButton.addEventListener('smart-tab-sharing-icon-changed', e => {
        reported.push((e as CustomEvent<HTMLElement|null>).detail);
      });
      // Showing the description re-creates the icon in an update that runs
      // after the button is removed.
      entrypointButton.showContextMenuDescription = true;
      entrypointButton.remove();
      await entrypointButton.updateComplete;
      assertDeepEquals([null], reported);
    });

    test(
        'STS is inactive, description hidden, has tabs (show coins)',
        async () => {
          entrypointButton.smartTabSharingActive = false;
          entrypointButton.showContextMenuDescription = false;

          entrypointButton.sharedTabs = [
            {
              tabId: 1,
              url: 'https://example.com',
              title: 'Tab 1',
              showInCurrentTabChip: false,
              showInPreviousTabChip: false,
              isLoading: false,
              recentTab: false,
              lastActive: {internalValue: 0n},
            },
          ];
          await microtasksFinished();
          await entrypointButton.updateComplete;

          const entrypoint = $$(entrypointButton, '#entrypoint');
          assertTrue(!!entrypoint);
          assertFalse(entrypoint.classList.contains('sts-active'));
          assertTrue(entrypoint.classList.contains('pill-button'));

          // Main icon remains "+"
          const icon = $$(entrypointButton, '#entrypointIcon');
          assertTrue(!!icon);
          assertEquals('cr:add', icon.getAttribute('icon'));

          // Favicon group is shown
          const faviconGroup = $$(entrypointButton, 'composebox-favicon-group');
          assertTrue(!!faviconGroup);

          // STS icon is NOT shown
          const coinIcon = $$(entrypointButton, '.sts-active-coin');
          assertFalse(!!coinIcon);
        });
  });

  suite('getTabs_', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        tabFaviconChipsToCoinsEnabled: true,
      });
      entrypointButton = createEntrypointButton();
      await microtasksFinished();
    });

    const tab1: TabInfo = {
      tabId: 1,
      title: 'Tab 1',
      url: 'https://example1.com',
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    const tab2: TabInfo = {
      tabId: 2,
      title: 'Tab 2',
      url: 'https://example2.com',
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    const tab3: TabInfo = {
      tabId: 3,
      title: 'Tab 3',
      url: 'https://example3.com',
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    const tab4: TabInfo = {
      tabId: 4,
      title: 'Tab 4',
      url: 'https://example4.com',
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };

    test('combines and reverses sharedTabs and restoredTabs', async () => {
      entrypointButton.sharedTabs = [tab1, tab2];
      entrypointButton.restoredTabs = [tab3, tab4];
      entrypointButton.smartTabSharingActive = false;
      await entrypointButton.updateComplete;

      const faviconGroup =
          entrypointButton.shadowRoot.querySelector('composebox-favicon-group');
      assertTrue(!!faviconGroup);
      // sharedTabs reversed first ([tab2, tab1]), then restoredTabs reversed
      // ([tab4, tab3]).
      assertDeepEquals([tab2, tab1, tab4, tab3], faviconGroup.tabs);
    });

    test('handles empty sharedTabs', async () => {
      entrypointButton.sharedTabs = [];
      entrypointButton.restoredTabs = [tab3, tab4];
      await entrypointButton.updateComplete;

      const faviconGroup =
          entrypointButton.shadowRoot.querySelector('composebox-favicon-group');
      assertTrue(!!faviconGroup);
      // Only restoredTabs reversed: [tab4, tab3].
      assertDeepEquals([tab4, tab3], faviconGroup.tabs);
    });

    test('handles empty restoredTabs', async () => {
      entrypointButton.sharedTabs = [tab1, tab2];
      entrypointButton.restoredTabs = [];
      await entrypointButton.updateComplete;

      const faviconGroup =
          entrypointButton.shadowRoot.querySelector('composebox-favicon-group');
      assertTrue(!!faviconGroup);
      // Only sharedTabs reversed: [tab2, tab1].
      assertDeepEquals([tab2, tab1], faviconGroup.tabs);
    });

    test('hides favicon group when smartTabSharingActive is true', async () => {
      entrypointButton.sharedTabs = [tab1];
      entrypointButton.smartTabSharingActive = true;
      await microtasksFinished();

      const faviconGroup =
          entrypointButton.shadowRoot.querySelector('composebox-favicon-group');
      assertFalse(!!faviconGroup);
      const entrypoint =
          entrypointButton.shadowRoot.querySelector('#entrypoint');
      assertTrue(!!entrypoint);
      assertEquals(
          entrypointButton.i18n('addContextTitle'),
          entrypoint.getAttribute('aria-label'));
    });
  });

  suite('AriaLabel', () => {
    let pluralStringProxy: TestPluralStringProxy;

    setup(() => {
      pluralStringProxy = new TestPluralStringProxy();
      pluralStringProxy.text = 'Sharing 1 tab';
      MojoPluralStringProxy.setInstance(pluralStringProxy);
    });

    test('default aria-label with no tabs attached', async () => {
      const testElement = createEntrypointButton();
      await microtasksFinished();

      const entrypoint = $$(testElement, '#entrypoint');
      assertTrue(!!entrypoint);
      assertEquals(
          testElement.i18n('addContextTitle'),
          entrypoint.getAttribute('aria-label'));
    });

    test('aria-label includes plural string when tabs attached', async () => {
      const testElement = createEntrypointButton();
      testElement.sharedTabs = [
        {
          tabId: 1,
          title: 'Tab 1',
          url: 'https://example1.com',
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        },
      ];
      await microtasksFinished();
      await testElement.updateComplete;

      const entrypoint = $$(testElement, '#entrypoint');
      assertTrue(!!entrypoint);
      assertEquals(
          `${testElement.i18n('addContextTitle')}, Sharing 1 tab`,
          entrypoint.getAttribute('aria-label'));
    });
  });
});
